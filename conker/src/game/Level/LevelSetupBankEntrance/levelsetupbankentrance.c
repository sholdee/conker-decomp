#include <ultra64.h>

#include "conker/level.h"
#include "conker/prop.h"
#include "conker/script.h"


void level_setupBankEntrance(void) {
    prop_clearWaveChains();
    prop_startWaveChain(2);
    prop_startWaveChain(3);
    if (TASK_IS_DONE(TASK_A0) != 0) {
        gLevelHeader->backgroundRed = 0x30;
        gLevelHeader->backgroundGreen = 0x38;
        gLevelHeader->backgroundBlue = 0x5F;
    }
}
