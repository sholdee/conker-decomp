/*
 * The exported API of the audio engine module (viewer/src/audio/engine.ts is its only caller).
 *
 * Every function is a thin call into the game's own C: audio_init, the audio thread step, the sequence
 * player API of init/Audio/SeqPlayer/seqplayer.c and the sound player API of libultra/audio/n_sndplayer.c.
 */
#include "shim.h"
#include "conker/audio.h"
#include "../rsp/rsp.h"

#define EXPORT(name) __attribute__((export_name(name)))

u32 gEngineFrame;

extern u8 gAudioUcodeData[];
extern s32 gMp3Requests[16][4];
extern u32 gMp3RequestCount;
s32 audiomgr_loadedBanks(void);
s32 audiomgr_selfCheck(void);
void platform_forceAiLen(s32 samples);
u32 audiomgr_frameSamples(void);

static s32 sOutputRate;

/* ---- setup ------------------------------------------------------------------------------------------ */

/* Where the host writes rspboot + the microcode text (up to 0x2000 bytes) before ae_init. */
EXPORT("ae_ucodeText") u8 *ae_ucodeText(void) {
    return gUcodeImage;
}

/* Where the host writes the microcode data (up to 0x1000 bytes) before ae_init. */
EXPORT("ae_ucodeData") u8 *ae_ucodeData(void) {
    return gAudioUcodeData;
}

/* viClock: VI_NTSC_CLOCK or VI_PAL_CLOCK. fieldsPerKilosecond: 59940 (NTSC) or 50000 (PAL). */
EXPORT("ae_init") s32 ae_init(u32 viClock, u32 fieldsPerKilosecond) {
    osViClock = viClock;
    gAiFieldsPerSecond = fieldsPerKilosecond / 1000.0;
    rsp_reset();
    rsp_bindRdram((u8 *)RDRAM_BASE, RDRAM_SIZE);
    audio_init();
    sOutputRate = n_syn->outputRate;
    return sOutputRate;
}

/* ---- frames ----------------------------------------------------------------------------------------- */

/* Runs one step of the audio thread (two video fields on the console): the game builds a command list,
 * the RSP runs it, and the buffer of an earlier frame goes to the AI. Returns the number of sample pairs
 * that went to the AI in this step (0 during the first two steps); they are at ae_pcm(). */
EXPORT("ae_frame") s32 ae_frame(void) {
    game_frameStart();
    platform_frameStart();
    audiomgr_threadStep();
    gEngineFrame++;
    return gAiOutSamples;
}

EXPORT("ae_pcm") s16 *ae_pcm(void) {
    return gAiOut;
}

/* ---- sequences (src: init/Audio/SeqPlayer/seqplayer.c) ---------------------------------------------- */

EXPORT("ae_seqCount") s32 ae_seqCount(void) {
    return seqplayer_count();
}

EXPORT("ae_seqLength") u32 ae_seqLength(s32 sequence) {
    return seqplayer_seqLength(sequence);
}

/* AL_STOPPED 0, AL_PLAYING 1, AL_STOPPING 2, paused 3 */
EXPORT("ae_seqState") s32 ae_seqState(s32 player) {
    return audio_getSeqState(player);
}

EXPORT("ae_seqStop") void ae_seqStop(s32 player) {
    audio_stopSeq(player);
}

/* Loads `sequence` into the player. The player must be stopped (ae_seqState 0): on the console
 * audio_playSequence waits for the audio thread to stop it, and there is no second thread here. */
EXPORT("ae_seqLoad") s32 ae_seqLoad(s32 player, s32 sequence) {
    return audio_playSequence(player, sequence);
}

EXPORT("ae_seqPlay") void ae_seqPlay(s32 player) {
    audio_playSeqIfStopped(player);
}

EXPORT("ae_seqPause") void ae_seqPause(s32 player) {
    audio_pauseSeq(player);
}

EXPORT("ae_seqSetVolume") void ae_seqSetVolume(s32 player, s32 volume) {
    audio_setSeqVolume(player, volume);
}

EXPORT("ae_seqSetChannelsEnabled") void ae_seqSetChannelsEnabled(s32 player, s32 mask, s32 enable) {
    audio_setChannelsEnabled(player, mask, enable);
}

EXPORT("ae_seqSetChannelsFade") void ae_seqSetChannelsFade(s32 player, s32 mask, s32 volume) {
    audio_setChannelsFade(player, mask, volume);
}

EXPORT("ae_seqFadeChannels") void ae_seqFadeChannels(s32 player, s32 mask, s32 volume, s32 time) {
    audio_fadeChannelsVolume(player, mask, volume, time);
}

/* Bit n set: MIDI channel n holds an instrument (the sequence has sent it a program change). */
EXPORT("ae_seqChannelsInUse") s32 ae_seqChannelsInUse(s32 player) {
    N_ALCSPlayer *seqp = seqplayer_get(player);
    s32 mask = 0;
    s32 i;

    for (i = 0; i < 16; i++) {
        if (seqp->chanState[i].instrument != NULL) {
            mask |= 1 << i;
        }
    }
    return mask;
}

