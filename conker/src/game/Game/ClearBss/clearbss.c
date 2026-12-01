#include <ultra64.h>

#include "conker/audio.h"
#include "conker/boot.h"
#include "conker/collision.h"
#include "conker/game.h"


void game_clearBss(void) {
    // zero out bss (?)
    bzero(&game_data_BSS_START, (s32)&D_800E9D00 - (s32)&game_data_BSS_START);
    // zero out (?)
    bzero(gAudioHeapMemory, 0x3E000); // 253952 bytes
}
