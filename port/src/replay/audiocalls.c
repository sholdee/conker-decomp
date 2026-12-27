/*
 * The walk of the measured audio calls (audiocalls.h).
 */
#include "audiocalls.h"
#include "port/host.h"

#include <stddef.h>

static const char *const gSequencerNames[SEQ_CALL_COUNT] = {
    "audio_playSeqIfStopped", "audio_setChannelNoteMesg", "audio_muteChannel", "audio_unmuteChannel",
    "audio_fadeChannelVolume", "func_100086FC", "audio_setChannelPan", "audio_fadeChannelsVolume",
    "audio_setChannelFade", "audio_setChannelsFade", "audio_setChannelsEnabled", "audio_setChannelMask",
    "audio_setChannelsFxBus", "audio_setSeqFxParam", "audio_setSeqFxMix", "audio_findSeqLoopMarkers",
    "audio_jumpToSeqMarker", "audio_playSequence", "audio_setSeqVolume", "audio_stopSeq", "audio_pauseSeq",
};

const char *acall_sequencerName(unsigned number) {
    return number >= 1 && number <= SEQ_CALL_COUNT ? gSequencerNames[number - 1] : NULL;
}

/* "audio_pauseSeq (player 0)" for a sequencer call, "sound_stop (handle 0x0374)" for a sound_stop call, "the bank
   release of game_loadLevel" for a store of gReleaseRawBanksPending, "audio_allocSoundState (sound 0x3a1)" for an
   allocation, "the sound player post of event 0x4000" for a post, "audio_stopSoundsWithFlags (flags 0x3)" and
   "audio_setSoundGroupVolume (group 1, volume 0x59d8)" for a loop, "sound_isPlaying (handle 0x0374) returning 1" for
   a return of sound_isPlaying, "kind 3 arg 604" for the others. */
static void describe(char *out, unsigned size, unsigned kind, unsigned argument) {
    const char *name = kind == CALL_SEQUENCER ? acall_sequencerName(argument >> 8) : NULL;
    if (name != NULL) {
        port_format(out, size, "%s (player %u)", name, argument & 0xFF);
    } else if (kind == CALL_SOUND_STOP) {
        port_format(out, size, "sound_stop (handle 0x%04x)", argument);
    } else if (kind == CALL_RELEASE_BANKS) {
        port_format(out, size, "the bank release of game_loadLevel");
    } else if (kind == CALL_SOUND_ALLOC) {
        port_format(out, size, "audio_allocSoundState (sound 0x%x)", argument);
    } else if (kind == CALL_SOUND_POST) {
        port_format(out, size, "the sound player post of event 0x%x", argument);
    } else if (kind == CALL_SOUND_LOOP && argument >> 24 == 1) {
        port_format(out, size, "audio_stopSoundsWithFlags (flags 0x%x)", argument & 0xFF);
    } else if (kind == CALL_SOUND_LOOP && argument >> 24 == 2) {
        port_format(out, size, "audio_setSoundGroupVolume (group %u, volume 0x%04x)", argument >> 16 & 0xFF,
                    argument & 0xFFFF);
    } else if (kind == CALL_IS_PLAYING) {
        port_format(out, size, "sound_isPlaying (handle 0x%04x) returning 1", argument);
    } else {
        port_format(out, size, "kind %u arg %u", kind, argument);
    }
}

