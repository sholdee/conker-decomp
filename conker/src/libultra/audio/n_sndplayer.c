#include <n_libaudio.h>
#include "version.h"


ALMicroTime _n_sndpVoiceHandler(void *node);

/* N_ALSndPlayer plus the wave-table slot at 0x54 that n_libaudio.h lacks. */
typedef struct {
    /* 0x00 */ N_ALSndPlayer sndp;
    /* 0x54 */ void         *unk54;
} SndPlayer;

/* This file's .bss: the player and the volume-table pointer. */
static SndPlayer gSndPlayerData;
static u8 D_800428A8[0x10]; /* not referenced */
static s16 *gSoundGroupVolumes;

#ifndef MIN
#define MIN(a,b) (((a)<(b))?(a):(b))
#endif
#ifndef MAX
#define MAX(a,b) (((a)>(b))?(a):(b))
#endif

/* The sound-state record.  Every offset below is proven by a load or store in the
 * ROM.  0x10 really is an N_ALVoice: every n_alSyn* call in here
 * is passed `state + 0x10`, and `state + 0x2C` is that voice's fxBus.  include/structs.h repeats this
 * layout (with field names) for game code, which cannot include n_libaudio.h. */
typedef struct SndState {
    /* 0x00 */ struct SndState *next;
    /* 0x04 */ struct SndState *prev;
    /* 0x08 */ u8               pad8[0x4];
    /* 0x0C */ ALSound         *snd;
    /* 0x10 */ N_ALVoice        voice;
    /* 0x30 */ f32              ratio;    /* key-map cents ratio            */
    /* 0x34 */ f32              pitch;    /* pitch requested by the client  */
    /* 0x38 */ struct SndState **owner;
    /* 0x3C */ ALBank          *bank;
    /* 0x40 */ s32              retries;
    /* 0x44 */ s16              volume;      /* client volume  */
    /* 0x46 */ s16              envVolume;   /* envelope volume */
    /* 0x48 */ s32              segEnd;
    /* 0x4C */ s16              soundIndex;  /* sound index within the instrument */
    /* 0x4E */ u8               priority;
    /* 0x4F */ u8               pan;         /* pan   */
    /* 0x50 */ u8               fxMix;       /* fxmix */
    /* 0x51 */ u8               fxBus;       /* fx bus */
    /* 0x52 */ u8               unk52;
    /* 0x53 */ u8               flags;       /* flags */
    /* 0x54 */ u8               state;       /* play state */
} SndState;

/* The sound player's event.  N_ALEvent's `type` is declared s16 but is read UNSIGNED
 * here (the bit-flag event codes run up to 0x8000), and the payload after `state` is a
 * plain word that some events read as a float. */
typedef struct {
    /* 0x00 */ u16       type;
    /* 0x04 */ SndState *state;
    /* 0x08 */ union { s32 i; f32 f; } arg;
    /* 0x0C */ ALBank   *bank;
} SndEvent;

/* This file's .data. */
static SndState *gSndStateHead = NULL; /* allocated sound states: head */
static SndState *gSndStateTail = NULL; /* allocated sound states: tail */
static SndState *gSndStateFree = NULL; /* free sound states */
static N_ALSndPlayer *gSndPlayer = &gSndPlayerData.sndp;
static s16 gSndVoiceCount = 0; /* number of sounds playing */

void _n_handleEvent(SndEvent *event);
void audio_freeSoundState(SndState *arg0);
void _removeEvents(ALEventQueue *evtq, SndState *state, u16 typeMask);

