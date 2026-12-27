#include <ultra64.h>

#include "effects.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/level.h"


/* Zone handler gNeutralZoneSpawnHandlers[...]: spawns timed effect 89 for the zone at its x/z. */
s32 level_spawnShapeEmitterZone(TriggerZone *zone) {
    ShapeEmitter tmp;
    TimedEffect *effect;

    tmp.shape = zone;
    tmp.rate = math_getZoneArea(zone);
    tmp.accumulator = 0.0f;

    collision_selectMap(0);

    tmp.zone = collision_findZoneLeaf(zone->x, zone->z);
    if (tmp.zone == NULL) {
        return 1;
    } else {
#ifdef NATIVE_PORT /* port: phase 6, literal size (question 49): ShapeEmitter grows from 16 to 32 bytes with wider pointers */
        effect = effect_newTimedEffect(300, -1, 89, -1, 0, 0, sizeof(ShapeEmitter), 255, 0);
#else
        effect = effect_newTimedEffect(300, -1, 89, -1, 0, 0, 16, 255, 0);
#endif
        if (effect != NULL) {
            memcpy(effect + 1, &tmp, sizeof(tmp));
        }
    }
    return 1;
}