int acall_init(AudioCalls *c, unsigned magic, const AudioCall *calls, unsigned count, unsigned frames,
               unsigned lastDispatch, char *why, unsigned size) {
    unsigned last;
    c->calls = calls;
    c->count = count;
    c->next = 0;
    c->sequencer = magic == ACALL_MAGIC2 || magic == ACALL_MAGIC3 || magic == ACALL_MAGIC4 || magic == ACALL_MAGIC5 ||
                   magic == ACALL_MAGIC6;
    c->soundStop = magic == ACALL_MAGIC3 || magic == ACALL_MAGIC4 || magic == ACALL_MAGIC5 || magic == ACALL_MAGIC6;
    c->releaseBanks = magic == ACALL_MAGIC4 || magic == ACALL_MAGIC5 || magic == ACALL_MAGIC6;
    c->soundQueue = magic == ACALL_MAGIC5 || magic == ACALL_MAGIC6;
    c->isPlaying = magic == ACALL_MAGIC6;
    if (magic != ACALL_MAGIC1 && magic != ACALL_MAGIC2 && magic != ACALL_MAGIC3 && magic != ACALL_MAGIC4 &&
        magic != ACALL_MAGIC5 && magic != ACALL_MAGIC6) {
        port_format(why, size, "audio calls: unknown file version %08x", magic);
        return 1;
    }
    last = c->isPlaying ? CALL_IS_PLAYING : c->soundQueue ? CALL_SOUND_LOOP : c->releaseBanks ? CALL_RELEASE_BANKS
         : c->soundStop ? CALL_SOUND_STOP : c->sequencer ? CALL_SEQUENCER : DISPATCH_PREFIX;
    for (unsigned i = 0; i < count; i++) {
        const AudioCall *call = &calls[i];
        if (call->kind < CALL_LEVEL_MUSIC || call->kind > last || call->frame >= frames ||
            call->dispatch > lastDispatch ||
            (call->kind == CALL_SEQUENCER && acall_sequencerName(call->argument >> 8) == NULL) ||
            (call->kind == CALL_SOUND_STOP && call->argument > 0xFFFF) ||
            (call->kind == CALL_RELEASE_BANKS && call->argument != 0) ||
            ((call->kind == CALL_SOUND_ALLOC || call->kind == CALL_SOUND_POST || call->kind == CALL_IS_PLAYING) &&
             call->argument > 0xFFFF) ||
            (call->kind == CALL_SOUND_LOOP && !(call->argument >> 24 == 1 && (call->argument & 0xFFFF00) == 0) &&
             call->argument >> 24 != 2) ||
            (i && (call->frame < call[-1].frame || call->dispatch < call[-1].dispatch))) {
            port_format(why, size, "audio calls: invalid record %u", i);
            return 1;
        }
    }
    return 0;
}

/* The kinds that a port can make more or fewer of than the original in a frame: these failures name an "extra
   call" or a "missing call". */
static int countedKind(unsigned kind) {
    return kind == CALL_SOUND_STOP || kind == CALL_RELEASE_BANKS || kind == CALL_SOUND_ALLOC ||
           kind == CALL_SOUND_POST || kind == CALL_SOUND_LOOP || kind == CALL_IS_PLAYING;
}

/* Whether a record after the next one, in logic frame `frame`, is this call. */
static int laterInFrame(const AudioCalls *c, unsigned kind, unsigned frame, unsigned argument) {
    for (unsigned i = c->next + 1; i < c->count && c->calls[i].frame <= frame; i++) {
        const AudioCall *later = &c->calls[i];
        if (later->kind == kind && later->frame == frame && later->argument == argument) {
            return 1;
        }
    }
    return 0;
}

int acall_take(AudioCalls *c, unsigned kind, unsigned frame, unsigned argument, const AudioCall **call,
               char *why, unsigned size) {
    char got[64], expected[64];
    describe(got, sizeof(got), kind, argument);
    if (c->next == c->count) {
        port_format(why, size, "audio calls: extra call %s in frame %u", got, frame);
        return 1;
    }
    *call = &c->calls[c->next];
    if ((*call)->kind != kind || (*call)->frame != frame || (*call)->argument != argument) {
        int later = laterInFrame(c, kind, frame, argument);
        describe(expected, sizeof(expected), (*call)->kind, (*call)->argument);
        if (countedKind(kind) && !later) {
            port_format(why, size, "audio calls: extra call %s in frame %u (the next record is %s in frame %u)", got,
                        frame, expected, (*call)->frame);
        } else if (countedKind((*call)->kind) &&
                   (*call)->frame == frame && later) {
            port_format(why, size, "audio calls: missing call %s in frame %u (the port made %s first)", expected,
                        frame, got);
        } else {
            port_format(why, size, "audio calls: expected %s in frame %u, got %s in frame %u", expected,
                        (*call)->frame, got, frame);
        }
        return 1;
    }
    c->next++;
    return 0;
}

const AudioCall *acall_peek(const AudioCalls *c) {
    return c->next < c->count ? &c->calls[c->next] : NULL;
}

int acall_endFrame(const AudioCalls *c, unsigned frame, char *why, unsigned size) {
    char missing[64];
    if (c->next < c->count) {
        const AudioCall *call = &c->calls[c->next];
        if (call->frame <= frame && call->kind != DISPATCH_PREFIX) {
            describe(missing, sizeof(missing), call->kind, call->argument);
            port_format(why, size, "audio calls: missing call: frame %u ended before %s of frame %u", frame, missing,
                        call->frame);
            return 1;
        }
    }
    return 0;
}
