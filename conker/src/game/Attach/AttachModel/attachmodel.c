#include <ultra64.h>
#include "structs.h"
#include "attachmodel.h"

/* This file's .bss, defined before the headers declare it (see init/Sched/SchedInit/schedinit.c); conker/attach.h describes it. */
u8 gAttachModelRefCounts[ATTACH_MODEL_COUNT + 1];               /* per-model load reference counts */
s16 *gAttachModelTexIds[ATTACH_MODEL_COUNT + 1];                /* per model: written by texture_resolveDl */
AttachModelHeader *gAttachModelHeaders[ATTACH_MODEL_COUNT + 1]; /* per model: loaded attachment model header */

#include "conker/attach.h"
#include "conker/effect.h"
#include "conker/heap.h"
#include "conker/rom.h"
#include "conker/texture.h"

// NEAR-MISS 16 -> MATCH (wave 61). The parked candidate carried a `u8 c` local that the
// original never had. Frame-layout law measured here (game/Attach/AttachModel/attachmodel, -O2 -g3):
//
//     temp_area_top = (frame - 4) - roundup4(sum of named-local sizes)
//     frame         = round8(0x28 + roundup4(locals) + 4 * n_temps)
//
// so golden's first spill at 0x38 with frame 0x40 proves the function has EXACTLY ONE
// named local (4 bytes), and its second spill at 0x2c (three slots lower, not two) proves
// four compiler temps, one more than any two-local spelling can produce. `ret` is that
// one local; the `move v1,v0` pair that looked like a named `c` is IDO's own temporary,
// created by the post-increment `gAttachModelRefCounts[model]++` -- which yields the old value as a
// separate live range while the CSE of the load feeds the addiu. Writing the increment as
// `= gAttachModelRefCounts[model] + 1` collapses the two live ranges and costs 847.
Gfx *attach_loadModelDl(s32 model) {
    AttachModelHeader *ret;

    if (gAttachModelRefCounts[model] == 0) {
        ret = rom_loadPathTable(0, 0, 0, 2, 9, model);
        if (ret == NULL) {
            return NULL;
        }
        // the table pointer is passed as one display list here
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): the first attachment word holds the display list address */
        texture_resolveDl((Gfx *)(size_t)*(u32 *)ret, 0, 1, 0x3E, &gAttachModelTexIds[model]);
        effect_relocateDisplayList((Gfx *)(size_t)*(u32 *)ret, (s32)ret);
#else
        texture_resolveDl((Gfx *)ret->dlists, 0, 1, 0x3E, &gAttachModelTexIds[model]);
        effect_relocateDisplayList((Gfx *)ret->dlists, (s32)ret);
#endif
        gAttachModelHeaders[model] = ret;
    } else {
        ret = gAttachModelHeaders[model];
    }
    if (gAttachModelRefCounts[model] != 0xFF) {
        gAttachModelRefCounts[model]++;
    }
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): the first attachment word holds the display list address */
    return (Gfx *)(size_t)*(u32 *)ret; // the table is used as one display list
#else
    return (Gfx *)ret->dlists; // the table is used as one display list
#endif
}

void attach_releaseModel(s32 model) {
    if (model != ATTACH_MODEL_COUNT + 1) {
        if (gAttachModelRefCounts[model] != 0) {
            if (--gAttachModelRefCounts[model] == 0) {
                texture_releaseList(gAttachModelTexIds[model]);
                heap_setTag(gAttachModelHeaders[model], 4);
            }
        }
    }
}
