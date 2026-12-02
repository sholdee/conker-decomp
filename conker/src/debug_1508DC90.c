#include <ultra64.h>
#include "version.h"

#if VERSION == VERSION_DEBUG
/*
 * Only the debug build has this file: zero words pad its code on both sides, between game/Mp/MpGame/mpgame and
 * game/Mp/LinkGroupOps/linkgroupops, and it has its own .rodata and .bss. It keeps the records of
 * debug_15016E40 (D_debug_800AC4B4, D_debug_800AC4B8 of them) on the floor.
 */
/* This file's .bss, defined before the headers declare it (IDO lays out .bss in the order it first sees each name). */
s32 D_debug_800AC4B0; /* not referenced */
struct Struct_debug_800AC4B4 *D_debug_800AC4B4;
s16 D_debug_800AC4B8;
#endif

#include "conker/collision.h"
#include "conker/mp.h"

#if VERSION == VERSION_DEBUG

void func_debug_1508DC90(s32 index, s32 group, s32 arg2, s32 arg3) {
    D_debug_800AC4B4[index].group = group;
    D_debug_800AC4B4[index].unk14 = arg2;
    D_debug_800AC4B4[index].unk17 = 0xFF;
    D_debug_800AC4B4[index].unk16 = arg3;
    D_debug_800AC4B4[index].unk18 = 0;
    D_debug_800AC4B4[index].unk1C = 0;
}

void func_debug_1508DCF8(s32 index) {
    u32 flags;
    f32 floorY;

    collision_findFloorInRange(&D_debug_800AC4B4[index].floorTri, NULL, &floorY, NULL, &flags, NULL,
                               D_debug_800AC4B4[index].x, D_debug_800AC4B4[index].y, D_debug_800AC4B4[index].z,
                               D_debug_800AC4B4[index].y, 0, NULL, -10000.0f, D_debug_800AC4B4[index].y);
    D_debug_800AC4B4[index].floorY = floorY;
    if (D_debug_800AC4B4[index].y < D_debug_800AC4B4[index].floorY) {
        D_debug_800AC4B4[index].y = D_debug_800AC4B4[index].floorY;
    }
}

void func_debug_1508DDEC(s32 index, s16 x, s16 y, s16 z) {
    if ((u32)index < D_debug_800AC4B8) {
        D_debug_800AC4B4[index].x = x;
        D_debug_800AC4B4[index].y = y;
        D_debug_800AC4B4[index].z = z;
        func_debug_1508DCF8(index);
    }
}
#endif
