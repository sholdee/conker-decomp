#include <ultra64.h>
#include "version.h"

#if VERSION == VERSION_DEBUG
/* This file's .bss, defined before the headers: IDO lays out .bss in the order it first sees each name. In US,
 * gScreenScaleX and gScreenScaleY are init/Boot/ScreenInit/screeninit's .bss; debug has no screeninit. */
f32 gScreenScaleX; // screen width / 292
f32 gScreenScaleY; // screen height / 216
u8 D_debug_80098AF8; // the screen mode (0-6)
u8 D_debug_80098AF9; // boot_runGame sets it to 1; nothing reads it
#endif

#include "conker/boot.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/view.h"

#if VERSION == VERSION_DEBUG
/* This file's .data: debug's screen modes 0-6: width and height, the VI's xScale and yScale, and the start and
 * end of the VI's horizontal picture (hStart). */
u16 D_debug_8005C6B0[7][2] = {
    { 160, 120 }, { 292, 216 }, { 400, 300 }, { 456, 342 }, { 512, 384 }, { 600, 450 }, { 640, 480 },
};
u16 D_debug_8005C6CC[7][2] = {
    { 0x115, 0x238 }, { 0x200, 0x400 }, { 0x2BD, 0x58E }, { 0x31F, 0x655 }, { 0x381, 0x71C }, { 0x42C, 0x800 }, { 0x474, 0x800 },
};
u8 D_debug_8005C6E8[7] = { 0x80, 0x8C, 0x90, 0x92, 0x92, 0x94, 0x94 };
u16 D_debug_8005C6F0[8] = { 0x2D5, 0x2D5, 0x2D5, 0x2D5, 0x2D5, 0x2D5, 0x2D5, 0x2D5 }; /* the ROM has 8; modes 0-6 read 7 */
extern OSViMode D_debug_8005B58C;     // the VI mode that the screen modes edit
extern OSViMode *D_debug_8005B5DC[4]; // the VI mode per player count (all four are D_debug_8005B58C)

/*
 * Only the debug build has this file: it lies between init/Cont/Motor/motor and game/Game/LevelChange/levelchange.
 * Debug's form of boot_initScreen with screen modes:
 * for the screen mode D_debug_80098AF8 (0-6), it sets the screen size, allocates both framebuffers and the
 * z-buffer, clears the framebuffers, sets the VI mode's size and scale, and makes the views again. With
 * keepViews set (func_debug_150081B0), the interrupts stay on and the views are kept.
 */
void func_debug_1501C2D0(s32 keepViews, s32 arg1) {
    u32 mask;
    OSViMode *mode;
    s32 xScale;
    s32 yScale;
    s32 hStart;
    s32 hEnd;
    u32 size;

    if (D_debug_80098AF8 < 7) {
        gScreenWidth = D_debug_8005C6B0[D_debug_80098AF8][0];
        gScreenHeight = D_debug_8005C6B0[D_debug_80098AF8][1];
        size = gScreenWidth * gScreenHeight * 2;
        gFramebuffers[0] = heap_alloc(size, 255, 3, 1, 0);
        gFramebuffers[1] = heap_alloc(size, 255, 3, 1, 0);
        gZBuffer = allocate_memory(size, 255, 3, 0);
        boot_clearFramebuffers(0, 0, 0);
        gScreenScaleX = gScreenWidth / 292.0f;
        gScreenScaleY = gScreenHeight / 216.0f;
        xScale = D_debug_8005C6CC[D_debug_80098AF8][0];
        yScale = D_debug_8005C6CC[D_debug_80098AF8][1];
        hStart = D_debug_8005C6E8[D_debug_80098AF8];
        hEnd = D_debug_8005C6F0[D_debug_80098AF8];
        mode = &D_debug_8005B58C;
        if (!keepViews) {
            mask = osSetIntMask(OS_IM_VI);
        }
        mode->comRegs.xScale = xScale;
        mode->fldRegs[0].yScale = yScale;
        mode->fldRegs[1].yScale = yScale;
        mode->comRegs.width = gScreenWidth;
        mode->fldRegs[1].origin = gScreenWidth * 2;
        mode->fldRegs[0].origin = gScreenWidth * 2;
        mode->comRegs.hStart = (hStart << 16) | hEnd;
        if (!keepViews) {
            osSetIntMask(mask);
        }
        view_initLayouts(gScreenWidth, gScreenHeight);
        if (!keepViews) {
            view_allocViews(gScreenLayout, keepViews);
        }
        osViSetMode(D_debug_8005B5DC[gLastPlayerIndex]);
        osViSwapBuffer(gFramebuffers[gDrawBufferIndex ^ 1]);
    }
}

/* Debug's boot_clearFramebuffers (US: init/Boot/ScreenInit/screeninit.c, after boot_initScreen as here): fills both
 * framebuffers with one colour (the RGBA16 of red, green and blue), without the US form's null checks. */
void boot_clearFramebuffers(s32 red, s32 green, s32 blue) {
    u16 *pixels;
    u32 byteCount;
    s32 count;
    s32 i;
    u32 color;

    byteCount = gScreenWidth * gScreenHeight * 2;
    count = (s32)byteCount >> 1;
    color = ((red << 8) & 0xF800) | ((green << 3) & 0x7C0) | ((blue >> 2) & 0x3E) | 1;
    pixels = gFramebuffers[0];
    for (i = 0; i < count; i++) {
        pixels[i] = color;
    }
    pixels = gFramebuffers[1];
    for (i = 0; i < count; i++) {
        pixels[i] = color;
    }
}
#endif
