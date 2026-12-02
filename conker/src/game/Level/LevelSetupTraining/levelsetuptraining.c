#include <ultra64.h>

#include "conker/flamethrower.h"
#include "conker/game.h"
#include "conker/level.h"
#include "conker/prop.h"
#include "conker/sound.h"
#include "conker/texture.h"
#include "conker/trail.h"
#include "version.h"

void level_setupTraining(void) {
    prop_clearWaveChains();
    prop_startWaveChain(0);
    prop_startWaveChain(1);
}

/* Starts two flamethrower_addTexScroll entries, spawns one trail_createSprayEmitter emitter and calls sound_addDynamicSound. */
void level_setup01(void) {
    flamethrower_addTexScroll(gLevelDisplayLists[0], D_800902E8, 0, -1, 0, 0, 0, -6);
    flamethrower_addTexScroll(gLevelDisplayLists[1], D_800902E8, 0, -1, 0, 1, 0, -6);
    {
        SprayDesc descriptor;

        descriptor.rate = 0.2142857164f;
        descriptor.halfWidth = 5.0f;
        descriptor.halfWidthRange = 6.0f;
        descriptor.speed = 8.0f;
        descriptor.speedRange = 7.0f;
        descriptor.rateRange = 0.0f;
        descriptor.pointCount = 3;
        descriptor.pointCountRange = 2;
        descriptor.yaw = 0x34;
        descriptor.yawSpread = 0x12;
        descriptor.pitch = -0x28;
        descriptor.pitchRange = 0xF;
        descriptor.alpha = 155;
        descriptor.alphaRange = 100;
        descriptor.life = 41;
        descriptor.lifeRange = 41;
        descriptor.origin.z = 400.0f;
        descriptor.extent.x = 0.0f;
        descriptor.extent.y = 0.0f;
        descriptor.gravity = 0.6000000238f;
        descriptor.gravityRange = 0.3999999762f;
        descriptor.origin.x = 800.0f;
        descriptor.origin.y = -3000.0f;
        descriptor.extent.z = 900.0f - descriptor.origin.z;
        trail_createSprayEmitter(&descriptor, 1);
    }
#if VERSION >= VERSION_US
    sound_addDynamicSound(1567, (level == LEVEL_THE_WINDMILL) ? 52 : 7, 0, 0, 12000, 1000, 400, sound_stopWhenSilentCallback, 0, 0, 72, 0);
#else
    sound_addDynamicSound(1567, (level == LEVEL_THE_WINDMILL) ? 52 : 7, 0, 0, 12000, 1000, 400, sound_stopWhenSilentCallback, 0, 0, 64, 0);
#endif
}

void level_setupBeeCavern(void) {
    flamethrower_addTexScroll(gLevelDisplayLists[0], D_80090320, 0, -1, 0, 0, 0, -8);
    flamethrower_addTexScroll(gLevelDisplayLists[1], D_80090320, 0, -1, 0, 1, 0, -8);
}
