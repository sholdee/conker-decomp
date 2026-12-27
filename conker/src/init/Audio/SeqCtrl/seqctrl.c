#include <n_libaudio.h>
#include "n_seqp.h"

extern f32 fabsf(f32);
#pragma intrinsic (fabsf)


/* Controller 0x07: the channel's volume. */
void audio_ctrlVolume(N_ALCSPlayer *seqp, N_ALEvent *event, s32 chan, s32 vol) {
    N_ALVoiceState *vs;
    s16 tmp;
    seqp->chanState[chan].vol = vol;
    for(vs = seqp->vAllocHead; vs != NULL; vs = vs->next) {
        if ((vs->channel == chan) && (vs->envPhase != 3)) {
            tmp = __n_vsVol(vs, (N_ALSeqPlayer *)seqp);
            n_alSynSetVol(&vs->voice, tmp, __n_vsDelta(vs, seqp->curTime));
        }
    }
}

/* Controller 0x0A: the channel's pan. */
void audio_ctrlPan(N_ALCSPlayer *seqp, N_ALEvent *event, s32 chan, s32 pan) {
    N_ALVoiceState *vs;
    u8 tmp;
    seqp->chanState[chan].pan = pan;
    for (vs = seqp->vAllocHead; vs != NULL; vs = vs->next) {
        if ((vs->channel == chan)) {
            tmp = __n_vsPan(vs, (N_ALSeqPlayer *)seqp);
            n_alSynSetPan(&vs->voice, tmp);
        }
    }
}

/* Controller 0x10: the channel's priority. */
void audio_ctrlPriority(N_ALCSPlayer *seqp, N_ALEvent *event, s32 chan, s32 priority) {
    seqp->chanState[chan].priority = priority;
}

/* Controller 0x1E: sends a message with the value's low 3 bits to the player's queue (init/Audio/SeqChannel/seqchannel.c sets it). */
void audio_ctrlSendMesg(N_ALCSPlayer *seqp, N_ALEvent *event, s32 chan, s32 arg3) {
    if (seqp->msgQueue != 0) {
        osSendMesg(seqp->msgQueue, (arg3 & 7) | 0x10 | ((seqp->node.samplesLeft << 5) & -0x100), 0);
    }
}

/* Controller 0x20: the bank of the channel's next program change (program = bank * 128 + number). */
void audio_ctrlBank(N_ALCSPlayer *seqp, N_ALEvent *event, s32 chan, s32 arg3) {
    seqp->chanState[chan].bank = arg3;
}

/* Sends the channel's low-pass settings to its voices: the gain (lowPassGain), and, when the gain is not 0, the
 * cutoff, 440 Hz moved by the note's key (plus lowPassKey - 64 semitones) and the pitch bend. */
