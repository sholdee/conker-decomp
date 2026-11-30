#include <ultra64.h>

/* This file's .bss, defined before the headers: IDO lays out .bss in the order it first sees each name. */
f32 gScreenScaleX; // screen width / 292
f32 gScreenScaleY; // screen height / 216

#include "conker/boot.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/os.h"
#include "conker/sched.h"
#include "conker/view.h"
#include "version.h"
#include "vimodes.h"

#if VERSION == VERSION_EU
/* PAL: a 320-pixel, 16-bit mode with gamma correction and no anti-aliasing. Nothing uses it. */
static OSViMode D_eu_8002AED0 = {
    OS_VI_PAL_LPN1, /* type */
    {
        /* comRegs */
        VI_CTRL_TYPE_16 | VI_CTRL_GAMMA_DITHER_ON | VI_CTRL_GAMMA_ON | VI_CTRL_ANTIALIAS_MODE_2 |
            VI_CTRL_PIXEL_ADV_3, /* ctrl */
        WIDTH(320),         /* width */
        PAL_BURST,          /* burst */
        VSYNC(625),         /* vSync */
        PAL_HSYNC,          /* hSync */
        PAL_LEAP,           /* leap */
        START(128, 768),    /* hStart */
        SCALE(2, 0),        /* xScale */
        VCURRENT(0),        /* vCurrent */
    },
    {
        /* fldRegs */
        {
            ORIGIN(640),         /* origin: 320 pixels * 2 bytes */
            SCALE(1, 0),         /* yScale */
            START(95, 485),      /* vStart */
            BURST(107, 2, 9, 0), /* vBurst */
            VINTR(2),            /* vIntr */
        },
        {
            ORIGIN(640),         /* origin: 320 pixels * 2 bytes */
            SCALE(1, 0),         /* yScale */
            START(95, 485),      /* vStart */
            BURST(107, 2, 9, 0), /* vBurst */
            VINTR(2),            /* vIntr */
        },
    },
};

/* PAL: the NTSC mode's 292-pixel picture with the PAL timings. EU's boot code sets it, and
 * func_eu_10003C10 moves and scales its picture. */
OSViMode gViModePal = {
    OS_VI_PAL_LPN1, /* type */
    {
        /* comRegs */
        VI_CTRL_TYPE_16 | VI_CTRL_GAMMA_DITHER_ON | VI_CTRL_DIVOT_ON | VI_CTRL_ANTIALIAS_MODE_1 |
            VI_CTRL_PIXEL_ADV_3, /* ctrl */
        WIDTH(292),         /* width */
        PAL_BURST,          /* burst */
        VSYNC(625),         /* vSync */
        PAL_HSYNC,          /* hSync */
        PAL_LEAP,           /* leap */
        START(140, 725),    /* hStart */
        SCALE(2, 0),        /* xScale */
        VCURRENT(0),        /* vCurrent */
    },
    {
        /* fldRegs */
        {
            ORIGIN(584),         /* origin: 292 pixels * 2 bytes */
            SCALE(1, 0),         /* yScale */
            START(63, 490),      /* vStart */
            BURST(107, 2, 9, 0), /* vBurst */
            VINTR(2),            /* vIntr */
        },
        {
            ORIGIN(584),         /* origin: 292 pixels * 2 bytes */
            SCALE(1, 0),         /* yScale */
            START(63, 490),      /* vStart */
            BURST(107, 2, 9, 0), /* vBurst */
            VINTR(2),            /* vIntr */
        },
    },
};
#else
/* NTSC: a 292-pixel, 16-bit, anti-aliased mode without gamma correction (it keeps the LPN1 type id). */
static OSViMode gViModeNtsc = {
    OS_VI_NTSC_LPN1, /* type */
    {
        /* comRegs */
        VI_CTRL_TYPE_16 | VI_CTRL_GAMMA_DITHER_ON | VI_CTRL_DIVOT_ON | VI_CTRL_ANTIALIAS_MODE_1 |
            VI_CTRL_PIXEL_ADV_3, /* ctrl */
        WIDTH(292),         /* width */
        BURST(57, 34, 5, 62), /* burst */
        VSYNC(525),         /* vSync */
        HSYNC(3093, 0),  /* hSync */
        LEAP(3093, 3093), /* leap */
        START(140, 725),    /* hStart */
        SCALE(2, 0),        /* xScale */
        VCURRENT(0),        /* vCurrent */
    },
    {
        /* fldRegs */
        {
            ORIGIN(584),        /* origin: 292 pixels * 2 bytes */
            SCALE(1, 0),        /* yScale */
            START(61, 488),     /* vStart */
            BURST(4, 2, 14, 0), /* vBurst */
            VINTR(2),           /* vIntr */
        },
        {
            ORIGIN(584),        /* origin: 292 pixels * 2 bytes */
            SCALE(1, 0),        /* yScale */
            START(61, 488),     /* vStart */
            BURST(4, 2, 14, 0), /* vBurst */
            VINTR(2),           /* vIntr */
        },
    },
};