/* Sequence player fields, for diagnostics and tests. */
EXPORT("ae_seqInfo") s32 ae_seqInfo(s32 player, s32 which) {
    N_ALCSPlayer *seqp = seqplayer_get(player);
    ALLink *l;
    s32 n = 0;

    switch (which) {
        case 0: return seqp->curTime;
        case 1: return seqp->uspt;
        case 2: return seqp->nextDelta;
        case 3: return seqp->chanMask;
        case 4: return seqp->vol;
        case 5: return seqp->target != NULL;
        case 6: return seqp->bank != NULL;
        case 7:
            for (l = seqp->evtq.allocList.next; l != NULL; l = l->next) {
                n++;
            }
            return n;
        case 8: return seqp->nextEvent.type;
        case 9: return seqp->node.samplesLeft;
        case 10: return n_syn->curSamples;
        case 11:
            for (l = (ALLink *)seqp->vAllocHead; l != NULL; l = l->next) {
                n++;
            }
            return n;
        default: return 0;
    }
}

/* ---- single notes ----------------------------------------------------------------------------------
 * A player only sounds MIDI events while it plays a sequence, so the note player gets a sequence that
 * does nothing: one track with a loop around a 480-tick rest. It is built here in host order (it is not
 * ROM data). Compact sequence format: src: libultra/audio/n_csq.c:__n_alCSeqGetTrackEvent. */

static u8 sIdleSeqData[0x58] __attribute__((aligned(4)));
static ALCSeq sIdleSeq;

EXPORT("ae_notePlayerStart") void ae_notePlayerStart(s32 player) {
    static const u8 track[] = {
        0x00, AL_MIDI_Meta, AL_CMIDI_LOOPSTART_CODE, 0x00, 0x00, /* loop start 0 */
        0x83, 0x60, AL_MIDI_Meta, AL_CMIDI_LOOPEND_CODE, 0xFF, 0xFF, /* after 480 ticks: loop end, forever */
        0x00, 0x00, 0x00, 0x0A, /* back 10 bytes, to the delta after the loop start */
        0x00, AL_MIDI_Meta, AL_MIDI_META_EOT,
    };
    ALCMidiHdr *hdr = (ALCMidiHdr *)sIdleSeqData;
    N_ALCSPlayer *seqp = seqplayer_get(player);

    bzero(sIdleSeqData, sizeof(sIdleSeqData));
    hdr->trackOffset[0] = sizeof(ALCMidiHdr);
    hdr->division = 480;
    bcopy(track, sIdleSeqData + sizeof(ALCMidiHdr), sizeof(track));
    n_alCSeqNew(&sIdleSeq, sIdleSeqData);
    n_alCSPSetSeq(seqp, &sIdleSeq);
    audio_enableAllCspChannels(seqp);
    n_alCSPPlay(seqp);
}

/* src: libultra/audio/n_cspsendmidi.c */
EXPORT("ae_midi") void ae_midi(s32 player, s32 status, s32 byte1, s32 byte2) {
    n_alCSPSendMidi(seqplayer_get(player), 0, status, byte1, byte2);
}

/* ---- sounds (src: libultra/audio/n_sndplayer.c) ------------------------------------------------------ */

#define MAX_HANDLES 64
static SndState *sHandles[MAX_HANDLES];

/* audio_playSound(gSoundBank, id, ...). `id` is 1-based. Returns a handle (0-63), or -1. */
EXPORT("ae_soundPlay") s32 ae_soundPlay(s32 id, s32 volume, s32 pan, f32 pitch, s32 fxMix, s32 bus) {
    s32 i;

    for (i = 0; i < MAX_HANDLES; i++) {
        if (sHandles[i] == NULL) {
            audio_playSound(gSoundBank, id, volume, pan, pitch, fxMix, bus, &sHandles[i]);
            return sHandles[i] != NULL ? i : -1;
        }
    }
    return -1;
}

/* The sound's play state (0: ended). */
EXPORT("ae_soundState") s32 ae_soundState(s32 handle) {
    return audio_getSoundPlayState(&sHandles[handle]);
}

EXPORT("ae_soundStop") void ae_soundStop(s32 handle) {
    audio_stopSound(sHandles[handle]);
}

EXPORT("ae_soundStopAll") void ae_soundStopAll(void) {
    audio_stopAllSounds();
}

/* The number of sounds of the sound bank's instrument 0. */
EXPORT("ae_soundCount") s32 ae_soundCount(void) {
    return gSoundBank->instArray[0]->soundCount;
}

EXPORT("ae_instrumentCount") s32 ae_instrumentCount(void) {
    return gSoundBank->instCount;
}

/* ---- output ------------------------------------------------------------------------------------------ */