void audio_applyChannelLowPass(N_ALCSPlayer *seqp, u8 chan) {
    N_ALVoiceState *vs;
    s16 gain;
    s8 keyoff;
    f32 pb;

    keyoff = (s8)seqp->chanState[chan].lowPassKey - 0x40; // matching: this file reads the byte signed
    pb = seqp->chanState[chan].pitchBend;

    for (vs = seqp->vAllocHead; vs != NULL; vs = vs->next) {
        if (vs->channel == chan) {
            gain = seqp->chanState[chan].lowPassGain;
            audio_setVoiceLowPassGain(&vs->voice, gain);
            if (gain != 0) {
                audio_setVoiceLowPassCutoff(&vs->voice,
                    /* port: read the object at the address in the bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                    audio_semitonesToRatio((vs->key - ((ALKeyMap *)(size_t)vs->sound->keyMap)->keyBase) + keyoff) * 440.0f * pb);
#else
                    audio_semitonesToRatio((vs->key - vs->sound->keyMap->keyBase) + keyoff) * 440.0f * pb);
#endif
            }
        }
    }
}

/* Controller 0x21: the gain of the channel's low-pass (0 turns it off). */
void audio_ctrlLowPassGain(N_ALCSPlayer *seqp, N_ALEvent *event, s32 chan, s32 arg3) {
    seqp->chanState[chan].lowPassGain = arg3;
    audio_applyChannelLowPass(seqp, chan);
}

/* Controller 0x22: the key offset of the low-pass cutoff (64 is no offset). */
void audio_ctrlLowPassKey(N_ALCSPlayer *seqp, N_ALEvent *event, s32 chan, s32 arg3) {
    seqp->chanState[chan].lowPassKey = arg3;
    audio_applyChannelLowPass(seqp, chan);
}

/* Controller 0x23: posts filter type 17 (func_1001E350) with the value for each voice of the channel. */
void func_10019F98(N_ALCSPlayer *seqp, N_ALEvent *event, s32 chan, s32 arg3) {
    N_ALVoiceState *vs;
    seqp->chanState[chan].unk16 = arg3;
    for (vs = seqp->vAllocHead; vs != NULL; vs = vs->next) {
        if (vs->channel == chan) {
            func_1001E350(&vs->voice, arg3);
        }
    }
}

/* Controller 0x40: the sustain pedal. */
void audio_ctrlSustain(N_ALCSPlayer *seqp, N_ALEvent *event, s32 chan, s32 arg3) {
    N_ALVoiceState *vs;

    seqp->chanState[chan].sustain = arg3;

    for (vs = seqp->vAllocHead; vs != NULL; vs = vs->next) {
        if (vs->channel == chan && vs->phase != 3) {
            if ((u32)arg3 >= 0x40) {
                if (vs->phase == 0) {
                    vs->phase = 2;
                }
            } else if (vs->phase == 2) {
                vs->phase = 0;
            } else if (vs->phase == 4) {
                vs->phase = 3;
                if (seqp->chanState[chan].useEnv != 0) {
                    __n_seqpReleaseVoice((N_ALSeqPlayer *)seqp, &vs->voice,
                        (seqp->chanState[chan].releaseTime < 0x3E80)
                            ? 0x3E80
                            : seqp->chanState[chan].releaseTime);
                } else {
                    __n_seqpReleaseVoice((N_ALSeqPlayer *)seqp, &vs->voice,
                        /* port: read the object at the address in the bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                        (((ALEnvelope *)(size_t)vs->sound->envelope)->releaseTime < 0x3E80)
#else
                        (vs->sound->envelope->releaseTime < 0x3E80)
#endif
                            ? 0x3E80
                            /* port: read the object at the address in the bank slot */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                            : ((ALEnvelope *)(size_t)vs->sound->envelope)->releaseTime);
#else
                            : vs->sound->envelope->releaseTime);
#endif
                }
            }
        }
    }
}

/* Controller 0x41: the top bit of the channel's fxmix. */
void audio_ctrlFxMixTopBit(N_ALCSPlayer *seqp, N_ALEvent *event, s32 chan, s32 arg3) {
    N_ALVoiceState *vs;

    seqp->chanState[chan].fxmix = (seqp->chanState[chan].fxmix & 0x7F) | (arg3 << 7);
    for (vs = seqp->vAllocHead; vs != NULL; vs = vs->next) {
        if ((vs->channel == chan) && (vs->envPhase != 3)) {
            n_alSynSetFXMix(&vs->voice, seqp->chanState[chan].fxmix);
        }
    }
}

/* Controller 0x5B: the channel's effect mix (the low 7 bits of fxmix). */
void audio_ctrlFxMix(N_ALCSPlayer *seqp, N_ALEvent *event, s32 chan, s32 arg3) {
    arg3 = arg3 & 0x7F;
    seqp->chanState[chan].fxmix = (seqp->chanState[chan].fxmix & 0x80) | arg3;
    audio_ctrlFxMixTopBit(seqp, event, chan, seqp->chanState[chan].fxmix >> 7);
}

/* Controller 0x5C: the aux bus of the channel's new voices. */
void audio_ctrlFxBus(N_ALCSPlayer *seqp, N_ALEvent *event, s32 chan, s32 arg3) {
    if ((u32)arg3 < n_syn->maxAuxBusses) {
        seqp->chanState[chan].fxBus = arg3;
    }
}

/* Controller 0x1B: the hundreds of the track number that controller 0x1A starts. */
void audio_ctrlMp3Bank(N_ALCSPlayer *seqp, N_ALEvent *event, s32 chan, s32 arg3) {
    seqp->mpegBank = arg3;
}

/* Controller 0x1A: starts the streamed track mpegBank * 100 + value. */
void audio_ctrlMp3Start(N_ALCSPlayer *seqp, N_ALEvent *event, s32 chan, s32 arg3) {
    mp3_startTrack(seqp->mpegBank * 100 + arg3, 0x7FFF, 0x40);
}

/* Sends the channel's volume to its voices. */
void audio_applyChannelVolume(N_ALCSPlayer *seqp, u8 chan) {
    N_ALVoiceState *vs;
    s16 tmp;
    for (vs = seqp->vAllocHead; vs != NULL; vs = vs->next) {
        if ((vs->channel == chan) && (vs->envPhase != 3)) {
            tmp = __n_vsVol(vs, (N_ALSeqPlayer *)seqp);
            n_alSynSetVol(&vs->voice, tmp, __n_vsDelta(vs, seqp->curTime));
        }
    }
}
/* Controller 0xFF: starts a fade of the channel's fade volume (fadeVol) to the value, in the number of steps
 * that controller 0xFD set. */
void audio_ctrlFadeTo(N_ALCSPlayer *seqp, N_ALEvent *event, s32 chan, s32 arg3) {
    f32 delta;

    if (seqp->chanState[chan].fadeSteps == 0) {
        seqp->chanState[chan].fadeSteps = 0x88;
    }
    if (seqp->chanState[chan].fadeTarget != arg3) {
        delta = arg3 - seqp->chanState[chan].fadeVol;
        seqp->chanState[chan].fadeStep = delta / (seqp->chanState[chan].fadeSteps & 0x7F);
        seqp->chanState[chan].fadeStep = fabsf(seqp->chanState[chan].fadeStep);
        if (seqp->chanState[chan].fadeTarget == seqp->chanState[chan].fadeVol) {
            seqp->chanState[chan].fadeTarget = arg3;
        } else {
            seqp->chanState[chan].fadeTarget = arg3;
            return;
        }
    } else {
        return;
    }
    event->msg.midi.byte1 = 0xFE;
    audio_ctrlFadeStep(seqp, event, chan, arg3);
}

/* Controller 0xFE: one step of the fade. It posts itself again until the fade volume reaches the target
 * (fadeTarget), and it takes a channel with fade volume 0 out of the channel mask. */
void audio_ctrlFadeStep(N_ALCSPlayer *seqp, N_ALEvent *event, s32 chan, s32 value) {
    u8 vol;
    u8 target;
    s32 delta;
    s32 step;
    f32 rate;
    f32 delayScale;

    vol = seqp->chanState[chan].fadeVol;
    target = seqp->chanState[chan].fadeTarget;
    rate = seqp->chanState[chan].fadeStep;
    delta = target - vol;
    if (delta > 0) {
        if (seqp->chanState[chan].fadeSteps & 0x80) {
            rate = rate * 2.0f;
        }
        step = rate;
        if (step == 0) {
            step = 1;
            delayScale = 1.0f / rate;
        } else {
            delayScale = step / rate;
        }
        if (delta > step) {
            delta = step;
        }
    } else {
        step = rate;
        if (step == 0) {
            step = 1;
            delayScale = rate;
        } else {
            delayScale = step / rate;
        }
        step = -step;
        if (delta < step) {
            delta = step;
        }
    }
    vol = delta + vol;
    seqp->chanState[chan].fadeVol = vol;
    if (vol != target) {
        n_alEvtqPostEvent(&seqp->evtq, event, seqp->uspt * 100 * delayScale, 2);
    }
    if (vol != 0) {
        seqp->chanMask |= (1 << chan);
    } else {
        seqp->chanMask &= ~(1 << chan);
    }
    audio_applyChannelVolume(seqp, chan);
}

/* Controller 0xFD: the number of steps of the next fade (bit 7: a rising fade is twice as fast). */
void audio_ctrlFadeTime(N_ALCSPlayer *seqp, N_ALEvent *event, s32 chan, s32 arg3) {
    seqp->chanState[chan].fadeSteps = arg3;
}

/* Controller 0xFC: sets the fade volume and its target at once (0 mutes the channel). */
void audio_ctrlFadeSet(N_ALCSPlayer *seqp, N_ALEvent *event, s32 chan, s32 arg3) {
    seqp->chanState[chan].fadeVol = arg3;
    seqp->chanState[chan].fadeTarget = arg3;
    if (arg3 == 0) {
        seqp->chanMask &= (1 << chan) ^ 0xFFFF; // disable
    } else {
        seqp->chanMask |= 1 << chan;
    }
    audio_applyChannelVolume(seqp, chan);
}

/* The controller-change handlers (see n_seqp.h). */
CSPCtrlHandler gCspCtrlHandlers[0x5D + 4] = {
    /* 0x00 */ NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    /* 0x07 */ audio_ctrlVolume,
    /* 0x08 */ NULL, NULL,
    /* 0x0A */ audio_ctrlPan,
    /* 0x0B */ NULL, NULL, NULL, NULL, NULL,
    /* 0x10 */ audio_ctrlPriority,
    /* 0x11 */ NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    /* 0x19 */ NULL,
    /* 0x1A */ audio_ctrlMp3Start,
    /* 0x1B */ audio_ctrlMp3Bank,
    /* 0x1C */ NULL, NULL,
    /* 0x1E */ audio_ctrlSendMesg,
    /* 0x1F */ NULL,
    /* 0x20 */ audio_ctrlBank,
    /* 0x21 */ audio_ctrlLowPassGain,
    /* 0x22 */ audio_ctrlLowPassKey,
    /* 0x23 */ func_10019F98,
    /* 0x24 */ NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    /* 0x2C */ NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    /* 0x34 */ NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    /* 0x3C */ NULL, NULL, NULL, NULL,
    /* 0x40 */ audio_ctrlSustain,
    /* 0x41 */ audio_ctrlFxMixTopBit,
    /* 0x42 */ NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    /* 0x4A */ NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    /* 0x52 */ NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    /* 0x5A */ NULL,
    /* 0x5B */ audio_ctrlFxMix,
    /* 0x5C */ audio_ctrlFxBus,
    /* 0x5D */ audio_ctrlFadeTo,   /* controller 0xFF */
    /* 0x5E */ audio_ctrlFadeStep, /* controller 0xFE */
    /* 0x5F */ audio_ctrlFadeTime, /* controller 0xFD */
    /* 0x60 */ audio_ctrlFadeSet   /* controller 0xFC */
};