/* MPAL: the same mode with the MPAL timings. */
static OSViMode gViModeMpal = {
    OS_VI_MPAL_LPN1, /* type */
    {
        /* comRegs */
        VI_CTRL_TYPE_16 | VI_CTRL_GAMMA_DITHER_ON | VI_CTRL_DIVOT_ON | VI_CTRL_ANTIALIAS_MODE_1 |
            VI_CTRL_PIXEL_ADV_3, /* ctrl */
        WIDTH(292),         /* width */
        BURST(57, 30, 5, 70), /* burst */
        VSYNC(525),         /* vSync */
        HSYNC(3089, 4),  /* hSync */
        LEAP(3097, 3098), /* leap */
        START(140, 725),    /* hStart */
        SCALE(2, 0),        /* xScale */
        VCURRENT(0),        /* vCurrent */
    },
    {
        /* fldRegs */
        {
            ORIGIN(584),        /* origin: 292 pixels * 2 bytes */
            SCALE(1, 0),        /* yScale */
            START(61, 488),     /* vStart */
            BURST(4, 2, 14, 0), /* vBurst */
            VINTR(2),           /* vIntr */
        },
        {
            ORIGIN(584),        /* origin: 292 pixels * 2 bytes */
            SCALE(1, 0),        /* yScale */
            START(61, 488),     /* vStart */
            BURST(4, 2, 14, 0), /* vBurst */
            VINTR(2),           /* vIntr */
        },
    },
};
#endif

void boot_initScreen(void) {
#if VERSION < VERSION_EU
    OSViMode *mode;
#endif

    gScreenWidth = 292; // screen width px
    gScreenHeight = 216; // screen height px
    gScreenScaleX =  gScreenWidth / 292.0f;
    gScreenScaleY =  gScreenHeight / 216.0f;
    gZBuffer = allocate_memory(gScreenWidth * gScreenHeight * 2, 255, 3, 0);
    boot_clearFramebuffers(0, 0, 0);
    view_initLayouts(gScreenWidth, gScreenHeight);
#if VERSION < VERSION_EU /* EU: boot_mainThread sets gViModePal (with the screen black), and there is no first swap here */
    if (D_80000300 == 2) {
        mode = &gViModeMpal;
    } else {
        mode = &gViModeNtsc;
    }
    osViSetMode(mode);
    osViSwapBuffer(gFramebuffers[gDrawBufferIndex ^ 1]);
#endif
}

void boot_clearFramebuffers(s32 red, s32 green, s32 blue) {
    u16 *pixels;
    u16 *second;
    u32 byteCount;
    s32 count;
    s32 i;
    u32 color;

    byteCount = gScreenWidth * gScreenHeight * 2;
    pixels = gFramebuffers[0];
    if (pixels != 0) {
        color = ((red << 8) & 0xF800) | ((green << 3) & 0x7C0) | ((blue >> 2) & 0x3E) | 1;
        count = (s32)byteCount >> 1;
        second = pixels;
        for (i = 0; i < count; i++) {
            // matching: the index through an array-pointer view; &second[i + 1] makes a longer loop
            pixels = &(*(u16 (*)[])second)[i + 1];
            pixels[-1] = color;
        }
        second = gFramebuffers[1];
        for (i = 0; i < count; i++) {
            second[i] = color;
        }
    }
}

#if VERSION == VERSION_EU
/*
 * Moves gViModePal's picture by (x, y) from its start at (140, 63) and sizes it to scaleX times 585
 * and scaleY times 517 lines, cut at the end of the PAL line (794) and frame (625). Unless a reset is pending.
 */
void func_eu_10003C10(s32 x, s32 y, f32 scaleX, f32 scaleY) {
    s32 height;
    s32 width;
    s32 vStart;
    s32 hStart;
    u32 reg;

    if (gResetPending == 0) {
        vStart = y + 63;
        height = 517.0f * scaleY;
        hStart = x + 140;
        width = 585.0f * scaleX;
        if (hStart + width > 794) {
            width = 794 - hStart;
        }
        if (vStart + height > 625) {
            height = 625 - vStart;
        }
        reg = (hStart << 16) | (hStart + width);
        gViModePal.comRegs.hStart = reg;
        reg = 512.0f - (width - 585);
        gViModePal.comRegs.xScale = reg;
        reg = (vStart << 16) | (vStart + height);
        gViModePal.fldRegs[1].vStart = gViModePal.fldRegs[0].vStart = reg;
        reg = 1024.0f - (height - 427) * 1.95f;
        gViModePal.fldRegs[1].yScale = gViModePal.fldRegs[0].yScale = reg;
    }
}
#endif
