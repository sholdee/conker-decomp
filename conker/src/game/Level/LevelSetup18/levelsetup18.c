#include <ultra64.h>

#include <math.h>
#include "conker/effect.h"
#include "conker/level.h"
#include "conker/particle.h"
#include "conker/prop.h"
#include "conker/rope.h"
#include "conker/script.h"
#include "conker/weapon.h"
#include "conker/zone.h"

/* The level's rope (higher end first). */
static const RopeEnds gMachineGunNestRopeEnds = { { -2495.0f, 729.0f, -906.0f }, { -2495.0f, 129.0f, -906.0f } };

void level_setupWarboss(void) {
    prop_createWaveDeformer(1, 255,    0, 108, 0, 0.0f, 15000, 80.0f, 77, 15, 127, 127, 127, 127, 127, 127);
    prop_createWaveDeformer(0, 255, 6628, 108, 0, 0.0f, 15000, 80.0f, 77, 15, 127, 127, 127, 127, 127, 127);
}

void level_setupCanyon(void) {
    prop_createWaveDeformer(0x10, 0xE9, -0x1B5, 0x463, -0xCBF, 90.0f, 0x3A98, 36.0f, 0x4D, 0xF, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F);
    gBulletImpactHook = effect_onBulletImpactZones;
    {
        ZonePairEmitter tmp;
        TimedEffect *effect;

        tmp.timer = 0;
        tmp.source = &zones[72];
        tmp.target = &zones[73];

#ifdef NATIVE_PORT /* port: phase 6, literal size (question 49): ZonePairEmitter grows from 12 to 24 bytes with wider pointers */
        effect = effect_newTimedEffect(0x12C, -1, 0x5E, -1, 0, 0, sizeof(ZonePairEmitter), 0xFF, 1);
#else
        effect = effect_newTimedEffect(0x12C, -1, 0x5E, -1, 0, 0,  0xC, 0xFF, 1);
#endif
        if (effect != NULL) {
            memcpy(effect + 1, &tmp, sizeof(tmp));
        }
    }
    if (TASK_IS_DONE(TASK_96)) {
        effect_newTimedEffect(5, 9, -1, -1, 1, 0, NULL, 0xFF, 1);
    }
}

void level_setupMachineGunNest(void) {
    RopeSpawn tmp;

    tmp.unk20 = 0;  
    tmp.ends = gMachineGunNestRopeEnds;

    tmp.id = 1;
    tmp.length = fabsf(tmp.ends.top.y - tmp.ends.bottom.y); 
    rope_create(&tmp, 0);
    particle_startShakeTimer();
}
