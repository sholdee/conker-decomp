#include <ultra64.h>

#include "conker/collision.h"
#include "conker/flamethrower.h"
#include "conker/gfx.h"
#include "conker/heap.h"
#include "conker/level.h"
#include "conker/particle.h"
#include "conker/texture.h"
#include "version.h"

struct TexScroll **gW3HauntedHouseTexScrolls; /* four texture scrolls */


void level_setupW3HauntedHouse(void) {
#ifdef NATIVE_PORT /* port: phase 6, literal size (question 49): the array holds four texture scroll pointers */
    gW3HauntedHouseTexScrolls = allocate_memory(4 * sizeof(struct TexScroll *), 1, 0, 0);
#else
    gW3HauntedHouseTexScrolls = allocate_memory(16, 1, 0, 0);
#endif
    gW3HauntedHouseTexScrolls[0] = flamethrower_addTexScroll(gLevelDisplayLists[1], D_80090310, 1, -1, 0, 1, 0, 0);
    gW3HauntedHouseTexScrolls[1] = flamethrower_addTexScroll(gLevelDisplayLists[0], D_80090314, 0, -1, 0, 0, 0, 0);
    gW3HauntedHouseTexScrolls[2] = flamethrower_addObjectTexScroll(gfx_findObjectById(250), D_80090310, 1, -1, 0, 0, 0);
    gW3HauntedHouseTexScrolls[3] = flamethrower_addObjectTexScroll(gfx_findObjectById(249), D_80090310, 1, -1, 0, 0, 0);
#if VERSION >= VERSION_US
    collision_selectMap(0);
    gHauntedHouseHiddenZone = collision_findZoneLeaf(0x1500, 0x700);
#endif
}