void n_alSndpNew(SndPlayerConfig *c) {
    u32 i;
    void *ptr;
    N_ALEvent event;

    gSndPlayer->maxSounds = c->maxSounds;
    gSndPlayer->target = 0;
    gSndPlayer->drvr = n_syn;
    gSndPlayer->frameTime = 16000;

    ptr = alHeapAlloc(c->heap, c->maxStates, sizeof(SndState));
    gSndPlayer->sndState = ptr;
    ((SndPlayer *)gSndPlayer)->unk54 = c->waveRom;

    ptr = alHeapAlloc(c->heap, c->maxEvents, sizeof(N_ALEventListItem));
    n_alEvtqNew(&gSndPlayer->evtq, ptr, c->maxEvents);

    gSndStateFree = gSndPlayer->sndState;

    /* alLink() each sound-state record onto its predecessor to build the free
     * list.  The block-scoped ln/lst are the alLink() macro's own locals: they
     * own stack homes 0x28/0x24, which is why the two &arr[i] computations are
     * not shared.  The second operand really is &arr[i] - 1 and not &arr[i - 1]
     * -- golden scales i by 0x58 and THEN subtracts 0x58. */
    for (i = 1; i < c->maxStates; i++) {
        SndState *arr = gSndPlayer->sndState;
        {
            ALLink *ln = (ALLink *)&arr[i];
            ALLink *lst = (ALLink *)(&arr[i] - 1);
            ln->next = lst->next;
            ln->prev = lst;
            if (lst->next) {
                lst->next->prev = ln;
            }
            lst->next = ln;
        }
    }

    gSoundGroupVolumes = alHeapAlloc(c->heap, 2, c->maxVolumes);
    for (i = 0; i < c->maxVolumes; i++) {
        gSoundGroupVolumes[i] = 0x7FFF;
    }

    gSndPlayer->node.next = NULL;
    gSndPlayer->node.handler = _n_sndpVoiceHandler;
    gSndPlayer->node.clientData = gSndPlayer;
    n_alSynAddPlayer(&gSndPlayer->node);

    event.type = 32;
    n_alEvtqPostEvent(&gSndPlayer->evtq, &event, gSndPlayer->frameTime, 3);
    gSndPlayer->nextDelta = n_alEvtqNextEvent(&gSndPlayer->evtq, &gSndPlayer->nextEvent);
}

ALMicroTime _n_sndpVoiceHandler(void *node) {
    N_ALSndPlayer *alsp;
    N_ALEvent event;

    alsp = node;
    do {
        switch (alsp->nextEvent.type) {
        case 32:
            event.type = 32;
            n_alEvtqPostEvent(&alsp->evtq, &event, alsp->frameTime, 3);
            break;
        default:
            _n_handleEvent((SndEvent *)&alsp->nextEvent);
            break;
        }
        alsp->nextDelta = n_alEvtqNextEvent(&alsp->evtq, &alsp->nextEvent);
    } while (alsp->nextDelta == 0);

    alsp->curTime += alsp->nextDelta;
    return alsp->nextDelta;
}

void     audio_endSound(SndState *arg0);
void     audio_postSoundPitch(SndState *state);
SndState *audio_playSound(ALBank *bank, s16 soundId, u16 volume, u8 pan, f32 pitch, u8 fxMix, u8 fxBus,
                         SndState **owner);

/* Volume actually sent to the synth: the sound's own sample volume, scaled by the
   envelope segment volume, the client volume and the channel volume. */
#define SND_VOL                                                                  \
    ((gSoundGroupVolumes[keyMap->keyMin & 0x1F] *                                   \
      (state->envVolume * state->volume * snd->sampleVolume / 0x3F01)) / 0x7FFF)

/* Drain one event out of the sound player's queue.  Every arm works on the sound-state
   record named by the event; `state->state` is the play state (1 = playing, 2 = releasing,
   4/5 = waiting for a voice).  The loop re-enters itself with a synthesised event when an
   arm hands the record straight on to the next stage. */
