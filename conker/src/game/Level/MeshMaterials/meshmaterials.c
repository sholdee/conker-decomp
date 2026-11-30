#include <ultra64.h>
#include "conker/collision.h"
#include "conker/level.h"

/*
 * A file of its own after game/Level/LevelModels/levelmodels: in EU, zero padding after levelmodels'
 * last function puts func_150039B0 on a new 16-aligned object start (ACCOUNTING.md, "File boundaries").
 */

void func_150039B0(s32 levelId) {
}

/* Sets gMeshTriMaterials to 8 bytes past `materials` (past the material block's header), or to NULL when `materials` is NULL. */
void level_setMeshTriMaterials(s32 *materials) {
    gMeshTriMaterials = (u32 *)materials;
    if (gMeshTriMaterials != NULL) {
        gMeshTriMaterials += 2;
    }
}
