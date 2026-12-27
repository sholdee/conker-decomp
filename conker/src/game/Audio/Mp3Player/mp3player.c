#include <ultra64.h>
#include <n_libaudio.h>
#include "structs.h"
#include "version.h"

/* This file's .bss, defined before the headers declare it (see init/Sched/SchedInit/schedinit.c).
 * Debug has only the voice and the test-tone table; its Huffman table pointer is with the decoder's .bss. */
#if VERSION != VERSION_DEBUG
u8 D_800E0D30[0x50]; /* not referenced */
#endif
StreamVoice gStreamVoice; /* the streaming music player's voice */
#if VERSION == VERSION_DEBUG
s16 *D_debug_800C17F0; /* 184 samples of a sine wave (mp3_initVoice) */
#else
s32 *gMp3HuffTreeRoots;        /* Huffman table pointers, relocated by gMp3HuffTrees */
void *gMp3HuffLookup;
void *gMp3HuffTrees;       /* the Huffman table data */
u8 gMp3TablesLoaded;          /* nonzero: the decoder tables are loaded */
#endif

#include "conker/audio.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/mp3.h"
#include "conker/rom.h"

extern s32  _getRate(f32 ivol, f32 tvol, s32 count, u16 *ratel);

/*
 * Local shadow of N_ALSynth.  n_libaudio.h calls 0x24..0x2B `u8 pad24[8]` and puts the one
 * DMA-callback it does name (`dma`) at 0x2C -- which is right for n_synfreevoice.c, and that
 * TU matches.  The streaming reads below go through a SECOND ALDMANew-shaped callback that
 * lives at 0x24 (the offset the stock SDK ALSynth uses).  Shadow it here rather than editing
 * the shared header, which would re-score every audio TU.
 */
typedef struct {
#ifdef NATIVE_PORT /* port: phase 6, runtime layout (question 33): read the DMA callback at its offset in N_ALSynth */
    /* 0x00 */ u8       pad0[(int)__builtin_offsetof(N_ALSynth, dma)];
#else
    /* 0x00 */ u8       pad0[0x24];
#endif
    /* 0x24 */ ALDMANew dmaNew;
} StreamSynth;

extern s16 _getVol(s16 ivol, s32 samples, s16 ratem, u16 ratel);

#if VERSION == VERSION_DEBUG
/* Clears the streaming voice and allocates its buffers. In the debug build this function is part of this file:
 * its code ends at an address that is not 16-aligned and mp3_playStream follows with no padding, and its code
 * needs gStreamVoice defined in the same file (the two pan stores share one lui). The later builds have it in
 * game/Audio/Mp3Voice/mp3voice.c. Debug also fills a table with one sine wave. */
void mp3_initVoice(ALHeap *heap) {
    s32 i;

    bzero(&gStreamVoice, 0xA0);
    D_debug_800C17F0 = alHeapDBAlloc(NULL, 0, heap, 184, 2);
    for (i = 0; i < 184; i++) {
        D_debug_800C17F0[i] = sinf(i * 0.2731819749f) * 10000.0f;
    }
    gStreamVoice.em_state = alHeapDBAlloc(NULL, 0, heap, 1, 0x50);
    gStreamVoice.unk74[0] = alHeapDBAlloc(NULL, 0, heap, 1, 0x440);
    gStreamVoice.fstate = alHeapDBAlloc(NULL, 0, heap, 1, 8);
    gStreamVoice.playState = 0;
    gStreamVoice.targetVolume = 0x7FFF;
    gStreamVoice.unk9A = 0;
    gStreamVoice.pan = gStreamVoice.targetPan = 0x40;
    gStreamVoice.fgain = 0;
    gStreamVoice.fc = 0;
    gStreamVoice.em_volume = 0x7FFF;
    gStreamVoice.em_pan = 0x40;
    gStreamVoice.em_cvolL = (n_eqpower[gStreamVoice.em_pan] * gStreamVoice.em_volume) >> 15;
    gStreamVoice.em_cvolR = (n_eqpower[127 - gStreamVoice.em_pan] * gStreamVoice.em_volume) >> 15;
    gStreamVoice.em_first = 1;
    gStreamVoice.em_dryamt = 0x7FFC;
    gStreamVoice.em_wetamt = 0;
    mp3_setReadFn(mp3_readStream);
}
#endif

