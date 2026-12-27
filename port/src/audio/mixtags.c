/* The kinds of the shadow mix's voices (port/include/port/mixshadow.h). Read-only on game data.
 *
 * Every synthesizer voice reaches the buses through its envelope command, and word 1 of that command is the address of
 * the voice's envelope state. So one state address names one voice in a task. The kinds:
 *  - Speech: the MP3 stream (gStreamVoice), every stream, also one that a music sequence starts (seqctrl.c).
 *  - Effects: a voice of the sound player (n_sndplayer.c): its N_ALVoice is the voice of one of the player's sound
 *    records. Short voice clips of the sound bank are sounds, so they are Effects.
 *  - Music: every other voice. In the audio sources only two clients allocate voices: the sound player and the three
 *    sequence players (n_csplayer.c), which play the music (tune.c).
 * A voice that the game released has no N_ALVoice while it ramps down. It keeps the kind it had last. A stolen voice,
 * and a voice that the game freed and took again in one frame, keep the kind of the old sound until the new sound
 * starts (below).
 *
 * This file reads the game's own synthesizer header (src/libultra/audio/n_synthInternals.h, one include path for this
 * file only), so N_PVoice has the game's layout in both builds. */
#include <ultra64.h>
#include <n_libaudio.h>
#include "n_synthInternals.h"
#include "conker/mp3.h"
#include "port/memory.h"
#include "port/mixshadow.h"
#include "port/host.h"
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

/* Weak: the platform library also links into tests that have no game. */
extern N_ALSynth *n_syn __attribute__((weak));
extern StreamVoice gStreamVoice __attribute__((weak));
ALMicroTime _n_sndpVoiceHandler(void *node) __attribute__((weak));

/* The game's view of a sound record (include/structs.h) has the offset of its voice and the stride of the player's array
   in both builds: game code indexes the same array with it (gVoiceSlots in dynamicsound.c). The proof runs compare the
   counts of each kind at 32 and 64 bits. */

/* The kinds of the voices: one entry per envelope state, kept from task to task while the shadow runs.
 *
 * A stolen voice (n_synallocvoice.c) gets its new owner at once, but its old sound plays on: the synthesizer ramps the
 * old sound down and stops it n_syn->paramSamples + 552 samples later, and only then starts the new one. A voice that
 * a player frees in a frame goes to pLameList, and _allocatePVoice takes voices from there first, with offset 0: its
 * old sound stops at paramSamples of that frame, which can lie after the start of the task. So when the kind of a voice
 * changes and the voice was stolen (offset is not 0), or it was in pAllocList at the start of the last task (its old
 * sound can still play), its envelopes keep the old kind until the new sound starts: the first ADPCM or resampler command of the voice that has A_INIT (a stop resets both, and the start
 * of a sound sets them), or, for a sound that has neither (raw samples at unity pitch), STEAL_SAMPLES after the start
 * of the task in which the change shows. The stop comes before then: paramSamples lies in the task of the change. A
 * voice that comes from pFreeList was silent, so it takes the new kind at once. */
enum { STEAL_SAMPLES = 736 + 552 };

struct Tag {
    unsigned state;            /* the envelope state's address word */
    unsigned resampler, adpcm; /* while pending: the voice's resampler and ADPCM states */
    enum MixKind kind;         /* the kind of the sound that plays */
    enum MixKind next;         /* while pending: the kind of the new owner */
    int pending;
    unsigned long long until;  /* while pending: the new kind from this sample time at the latest */
    unsigned long long played; /* the last walk that found the voice in pAllocList, plus 1 */
};
static struct Tag *gTags;
static unsigned gTagCount, gCapacity;
static unsigned *gPresent, gPresentCount; /* the entries of this task's voices */
static unsigned long long gSteals, gStartsSeen, gDeadlines, gReuses;
static unsigned long long gWalk; /* the walks so far, this one included */

static unsigned stateWord(const void *state) {
    return osVirtualToPhysical((void *)state) & 0xffffff & ~7u;
}

static const N_ALSndPlayer *soundPlayer(void) {
    if (_n_sndpVoiceHandler == NULL) return NULL;
    for (ALPlayer *client = n_syn->head; client != NULL; client = client->next) {
        if (client->handler == _n_sndpVoiceHandler) return (const N_ALSndPlayer *)client->clientData;
    }
    return NULL;
}

static enum MixKind kindOfVoice(const N_PVoice *voice, const N_ALSndPlayer *player) {
    uintptr_t v = (uintptr_t)voice->vvoice;
    if (v == 0) return MIX_UNTAGGED;
    if (player != NULL && player->sndState != NULL) {
        /* Integer addresses: the voice need not be in the player's array. */
        uintptr_t first = (uintptr_t)player->sndState + offsetof(struct SndState, voice);
        if (v >= first && (v - first) % sizeof(struct SndState) == 0 &&
            (v - first) / sizeof(struct SndState) < PORT_MIX_SOUND_STATES) return MIX_EFFECTS;
    }
    return MIX_MUSIC;
}