/* src: init/Audio/OutputMode/outputmode.c:audio_setOutputMode. 1 mono, 2 stereo, 3 narrow pan (half the
 * pan range; the game never sets it), 4 surround. */
EXPORT("ae_setOutputMode") void ae_setOutputMode(s32 mode) {
    audio_setOutputMode(mode);
}

/* src: init/Audio/OutputMode/outputmode.c:audio_setBusReverbMode. How aux bus `bus` (0 or 1) runs its
 * reverb; the game sets bus 1 per level (game/Audio/LevelMusic/levelmusic.c). */
EXPORT("ae_setBusReverbMode") void ae_setBusReverbMode(s32 bus, s32 mode) {
    audio_setBusReverbMode(bus, mode);
}

/* ---- statistics and test hooks ------------------------------------------------------------------------ */

EXPORT("ae_stat") u32 ae_stat(s32 which) {
    switch (which) {
        case 0: return gTaskInstructions;
        case 1: return gTaskCommands;
        case 2: return game_heapUsed();
        case 3: return gAudioHeap.cur - gAudioHeap.base;
        case 4: return gAiDropped;
        case 5: return audiomgr_loadedBanks();
        case 6: return gEngineFrame;
        case 7: return audiomgr_frameSamples();
        case 8: return gMp3RequestCount;
        case 9: return (u32)gMp3Requests;
        case 10: return gTaskListCopyLen;
        case 11: return gSwapLogCount;
        case 12: return (u32)gSwapLog;
        case 13: return (u32)gAudioHeap.base;
        case 14: return gAudioHeap.len;
        default: return 0;
    }
}

/* 0 when the module's view of audiomgr.c's bank state is intact (audiomgr_unit.c). Needs no ROM. */
EXPORT("ae_selfCheck") s32 ae_selfCheck(void) {
    return audiomgr_selfCheck();
}

/* The next read of AI_LEN_REG returns `samples` (see platform_forceAiLen). */
EXPORT("ae_forceAiLen") void ae_forceAiLen(s32 samples) {
    platform_forceAiLen(samples);
}

/* A buffer for tests and for the command list copy. */
static u8 sScratch[0x10000] __attribute__((aligned(16)));

EXPORT("ae_scratch") u8 *ae_scratch(void) {
    return sScratch;
}

/* Copies each task's command list (host order) to the first half of the scratch buffer. */
EXPORT("ae_captureCommands") void ae_captureCommands(s32 on) {
    gTaskListCopy = on ? sScratch : NULL;
    gTaskListCopyMax = sizeof(sScratch) / 2;
}

/* Runs one typed swap on `size` bytes at `p` (kind 0: sound blob, 1: instrument blob, 2: bank file,
 * 3: sequence table, 4: compact sequence header). */
EXPORT("ae_swap") void ae_swap(s32 kind, void *p, u32 size) {
    switch (kind) {
        case 0: swap_soundBlob(p, size); break;
        case 1: swap_instrumentBlob(p, size); break;
        case 2: swap_bankFile(p, size); break;
        case 3: swap_seqFile(p, size); break;
        case 4: swap_cseqHeader(p, size); break;
    }
}

/* ---- RSP access for the interpreter's unit tests ------------------------------------------------------ */

EXPORT("rsp_state") Rsp *rsp_state(void) {
    return &rsp;
}

EXPORT("rsp_reset") void rsp_resetExport(void) {
    rsp_reset();
    rsp_bindRdram((u8 *)RDRAM_BASE, RDRAM_SIZE);
}

EXPORT("rsp_setPc") void rsp_setPcExport(u32 pc) {
    rsp_setPc(pc);
}

EXPORT("rsp_run") u32 rsp_runExport(u32 maxInstructions) {
    return rsp_run(maxInstructions);
}

EXPORT("rsp_status") u32 rsp_statusExport(void) {
    return rsp_status();
}

EXPORT("rsp_ioWrite") void rsp_ioWriteExport(u32 reg, u32 data) {
    rsp_ioWrite(reg, data);
}

EXPORT("rsp_ioRead") u32 rsp_ioReadExport(u32 reg) {
    return rsp_ioRead(reg);
}

/* Offsets of the Rsp fields the tests read and write, so the TypeScript side does not hard-code the
 * struct layout. */
EXPORT("rsp_offset") u32 rsp_offset(s32 which) {
    switch (which) {
        case 0: return __builtin_offsetof(Rsp, r);
        case 1: return __builtin_offsetof(Rsp, vr);
        case 2: return __builtin_offsetof(Rsp, acc);
        case 3: return __builtin_offsetof(Rsp, vcol);
        case 4: return __builtin_offsetof(Rsp, vcoh);
        case 5: return __builtin_offsetof(Rsp, vccl);
        case 6: return __builtin_offsetof(Rsp, vcch);
        case 7: return __builtin_offsetof(Rsp, vce);
        case 8: return __builtin_offsetof(Rsp, mem);
        case 9: return __builtin_offsetof(Rsp, pc);
        default: return 0;
    }
}
