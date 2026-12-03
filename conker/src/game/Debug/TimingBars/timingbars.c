#include <ultra64.h>
#include "version.h"

#if VERSION == VERSION_DEBUG
/* This file's .bss, defined before debug.h declares it: IDO lays out .bss in the order it first sees each name. */
/* func_debug_1503F888's timings in milliseconds (game/Debug/TaskMenu/taskmenu), which debug_drawTimingBars draws */
f32 gFrameTimeMs;
f32 D_debug_800A0984;
f32 D_debug_800A0988;
f32 D_debug_800A098C;
f32 D_debug_800A0990;
/* the left and right edges of the bars (debug_drawTimingBars sets them) */
s32 gTimingBarLeft;
s32 gTimingBarRight;
#endif

#include "conker/debug.h"
#include "conker/game.h"

#if VERSION == VERSION_DEBUG
/*
 * Only the debug build has this file: it follows debug_1503FD20. func_debug_1503F888 (game/Debug/TaskMenu/taskmenu)
 * writes the frame and scheduler timings in milliseconds and calls debug_drawTimingBars, which draws them as bars.
 */

s32 gTimingBarTicks = 3; // frame ticks (3, 5 or 7); the bars span one frame fewer

/* Adds 2 ticks at a time (up to 7) until the bars' span, ticks - 1 frames, is about 1/0.7 of the longer of
 * gFrameTimeMs and D_debug_800A098C (1.4285715 is 1/0.7). */
void debug_fitTimingBarSpan(void) {
    f32 longest;

    longest = (D_debug_800A098C < gFrameTimeMs) ? gFrameTimeMs : D_debug_800A098C;
    if (gTimingBarTicks < 1.4285715f * longest / 16.67f + 1.0f) {
        while (gTimingBarTicks < 1.4285715f * longest / 16.67f + 1.0f && gTimingBarTicks != 7) {
            gTimingBarTicks += 2;
        }
    }
}

#define BAR_COLOR(r, g, b) ((GPACK_RGBA5551(r, g, b, 1) << 16) | GPACK_RGBA5551(r, g, b, 1))

/* Draws the timings as bars between x = gTimingBarLeft and gTimingBarRight (one frame of 16.67 ms per span
 * unit), with a black tick at each frame. The red bar (gFrameTimeMs) is drawn only from 3 frame ticks up. */
Gfx *debug_drawTimingBars(Gfx *gfx) {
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
    debug_fitTimingBarSpan();
    gTimingBarLeft = 40;
    gTimingBarRight = 280;
    scale = (gTimingBarRight - gTimingBarLeft) / (gTimingBarTicks - 1.0f);
    frameTime = 16.67f;
    frameTime *= gTimingBarTicks - 1;
    bar4 = gFrameTimeMs / frameTime;
    bar2 = D_debug_800A0988 / frameTime;
    bar1 = D_debug_800A0984 / frameTime;
    bar0 = D_debug_800A098C / frameTime;
    bar3 = D_debug_800A0990 / frameTime;
    if (gFrameTicks >= 3) {
        gDPPipeSync(gfx++);
        gDPSetFillColor(gfx++, BAR_COLOR(255, 0, 0));
        gDPFillRectangle(gfx++, gTimingBarLeft, 190, gTimingBarRight, 200);
    }
    gDPPipeSync(gfx++);
    gDPSetFillColor(gfx++, BAR_COLOR(0, 0, 255));
    gDPFillRectangle(gfx++, gTimingBarLeft, 190,
                     (s32)((gTimingBarRight - gTimingBarLeft) * bar0) + gTimingBarLeft, 200);
    gDPPipeSync(gfx++);
    gDPSetFillColor(gfx++, BAR_COLOR(0, 255, 0));
    gDPFillRectangle(gfx++, gTimingBarLeft, 191,
                     (s32)((gTimingBarRight - gTimingBarLeft) * bar1) + gTimingBarLeft, 199);
    gDPPipeSync(gfx++);
    gDPSetFillColor(gfx++, BAR_COLOR(255, 0, 255));
    gDPFillRectangle(gfx++, gTimingBarLeft, 192,
                     (s32)((gTimingBarRight - gTimingBarLeft) * bar2) + gTimingBarLeft, 198);
    gDPPipeSync(gfx++);
    gDPSetFillColor(gfx++, BAR_COLOR(0, 255, 0));
    gDPFillRectangle(gfx++, gTimingBarLeft, 190,
                     (s32)((gTimingBarRight - gTimingBarLeft) * bar3) + gTimingBarLeft, 200);
    gDPPipeSync(gfx++);
    gDPSetFillColor(gfx++, BAR_COLOR(255, 255, 0));
    gDPFillRectangle(gfx++, gTimingBarLeft, 193,
                     (s32)((gTimingBarRight - gTimingBarLeft) * bar4) + gTimingBarLeft, 197);
    gDPPipeSync(gfx++);
    gDPSetFillColor(gfx++, BAR_COLOR(0, 0, 0));
    {
        s32 i;

        for (i = 0; i < gTimingBarTicks; i++) {
            gDPFillRectangle(gfx++, gTimingBarLeft + i * (s32)scale, 190, gTimingBarLeft + i * (s32)scale, 200);
        }
    }
    gDPPipeSync(gfx++);
    return gfx;
}
#endif
