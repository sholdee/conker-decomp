#include <ultra64.h>
#include "structs.h"
#include "conker/collision.h"

/* propquery.s uses the point as both corners in X and Z, with fixed Y bounds. */
s32 collision_findPropsAt(s16 x, s16 z, s32 *groups, u16 mask) {
    return collision_findPropsInBox(x, z, groups, mask, x, z, -10000, 20000);
}
