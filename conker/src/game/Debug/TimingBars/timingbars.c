#include <ultra64.h>
#include "version.h"

#if VERSION == VERSION_DEBUG
/* This file's .bss, defined before debug.h declares it: IDO lays out .bss in the order it first sees each name. */
/* func_debug_1503F888's timings in milliseconds (game/Debug/TaskMenu/taskmenu), which func_debug_1503FE0C draws */
f32 D_debug_800A0980;
f32 D_debug_800A0984;
f32 D_debug_800A0988;
f32 D_debug_800A098C;
f32 D_debug_800A0990;
/* the left and right edges of the bars (func_debug_1503FE0C sets them) */
s32 D_debug_800A0994;
s32 D_debug_800A0998;
#endif

#include "conker/debug.h"
#include "conker/game.h"

#if VERSION == VERSION_DEBUG
/*
 * Only the debug build has this file: it follows game/Debug/TaskMenuOverlay/taskmenuoverlay. func_debug_1503F888 (game/Debug/TaskMenu/taskmenu)
 * writes the frame and scheduler timings in milliseconds and calls func_debug_1503FE0C, which draws them as bars.
 */

s32 D_debug_8005CB30 = 3; // the number of frames that the bars span (3, 5 or 7)

/* Widens the bars' span (by 2 frames, up to 7) while the longer of D_debug_800A0980 and D_debug_800A098C does not
 * fit in it. */
void func_debug_1503FD50(void) {
    f32 longest;

    longest = (D_debug_800A098C < D_debug_800A0980) ? D_debug_800A0980 : D_debug_800A098C;
    if (D_debug_8005CB30 < 1.4285715f * longest / 16.67f + 1.0f) {
        while (D_debug_8005CB30 < 1.4285715f * longest / 16.67f + 1.0f && D_debug_8005CB30 != 7) {
            D_debug_8005CB30 += 2;
        }
    }
}

#define BAR_COLOR(r, g, b) ((GPACK_RGBA5551(r, g, b, 1) << 16) | GPACK_RGBA5551(r, g, b, 1))

/* Draws the timings as bars between x = D_debug_800A0994 and D_debug_800A0998 (one frame of 16.67 ms per span
 * unit), with a black tick at each frame. The red bar (D_debug_800A0980) is drawn only from 3 frame ticks up. */
Gfx *func_debug_1503FE0C(Gfx *gfx) {
    f32 bar0; /* each timing as a share of the span, in the order of the bars */
    f32 bar1;
    f32 bar2;
    f32 bar3;
    f32 bar4;
    f32 scale;
    f32 frameTime;

    gDPPipeSync(gfx++);
    gDPSetOtherMode(gfx++, 0x302C0F, 4);
    gSPClearGeometryMode(gfx++, G_ZBUFFER | G_FOG | G_LIGHTING | G_TEXTURE_GEN | G_TEXTURE_GEN_LINEAR | G_LOD);
    gSPSetGeometryMode(gfx++, G_SHADE | G_SHADING_SMOOTH);
    func_debug_1503FD50();
    D_debug_800A0994 = 40;
    D_debug_800A0998 = 280;
    scale = (D_debug_800A0998 - D_debug_800A0994) / (D_debug_8005CB30 - 1.0f);
    frameTime = 16.67f;
    frameTime *= D_debug_8005CB30 - 1;
    bar4 = D_debug_800A0980 / frameTime;
    bar2 = D_debug_800A0988 / frameTime;
    bar1 = D_debug_800A0984 / frameTime;
    bar0 = D_debug_800A098C / frameTime;
    bar3 = D_debug_800A0990 / frameTime;
    if (gFrameTicks >= 3) {
        gDPPipeSync(gfx++);
        gDPSetFillColor(gfx++, BAR_COLOR(255, 0, 0));
        gDPFillRectangle(gfx++, D_debug_800A0994, 190, D_debug_800A0998, 200);
    }
    gDPPipeSync(gfx++);
    gDPSetFillColor(gfx++, BAR_COLOR(0, 0, 255));
    gDPFillRectangle(gfx++, D_debug_800A0994, 190,
                     (s32)((D_debug_800A0998 - D_debug_800A0994) * bar0) + D_debug_800A0994, 200);
    gDPPipeSync(gfx++);
    gDPSetFillColor(gfx++, BAR_COLOR(0, 255, 0));
    gDPFillRectangle(gfx++, D_debug_800A0994, 191,
                     (s32)((D_debug_800A0998 - D_debug_800A0994) * bar1) + D_debug_800A0994, 199);
    gDPPipeSync(gfx++);
    gDPSetFillColor(gfx++, BAR_COLOR(255, 0, 255));
    gDPFillRectangle(gfx++, D_debug_800A0994, 192,
                     (s32)((D_debug_800A0998 - D_debug_800A0994) * bar2) + D_debug_800A0994, 198);
    gDPPipeSync(gfx++);
    gDPSetFillColor(gfx++, BAR_COLOR(0, 255, 0));
    gDPFillRectangle(gfx++, D_debug_800A0994, 190,
                     (s32)((D_debug_800A0998 - D_debug_800A0994) * bar3) + D_debug_800A0994, 200);
    gDPPipeSync(gfx++);
    gDPSetFillColor(gfx++, BAR_COLOR(255, 255, 0));
    gDPFillRectangle(gfx++, D_debug_800A0994, 193,
                     (s32)((D_debug_800A0998 - D_debug_800A0994) * bar4) + D_debug_800A0994, 197);
    gDPPipeSync(gfx++);
    gDPSetFillColor(gfx++, BAR_COLOR(0, 0, 0));
    {
        s32 i;

        for (i = 0; i < D_debug_8005CB30; i++) {
            gDPFillRectangle(gfx++, D_debug_800A0994 + i * (s32)scale, 190, D_debug_800A0994 + i * (s32)scale, 200);
        }
    }
    gDPPipeSync(gfx++);
    return gfx;
}
#endif
