#include <ultra64.h>

#include "conker/effect.h"
#include "conker/flamethrower.h"
#include "conker/game.h"
#include "conker/level.h"
#include "conker/particle.h"
#include "conker/prop.h"
#include "conker/save.h"
#include "conker/screen.h"
#include "conker/sound.h"
#include "conker/sprite.h"
#include "conker/texture.h"
#include "conker/trail.h"
#include "conker/view.h"
#include "conker/weapon.h"
#include "version.h"

#if VERSION >= VERSION_US
/* Resets this module's state: runs three sub-resets, then clears its flags, tables and pointers. */
void level_resetSetupState(void) {
    s32 i;
    s32 j;

    view_initGroundDecalQueue();
    screen_resetKickableTargets();
    func_15012770();
    for (i = 0; i < 20; i++) {
        gAnchorRefCounts[i] = 0;
    }
    D_800D9921 = 0;
    D_800D9920 = 0;
    for (j = 0; j < 14; j++) {
        D_800D9928[j] = 0;
        D_800D9938[j] = 0;
    }
    {
        // matching: IDO materializes &gLevelSprayEffects before the two scalar stores only via a local
        EffectHeader **entries = gLevelSprayEffects;

        gSpriteQueuedCmd = 0;
        gSpriteTintEffect = NULL;
        entries[0] = NULL;
        entries[1] = NULL;
        entries[2] = NULL;
        entries[3] = NULL;
    }
    gDriftBurstEmitter = NULL;
    bzero(gFlagLightStates, sizeof(gFlagLightStates));
    gMaterialGlowLevels[0] = gMaterialGlowLevels[1] = gMaterialGlowLevels[2] = 0;
    gWarpModelSetupDone = 0;
    gSprayAreas[0] = NULL;
    gSprayAreas[1] = NULL;
    gSprayAreas[2] = NULL;
    gW3HauntedHouseTexScrolls = NULL;
    gZoneFlag = 0;
}
#endif

/* Called with level; id 43 also runs level_setup28. */
void func_1500E70C(s32 id) {
    if (id == 43) {
        level_setup28();
    }
}

/* Sets two (shift, scale = 1 / 2^shift) pairs: gLayoutDetailShift/gLayoutDetailScale from gScreenLayout, gPlayerCountDetailShift/gPlayerCountDetailScale
 * from gPlayerCount. */
void level_setEffectDetail(void) {
    switch (gScreenLayout) {
    case 0:
        gLayoutDetailShift = 0;
        gLayoutDetailScale = 1.0f;
        break;
    case 1:
        gLayoutDetailShift = 1;
        gLayoutDetailScale = 0.5f;
        break;
    case 2:
    case 3:
        gLayoutDetailShift = 2;
        gLayoutDetailScale = 0.25f;
        break;
    }
    switch (gPlayerCount) {
    case 2:
        gPlayerCountDetailShift = 1;
        gPlayerCountDetailScale = 0.5f;
        return;
    case 3:
    case 4:
        gPlayerCountDetailShift = 2;
        gPlayerCountDetailScale = 0.25f;
        return;
    case 5:
    case 6:
    case 7:
    case 8:
        gPlayerCountDetailShift = 3;
        gPlayerCountDetailScale = 0.125f;
        return;
    case 9:
    case 10:
    case 11:
    case 12:
    case 13:
    case 14:
    case 15:
    case 16:
        gPlayerCountDetailShift = 4;
        gPlayerCountDetailScale = 0.0625f;
        return;
    case 1:
    default:
        gPlayerCountDetailShift = 0;
        gPlayerCountDetailScale = 1.0f;
        return;
    }
}
