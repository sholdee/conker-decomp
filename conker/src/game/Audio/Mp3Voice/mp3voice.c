#include <ultra64.h>
#include "version.h"

#include "conker/audio.h"
#include "conker/mp3.h"



/* The debug build has mp3_initVoice in game/Audio/Mp3Player/mp3player.c. */
#if VERSION != VERSION_DEBUG
void mp3_initVoice(ALHeap *heap) {
    bzero(&gStreamVoice, 0xA0);
    gStreamVoice.em_state = alHeapDBAlloc(NULL, 0, heap, 1, 0x50);
    gStreamVoice.unk74[0] = alHeapDBAlloc(NULL, 0, heap, 1, 0x440);
    gStreamVoice.fstate = alHeapDBAlloc(NULL, 0, heap, 1, 8);
    gStreamVoice.em_pan = 0x40;
    gStreamVoice.targetPan = 0x40;
    gStreamVoice.playState = 0;
    *(u32 *)&gStreamVoice.targetVolume = 0x7FFF; // matching: a plain store schedules differently
    gStreamVoice.unk9A = 0;
    gStreamVoice.fgain = 0;
    gStreamVoice.fc = 0;
    gStreamVoice.pan = gStreamVoice.targetPan;
    gStreamVoice.em_volume = 0x7FFF;
    gStreamVoice.em_cvolL = (n_eqpower[gStreamVoice.em_pan] * gStreamVoice.em_volume) >> 15;
    gStreamVoice.em_cvolR = (n_eqpower[127 - gStreamVoice.em_pan] * gStreamVoice.em_volume) >> 15;
    gStreamVoice.em_first = 1;
    gStreamVoice.em_dryamt = 0x7FFC;
    gStreamVoice.em_wetamt = 0;
    mp3_setReadFn(mp3_readStream, gStreamVoice.em_volume, 0x40);
}
#endif
