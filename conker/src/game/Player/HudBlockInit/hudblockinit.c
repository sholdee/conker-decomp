#include <ultra64.h>
#include "version.h"

#include "conker/game.h"
#include "conker/hud.h"
#include "conker/player.h"
#include "conker/script.h"


#if VERSION >= VERSION_US
void player_initHudBlockCount(void) {
    if ((gIsMultiplayer == 0) && ((gTaskDoneBits[0x18] & 1) == 0)) {
        gHudBlockTarget = gHudBlockCount = 3;
    } else {
        gHudBlockTarget = gHudBlockCount = 6;
    }
}
#endif

void player_resetHudBlocks(void) {
    f32 *p;
    f32 *end;
    s32 i;

#if VERSION >= VERSION_US
    gHudClockShown = 0;
    gHudBlockDl = NULL;
#endif

    gHudBlockStackPos[0] = gHudBlockStackPath[0];
    gHudBlockStackPos[1] = gHudBlockStackPath[1];
    gHudBlockStackPos[2] = gHudBlockStackPath[2];

    gHudBlockStackWobble[0] = 0.0f;
    gHudBlockStackWobble[1] = 0.0f;
    gHudBlockStackWobble[2] = 0.0f;

    gHudBlockStackTimer = 0;
#if VERSION == VERSION_DEBUG
    gHudBlockTarget = gHudBlockCount = 6;
#endif
    gHudBlockDebris = NULL;

    p = gHudBlockScales, end = &gHudBlockScales[6];
    do {
        *p = 1.0f;
        p++;
    } while (p < end);

    for (i = 0; i < 6; i++) {
        gHudBubbles[i].state = 0;
    }

    gHudBubbleCooldown = 0;
#ifdef NATIVE_PORT /* port: phase 6, literal size (question 49): WaterStage grows from 0xC0 to 0xD0 bytes with its five pointers, and the clear must reach alpha */
    bzero(&gHudWaterStage, sizeof(gHudWaterStage));
#else
    bzero(&gHudWaterStage, 0xC0);
#endif
    guPerspective(&gHudProjection, &gHudPerspNorm, 50.0f, 60.6f, 53.0f, 20000.0f, 1.0f);
#if VERSION == VERSION_DEBUG
    gHudClockShown = 0;
#endif
}

#if VERSION == VERSION_DEBUG
void func_debug_15017488(void) {
    gHudClockShown = 0;
    gHudBlockDl = NULL;
}
#endif
