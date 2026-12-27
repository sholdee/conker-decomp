/*
 * The C version of the hand-written collision_gatherPropGroundTris (conker/src/game/Collision/PropGround/propground.s;
 * ADR 0008). Its triangle test is the one of groundquery.s, in shared.c. The equivalence tool (port/tools/equiv, spec
 * propground.py) compares it with the original routine.
 */

#include <ultra64.h>
#include "structs.h"
#include "conker/collision.h"
#include "conker/gfx.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/actor.h"
#include "conker/model.h"
#include "conker/zone.h"
#include "conker/view.h"
#include "port/mathasm.h"
#include "port/host.h"
#include "shared.h"
#include <stdint.h>

/*
 * collision_gatherPropGroundTris: gathers into gGroundCandidates the collision triangles of the objects props[0 ..
 * count-1] that lie under or over (x, z), with their heights there, and returns their count (propground.s). An
 * object with no vertex block (gObjectBlocks, see collision_transformPropTris) is skipped. Each candidate records
 * the block and the object's index. The triangles go through the test of collision_gatherGroundTris.
 */
s32 collision_gatherPropGroundTris(s32 x, s32 z, s32 count, u16 *props) {
    u16 *end;
    s32 found = 0;

    if (count == 0) {
        return 0;
    }
    end = (u16 *)((u8 *)props + (u32)count * 2);
    while (props != end) {
        u16 index = *props++;
        WorldObject *obj = (WorldObject *)((u8 *)db_Object_array + MUL(index, sizeof(WorldObject)));
        u32 first = obj->firstTri;
        u32 block = (u32)(uintptr_t)blockSlotLoad(&gObjectBlocks[index]);
        u32 i, n;

        if (block == 0) {
            continue;
        }
        n = obj->numTris;
        for (i = 0; i != n; i++) {
            found = groundTestTri(x, z, (s16 *)gCurMapTriXZBounds + (first + i) * 4, &gCurMapTris[first + i], found,
                                  block, index);
        }
    }
    return found;
}