void _n_handleEvent(SndEvent *event) {
    ALVoiceConfig vc;                /* 0x9C */
    ALSound      *snd;               /* 0x98 */
    ALKeyMap     *keyMap;            /* 0x94 */
    u8            pan;               /* 0x93 */
    SndEvent      evt;               /* 0x80 */
    SndEvent      copy;              /* 0x70 */
    s32           delta;             /* 0x6C */
    s32           fxmix;             /* 0x68 */
    s32           vol;               /* 0x64 */
    s32           tmp;               /* 0x60 */
    s32           noRoom;            /* 0x5C */
    s32           typeMask;          /* 0x58 */
    s32           done = 1;          /* 0x54 */
    s32           voice = 0;         /* 0x50 */
    SndState     *state = NULL;      /* 0x4C */
    SndState     *next = NULL;       /* 0x48 */
    s32           looping;           /* 0x44 */
#if VERSION <= VERSION_DEBUG
    SndState     *victim;
    SndEvent      stopEvt;
#endif

    do {
        if (next != NULL) {
            copy.state = state;
            copy.type = event->type;
            copy.arg.i = event->arg.i;
            event = &copy;
        }
        state = event->state;
        if (state == NULL) {
        }
        snd = state->snd;
        next = state->next;

        if ((snd == NULL) && (event->type != 0x4000)) {
            if (state->retries > 0) {
#if VERSION >= VERSION_US
                if ((event->type != 4) && (event->type != 8) && (event->type != 0x100) &&
                    (event->type != 0x10) && (event->type != 0x800) &&
                    (event->type != 0x2000)) {
                    state->retries--;
                }
#else
                state->retries--;
#endif
                n_alEvtqPostEvent(&gSndPlayer->evtq, (N_ALEvent *)event, 0x8235, 2);
            } else {
                audio_endSound(state);
            }
        } else {
            switch (event->type) {
                case 0x4000:
                    if (snd == NULL) {
                        snd = audio_loadInstrument(gSndPlayer->drvr,
                                                       &state->bank->instArray[0],
                                                       state->soundIndex);
                        state->snd = snd;
                        if (snd == NULL) {
                            event->type = 0x4000;
                            state->state = 5;
                            state->retries--;
                            n_alEvtqPostEvent(&gSndPlayer->evtq, (N_ALEvent *)event, 0x8235, 2);
                            break;
                        }
                    }
                    if (snd != NULL) {
                        if ((u32)snd->envelope < 0x1000000) {
                            _bnkfPatchSound(snd, (s32)snd, (s32)((SndPlayer *)gSndPlayer)->unk54);
                        }
#if VERSION >= VERSION_US
                        if (((s32)snd->envelope & 0xFF000003) != 0x80000000) {
                            break;
                        }
#endif
                        /* port: read the address from the four-byte bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                        keyMap = (ALKeyMap *)(size_t)snd->keyMap;
#else
                        keyMap = snd->keyMap;
#endif
                        state->snd = snd;
                        /* port: read the object at the address in the bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                        looping = (((ALEnvelope *)(size_t)snd->envelope)->decayTime == -1);
#else
                        looping = (snd->envelope->decayTime == -1);
#endif
                        state->priority = looping + 0x40;
                        state->flags = (keyMap->keyMax & 0xF0) | 1;
                        if (state->flags & 0x20) {
                            state->ratio = alCents2Ratio(keyMap->keyBase * 100 - 6000);
                        } else {
                            state->ratio =
                                alCents2Ratio(keyMap->keyBase * 100 + keyMap->detune - 6000);
                        }
                        if (looping) {
                            state->flags |= 2;
                        }
                    }
                    event->type = 1;
                    /* fallthrough */
                case 1:
                    if ((state->state != 5) && (state->state != 4)) {
                        return;
                    }
                    /* port: read the address from the four-byte bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                    keyMap = (ALKeyMap *)(size_t)snd->keyMap;
#else
                    keyMap = snd->keyMap;
#endif
                    vc.fxBus = state->fxBus;
                    vc.priority = state->priority;
                    vc.unityPitch = 0;
                    /* port: read the object at the address in the bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                    vc.unk8 = (void *)(size_t)((ALInstrument *)(size_t)state->bank->instArray[0])->soundArray[state->soundIndex];
#else
                    vc.unk8 = state->bank->instArray[0]->soundArray[state->soundIndex];
#endif
                    noRoom = (gSndVoiceCount >= gSndPlayer->maxSounds);
                    if ((noRoom == 0) || (state->flags & 0x10)) {
                        voice = n_alSynAllocVoice(&state->voice, &vc);
                    }
                    if (voice == 0) {
                        if (((state->flags & 0x12) != 0) || (state->retries > 0)) {
                            state->state = 4;
                            state->retries--;
                            n_alEvtqPostEvent(&gSndPlayer->evtq, (N_ALEvent *)event, 0x8235, 2);
#if VERSION <= VERSION_DEBUG
                        } else if (noRoom) {
                            /* debug: no voice is free. Walking back from the list's tail, release the first sound
                             * that has a voice, is not flagged 2 or 0x10 and is not being released (3); then post
                             * this event again. */
                            victim = gSndStateTail;
                            do {
                                if (!(victim->flags & 0x12) && (victim->flags & 4) && (victim->state != 3)) {
                                    noRoom = 0;
                                    stopEvt.type = 0x80;
                                    stopEvt.state = victim;
                                    victim->state = 3;
                                    n_alEvtqPostEvent(&gSndPlayer->evtq, (N_ALEvent *)&stopEvt, 1000, 2);
                                    n_alSynSetVol(&victim->voice, 0, 1000);
                                }
                                victim = victim->prev;
                            } while (noRoom && (victim != NULL));
                            if (!noRoom) {
                                state->retries = 2;
                                n_alEvtqPostEvent(&gSndPlayer->evtq, (N_ALEvent *)event, 1001, 2);
                            } else {
                                audio_endSound(state);
                            }
#endif
                        } else {
                            audio_endSound(state);
                        }
                        return;
                    }
                    state->flags |= 4;
                    /* port: read the object at the address in the bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                    state->envVolume = ((ALEnvelope *)(size_t)snd->envelope)->attackVolume;
#else
                    state->envVolume = snd->envelope->attackVolume;
#endif
                    state->fxBus = vc.fxBus;
                    /* port: read the object at the address in the bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                    delta = ((ALEnvelope *)(size_t)snd->envelope)->attackTime / state->pitch / state->ratio;
#else
                    delta = snd->envelope->attackTime / state->pitch / state->ratio;
#endif
                    state->segEnd = gSndPlayer->curTime + delta;
                    if (SND_VOL <= 0) {
                        vol = 0;
                    } else {
                        vol = SND_VOL - 1;
                    }
                    tmp = state->pan + snd->samplePan - 0x40;
                    pan = MIN(MAX(tmp, 0), 0x7F);
                    fxmix = (state->fxMix & 0x7F) + ((keyMap->keyMax & 0xF) << 3);
                    fxmix = (MAX(0, fxmix) > 0x7F) ? 0x7F : MAX(0, fxmix);
                    fxmix |= state->fxMix & 0x80;
                    /* port: read the address from the four-byte bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                    audio_releaseInstrument(gSndPlayer->drvr, (ALInstrument *)(size_t)state->bank->instArray[0], state->soundIndex);
                    n_alSynStartVoiceParams(&state->voice, (ALWaveTable *)(size_t)snd->wavetable,
#else
                    audio_releaseInstrument(gSndPlayer->drvr, state->bank->instArray[0], state->soundIndex);
                    n_alSynStartVoiceParams(&state->voice, snd->wavetable,
#endif
                                            state->pitch * state->ratio, vol, pan, fxmix, 0,
                                            0.0f, 0, delta);
                    state->state = 1;
                    gSndVoiceCount++;
                    if ((state->flags & 2) == 0) {
                        if (delta == 0) {
                            /* port: read the object at the address in the bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                            state->envVolume = ((ALEnvelope *)(size_t)snd->envelope)->decayVolume;
#else
                            state->envVolume = snd->envelope->decayVolume;
#endif
                            if (SND_VOL <= 0) {
                                vol = 0;
                            } else {
                                vol = SND_VOL - 1;
                            }
                            /* port: read the object at the address in the bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                            delta = ((ALEnvelope *)(size_t)snd->envelope)->decayTime / state->ratio /
#else
                            delta = snd->envelope->decayTime / state->ratio /
#endif
                                          state->pitch;
                            state->segEnd = gSndPlayer->curTime + delta;
                            n_alSynSetVol(&state->voice, vol, delta);
                            evt.type = 2;
                            evt.state = state;
                            n_alEvtqPostEvent(&gSndPlayer->evtq, (N_ALEvent *)&evt, delta, 2);
                            if (state->flags & 0x20) {
                                audio_postSoundPitch(state);
                            }
                        } else {
                            evt.type = 0x40;
                            evt.state = state;
                            /* port: read the object at the address in the bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                            delta = ((ALEnvelope *)(size_t)snd->envelope)->attackTime / state->pitch /
#else
                            delta = snd->envelope->attackTime / state->pitch /
#endif
                                          state->ratio;
                            n_alEvtqPostEvent(&gSndPlayer->evtq, (N_ALEvent *)&evt, delta, 2);
                        }
                    }
                    break;

                case 2:
                case 0x400:
                case 0x1000:
                    if ((event->type != 0x1000) || ((state->flags & 2) != 0)) {
                        switch (state->state) {
                            case 1:
                                if (1) {
                                    _removeEvents(&gSndPlayer->evtq, state, 0x40);
                                } else {
                                    osSyncPrintf(
                                        "snd %d has been freed too early - %d\n\n\n\n\n",
                                        state->state, state->state);
                                    osSyncPrintf(
                                        "-2 sound has been freed too early - %d\n\n\n\n\n",
                                        state->state);
                                }
                                /* port: read the object at the address in the bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                                delta = ((ALEnvelope *)(size_t)snd->envelope)->releaseTime / state->ratio /
#else
                                delta = snd->envelope->releaseTime / state->ratio /
#endif
                                              state->pitch;
                                n_alSynSetVol(&state->voice, 0, delta);
                                if (delta != 0) {
                                    evt.type = 0x80;
                                    evt.state = state;
                                    n_alEvtqPostEvent(&gSndPlayer->evtq, (N_ALEvent *)&evt,
                                                      delta, 2);
                                    state->state = 2;
                                } else {
                                    audio_endSound(state);
                                }
                                break;
                            case 4:
                            case 5:
                                audio_endSound(state);
                                break;
                            default:
                                break;
                        }
                        if (event->type == 2) {
                            event->type = 0x1000;
                        }
                    }
                    break;

                case 4:
                    state->pan = event->arg.i;
                    if (state->state == 1) {
                        tmp = state->pan + snd->samplePan - 0x40;
                        pan = MIN(MAX(tmp, 0), 0x7F);
                        n_alSynSetPan(&state->voice, pan);
                    }
                    break;

                case 16:
                    state->pitch = event->arg.f;
                    if (state->state == 1) {
                        n_alSynSetPitch(&state->voice, state->pitch * state->ratio);
                        if (state->flags & 0x20) {
                            audio_postSoundPitch(state);
                        }
                    }
                    break;

                case 0x100:
                    /* port: read the address from the four-byte bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                    keyMap = (ALKeyMap *)(size_t)snd->keyMap;
#else
                    keyMap = snd->keyMap;
#endif
                    state->fxMix = event->arg.i;
                    if (state->state == 1) {
                        fxmix = (state->fxMix & 0x7F) + ((keyMap->keyMax & 0xF) << 3);
                        fxmix = (MAX(0, fxmix) > 0x7F) ? 0x7F : MAX(0, fxmix);
                        fxmix |= state->fxMix & 0x80;
                        n_alSynSetFXMix(&state->voice, fxmix);
                    }
                    break;

                case 0x2000:
                    state->fxBus = event->arg.i;
                    if (state->fxBus >= n_syn->maxAuxBusses) {
                        state->fxBus = 0;
                    }
                    if (state->state == 1) {
                        state->voice.fxBus = state->fxBus;
                    }
                    break;

                case 8:
                    /* port: read the address from the four-byte bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                    keyMap = (ALKeyMap *)(size_t)snd->keyMap;
#else
                    keyMap = snd->keyMap;
#endif
                    state->volume = event->arg.i;
                    if (state->state == 1) {
                        if (SND_VOL <= 0) {
                            vol = 0;
                        } else {
                            vol = SND_VOL - 1;
                        }
                        n_alSynSetVol(&state->voice, vol,
                                      (state->segEnd - gSndPlayer->curTime) < 1000
                                          ? 1000
                                          : (state->segEnd - gSndPlayer->curTime));
                    }
                    break;

                case 0x800:
                    /* port: read the address from the four-byte bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                    keyMap = (ALKeyMap *)(size_t)snd->keyMap;
#else
                    keyMap = snd->keyMap;
#endif
                    if (state->state == 1) {
                        /* port: read the object at the address in the bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                        delta = ((ALEnvelope *)(size_t)snd->envelope)->releaseTime / state->ratio /
#else
                        delta = snd->envelope->releaseTime / state->ratio /
#endif
                                      state->pitch;
                        if (SND_VOL <= 0) {
                            vol = 0;
                        } else {
                            vol = SND_VOL - 1;
                        }
                        n_alSynSetVol(&state->voice, vol, delta);
                    }
                    break;

                case 0x40:
                    if ((state->flags & 2) == 0) {
                        /* port: read the address from the four-byte bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                        keyMap = (ALKeyMap *)(size_t)snd->keyMap;
#else
                        keyMap = snd->keyMap;
#endif
                        /* port: read the object at the address in the bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                        state->envVolume = ((ALEnvelope *)(size_t)snd->envelope)->decayVolume;
#else
                        state->envVolume = snd->envelope->decayVolume;
#endif
                        if (SND_VOL <= 0) {
                            vol = 0;
                        } else {
                            vol = SND_VOL - 1;
                        }
                        /* port: read the object at the address in the bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                        delta = ((ALEnvelope *)(size_t)snd->envelope)->decayTime / state->ratio /
#else
                        delta = snd->envelope->decayTime / state->ratio /
#endif
                                      state->pitch;
                        state->segEnd = gSndPlayer->curTime + delta;
                        n_alSynSetVol(&state->voice, vol, delta);
                        evt.type = 2;
                        evt.state = state;
                        n_alEvtqPostEvent(&gSndPlayer->evtq, (N_ALEvent *)&evt, delta, 2);
                        if (state->flags & 0x20) {
                            audio_postSoundPitch(state);
                        }
                    }
                    break;

                case 0x80:
                    audio_endSound(state);
                    break;

                case 0x200:
                    if (state->flags & 0x10) {
                        audio_playSound(event->bank, event->arg.i, state->volume, state->pan,
                                      state->pitch, state->fxMix, state->fxBus, state->owner);
                    }
                    break;

                case 0x8000:
                    state->unk52 = event->arg.i;
                    if (state->state == 1) {
                        func_1001E350(&state->voice, state->unk52);
                    }
                    break;

                default:
                    break;
            }
        }

        typeMask = event->type & 0x42D1;
        if (((state = next) != NULL) && (typeMask == 0)) {
            done = state->flags & 1;
        }
    } while ((done == 0) && (state != NULL) && (typeMask == 0));
}

/* Ends the sound at once: stops and frees its voice if it has one (flag 4), frees the record and removes
 * the sound's events from the queue. */
void audio_endSound(SndState *arg0) {
    if ((arg0->flags & 4) != 0) {
        n_alSynStopVoice(&arg0->voice);
        n_alSynFreeVoice(&arg0->voice);
    }
    audio_freeSoundState(arg0);
    _removeEvents(&gSndPlayer->evtq, arg0, 0xFFFF);
}

/* Posts a pitch event (type 16) for `state`: its requested pitch times the key map's detune ratio. */
void audio_postSoundPitch(SndState *state) {
    SndEvent event;
    f32 res;

    /* port: read the object at the address in the bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
    res = alCents2Ratio(((ALKeyMap *)(size_t)state->snd->keyMap)->detune) * state->pitch;
#else
    res = alCents2Ratio(state->snd->keyMap->detune) * state->pitch;
#endif

    event.type = 16;
    event.state = state;
    event.arg.i = *(s32 *)&res; // matching: the float goes through memory as a word

    n_alEvtqPostEvent(&gSndPlayer->evtq, (N_ALEvent *)&event, 33333, 2);
}

/* libultra's static _removeEvents(), with a type mask added: unlink every
 * pending event belonging to `state` whose type matches, and put its list item
 * back on the queue's free list. */
void _removeEvents(ALEventQueue *evtq, SndState *state, u16 typeMask) {
    ALLink            *thisNode;
    ALLink            *nextNode;
    N_ALEventListItem *thisItem;
    N_ALEventListItem *nextItem;
    SndEvent          *evt;
#if VERSION >= VERSION_US /* debug does not mask interrupts here */
    s32                mask;

    mask = osSetIntMask(1);
#endif

    thisNode = evtq->allocList.next;
    while (thisNode) {
        nextNode = thisNode->next;
        thisItem = (N_ALEventListItem *)thisNode;
        nextItem = (N_ALEventListItem *)nextNode;
        evt = (SndEvent *)&thisItem->evt;
        if ((evt->state == state) && (evt->type & typeMask)) {
            /* port: event 32 is the only sound tick. Its removal can hang the handler. */
#ifdef NATIVE_PORT
            if (evt->type == 32) {
                extern void port_fatal(const char *fmt, ...);

                port_fatal("check: sound player: tick event 32 was removed. Please report it");
            }
#endif
            if (nextItem) {
                nextItem->delta += thisItem->delta;
            }
            {
                ALLink *ln = thisNode;
                if (ln->next) {
                    ln->next->prev = ln->prev;
                }
                if (ln->prev) {
                    ln->prev->next = ln->next;
                }
            }
            {
                ALLink *ln = thisNode;
                ALLink *lst = &evtq->freeList;
                ln->next = lst->next;
                ln->prev = lst;
                if (lst->next) {
                    lst->next->prev = ln;
                }
                lst->next = ln;
            }
        }
        thisNode = nextNode;
    }
#if VERSION >= VERSION_US
    osSetIntMask(mask);
#endif
}


/* Takes a record from the free list for sound `arg1` of `bank` and puts it at the head of the allocated list
 * (play state 5); NULL if none is free. */
SndState *audio_allocSoundState(ALBank *bank, s16 arg1) {
    SndState *sp24;
    u32 mask;
    SndState *sp1C;

    /* port: the oracle runs the audio replay to the N64's dispatch count before the masked section of the
       allocation (question 85) */
#ifdef NATIVE_PORT
    {
        extern void port_beforeSoundAlloc(s16 sound);

        port_beforeSoundAlloc(arg1);
    }
#endif
    mask = osSetIntMask(1);
    sp24 = gSndStateFree;
    if (sp24 != 0) {
        gSndStateFree = sp24->next;
        sp1C = sp24;
        if (sp1C->next) {
            sp1C->next->prev = sp1C->prev;
        }
        if (sp1C->prev) {
            sp1C->prev->next = sp1C->next;
        }
        if (gSndStateHead) {
            sp24->next = gSndStateHead;
            sp24->prev = NULL;
            gSndStateHead->prev = sp24;
            gSndStateHead = sp24;
        } else {
            sp24->prev = 0;
            sp24->next = sp24->prev;
            gSndStateHead = sp24;
            gSndStateTail = sp24;
        }
        osSetIntMask(mask);
        sp24->snd = NULL;
        sp24->soundIndex = arg1;
        sp24->bank = bank;
        sp24->priority = 64;
        sp24->state = 5;
        sp24->retries = 2;
        sp24->flags = 0;
        sp24->owner = NULL;
        sp24->ratio = 1.0f;
    } else {
        osSetIntMask(mask);
    }
    return sp24;
}

/* Returns the record to the free list, counts one sound less if it had a voice (flag 4), and clears the
 * owner's handle. */
void audio_freeSoundState(SndState *arg0) {
    SndState *sp4;

    if (gSndStateHead == arg0) {
        gSndStateHead = arg0->next;
    }
    if (gSndStateTail == arg0) {
        gSndStateTail = arg0->prev;
    }

    sp4 = arg0;
    if (sp4->next) {
        sp4->next->prev = sp4->prev;
    }

    if (sp4->prev) {
        sp4->prev->next = sp4->next;
    }

    if (gSndStateFree) {
        arg0->next = gSndStateFree;
        arg0->prev = NULL;
        gSndStateFree->prev = arg0;
        gSndStateFree = arg0;
    } else {
        arg0->prev = NULL;
        arg0->next = arg0->prev;
        gSndStateFree = arg0;
    }
    if (arg0->flags & 4) {
        gSndVoiceCount -= 1;
    }
    arg0->state = 0;
    if (arg0->owner) {
        if (*arg0->owner == arg0) {
            *arg0->owner = NULL;
        }
        arg0->owner = NULL;
    }
}

/* The play state of the sound that `handle` (a SndState owner slot) refers to, or 0. */
s32 audio_getSoundPlayState(SndState **handle) {
    s32 ret;
    s32 mask;

    ret = 0;
    if (*handle) {
        mask = __osDisableInt();
        if (*handle) {
            ret = (*handle)->state;
        }
        __osRestoreInt(mask);
    }
    return ret;
}

/* Allocate a sound-state record, stamp the caller's parameters into it and post
 * the 0x4000 event.
 *
 * `count` and `delta` are both LOAD-BEARING despite never taking a non-zero
 * value: golden really does zero them and then read them back (sh/lh 0x2E, sw
 * zero/lw + addiu 1 at 0x28).  Delete-and-measure: dropping `count` and its
 * empty guard takes the function from 87 instructions to 83, dropping `delta`
 * takes it to 85 -- both BELOW golden's 87, so they are original source, not
 * register forcers.  The retry loop is the same story: soundId is reset to 0 on
 * every pass, so the `soundId != 0 && state != NULL` back-edge can never be
 * taken. */
SndState *audio_playSound(ALBank *bank, s16 soundId, u16 volume, u8 pan, f32 pitch, u8 fxMix, u8 fxBus, SndState **owner) {
    SndState *state;
    SndState *result;
    s16 count;
    s32 delta;
    N_ALEvent event;

    result = NULL;
    count = 0;
    if (soundId != 0) {
        do {
            state = audio_allocSoundState(bank, soundId - 1);
            if (state != NULL) {
                gSndPlayer->target = (s32)state;
                event.type = 0x4000;
                event.msg.unknown1.unk0 = state;
                state->pan = pan;
                state->volume = volume;
                state->pitch = pitch;
                state->fxMix = fxMix;
                state->fxBus = fxBus;
                delta = 0;
                n_alEvtqPostEvent(&gSndPlayer->evtq, &event, delta + 1, 2);
                result = state;
            }
            soundId = 0;
        } while (soundId != 0 && state != NULL);
        if (result != NULL) {
            result->flags |= 1;
            result->owner = owner;
            if (count != 0) {
            }
        }
    }
    if (owner != NULL) {
        *owner = result;
    }
    return result;
}


/* Posts the stop event (0x400) for the sound: _n_handleEvent releases it with its envelope's release time. */
void audio_stopSound(SndState *arg0) {
    N_ALEvent event;

    if (arg0) {
        event.type = 1024;
        event.msg.unknown1.unk0 = arg0;
        event.msg.unknown1.unk0->flags &= -0x11;
        n_alEvtqPostEvent(&gSndPlayer->evtq, &event, 0, 2);
    }
}

/* audio_stopSound for every allocated sound that has all the flags in `arg0`. */
void audio_stopSoundsWithFlags(u8 arg0) {
    s32 mask;
    N_ALEvent event;
    SndState *ptr;

    /* port: the oracle runs the audio replay to the N64's dispatch count before the masked loop of posts (question
       85) */
#ifdef NATIVE_PORT
    {
        extern void port_beforeSoundLoop(unsigned number, unsigned value);

        port_beforeSoundLoop(1, arg0);
    }
#endif
    mask = osSetIntMask(1);
    ptr = gSndStateHead;
    while (ptr) {
        event.type = 1024;
        event.msg.unknown1.unk0 = ptr;
        if ((ptr->flags & arg0) == arg0) {
            event.msg.unknown1.unk0->flags &= -0x11;
            n_alEvtqPostEvent(&gSndPlayer->evtq, &event, 0, 2);
        }
        ptr = ptr->next;
    }
    osSetIntMask(mask);
}

/* Stops every sound: flag 1 is set for every sound that audio_playSound starts. */
void audio_stopAllSounds(void) {
    audio_stopSoundsWithFlags(1);
}

/* Stops the looping sounds: _n_handleEvent sets flag 2 for a sound whose envelope has decay time -1. */
void audio_stopLoopingSounds(void) {
    audio_stopSoundsWithFlags(3);
}

/* Posts event `type` with the argument `arg` for the sound. */
void audio_postSoundEvent(SndState *state, s16 type, s32 arg) {
    SndEvent event;

    if (state != NULL) {
        event.type = type;
        event.state = state;
        event.arg.i = arg;
        n_alEvtqPostEvent(&gSndPlayer->evtq, (N_ALEvent *)&event, 0, 2);
    }
}

/* Sets the volume of sound group `arg0` in the volume table and posts the volume event (0x800) for each sound
 * of the group. */
void audio_setSoundGroupVolume(u8 group, u16 volume) {
#if VERSION >= VERSION_US /* debug does not mask interrupts here */
    s32 mask;
#endif
    SndState *ptr;
    s32 count;
    N_ALEvent event;

    /* port: the oracle runs the audio replay to the N64's dispatch count before the masked store and loop of posts
       (question 85) */
#ifdef NATIVE_PORT
    {
        extern void port_beforeSoundLoop(unsigned number, unsigned value);

        port_beforeSoundLoop(2, (unsigned)group << 16 | volume);
    }
#endif
#if VERSION >= VERSION_US
    mask = osSetIntMask(1);
#endif
    ptr = gSndStateHead;
    gSoundGroupVolumes[group] = volume;
    for (count = 0; ptr != 0; count++, ptr = ptr->next) {
        // The low 5 bits of the sound's
        // key map's keyMin select the sound's group, which indexes gSoundGroupVolumes.
        /* port: read the object at the address in the bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
        if ((ptr->snd != NULL) && ((((ALKeyMap *)(size_t)ptr->snd->keyMap)->keyMin & 0x1F) == group)) {
#else
        if ((ptr->snd != NULL) && ((ptr->snd->keyMap->keyMin & 0x1F) == group)) {
#endif
            event.type = 0x800;
            event.msg.unknown1.unk0 = ptr;
            n_alEvtqPostEvent(&gSndPlayer->evtq, &event, 0, 2);
        }
    }
#if VERSION >= VERSION_US
    osSetIntMask(mask);
#endif
}
