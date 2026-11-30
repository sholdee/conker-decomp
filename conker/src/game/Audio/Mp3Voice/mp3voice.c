#include <ultra64.h>

#include "conker/audio.h"
#include "conker/mp3.h"



void mp3_initVoice(ALHeap *heap) {
    bzero(&gStreamVoice, 0xA0);
    gStreamVoice.unk8 = alHeapDBAlloc(NULL, 0, heap, 1, 0x50);
    gStreamVoice.unk74[0] = alHeapDBAlloc(NULL, 0, heap, 1, 0x440);
    gStreamVoice.unk5C = alHeapDBAlloc(NULL, 0, heap, 1, 8);
    gStreamVoice.em_pan = 0x40;
    gStreamVoice.unk96 = 0x40;
    gStreamVoice.playState = 0;
    *(u32 *)&gStreamVoice.unk88 = 0x7FFF; // matching: a plain store schedules differently
    gStreamVoice.unk9A = 0;
    gStreamVoice.unk32 = 0;
    gStreamVoice.unk30 = 0;
    gStreamVoice.unk94 = gStreamVoice.unk96;
    gStreamVoice.em_volume = 0x7FFF;
    gStreamVoice.em_cvolL = (n_eqpower[gStreamVoice.em_pan] * gStreamVoice.em_volume) >> 15;
    gStreamVoice.em_cvolR = (n_eqpower[127 - gStreamVoice.em_pan] * gStreamVoice.em_volume) >> 15;
    gStreamVoice.unk24 = 1;
    gStreamVoice.unk14 = 0x7FFC;
    gStreamVoice.unk16 = 0;
    mp3_setReadFn(mp3_readStream, gStreamVoice.em_volume, 0x40);
}

