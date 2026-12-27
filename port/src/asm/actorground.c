/*
 * The C version of the hand-written collision_gatherActorGroundTris
 * (conker/src/game/Collision/ActorGround/actorground.s; ADR 0008). Its triangle test is the one of groundquery.s, in
 * shared.c. The equivalence tool (port/tools/equiv, spec actorground.py) compares it with the original routine.
 */

#include "port/memory.h"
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
 * collision_gatherActorGroundTris: gathers into gGroundCandidates the hit triangles of the actors that lie under or
 * over (x, z), with their heights there, and returns their count (actorground.s). It skips the actor that is being
 * updated (gCurrentActorSlot), an actor of type 0, one without flag 0x4000 in noshove, and one with no hit
 * vertices or no hit boxes. An actor's triangles are those of its model (gModelTris), with offsets from its hit
 * vertices. Each candidate records the hit vertices and the actor's slot (0-based).
 */
s32 collision_gatherActorGroundTris(s32 x, s32 z) {
    Actor *actor = movement_obj;
    Actor *end = movement_obj + 25;
    s32 skip = (s32)gCurrentActorSlot - 1;
    s32 slot = -1;
    s32 found = 0;

    for (;;) {
        u32 base;
        s16 *bounds;
        VtxTri *tris;
        u32 i, n;

        slot++;
        if (actor == end) {
            break;
        }
        actor++;
        if (slot == skip) {
            continue;
        }
        if (actor[-1].type == 0) {
            continue;
        }
        base = (u32)actor[-1].hit_vtx_array;
        if (!(actor[-1].noshove & 0x4000)) {
            continue;
        }
        bounds = (s16 *)port_hostPtr((uint32_t)actor[-1].hit_box_array);
        if (base == 0) {
            continue;
        }
        n = gModelTriCounts[actor[-1].character_type];
        tris = gModelTris[actor[-1].character_type];
        if (bounds == NULL) {
            continue;
        }
        for (i = 0; i != n; i++) {
#ifdef PORT_64BIT
            found = groundTestActorTri(x, z, bounds + i * 4, &tris[i], found, base, slot);
#else
            found = groundTestTri(x, z, bounds + i * 4, (MeshTri *)&tris[i], found, base, slot);
#endif
        }
    }
    return found;
}
