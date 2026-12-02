#include <ultra64.h>

#include <math.h>
#include "conker/math.h"
#include "conker/mp.h"
#include "conker/texture.h"
#include "version.h"

/*
 * This unit's .data and .bss, by their place between game/Mp/MpGame/mpgame's and
 * game/Hud/PlayerOverlay/playeroverlay's (game/Mp/LinkGroupOps/linkgroupops, the object just before
 * this one, has no data): no function here reads them. gScriptOperandSlots is read by the hand-written
 * script_runTask (game/Script/ScriptInterp/scriptinterp.s); gLinkGroupCount and gLinkGroups by the
 * link-group functions of game/Mp/LinkGroupOps/linkgroupops (player_loadLinkGroups in
 * game/Player/LinkGroups/linkgroups fills them). Debug has its record groups D_debug_8005FA00 between
 * them (debug_15016E40.c counts each group's records; game/Shadow/BlobShadow/blobshadow reads unk0).
 */
u8 D_80087350[5] = { 0, 2, 4, 6, 8 }; /* not referenced */
/* 40 bytes: gLinkGroupCount follows at 0x80087380 */
/* per opcode: 1 + the number of operands that script_runTask reads before it dispatches (3 at most) */
u8 gScriptOperandSlots[40] = {
    1, 4, 4, 4, 4, 4, 3, 3, 3, 4, 4, 4, 4, 4, 3, 2, 3, 3, 4, 4, 4, 4, 4, 4, 2, 2, 2, 2, 1, 4, 4,
};
#if VERSION == VERSION_DEBUG
Struct_debug_8005FA00 D_debug_8005FA00[2] = {
    { &D_80090394, 0, { 0, 0, 0, 0 }, 1, 0 },
    { &D_800903A0, 0, { 0, 0, 0, 0 }, 0, 0 },
};
s32 D_debug_8005FA28[2] = { 0, 0 }; /* not referenced */
#endif
u32 gLinkGroupCount = 0;  /* number of groups in gLinkGroups */
ObjGroup *gLinkGroups; /* the level's link groups */

void math_rotateAroundY(Vec3f *arg0, Vec3f *arg1, f32 arg2, Vec3f *arg3) {
    f32 dx;
    f32 dz;
    f32 ang;
    Vec3f out;

    dx = arg0->x - arg1->x;
    dz = arg0->z - arg1->z;
    ang = arg2 * 0.01745329238f; // degrees to radians
    out.x = ((cosf(ang) * dx) + (sinf(ang) * dz)) + arg1->x;
    out.z = ((-sinf(ang) * dx) + (cosf(ang) * dz)) + arg1->z;
    arg3->x = out.x;
    arg3->z = out.z;
}