/* Starts the stream of `size` bytes at ROM address `romAddr` (state 5). The first call loads the decoder's tables. */
#if VERSION == VERSION_DEBUG
/* Debug loads only the Huffman tree roots and the pow43 buffer, and only when the heap has room for them. */
void mp3_playStream(s32 romAddr, s32 size) {
    void *roots;
    void *pow43;

    if (gStreamVoice.read == 0) {
        return;
    }
    if (gMp3HuffTreeRoots == 0) {
        if (gHeapLargestFreeSize < 0x11170) {
            return;
        }
        roots = rom_loadPath(0, 2, 0x17, 4);
        if (roots == 0) {
            return;
        }
        heap_setTag(roots, 0xFF);
        pow43 = allocate_memory(0x8000, 0xFF, 2, 1);
        if (pow43 == 0) {
            heap_free(roots);
            return;
        }
        gMp3HuffTreeRoots = roots;
        gMp3Pow43Buffer = pow43;
        mp3_initTables();
    }
    gStreamVoice.romAddr = romAddr;
    gStreamVoice.streamSize = size;
    gStreamVoice.streamPos = 0;
    gStreamVoice.rampLength = 0;
    gStreamVoice.waitFrames = 5;
    mp3_prefetchStream();
    gStreamVoice.playState = 4;
}
#else
void mp3_playStream(s32 romAddr, s32 size) {
    if (gStreamVoice.read == 0) {
        return;
    }
    gStreamVoice.playState = 4;
    if (gMp3TablesLoaded == 0) {
      gMp3TablesLoaded = 1;
        gMp3Pow43Buffer = allocate_memory(0x8000, 0xFF, 2, 1);
        if (gMp3Pow43Buffer == 0) {
            gMp3TablesLoaded = 0;
            return;
        }
        gMp3HuffTreeRoots = rom_loadPath(0, 2, 0x17, 4);
        if (gMp3HuffTreeRoots != 0) {
            heap_setTag(gMp3HuffTreeRoots, 0xFF);
        }
        gMp3HuffLookup = rom_loadPath(0, 2, 0x17, 5);
        if (gMp3HuffLookup != 0) {
            heap_setTag(gMp3HuffLookup, 0xFF);
        }
        gMp3HuffTrees = rom_loadPath(0, 2, 0x17, 6);
        if (gMp3HuffTrees != 0) {
            heap_setTag(gMp3HuffTrees, 0xFF);
        }
        if ((gMp3HuffTreeRoots == 0) || (gMp3HuffLookup == 0) || (gMp3HuffTrees == 0)) {
            if (gMp3HuffTreeRoots != 0) {
                heap_free(gMp3HuffTreeRoots);
            }
            if (gMp3HuffLookup != 0) {
                heap_free(gMp3HuffLookup);
            }
            if (gMp3HuffTrees != 0) {
                heap_free(gMp3HuffTrees);
            }
            heap_free(gMp3Pow43Buffer);
            gMp3Pow43Buffer = NULL;
            gMp3TablesLoaded = 0;
            return;
        }
        mp3_initTables();
    }
#ifdef NATIVE_PORT /* port: replay the measured audio work here whether the decoder tables were loaded or reused. */
    {
        extern void port_oracleMp3TablesReady(void);
        port_oracleMp3TablesReady();
    }
#endif
    gStreamVoice.romAddr = romAddr;
    gStreamVoice.streamSize = size;
    gStreamVoice.streamPos = 0;
    gStreamVoice.rampLength = 0;
    gStreamVoice.waitFrames = 5;
    gStreamVoice.playState = 5;
}
#endif

/* State 3: mp3_pullFrame shuts the stream down. */
void mp3_stop(void) {
#if VERSION >= VERSION_US /* debug does not mask interrupts in these functions */
    u32 mask = osSetIntMask(1);
#endif
    gStreamVoice.playState = 3;
#if VERSION >= VERSION_US
    osSetIntMask(mask);
#endif
}

/* Pauses: a stream that is still opening (5) waits in state 6, any other goes to state 2. */
void mp3_pause(void) {
#if VERSION >= VERSION_US
    u32 mask = osSetIntMask(1);
    if (gStreamVoice.playState == 5) {
        gStreamVoice.playState = 6;
    } else {
        gStreamVoice.playState = 2;
    }
    osSetIntMask(mask);
#else
    gStreamVoice.playState = 2;
#endif
}