static struct Tag *find(unsigned state) {
    for (unsigned i = 0; i < gTagCount; i++) {
        if (gTags[i].state == state) return &gTags[i];
    }
    return NULL;
}

static void walk(const ALLink *head, const N_ALSndPlayer *player, unsigned long long clock, int allocated) {
    for (const ALLink *link = head->next; link != NULL; link = link->next) {
        const N_PVoice *voice = (const N_PVoice *)link;
        unsigned state = stateWord(voice->em_state);
        enum MixKind kind = kindOfVoice(voice, player);
        struct Tag *tag = find(state);
        if (tag == NULL) {
            /* A list longer than the synthesizer's voices is not a voice list: its extra voices stay untagged. */
            if (gTagCount == gCapacity) continue;
            tag = &gTags[gTagCount++];
            *tag = (struct Tag){.state = state, .kind = kind};
        } else {
            if (tag->pending && clock >= tag->until) {
                /* the limit passed in a task in which the shadow only followed the voices */
                tag->pending = 0;
                tag->kind = tag->next;
                gDeadlines++;
            }
            /* the voice was in pAllocList at the start of the last task: its old sound can still play */
            int played = tag->played == gWalk - 1;
            if (kind == MIX_UNTAGGED) {
                /* released: the voice keeps the kind it had last while it ramps down */
            } else if (tag->pending) {
                if (kind == tag->kind) tag->pending = 0;
                else tag->next = kind;
            } else if (kind != tag->kind) {
                if (tag->kind != MIX_UNTAGGED && (voice->offset != 0 || played)) {
                    tag->pending = 1;
                    tag->next = kind;
                    tag->resampler = voice->rs_state != NULL ? stateWord(voice->rs_state) : ~0u;
                    tag->adpcm = voice->dc_state != NULL ? stateWord(voice->dc_state) : ~0u;
                    tag->until = clock + STEAL_SAMPLES;
                    if (voice->offset != 0) gSteals++;
                    else gReuses++;
                } else {
                    tag->kind = kind;
                }
            }
        }
        if (allocated) tag->played = gWalk;
        if (gPresentCount < gCapacity) gPresent[gPresentCount++] = (unsigned)(tag - gTags);
    }
}

int port_mixTagVoices(unsigned long long clock) {
    gPresentCount = 0;
    if (&n_syn == NULL || n_syn == NULL) return 1;
    unsigned needed = n_syn->numPVoices > 0 ? (unsigned)n_syn->numPVoices : 0;
    if (needed > gCapacity) {
        struct Tag *tags = realloc(gTags, needed * sizeof(*gTags));
        if (tags != NULL) gTags = tags;
        unsigned *present = tags != NULL ? realloc(gPresent, needed * sizeof(*gPresent)) : NULL;
        if (present == NULL) return 0;
        gPresent = present;
        gCapacity = needed;
    }
    const N_ALSndPlayer *player = soundPlayer();
    gWalk++;
    walk(&n_syn->pAllocList, player, clock, 1);
    walk(&n_syn->pLameList, player, clock, 0);
    walk(&n_syn->pFreeList, player, clock, 0);
    return 1;
}

void port_mixVoiceStart(unsigned state) {
    state = state & 0xffffff & ~7u;
    for (unsigned i = 0; i < gPresentCount; i++) {
        struct Tag *tag = &gTags[gPresent[i]];
        if (tag->pending && (tag->resampler == state || tag->adpcm == state)) {
            tag->pending = 0;
            tag->kind = tag->next;
            gStartsSeen++;
        }
    }
}

enum MixKind port_mixKindOf(unsigned state, unsigned long long time) {
    state = state & 0xffffff & ~7u;
    if (&gStreamVoice != NULL && gStreamVoice.em_state != NULL && state == stateWord(gStreamVoice.em_state))
        return MIX_SPEECH;
    for (unsigned i = 0; i < gPresentCount; i++) {
        struct Tag *tag = &gTags[gPresent[i]];
        if (tag->state != state) continue;
        if (tag->pending && time >= tag->until) {
            tag->pending = 0;
            tag->kind = tag->next;
            gDeadlines++;
        }
        return tag->kind;
    }
    return MIX_UNTAGGED;
}

void port_mixTagCounts(unsigned long long *steals, unsigned long long *reuses, unsigned long long *starts,
                       unsigned long long *deadlines) {
    *steals = gSteals;
    *reuses = gReuses;
    *starts = gStartsSeen;
    *deadlines = gDeadlines;
}

int port_mixStreamStereo(void) {
    return &gStreamVoice != NULL && gStreamVoice.stereo != 0;
}

int port_mixStreamRing(unsigned *start, unsigned *end) {
    if (&gStreamVoice == NULL || gStreamVoice.decoder == NULL) return 0;
    *start = (unsigned)(uintptr_t)gStreamVoice.decoder->outBuf - PORT_RAM_BASE;
    *end = *start + (unsigned)sizeof(gStreamVoice.decoder->outBuf);
    return 1;
}
