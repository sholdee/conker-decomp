#include <ultra64.h>
#include "effects.h"
#include "conker/effect.h"
#include "conker/gfx.h"
#include "conker/level.h"
#include "conker/light.h"


/* Clears gMaterialGlowLevels and gWarpModelSetupDone of game/Effects/MaterialScroll (the level's update hook) and sets
 * touch.f.a of object 0xF6 to 2. */
void level_setupHarbour(void) {
    WorldObject *prop;

    gMaterialGlowLevels[0] = (gMaterialGlowLevels[1] = (gMaterialGlowLevels[2] = 0));
    prop = gfx_findObjectById(0xF6);
    prop->touch.f.a = 2.0f;
    gWarpModelSetupDone = 0;
}

void level_spawnBoltEmitter(Actor *obj) {
    light_createAtActor(obj, 2, 2, 300, 30, 100, 200, 255, 255, 1);
    {
        BoltSource tmp;
        TimedEffect *effect;

        tmp.obj = obj;
        tmp.id = obj->unique_id;
        tmp.flashTimer = 0;
        tmp.boltTimer = 0;
        tmp.timer2 = 0;

#ifdef NATIVE_PORT /* port: phase 6, literal size (question 49): BoltSource grows from 12 to 16 bytes with wider pointers */
        effect = effect_newTimedEffect(300, -1, 80, -1, 0, 61, sizeof(BoltSource), 255, 1);
#else
        effect = effect_newTimedEffect(300, -1, 80, -1, 0, 61, 12, 255, 1);
#endif
        if (effect != NULL) {
            memcpy(effect + 1, &tmp, sizeof(tmp));
        }
    }
}