/* Ends a pause: state 2 restarts (7), state 6 opens again (5). */
void mp3_resume(void) {
#if VERSION >= VERSION_US
    u32 mask = osSetIntMask(1);
    if (gStreamVoice.playState == 2) {
        gStreamVoice.waitFrames = 5;
        gStreamVoice.playState = 7;
    } else if (gStreamVoice.playState == 6) {
        gStreamVoice.waitFrames = 5;
        gStreamVoice.playState = 5;
    }
    osSetIntMask(mask);
#else
    gStreamVoice.waitFrames = 5;
    gStreamVoice.playState = 5;
#endif
}

/* The state while a stream is open, running or paused (1, 2, 5, 6 or 7); 0 otherwise. */
s32 mp3_getPlayState(void) {
#if VERSION >= VERSION_US
    s32 ret = 0;
    u32 mask = osSetIntMask(1);

    if ((gStreamVoice.playState == 1) || (gStreamVoice.playState == 5) || (gStreamVoice.playState == 6) || (gStreamVoice.playState == 7) || (gStreamVoice.playState == 2)) {
        ret = gStreamVoice.playState;
    }
    osSetIntMask(mask);
    return ret;
#else
    if ((gStreamVoice.playState == 1) || (gStreamVoice.playState == 4) || (gStreamVoice.playState == 5) || (gStreamVoice.playState == 2)) {
        return gStreamVoice.playState;
    } else {
        return 0;
    }
#endif
}

/* The target volume (0..0x7FFF) and the length of the ramp to it; a ramp down to 0 stops the stream
 * (mp3_updateVolumeRamp). */
void mp3_setVolume(s32 arg0, s32 arg1) {
#if VERSION >= VERSION_US
    u32 mask = osSetIntMask(1);
#endif
    if (arg0 < 0) {
        gStreamVoice.targetVolume = 0;
    } else if (arg0 >= 0x8000) {
        gStreamVoice.targetVolume = 0x7FFF;
    } else {
        gStreamVoice.targetVolume = arg0;
    }
    gStreamVoice.rampLength = arg1;
#if VERSION >= VERSION_US
    osSetIntMask(mask);
#endif
}

/* The target pan (0..127); with arg1 the current pan follows at once. */
void mp3_setPan(s32 arg0, s32 arg1) {
    if (arg0 >= 0x80) {
        arg0 = 0x7F;
    } else {
        if (arg0 < 0) {
            arg0 = 0;
        }
    }
    gStreamVoice.targetPan = arg0;
    if (arg1 != 0) {
        gStreamVoice.pan =  gStreamVoice.targetPan;
    }
}

#if VERSION == VERSION_DEBUG
void func_debug_151F4CE4(s32 arg0) {
    gStreamVoice.unk9A = arg0;
}
#endif

/* The gain and the cutoff of the stream's low-pass (0, 0 is off). */
void mp3_setLowPass(s32 arg0, s32 arg1) {
    gStreamVoice.fgain = arg0;
    gStreamVoice.fc = arg1;
    if (gStreamVoice.first == 0) {
        gStreamVoice.first = 2;
    }
}

/*
 * One audio frame of the streaming player: ramp the master volume towards its target, service
 * the state machine on gStreamVoice.playState (5 = opening / 7 = restarting / 1 = running / 3 = shutting
 * down), and, while running, append the acmds that DMA the decoded stream into DMEM, clear the
 * two output halves, program the envmixer and finally mix.  `nSamples` is how many samples the
 * caller wants this frame; `cmdList` is the audio command pointer, advanced in place.
 * Returns 1 while the stream is still running, 0 otherwise.
 */
s32 mp3_pullFrame(s32 nSamples, Acmd **cmdList) {
    s32 i;
    s32 diff;
    s32 count = 0;
    u8 *ptr;
    u8 *buf = NULL;
    s32 len;
    s32 dmemL = 0x4E0;
    s32 dmemR = 0x650;
#if VERSION == VERSION_DEBUG
    s16 *tone = D_debug_800C17F0;
#endif

    /* the pan slews towards gStreamVoice.targetPan two units at a time */
    if (gStreamVoice.pan != gStreamVoice.targetPan) {
        diff = gStreamVoice.targetPan - gStreamVoice.pan;
        if ((diff >= -2) && (diff < 3)) {
            gStreamVoice.pan = gStreamVoice.pan + diff;
        } else if (diff >= 3) {
            gStreamVoice.pan = gStreamVoice.pan + 2;
        } else {
            gStreamVoice.pan = gStreamVoice.pan - 2;
        }
    }

#if VERSION == VERSION_DEBUG
    if (gStreamVoice.playState == 4) {
#else
    if (gStreamVoice.playState == 5) {
#endif
        mp3_prefetchStream();
        if (gStreamVoice.waitFrames == 0) {
            gStreamVoice.decoder = mp3_open(0, gStreamVoice.read, gStreamVoice.streamSize);
            if (gStreamVoice.decoder == 0) {
#if VERSION == VERSION_DEBUG
                gStreamVoice.playState = 0;
#else
                gStreamVoice.streamPos = 0;
                gStreamVoice.rampLength = 0;
                gStreamVoice.waitFrames = 5;
                mp3_prefetchStream();
                gStreamVoice.playState = 5;
#endif
                return 0;
            } else {
                gStreamVoice.playState = 1;
                gStreamVoice.em_first = 1;
#if VERSION == VERSION_EU
                gStreamVoice.unk25 = 1;
#endif
                gStreamVoice.pcm = 0;
                gStreamVoice.pcmCount = 0;
                gStreamVoice.pcmPos = 0;
                gStreamVoice.unk78 = 0;
                bzero(gStreamVoice.unk74[0], 0x440);
            }
        } else {
            gStreamVoice.waitFrames = gStreamVoice.waitFrames - 1;
        }
    }

#if VERSION == VERSION_DEBUG
    if (gStreamVoice.playState == 5) {
#else
    if (gStreamVoice.playState == 7) {
#endif
        mp3_prefetchStream();
        if (gStreamVoice.waitFrames == 0) {
            gStreamVoice.playState = 1;
        } else {
            gStreamVoice.waitFrames = gStreamVoice.waitFrames - 1;
        }
    }

    if (gStreamVoice.playState == 1) {
        /* out of decoded samples: pull the next block of decoded buffers from the decoder */
        if (nSamples + gStreamVoice.pcmPos > gStreamVoice.pcmCount) {
            gStreamVoice.pcmCount = gStreamVoice.pcmCount - gStreamVoice.pcmPos;
            if ((gStreamVoice.pcmCount != 0) && (gStreamVoice.pcm != 0)) {
                buf = gStreamVoice.pcmPos * 2 + gStreamVoice.pcm;
                len = gStreamVoice.pcmCount;
            }
            gStreamVoice.pcmPos = 0;
            gStreamVoice.pcmCount = 0;
            if (mp3_decodeFrame(gStreamVoice.decoder, &ptr, &count) != 0) {
                gStreamVoice.pcm = ptr;
                for (i = 0; i < count; i++) {
                    {
                        Acmd *_a = (*cmdList)++;
                        _a->words.w0 = 0x08000000;
                        _a->words.w1 = osVirtualToPhysical(gStreamVoice.unk74[i]);
                    }
                    {
                        Acmd *_a = (*cmdList)++;
                        _a->words.w0 = 0x07000000 | (gStreamVoice.unk78 & 0xFFFF);
                        _a->words.w1 = osVirtualToPhysical(ptr);
                    }
                    ptr += 0x488;
                }
                gStreamVoice.unk78 = (gStreamVoice.unk78 - 0x24) & 0x1E;
                gStreamVoice.pcmCount = 0x240;
                gStreamVoice.stereo = (count == 2);
            } else {
                /*
                 * matching: empty on purpose.  IDO emits the `b` at 0x151F326C (ROM 0x22071C) only for a
                 * then-block that has a matching else, and without this clause the function is
                 * exactly one instruction short.  Whatever stood here in Rare's source (a debug
                 * print, a #if 0) produced no code; the else itself is load-bearing.
                 */
            }
        }
        mp3_prefetchStream();
        if (gStreamVoice.stereo == 0) {
            dmemL = 0;
        }
        /* leftovers from the previous block, if any */
        if (buf != NULL) {
#if VERSION == VERSION_DEBUG
            /* debug can play the tone buffer in place of the stream */
            if (gStreamVoice.unk9A != 0) {
                {
                    Acmd *_a = (*cmdList)++;
                    _a->words.w0 = 0x04000000 | (((len + len) & 0xFFF) << 12) | (dmemL & 0xFFF);
                    _a->words.w1 = osVirtualToPhysical(tone);
                }
            } else {
#endif
            {
                Acmd *_a = (*cmdList)++;
                _a->words.w0 = 0x04000000 | (((len + len) & 0xFFF) << 12) | (dmemL & 0xFFF);
                _a->words.w1 = osVirtualToPhysical(buf);
            }
            if (gStreamVoice.stereo != 0) {
                buf += 0x488;
                {
                    Acmd *_a = (*cmdList)++;
                    _a->words.w0 = 0x04000000 | (((len + len) & 0xFFF) << 12) | (dmemR & 0xFFF);
                    _a->words.w1 = osVirtualToPhysical(buf);
                }
            }
#if VERSION == VERSION_DEBUG
            }
#endif
            dmemL += len + len;
            dmemR += len + len;
#if VERSION == VERSION_DEBUG
            tone += len;
#endif
            nSamples = nSamples - len;
        }
        if ((nSamples > 0) && (gStreamVoice.pcm != 0)) {
            buf = gStreamVoice.pcmPos * 2 + gStreamVoice.pcm;
#if VERSION == VERSION_DEBUG
            if (gStreamVoice.unk9A != 0) {
                {
                    Acmd *_a = (*cmdList)++;
                    _a->words.w0 = 0x04000000 | (((nSamples + nSamples) & 0xFFF) << 12) | (dmemL & 0xFFF);
                    _a->words.w1 = osVirtualToPhysical(tone);
                }
            } else {
#endif
            {
                Acmd *_a = (*cmdList)++;
                _a->words.w0 = 0x04000000 | (((nSamples + nSamples) & 0xFFF) << 12) | (dmemL & 0xFFF);
                _a->words.w1 = osVirtualToPhysical(buf);
            }
            if (gStreamVoice.stereo != 0) {
                buf += 0x488;
                {
                    Acmd *_a = (*cmdList)++;
                    _a->words.w0 = 0x04000000 | (((nSamples + nSamples) & 0xFFF) << 12) | (dmemR & 0xFFF);
                    _a->words.w1 = osVirtualToPhysical(buf);
                }
            }
#if VERSION == VERSION_DEBUG
            }
#endif
            gStreamVoice.pcmPos = gStreamVoice.pcmPos + nSamples;
        }
        mp3_updateVolumeRamp(&gStreamVoice);
        if (gStreamVoice.stereo == 0) {
            {
                Acmd *_a = (*cmdList)++;
                _a->words.w0 = 0x020004E0;
                _a->words.w1 = 0x2E0;
            }
            {
                Acmd *_a = (*cmdList)++;
                _a->words.w0 = 0x020007C0;
                _a->words.w1 = 0x2E0;
            }
#if VERSION == VERSION_EU
            /* EU skips the filter and the envmixer for one frame after mp3_open succeeds (unk25 is set above) */
            if (gStreamVoice.unk25 == 0) {
#endif
            if (gStreamVoice.fgain > 0) {
                if (gStreamVoice.first != 0) {
                    audio_updateLowPassCoefs((LowPass *)&gStreamVoice.fc, 22020.0f);
                }
                {
                    Acmd *_a = (*cmdList)++;
                    _a->words.w0 = 0x0B000020;
                    _a->words.w1 = osVirtualToPhysical(gStreamVoice.fccoef) & 0xFFFFFF;
                }
                if (gStreamVoice.first == 2) {
                    gStreamVoice.first = 0;
                }
                {
                    Acmd *_a = (*cmdList)++;
                    _a->words.w0 = 0x0E000000 | ((gStreamVoice.first & 0xFF) << 16);
                    /* the outer mask is redundant but is in the ROM: two `and`s at 0x151F3620 */
                    _a->words.w1 = (osVirtualToPhysical(gStreamVoice.fstate) & 0xFFFFFF) & 0xFFFFFF;
                }
                gStreamVoice.first = 0;
            }
            if (gStreamVoice.em_first != 0) {
                gStreamVoice.em_first = 0;
                gStreamVoice.em_ltgt = (n_eqpower[gStreamVoice.em_pan] * gStreamVoice.em_volume) >> 15;
                gStreamVoice.em_lratm = _getRate(gStreamVoice.em_cvolL, gStreamVoice.em_ltgt, gStreamVoice.em_segEnd,
                                      &gStreamVoice.em_lratl);
                gStreamVoice.em_rtgt = (n_eqpower[127 - gStreamVoice.em_pan] * gStreamVoice.em_volume) >> 15;
                gStreamVoice.em_rratm = _getRate(gStreamVoice.em_cvolR, gStreamVoice.em_rtgt, gStreamVoice.em_segEnd,
                                      &gStreamVoice.em_rratl);
                {
                    Acmd *_a = (*cmdList)++;
                    _a->words.w0 = 0x09060000 | (gStreamVoice.em_cvolL & 0xFFFF);
                    _a->words.w1 = ((gStreamVoice.em_dryamt & 0xFFFF) << 16) | (gStreamVoice.em_wetamt & 0xFFFF);
                }
                {
                    Acmd *_a = (*cmdList)++;
                    _a->words.w0 = 0x09040000 | (gStreamVoice.em_rtgt & 0xFFFF);
                    _a->words.w1 = ((gStreamVoice.em_rratm & 0xFFFF) << 16) | (gStreamVoice.em_rratl & 0xFFFF);
                }
                {
                    Acmd *_a = (*cmdList)++;
                    _a->words.w0 = 0x09000000 | (gStreamVoice.em_ltgt & 0xFFFF);
                    _a->words.w1 = ((gStreamVoice.em_lratm & 0xFFFF) << 16) | (gStreamVoice.em_lratl & 0xFFFF);
                }
                {
                    Acmd *_a = (*cmdList)++;
                    _a->words.w0 = 0x03010000 | (gStreamVoice.em_cvolR & 0xFFFF);
                    _a->words.w1 = osVirtualToPhysical(gStreamVoice.em_state);
                }
            } else {
                {
                    Acmd *_a = (*cmdList)++;
                    _a->words.w0 = 0x03000000;
                    _a->words.w1 = osVirtualToPhysical(gStreamVoice.em_state);
                }
            }
            gStreamVoice.em_delta = gStreamVoice.em_delta + 0xB8;
            if (gStreamVoice.em_delta > gStreamVoice.em_segEnd) {
                gStreamVoice.em_delta = gStreamVoice.em_segEnd;
            }
#if VERSION == VERSION_EU
            } else {
                gStreamVoice.unk25 = 0;
            }
#endif
        }
#if VERSION >= VERSION_US /* debug frees the tables in func_debug_151F5C9C */
    } else if ((gStreamVoice.playState == 3) && (level != 0x35)) {
        if (gMp3TablesLoaded != 0) {
            heap_free(gMp3HuffTreeRoots);
            heap_free(gMp3HuffLookup);
            heap_free(gMp3HuffTrees);
            gMp3TablesLoaded = 0;
        }
        if (gMp3Pow43Buffer != 0) {
            heap_free(gMp3Pow43Buffer);
            gMp3Pow43Buffer = NULL;
        }
        gStreamVoice.playState = 0;
        return 0;
#endif
    } else {
        return 0;
    }
    return 1;
}

/*
 * Re-arm the streaming voice's pan/volume ramp whenever the requested volume or pan has
 * changed: finish (or snap) the ramp that is running, force a non-zero current volume so the
 * envmixer keeps mixing, latch the new volume/pan -- remapping the pan for the mono and
 * narrow-pan output modes -- and start a fresh segment rounded up to a whole 184-sample frame.
 */
void mp3_updateVolumeRamp(StreamVoice *v) {
    if ((v->em_volume != v->targetVolume) || (v->em_pan != v->pan)) {
        if (v->em_delta >= v->em_segEnd) {
            v->em_ltgt  = (n_eqpower[v->em_pan] * v->em_volume) >> 15;
            v->em_rtgt  = (n_eqpower[127 - v->em_pan] * v->em_volume) >> 15;
            v->em_delta = v->em_segEnd;
            v->em_cvolL = v->em_ltgt;
            v->em_cvolR = v->em_rtgt;
        } else {
            v->em_cvolL = _getVol(v->em_cvolL, v->em_delta, v->em_lratm, v->em_lratl);
            v->em_cvolR = _getVol(v->em_cvolR, v->em_delta, v->em_rratm, v->em_rratl);
        }
        if (v->em_cvolL == 0) {
            v->em_cvolL = 1;
        }
        if (v->em_cvolR == 0) {
            v->em_cvolR = 1;
        }
        v->em_volume = v->targetVolume;
        if ((v->em_volume == 0) && (v->rampLength != 0)) {
            mp3_stop();
        }
        if (v->em_pan != v->pan) {
            if (gOutputNarrowPan != 0) {
                v->em_pan = (v->pan >> 1) + 0x20;
            } else if (gOutputMono != 0) {
                v->em_pan = 0x40;
            } else {
                v->em_pan = v->pan;
            }
        }
        v->em_delta  = 0;
        v->em_segEnd = ((v->rampLength + 0xB7) / 0xB8) * 0xB8;
        v->em_first     = 1;
    }
}

/* The function that gets the stream's message tags (init/Audio/Mp3Stream/mp3stream.c: mp3_pushMessage). */
void mp3_setTagCallback(void (*callback)(s32, void *, s32)) {
    gStreamVoice.tagCallback = callback;
}

/* The function that reads the stream's bytes (mp3_readStream). */
void mp3_setReadFn(read)
    Mp3ReadFn read;
{
    gStreamVoice.read = read;
}

/*
 * Copy `len` bytes of the stream out of ROM into `dst`, starting at byte `offset` of the
 * stream (offset == -1 means "carry on from where the last read stopped").  Clamps the
 * request to what is left, returns the number of bytes actually copied, 0 if the DMA failed.
 */
s32 mp3_readStream(s32 arg0, void *dst, s32 len, s32 offset) {
    s32       addr;
    ALDMAproc dma;

    if (offset != -1) {
        gStreamVoice.streamPos = offset;
    }
    if (gStreamVoice.streamPos + len > gStreamVoice.streamSize) {
        len = gStreamVoice.streamSize - gStreamVoice.streamPos;
    }
#ifdef NATIVE_PORT /* port: phase 6, four-byte slot (question 52): the DMA state pointer and the 32-bit cache address share one slot */
    union {
        void *state;
        s32 addr;
    } transfer;

    dma = ((StreamSynth *) n_syn)->dmaNew(&transfer.state);
    addr = dma(gStreamVoice.romAddr + gStreamVoice.streamPos, len, 0);
#if VERSION >= VERSION_US
    if (addr == 0) {
        return 0;
    }
#endif
    transfer.addr = addr + 0x80000000;
    osInvalDCache((void *) transfer.addr, len);
    bcopy((void *) transfer.addr, dst, len);
#else
    dma  = ((StreamSynth *) n_syn)->dmaNew(&addr);
#if VERSION >= VERSION_US
    addr = dma(gStreamVoice.romAddr + gStreamVoice.streamPos, len, 0);
    if (addr == 0) {
        return 0;
    }
    addr += 0x80000000;
#else
    addr = dma(gStreamVoice.romAddr + gStreamVoice.streamPos, len, 0) + 0x80000000;
#endif
    osInvalDCache((void *) addr, len);
    bcopy((void *) addr, dst, len);
#endif
    gStreamVoice.streamPos += len;
    return len;
}

/* Prefetch the next 0x810 bytes of the stream; the data is not copied anywhere, the point is
   the DMA into the audio cache. */
void mp3_prefetchStream(void) {
#ifdef NATIVE_PORT /* port: phase 6, four-byte slot (question 52): dmaNew writes a full pointer to its state argument */
    void *state;
    ALDMAproc dma;

    dma = ((StreamSynth *) n_syn)->dmaNew(&state);
#else
    s32       addr;
    ALDMAproc dma;

    dma = ((StreamSynth *) n_syn)->dmaNew(&addr);
#endif
#if VERSION >= VERSION_US
    dma(gStreamVoice.romAddr + gStreamVoice.streamPos, 0x810, 0);
#else
    dma(gStreamVoice.romAddr + gStreamVoice.streamPos, 0x400, 0);
#endif
}

#if VERSION == VERSION_DEBUG
/* Frees the decoder's tables once the stream has stopped (init/Audio/Tune/tune.c: music_update). */
void func_debug_151F5C9C(void) {
    if (gStreamVoice.playState == 3) {
        if (gMp3HuffTreeRoots != NULL) {
            heap_free(gMp3HuffTreeRoots);
            gMp3HuffTreeRoots = NULL;
        }
        if (gMp3Pow43Buffer != NULL) {
            heap_free(gMp3Pow43Buffer);
            gMp3Pow43Buffer = NULL;
        }
    }
}
#endif
