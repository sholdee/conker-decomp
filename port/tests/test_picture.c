/* Exercise the same task entry, RAM and completion events that the game uses. */
#define _POSIX_C_SOURCE 200809L
#include <ultra64.h>
#include "port/host.h"
#include "port/memory.h"
#include "port/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../src/replay/stale.h"
#include "../src/picture/live_rdp.h"
#include "nocore.h"

s32 osTvType;
u8 gFont0Bitmaps[95][0xe0];
s32 gScreenWidth = 7, gScreenHeight = 4;
s32 level;
u8 gFrontEndState;
u16 *gFramebuffers[2], *gZBuffer, *gScreenCopy;
const Gfx gFrameSetupDL[] = {
    gsSPClearGeometryMode(G_ZBUFFER), gsSPSetGeometryMode(G_SHADE),
    gsDPSetOtherMode(0xf, 0), gsDPPipeSync(), gsSPEndDisplayList()
};
u32 port_pictureGradientBytes(u32 address) { (void)address; return 0; }
u32 port_pictureAssetBytes(u32 address) {
    return address == (u32)(uintptr_t)gFrameSetupDL ? sizeof(gFrameSetupDL) : 0;
}
int port_shadowTarget(u32 address,u32 cimg) { (void)address; (void)cimg; return 0; }
/* The z rows of the cameras in the RT64 tests. */
static u16 *cameraRows[4];
u32 port_pictureRowCapacity(const u16 *pixels) { return pixels && pixels == cameraRows[0] ? 8 : 0; }
u16 *port_pictureRowBuffer(int i) { return i >= 0 && i < 4 ? cameraRows[i] : NULL; }
int port_pictureUcode(const u64 *text, const u64 *data) {
    (void)text;
    (void)data;
    return 4;
}
/* A pointer into the N64 RAM as a constant expression (port_hostPtr is not one), also with PORT_H. */
#define RAM_AT(offset) ((uintptr_t)(PORT_H + PORT_RAM_BASE + (offset)))
static u16 *const color = (u16 *)RAM_AT(0x2000);
static u16 *const depth = (u16 *)RAM_AT(0x3000);
static unsigned events, eventError;
static u16 expectedAtSp;
static int gbi;

/* A producer must finish its writes before the first completion notification. */
void port_postEvent(OSEvent event) {
    if (events == 0 && (event != OS_EVENT_SP || color[9] != expectedAtSp)) {
        eventError = 1;
    }
    if (events == 1 && event != OS_EVENT_DP) {
        eventError = 1;
    }
    events++;
}

static void run(Gfx *begin, Gfx *end) {
    /* Like cutscene_sendGfxTask, supply text and data even for a copy.
       port_pictureUcode above selects build 4, so only the layout matters here. */
    static u64 image[1 + 0x800 / 8];
    OSTask task = {0};
    task.t.ucode = image;
    task.t.ucode_data = image + 1;
    task.t.ucode_data_size = 0x800;
    task.t.type = M_GFXTASK;
    task.t.data_ptr = (u64 *)begin;
    task.t.data_size = (unsigned)((end - begin) * sizeof(Gfx));
    events = 0;
    osSpTaskStartGo(&task);
    if (events || !port_rspPending()) eventError = 1;
    /* The CPU can reuse the display list before the completion interrupt. */
    Gfx saved = *begin;
    gSPEndDisplayList(begin);
    port_rspFinish();
    *begin = saved;
}

/* Check that truncation, an unimplemented draw, an unknown surface and a
   rectangle extending past the allocation cannot write or run later draws. */
static int checkBounds(Gfx *dl) {
    for (unsigned which = 0; which < 8; which++) {
        Gfx *p = dl, *limit;
        gSPSegment(p++, 0, 0);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 7, color);
        gDPSetOtherMode(p++, 0x300000, 0);
        gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, 6, 8);
        gDPSetFillColor(p++, 0x12345678);
        limit = p;
        switch (which) {
        case 0:
            break; /* The task ends before the draw. */
        case 1:
            gSP1Triangle(p++, 0, 1, 2, 0);
            break;
        case 2:
            gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 7, color + 4);
            break;
        case 3:
            gDPFillRectangle(p++, 2, 1, 3, 4); /* Last row is outside the allocation. */
            break;
        case 4:
            gDPSetOtherMode(p++, 0, 0); /* One-cycle draw. */
            break;
        case 5:
            gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 4, color);
            gDPFillRectangle(p++, 2, 0, 5, 1); /* Crosses the programmed row stride. */
            break;
        case 6:
            gSPVertex(p++, (Vtx *)0xa07ffff8u, 1, 0);
            break;
        case 7:
            gSPVertex(p++, (Vtx *)0xa0800000u, 1, 0);
            break;
        }
        gDPFillRectangle(p++, 2, 1, 3, 2);
        gSPEndDisplayList(p++);
        run(dl, which == 0 ? limit : p);
        for (int i = -1; i <= 35; i++) {
            if (color[i] != 0x5555) {
                fprintf(stderr, "case %u changed pixel %d to %04x\n", which, i, color[i]);
                return 1;
            }
        }
    }
    return eventError || events != 2;
}

static int checkImageWidth(Gfx *dl) {
    Gfx *p = dl;
    gScreenWidth = 32;
    gScreenHeight = 36;
    for (int i = -1; i <= 1152; i++) {
        color[i] = 0x5555;
    }
    gSPSegment(p++, 0, 0);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1025, (u32)color | 0x20000000u);
    gDPSetOtherMode(p++, 0x300000, 0);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, 1, 2);
    gDPSetFillColor(p++, 0x13572468);
    gDPFillRectangle(p++, 0, 1, 0, 1);
    gSPEndDisplayList(p++);
    run(dl, p);
    for (int i = -1; i <= 1152; i++) {
        if (color[i] != (i == 1 ? 0x2468 : 0x5555)) {
            fprintf(stderr, "encoded width 1025 selected the wrong halfword: [1]=%04x [1025]=%04x\n",
                    color[1], color[1025]);
            return 1;
        }
    }
    return eventError || events != 2;
}

/* One-cycle opaque environment rectangle. The RDP preserves the low coverage
   bit and rounds each color via the 4-by-4 magic-square dither. */
static int checkEnvironment(Gfx *dl, int primitive) {
    Gfx *p = dl;
    static const u16 expected[] = {0x8c62, 0x8421, 0x8c62, 0x8421,
                                   0x8421, 0x8c62, 0x8421, 0x8c62};
    gScreenWidth = 8;
    for (int i = 0; i < 32; i++) color[i] = (i ^ (i / 8)) & 1;
    expectedAtSp = primitive ? 0x8420 : 0x8c62;
    gSPSegment(p++, 0, 0);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 8, color);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, 8, 4);
    if (primitive) {
        gDPSetOtherMode(p++, 0x002cff, 0x504344);
        gDPSetCombine(p++, 0xffffff, 0xfffdf6fb);
        gDPSetPrimColor(p++, 0, 0, 0x84, 0x84, 0x84, 255);
    } else {
        gDPSetOtherMode(p++, 0x082c3f, 0x504340);
        gDPSetCombine(p++, 0xffffff, 0xfffefb7d);
        gDPSetEnvColor(p++, 0x84, 0x84, 0x84, 255);
    }
    gDPFillRectangle(p++, 0, 0, 4, 2);
    gSPEndDisplayList(p++);
    run(dl, p);
    for (int i = 0; i < 32; i++) {
        int x = i % 8, y = i / 8;
        u16 want = (x < 4 && y < 2) ? expected[4*y+x] : (u16)((i ^ y) & 1);
        if (primitive && x<4 && y<2) want = 0x8420 | ((i^y)&1);
        if (color[i] != want) {
            fprintf(stderr, "one-cycle rectangle (%d,%d) = %04x expected %04x\n", x,y,color[i],want);
            return 1;
        }
    }
    return eventError || events != 2;
}

/* Packed RGBA16 from the serial RDP. The low bit holds saved coverage. */
static int checkEnvironmentFade(Gfx *dl) {
    static const u16 seed[] = {0x5a07, 0x5a06, 0x8c6b, 0xe0af};
    static const struct {
        u32 rgba;
        u16 drawn[3][5];
    } cases[] = {
        {0x00000006, {{0x5a06, 0x8c6b, 0xe0af, 0x5a07, 0x5a06},
                      {0x8c6b, 0xe0af, 0x5a07, 0x5a06, 0x8c6b},
                      {0xe0af, 0x5a07, 0x5a06, 0x8c6b, 0xe0af}}},
        {0x0000000c, {{0x51c6, 0x8c6b, 0xd86d, 0x5a07, 0x51c6},
                      {0x8c69, 0xd8ad, 0x5a07, 0x5a06, 0x8c69},
                      {0xd8ad, 0x5a07, 0x5a06, 0x8429, 0xd8ad}}},
        {0x4a327d7f, {{0x51d2, 0x7327, 0x98e7, 0x5a13, 0x51d2},
                      {0x6b27, 0x9927, 0x51d3, 0x51d2, 0x6b27},
                      {0x9927, 0x51d3, 0x51d2, 0x6b25, 0x9927}}}
    };
    gScreenWidth = 8;
    gScreenHeight = 4;
    for (unsigned n = 0; n < sizeof(cases) / sizeof(cases[0]); n++) {
        Gfx *p = dl;
        u32 rgba = cases[n].rgba;
        for (int i = 0; i < 32; i++) {
            color[i] = seed[(i + i / 8) & 3];
            depth[i] = 0x2345 + i;
        }
        expectedAtSp = cases[n].drawn[1][0];
        gSPSegment(p++, 0, 0);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 8, color);
        gDPSetDepthImage(p++, depth);
        gDPSetScissor(p++, G_SC_NON_INTERLACE, 1, 0, 7, 3);
        gDPSetOtherMode(p++, 0x082c3f, 0x00504340);
        gDPSetCombine(p++, 0xffffff, 0xfffefb7d);
        gDPSetEnvColor(p++, rgba >> 24, rgba >> 16, rgba >> 8, rgba);
        gDPFillRectangle(p++, 0, 0, 6, 4);
        /* Alpha 6 leaves the colors unchanged. Prove the command completed. */
        gDPSetOtherMode(p++, 0x300000, 0);
        gDPSetFillColor(p++, 0x12341234);
        gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, 8, 4);
        gDPFillRectangle(p++, 7, 3, 7, 3);
        gSPEndDisplayList(p++);
        run(dl, p);
        for (int i = 0; i < 32; i++) {
            int x = i % 8, y = i / 8;
            u16 want = seed[(i + y) & 3];
            if (x >= 1 && x < 6 && y < 3) want = cases[n].drawn[y][x - 1];
            if (i == 31) want = 0x1234;
            if (color[i] != want || depth[i] != 0x2345 + i) {
                fprintf(stderr, "environment %08x (%d,%d): color %04x expected %04x, depth %04x\n",
                        rgba, x, y, color[i], want, depth[i]);
                return 1;
            }
        }
        if (eventError || events != 2) return 1;
    }
    return 0;
}

static int checkPrimitiveFade(Gfx *dl) {
    const u8 alpha[]={0,7,127,245,248,254,255};
    const u16 expected[]={0xe0af,0xe0af,0x98e7,0x5161,0x499f,0x499f,0x499f};
    Gfx *p=dl;
    gScreenWidth=8;
    for (int i=0; i<32; i++) color[i]=0xe0af;
    expectedAtSp=expected[1];
    gSPSegment(p++,0,0);
    gDPSetColorImage(p++,G_IM_FMT_RGBA,G_IM_SIZ_16b,8,color);
    gDPSetScissor(p++,0,0,0,8,4);
    gDPSetOtherMode(p++,0x002cff,0x504344);
    gDPSetCombine(p++,0xffffff,0xfffdf6fb);
    for (int i=0; i<7; i++) {
        gDPSetPrimColor(p++,0,0,0x4a,0x32,0x7d,alpha[i]);
        gDPFillRectangle(p++,i,0,i+1,4);
    }
    gSPEndDisplayList(p++);
    run(dl,p);
    for (int i=0; i<32; i++) if (color[i]!=(i%8==7 ? 0xe0af : expected[i%8])) return 1;
    return eventError || events!=2;
}

/* The RDP retains its registers across two full syncs. The new RSP task
   starts with a fresh segment table. */
static int checkRetainedFill(Gfx *dl) {
    Gfx *p=dl;
    gScreenWidth=8;
    gScreenHeight=4;
    gSPSegment(p++,0,0);
    gSPSegment(p++,6,color);
    gDPSetColorImage(p++,G_IM_FMT_RGBA,G_IM_SIZ_16b,8,color);
    gDPSetOtherMode(p++,0x300000,0);
    gDPSetScissor(p++,G_SC_NON_INTERLACE,0,0,8,4);
    gDPSetFillColor(p++,0x12341234);
    gDPFillRectangle(p++,0,0,1,0);
    gDPFullSync(p++);
    gSPEndDisplayList(p++);
    run(dl,p);
    p=dl;
    gDPFillRectangle(p++,2,0,3,0);
    gDPFullSync(p++);
    gSPEndDisplayList(p++);
    run(dl,p);
    p=dl;
    gDPSetColorImage(p++,G_IM_FMT_RGBA,G_IM_SIZ_16b,8,0x06000000u);
    gDPFillRectangle(p++,4,0,5,0);
    gSPEndDisplayList(p++);
    run(dl,p);
    for (int i=0;i<6;i++) if (color[i]!=(i<4 ? 0x1234 : 0x5555)) return 1;
    return eventError || events!=2;
}

/* From the original RDP with a fractional rectangle origin, scaled S/T,
   asymmetric I8 rows and an existing RGB value in the color buffer. */
static int checkTexture(Gfx *dl, int split) {
    static const u8 data[] = {0,32,96,200,255,192,112,7, 16,240,32,0,64,80,128,176, 0,8,96,176,248,64,192,112};
    static const u16 drawn[3][6] = {
        {0x394d,0x5953,0x815b,0x6155,0x6155,0x294b},
        {0x414f,0x5953,0x5953,0x7159,0x414f,0x394d},
        {0x294b,0x5993,0x7959,0x6997,0x6155,0x5995}
    };
    Gfx *p = dl;
    u8 *texture = (u8 *)RAM_AT(0x7000);
    gScreenWidth = 8;
    gScreenHeight = 5;
    for (unsigned i = 0; i < sizeof(data); i++) texture[i] = data[i];
    for (int i = 0; i < 40; i++) color[i] = 0x294a + (i & 1);
    expectedAtSp = 0x294b;
    gSPSegment(p++, 0, 0);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 8, color);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, 8, 5);
    gDPSetOtherMode(p++, 0x002c3f, 0x504240);
    gDPSetCombine(p++, 0xffb3ff, 0xff65feff);
    gDPSetPrimColor(p++, 0, 1, 0xd3, 0x2f, 0xa5, 160);
    gDPSetTextureImage(p++, G_IM_FMT_I, G_IM_SIZ_16b, 1, texture);
    gDPSetTile(p++, G_IM_FMT_I, G_IM_SIZ_16b, 0, 0, 1, 0, G_TX_CLAMP, 0, 0, G_TX_CLAMP, 0, 0);
    if (split) {
        gDPFullSync(p++);
        gSPEndDisplayList(p++);
        run(dl,p);
        p=dl;
    }
    gDPLoadBlock(p++, 1, 0, 0, 11, 0);
    gDPSetTile(p++, G_IM_FMT_I, G_IM_SIZ_8b, 1, 0, 3, 0, G_TX_CLAMP, 0, 0, G_TX_CLAMP, 0, 0);
    gDPSetTileSize(p++, 3, 0, 0, 28, 8);
    if (split) {
        gDPFullSync(p++);
        gSPEndDisplayList(p++);
        run(dl,p);
        p=dl;
        /* Distinguish TMEM resident from a fresh read of the image pointer. */
        for (unsigned i=0; i<sizeof(data); i++) texture[i]=0;
    }
    gSPTextureRectangle(p++, 5, 4, 30, 16, 3, 2, 12, 0x4c0, 0x380);
    gSPEndDisplayList(p++);
    run(dl, p);
    for (int i = 0; i < 40; i++) {
        int x = i % 8, y = i / 8;
        u16 want = y >= 1 && y < 4 && x >= 2 ? drawn[y-1][x-2] : (u16)(0x294a + (i & 1));
        if (color[i] != want) {
            fprintf(stderr, "I8 rectangle (%d,%d) = %04x expected %04x\n",x,y,color[i],want);
            return 1;
        }
    }
    return eventError || events != 2;
}

/* Original RDP result for an asymmetric split-bank RGBA32 texture. */
static int checkHud(Gfx *dl) {
    static const u32 data[] = {0xff10a000,0x0060ff60,0xf0008040,0x10ff10ff,
                               0x90909040,0xffffffff,0x100080c0,0x48201000};
    static const u16 expected[] = {0x5a57,0x5a17,0x4a59,0x5a15,0x7217,0x6251,0x2c4b,0x2c09,
                                   0x3113,0x51d3,0x5a57,0x5a57,0x6255,0x8317,0xbc59,0xbc59};
    Gfx *p = dl;
    u8 *texture = (u8 *)RAM_AT(0x7000);
    gScreenWidth = 8;
    gScreenHeight = 2;
    for (unsigned i = 0; i < sizeof(data); i++) texture[i] = data[i/4] >> (24-8*(i%4));
    for (unsigned i = 0; i < 16; i++) color[i] = 0x5a56 + (i & 1);
    expectedAtSp = expected[9];
    gSPSegment(p++,0,0);
    gDPSetColorImage(p++,G_IM_FMT_RGBA,G_IM_SIZ_16b,8,color);
    gDPSetScissor(p++,0,0,0,8,2);
    gDPSetOtherMode(p++,0x000c3f,0x00504240);
    gDPSetTextureFilter(p++,G_TF_BILERP);
    gSPSetOtherMode(p++,G_SETOTHERMODE_L,2,1,4);
    gDPSetCombine(p++,0x12d225,0xffa7ffff);
    /* The pause HUD clears the block list's combiner opcode and keeps its low word. */
    gDPNoOpTag(p++, 0xff33ffff);
    gDPSetEnvColor(p++,0xf1,0xa9,0x65,0xb0);
    gDPSetTextureImage(p++,G_IM_FMT_RGBA,G_IM_SIZ_32b,1,texture);
    gDPSetTile(p++,G_IM_FMT_RGBA,G_IM_SIZ_32b,0,0,7,0,0,0,0,0,0,0);
    gDPLoadBlock(p++,7,0,0,7,0);
    gDPSetTile(p++,G_IM_FMT_RGBA,G_IM_SIZ_32b,1,0,3,0,G_TX_CLAMP,1,0,G_TX_CLAMP,2,0);
    gDPSetTileSize(p++,3,0,0,12,4);
    gSPTextureRectangle(p++,0,0,32,8,3,0,0,0x200,0x400);
    gSPEndDisplayList(p++);
    run(dl,p);
    for (int i=0; i<16; i++) if (color[i] != expected[i]) {
        fprintf(stderr,"HUD halfword %d is %04x expected %04x\n",i,color[i],expected[i]);
        return 1;
    }
    return eventError || events != 2;
}

/* Serial RDP result for a fractional, random-dithered IA16 effect.
   Two nearer depth samples interrupt the draw. */
static int checkParticle(Gfx *dl) {
    static const u8 bytes[]={0x8c,0x23,0xff,0x7f,0x40,0xf2,0x3b,0x15,0x4e,0xaf,0,0x23,0xc0,0xab,0xff,0xcc};
    static const u16 want[]={0x294b,0x318c,0x4210,0x6a9a,0x629a,0x41d0,0x314c,0x294b,
                             0x294b,0x294b,0x629b,0x7b61,0x72df,0x41d1,0x318d,0x294b,
                             0x294b,0x6a9d,0x7b21,0x294b,0x6add,0x41d1,0x290b,0x294b,
                             0x294b,0x6a9a,0x7b1e,0x8ba4,0x72dc,0x4192,0x294a,0x294b};
    gScreenWidth=8;
    gScreenHeight=4;
    u8 *texture=(u8 *)RAM_AT(0x7000);
    for (unsigned i=0;i<sizeof(bytes);i++) texture[i]=bytes[i];
    for (int i=0;i<32;i++) depth[i]=i==9 || i==19 ? 0 : 0xfffc;
    expectedAtSp=want[9];
    Gfx *p=dl;
    gSPSegment(p++,0,0);
    gDPSetColorImage(p++,G_IM_FMT_RGBA,G_IM_SIZ_16b,8,color);
    gDPSetDepthImage(p++,depth);
    gDPSetScissor(p++,0,0,0,8,4);
    gDPSetOtherMode(p++,0x302c0f,4);
    gDPSetFillColor(p++,0x294b294b);
    gDPFillRectangle(p++,0,0,7,3);
    gDPSetPrimDepth(p++,0x4200,0);
    gDPSetOtherMode(p++,0x002caf,0x005049dc);
    gDPSetCombine(p++,0x129a25,0xff37ffff);
    gDPSetEnvColor(p++,0xde,0xaa,0xed,0xc1);
    gDPSetTextureImage(p++,G_IM_FMT_IA,G_IM_SIZ_16b,1,texture);
    gDPSetTile(p++,G_IM_FMT_IA,G_IM_SIZ_16b,0,0,7,0,0,0,0,0,0,0);
    gDPLoadBlock(p++,7,0,0,7,0);
    gDPSetTile(p++,G_IM_FMT_IA,G_IM_SIZ_16b,1,0,0,0,G_TX_CLAMP,1,0,G_TX_CLAMP,2,0);
    gDPSetTileSize(p++,0,0,0,12,4);
    gSPTextureRectangle(p++,5,2,28,13,0,0,0,0x200,0x200);
    gSPEndDisplayList(p++);
    run(dl,p);
    for(int i=0;i<32;i++) if(color[i]!=want[i]) {
        fprintf(stderr,"IA16 sprite pixel %d is %04x expected %04x\n",i,color[i],want[i]);
        return 1;
    }
    return eventError || events!=2;
}

/* One-cycle particle sprite state as g0561. RGBA16 Z = 0x4001
   with hidden bits 3 expands to 0x30000 with a tolerance of 0x800. */
static int checkSpriteEdges(Gfx *dl) {
    static const u16 expected[32]={
        0x1082,0x1082,0x1082,0x1082,0xbb0a,0xbb0a,0xb2ca,0x1082,
        0x1082,0xbb0a,0xbb0a,0xbb0a,0xbb0a,0xbb0a,0xbb0c,0x1082,
        0x1082,0x1082,0x1082,0x1082,0x1082,0xbb0a,0xbb0a,0x1082,
        0x1082,0x1082,0x1082,0x1082,0x1082,0xbb0a,0xbb0a,0x1082
    };
    gScreenWidth=8; gScreenHeight=4;
    u8 *tex=(u8 *)RAM_AT(0x7000);
    for (int i=0;i<16;i+=2) { tex[i]=0xee; tex[i+1]=0xff; }
    Gfx *p=dl;
    gSPSegment(p++,0,0);
    gDPSetColorImage(p++,G_IM_FMT_RGBA,G_IM_SIZ_16b,8,depth);
    gDPSetScissor(p++,0,0,0,8,4);
    gDPSetOtherMode(p++,0x302c0f,4);
    gDPSetFillColor(p++,0x40014001);
    gDPFillRectangle(p++,0,0,7,3);
    gDPSetColorImage(p++,G_IM_FMT_RGBA,G_IM_SIZ_16b,8,color);
    gDPSetFillColor(p++,0x10821082);
    gDPFillRectangle(p++,0,0,7,3);
    gDPSetDepthImage(p++,depth);
    gDPSetOtherMode(p++,0x002caf,0x00504354);
    gDPSetCombine(p++,0x343268,0x5566ff7f);
    gDPSetPrimColor(p++,0,0,0xb8,0x60,0x28,0xff);
    gDPSetEnvColor(p++,0xdd,0xd3,0xcd,0);
    gDPSetTextureImage(p++,G_IM_FMT_IA,G_IM_SIZ_16b,1,tex);
    gDPSetTile(p++,G_IM_FMT_IA,G_IM_SIZ_16b,0,0,7,0,0,0,0,0,0,0);
    gDPLoadBlock(p++,7,0,0,7,0);
    gDPSetTile(p++,G_IM_FMT_IA,G_IM_SIZ_16b,1,0,0,0,G_TX_CLAMP,1,0,G_TX_CLAMP,2,0);
    gDPSetTileSize(p++,0,0,0,12,4);
    gDPSetScissor(p++,0,0,0,7,4);
    gDPSetPrimDepth(p++,0x6100,0); /* Exactly old Z + tolerance. */
    gSPTextureRectangle(p++,4,0,18,6,0,0,0,0x200,0x200);
    gDPSetPrimDepth(p++,0x6101,0); /* One depth step beyond tolerance. */
    gSPTextureRectangle(p++,4,8,18,14,0,0,0,0x200,0x200);
    gDPSetPrimDepth(p++,0x5000,0);
    gSPTextureRectangle(p++,18,8,36,15,0,0,0,0x200,0x200);
    gSPTextureRectangle(p++,28,0,36,16,0,0,0,0x200,0x200);
    gSPTextureRectangle(p++,20,0,28,8,0,0,0,0x200,0x200);
    gSPEndDisplayList(p++);
    expectedAtSp=expected[9];
    run(dl,p);
    for (int i=0;i<32;i++) if (color[i]!=expected[i] || depth[i]!=0x4001) {
        fprintf(stderr,"sprite bounds pixel %d is %04x / Z %04x, expected %04x / 4001\n",
                i,color[i],depth[i],expected[i]);
        return 1;
    }
    return eventError || events!=2;
}

/* Runs the list with stderr in a file; 1 if the log holds the text. */
static int runLogs(Gfx *dl, Gfx *end, const char *want) {
    char out[4096];
    size_t used;
    FILE *log = tmpfile();
    int saved = dup(2);
    if (!log || saved < 0) return 0;
    fflush(stderr);
    dup2(fileno(log), 2);
    run(dl, end);
    fflush(stderr);
    dup2(saved, 2);
    close(saved);
    rewind(log);
    used = fread(out, 1, sizeof out - 1, log);
    out[used] = 0;
    fclose(log);
    return strstr(out, want) != NULL;
}

/* The depth update of 002caf 00504874 is measured with a primitive dz of 0 only (rect_table.tsv,
   zsprite-*). A rectangle with another dz in SETPRIMDEPTH stops by name and writes nothing; the same
   list with dz 0 draws and writes depth. */
static int checkSpriteDepthDelta(Gfx *dl) {
    static const u32 layout[10] = {0xfd100000, 0, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff100,
                                   0xf5101000, 0x00098250, 0xf2400400, 0x0047c4fc};
    u16 *tex = (u16 *)RAM_AT(0x7000);
    for (int i = 0; i < 32 * 64; i++) tex[i] = (u16)(0x8421 * (i % 7) | 1);
    gScreenWidth = 8; gScreenHeight = 4;
    for (int dz = 1; dz >= 0; dz--) {
        Gfx *p = dl;
        gSPSegment(p++, 0, 0);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 8, depth);
        gDPSetScissor(p++, 0, 0, 0, 8, 4);
        gDPSetOtherMode(p++, 0x302c0f, 4);
        gDPSetFillColor(p++, 0xfffcfffc);
        gDPFillRectangle(p++, 0, 0, 7, 3);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 8, color);
        gDPSetFillColor(p++, 0x10821082);
        gDPFillRectangle(p++, 0, 0, 7, 3);
        gDPSetDepthImage(p++, depth);
        for (int i = 0; i < 10; i += 2, p++) {
            p->words.w0 = layout[i];
            p->words.w1 = i ? layout[i + 1] : (u32)(uintptr_t)tex;
        }
        gDPSetOtherMode(p++, 0x002caf, 0x00504874);
        gDPSetCombine(p++, 0x119623, 0xff2fffff);
        gDPSetPrimColor(p++, 0, 0, 0xff, 0xff, 0xff, 0xa5);
        gDPSetEnvColor(p++, 0, 0, 0, 0xff);
        gDPSetPrimDepth(p++, 0x5f68, dz);
        gSPTextureRectangle(p++, 0, 0, 32, 16, 0, 0x2000, 0x2000, 0x400, 0x400);
        gSPEndDisplayList(p++);
        expectedAtSp = 0x1082;
        int stopped = runLogs(dl, p, ": sprite primitive depth delta at ");
        int drawn = 0, written = 0;
        for (int i = 0; i < 32; i++) {
            drawn += color[i] != 0x1082;
            written += depth[i] != 0xfffc;
        }
        if (dz ? !stopped || drawn || written || eventError : stopped || !drawn || !written) {
            fprintf(stderr, "primitive dz %d: stop %d, %d pixels drawn, %d depths written\n", dz, stopped, drawn,
                    written);
            return 1;
        }
    }
    return 0;
}

/* The camera copies packed depth into its one-row allocation. The copy
   includes the right scissor column, which comes from the preceding TMEM load. */
static int checkCopy(Gfx *dl) {
    Gfx *p = dl;
    u16 *row = cameraRows[0] ? cameraRows[0] : gFramebuffers[1];
    u8 *texture = (u8 *)RAM_AT(0x7000);
    for (int i = 0; i < 16; i++) texture[i] = (u8)(0x40+i);
    gScreenWidth = 4;
    gScreenHeight = 4;
    for (int i = 0; i < 4; i++) depth[4+i] = (u16)(0x1200+i);
    for (int i = 0; i < 8; i++) row[i] = 0xbeef;
    gSPSegment(p++, 0, 0);
    gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, texture);
    gDPSetTile(p++, G_IM_FMT_RGBA,G_IM_SIZ_16b,0,0,7,0,0,0,0,0,0,0);
    gDPLoadBlock(p++,7,0,0,7,0);
    gDPSetTextureImage(p++,G_IM_FMT_RGBA,G_IM_SIZ_16b,1,depth+4);
    gDPLoadBlock(p++,7,0,0,3,2048);
    gDPSetTile(p++,G_IM_FMT_RGBA,G_IM_SIZ_16b,1,0,0,0,0,0,0,0,0,0);
    gDPSetTileSize(p++,0,0,0,12,0);
    gDPSetColorImage(p++,G_IM_FMT_RGBA,G_IM_SIZ_16b,4,row);
    gDPSetScissor(p++,0,0,0,4,1);
    gDPSetOtherMode(p++,0x202cff,0);
    gSPTextureRectangle(p++,0,0,16,4,0,0,0,4096,1024);
    gSPEndDisplayList(p++);
    run(dl,p);
    const u16 want[]={0x1200,0x1201,0x1202,0x1203,0x4849,0xbeef,0xbeef,0xbeef};
    for (int i=0;i<8;i++) if (row[i]!=want[i]) {
        fprintf(stderr,"copied halfword %d is %04x expected %04x\n",i,row[i],want[i]);
        return 1;
    }
    return eventError || events != 2;
}

/* The frame copy of screen_drawFrameEcho (gScreenCopy) is a software color image: its stores write host-order
   halfwords, as for the framebuffers. The next frame loads it back as a texture, so a load of the copy must read
   it in that order. A raw byte load swaps each texel, and the echo then blends the swapped image into every
   later frame. The STATE records of a replay see only the pixels that the CPU reads, so this test pins the read
   back: fill two rows of the copy, load them from inside the copy, and copy the texels out unchanged. */
static int checkScreenCopy(Gfx *dl, int loadTile) {
    Gfx *p = dl;
    static const u16 rows[] = {0x1234, 0x5678, 0x1234, 0x5678, 0x9abc, 0xdef0, 0x9abc, 0xdef0};
    gScreenWidth = 4;
    gScreenHeight = 4;
    gScreenCopy = (u16 *)RAM_AT(0xb000);
    for (int i = 0; i < 16; i++) gScreenCopy[i] = 0x5555;
    for (int i = 0; i < 8; i++) gFramebuffers[1][i] = 0xbeef;
    gSPSegment(p++, 0, 0);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 4, gScreenCopy);
    gDPSetOtherMode(p++, 0x300000, 0);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, 4, 4);
    gDPSetFillColor(p++, 0x12345678u);
    gDPFillRectangle(p++, 0, 1, 3, 1);
    gDPSetFillColor(p++, 0x9abcdef0u);
    gDPFillRectangle(p++, 0, 2, 3, 2);
    gDPPipeSync(p++);
    if (loadTile) {
        gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 4, gScreenCopy);
        gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, 0, 7, 0, 0, 0, 0, 0, 0, 0);
        gDPLoadTile(p++, 7, 0, 4, 12, 8);
    } else {
        gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, gScreenCopy + 4);
        gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 0, 0, 7, 0, 0, 0, 0, 0, 0, 0);
        gDPLoadBlock(p++, 7, 0, 0, 7, 0);
    }
    gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    gDPSetTileSize(p++, 0, 0, 0, 12, 0);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 4, gFramebuffers[1]);
    gDPSetScissor(p++, 0, 0, 0, 4, 1);
    gDPSetOtherMode(p++, 0x202cff, 0);
    gSPTextureRectangle(p++, 0, 0, 16, 4, 0, 0, 0, 4096, 1024);
    gSPEndDisplayList(p++);
    run(dl, p);
    for (int i = 0; i < 16; i++) {
        u16 want = i >= 4 && i < 12 ? rows[i - 4] : 0x5555;
        if (gScreenCopy[i] != want) {
            fprintf(stderr, "frame copy halfword %d is %04x expected %04x\n", i, gScreenCopy[i], want);
            return 1;
        }
    }
    /* The copy cycle writes the four texels of row 1 and the next texel of the TMEM word (row 2's first). */
    const u16 want[] = {0x1234, 0x5678, 0x1234, 0x5678, 0x9abc, 0xbeef, 0xbeef, 0xbeef};
    for (int i = 0; i < 8; i++) if (gFramebuffers[1][i] != want[i]) {
        fprintf(stderr, "texel %d loaded from the frame copy is %04x expected %04x\n", i, gFramebuffers[1][i], want[i]);
        return 1;
    }
    return eventError || events != 2;
}

/* The scan of a stopped task's rest, the clears of later draws, and texture loads of stale
   memory. The images have pages of their own, apart from color[], which port_postEvent reads. */
enum { STALE_W = 8, STALE_H = 4 };
static u16 *const staleImage = (u16 *)RAM_AT(0x8000), *const staleOther = (u16 *)RAM_AT(0x9000),
           *const staleDepth = (u16 *)RAM_AT(0xa000), *const staleSet = (u16 *)RAM_AT(0xc000);
static int staleFailures;

static void staleExpect(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        staleFailures++;
    }
}

/* The record of the first stale byte of pixel (x, y) of an image, or NULL. */
static const StaleStop *staleAt(const u16 *image, u32 x, u32 y) {
    u32 at;
    return port_staleMap() ? stale_find(port_staleMap(), (u32)(uintptr_t)&image[y * STALE_W + x], 2, &at) : NULL;
}

/* 1 if exactly the pixels [left, right) x [top, bottom) of the image are stale. */
static int staleBoxIs(const u16 *image, u32 left, u32 top, u32 right, u32 bottom) {
    for (u32 y = 0; y < STALE_H; y++) {
        for (u32 x = 0; x < STALE_W; x++) {
            int inside = x >= left && x < right && y >= top && y < bottom;
            if ((staleAt(image, x, y) != NULL) != inside) return 0;
        }
    }
    return 1;
}

/* 1 if exactly the pixels of the n boxes {left, top, right, bottom} (right and bottom excluded) of the image are
   stale; prints each pixel that differs. */
static int staleBoxesAre(const char *name, const u16 *image, unsigned n, const u32 box[][4]) {
    int ok = 1;
    for (u32 y = 0; y < STALE_H; y++) {
        for (u32 x = 0; x < STALE_W; x++) {
            int inside = 0;
            for (unsigned i = 0; i < n; i++) {
                inside |= x >= box[i][0] && x < box[i][2] && y >= box[i][1] && y < box[i][3];
            }
            if ((staleAt(image, x, y) != NULL) != inside) {
                fprintf(stderr, "pixel (%u, %u) of the %s is %s\n", x, y, name, inside ? "clean" : "stale");
                ok = 0;
            }
        }
    }
    return ok;
}

static Gfx *staleLoad(Gfx *p, const u16 *source) {
    gSPSegment(p++, 0, 0);
    gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, source);
    gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 0, 0, 7, 0, 0, 0, 0, 0, 0, 0);
    gDPLoadBlock(p++, 7, 0, 0, 3, 0);
    gSPEndDisplayList(p++);
    return p;
}

/* A LOADTILE of the texels [left, left + 4) x [top, bottom] of the framebuffer, an image STALE_W wide. */
static Gfx *staleLoadTile(Gfx *p, u32 left, u32 top, u32 bottom) {
    gSPSegment(p++, 0, 0);
    gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, STALE_W, staleImage);
    gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, 0, 7, 0, 0, 0, 0, 0, 0, 0);
    gDPLoadTile(p++, 7, left * 4, top * 4, (left + 3) * 4, bottom * 4);
    gSPEndDisplayList(p++);
    return p;
}

static Gfx *staleDl;
static int staleLoadTileChild;
static const u16 *staleLoadSource; /* the block load's source, or NULL for pixel (4, 1) */

static void staleLoadChild(void) {
    if (staleLoadTileChild) run(staleDl, staleLoadTile(staleDl, 4, 0, 2));
    else run(staleDl, staleLoad(staleDl, staleLoadSource ? staleLoadSource : &staleImage[1 * STALE_W + 4]));
}

/* Runs staleLoadChild in a child process; 1 if it stopped with both texts in its log. */
static int staleLoadStops(Gfx *dl, int loadTile, const char *want, const char *task) {
    int pipefd[2];
    char out[4096];
    unsigned used = 0;
    ssize_t n;
    int status = 0;
    staleDl = dl;
    staleLoadTileChild = loadTile;
    if (pipe(pipefd) != 0) return 0;
    fflush(stderr);
    pid_t pid = fork();
    if (pid == 0) {
        test_noCoreFile();
        dup2(pipefd[1], 2);
        close(pipefd[0]);
        staleLoadChild();
        _exit(0);
    }
    close(pipefd[1]);
    while (used + 1 < sizeof out && (n = read(pipefd[0], out + used, sizeof out - 1 - used)) > 0) used += (unsigned)n;
    out[used] = 0;
    close(pipefd[0]);
    waitpid(pid, &status, 0);
    return !(WIFEXITED(status) && WEXITSTATUS(status) == 0) && strstr(out, want) && strstr(out, task);
}

static int checkStale(Gfx *dl) {
    Gfx *p = dl;
    const StaleStop *r;
    setenv("PORT_ORACLE_REPLAY", "test", 1);
    gScreenWidth = STALE_W;
    gScreenHeight = STALE_H;
    gFramebuffers[0] = staleImage;
    gFramebuffers[1] = staleOther;
    gZBuffer = staleDepth;
    gScreenCopy = staleSet;
    for (int i = 0; i < STALE_W * STALE_H; i++) staleImage[i] = staleOther[i] = staleDepth[i] = staleSet[i] = 0x5555;

    /* Task 1 stops at a one-cycle fill rectangle that no fill path draws. The scan marks the rest: that
       rectangle with its lower-right corner (as a fill-cycle fill), then the scissor box of a one-cycle triangle
       without its right and bottom edges, in the depth image too because the mode updates depth, then a
       fill-cycle fill rectangle across the scissor's right edge, which keeps that column (not the bottom row).
       In the second image, a copy-cycle texture rectangle across the right and bottom edges keeps the right
       column (not the bottom row), and a key command, which the scan does not know, marks the one-cycle scissor
       box of both images with both edges. The rest then sets the frame copy, which the next task must not see. */
    gSPSegment(p++, 0, 0);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, STALE_W, staleImage);
    gDPSetDepthImage(p++, staleDepth);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, STALE_W, STALE_H);
    gDPSetOtherMode(p++, 0, 0);
    gDPFillRectangle(p++, 1, 0, 2, 1);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 4, 1, 6, 3);
    gDPSetOtherMode(p++, 0, Z_UPD);
    gSP1Triangle(p++, 0, 1, 2, 0);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 5, 2, 6, 3);
    gDPSetOtherMode(p++, 0x300000, 0);
    gDPFillRectangle(p++, 5, 2, 7, 3);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, STALE_W, staleOther);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 3, 0, 5, 2);
    gDPSetOtherMode(p++, 0x200000, 0);
    gSPTextureRectangle(p++, 16, 0, 32, 16, 0, 0, 0, 0x1000, 0x400);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 1, 1, 2);
    gDPSetOtherMode(p++, 0, 0);
    gDPSetKeyGB(p++, 0, 0, 0, 0, 0, 0);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, STALE_W, staleSet);
    gSPEndDisplayList(p++);
    run(dl, p);
    staleExpect(port_staleMap() != NULL, "a stopped task arms the trap in a replay with the software picture");
    if (!port_staleMap()) return 1;
    r = staleAt(staleImage, 1, 0);
    staleExpect(r && r->task == 1 && !strcmp(r->reason, "fill state") && !strcmp(r->what, "framebuffer") &&
                r->how == NULL && r->modes[1] == 0, "the record names the task, its stop and the image");
    {
        const u32 depthBoxes[][4] = {{4, 1, 6, 3}, {0, 1, 2, 3}}, otherBoxes[][4] = {{4, 0, 6, 2}, {0, 1, 2, 3}};
        staleExpect(staleBoxesAre("depth image", staleDepth, 2, depthBoxes),
                    "a triangle with Z_UPD and an unknown command mark their scissor boxes of the depth image");
        staleExpect(staleBoxesAre("second image", staleOther, 2, otherBoxes),
                    "a copy-cycle rectangle keeps the right column only; an unknown command keeps both edges");
    }
    r = staleAt(staleDepth, 4, 1);
    staleExpect(r && !strcmp(r->what, "z-buffer"), "the depth record names the z-buffer");
    staleExpect(staleBoxIs(staleSet, 0, 0, 0, 0), "an image that the rest only sets is clean");
    for (u32 y = 0; y < STALE_H; y++) {
        for (u32 x = 0; x < STALE_W; x++) {
            int fill = x >= 1 && x <= 2 && y <= 1, triangle = x >= 4 && x <= 5 && y >= 1 && y <= 2;
            int edge = x >= 5 && x <= 6 && y == 2;
            if ((staleAt(staleImage, x, y) != NULL) != (fill || triangle || edge)) {
                fprintf(stderr, "pixel (%u, %u) of the color image is %s\n", x, y,
                        fill || triangle || edge ? "clean" : "stale");
                staleFailures++;
            }
        }
    }

    /* Task 2 draws with the RDP state at the stop: the first image and the full scissor. Its fill-cycle fill
       stores the values already there, and those stores clear the rectangle. */
    p = dl;
    gSPSegment(p++, 0, 0);
    gDPSetOtherMode(p++, 0x300000, 0);
    gDPSetFillColor(p++, 0x55555555);
    gDPFillRectangle(p++, 1, 0, 2, 1);
    gSPEndDisplayList(p++);
    run(dl, p);
    staleExpect(staleAt(staleImage, 1, 0) == NULL && staleAt(staleImage, 2, 1) == NULL &&
                staleAt(staleImage, 4, 1) != NULL,
                "the next task starts from the state at the stop, and an unchanged store clears");

    /* Task 3 loads texels from a clean row of the framebuffer; a load from stale memory stops by name. */
    run(dl, staleLoad(dl, &staleImage[3 * STALE_W]));
    staleExpect(port_staleMap() != NULL, "a load of clean framebuffer memory does not stop");
    {
        char want[96];
        snprintf(want, sizeof want, "a texture load of 8 bytes at 0x%08X", (unsigned)(u32)(uintptr_t)&staleImage[1 * STALE_W + 4]);
        staleExpect(staleLoadStops(dl, 0, want, "picture task 1 (in STATE 0) stopped at fill state"),
                    "a texture load of stale framebuffer memory stops by name");
        /* A LOADTILE reads only the rows of its rectangle: texels 0 to 3 of rows 0 to 3 are clean, although the
           image between its first and last texel holds the triangle's stale box. Texels 4 to 7 of rows 0 to 2
           reach the box in row 1. */
        run(dl, staleLoadTile(dl, 0, 0, 3));
        staleExpect(port_staleMap() != NULL, "a LOADTILE of clean rows beside stale memory does not stop");
        snprintf(want, sizeof want, "a texture load of 8 bytes at 0x%08X", (unsigned)(u32)(uintptr_t)&staleImage[1 * STALE_W + 4]);
        staleExpect(staleLoadStops(dl, 1, want, "picture task 1 (in STATE 0) stopped at fill state"),
                    "a LOADTILE of stale framebuffer memory stops by name");
    }

    /* Task 5 runs out of list: the scan cannot follow it, so it marks every surface that it knows. */
    p = dl;
    gSPSegment(p++, 0, 0);
    run(dl, p);
    r = staleAt(staleOther, 7, 3);
    staleExpect(staleBoxIs(staleOther, 0, 0, STALE_W, STALE_H) && r && r->task == 5 && r->how &&
                !strcmp(r->how, "list bounds"), "a list that runs out marks every surface, and says why");
    staleExpect(staleAt(staleDepth, 0, 0) != NULL, "the fall-back marks the z-buffer");

    /* Task 6: a store whose blend read the old pixel keeps its mark. The environment fill blends
       at alpha 0x80 in row 0 and keeps only the coverage bit at alpha 255 in row 1; the font rectangle blends
       at every alpha in rows 2 and 3. Every pixel of the image is stale (task 5). */
    u8 *font = (u8 *)RAM_AT(0x7000);
    for (unsigned i = 0; i < 32; i++) font[i] = 0xff;
    p = dl;
    gSPSegment(p++, 0, 0);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, STALE_W, staleImage);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, STALE_W, STALE_H);
    gDPSetOtherMode(p++, 0x082c3f, 0x00504340);
    gDPSetCombine(p++, 0xffffff, 0xfffefb7d);
    gDPSetEnvColor(p++, 0xff, 0x00, 0x00, 0x80);
    gDPFillRectangle(p++, 0, 0, 3, 1);
    gDPSetEnvColor(p++, 0x00, 0xff, 0x00, 0xff);
    gDPFillRectangle(p++, 0, 1, 3, 2);
    gDPSetOtherMode(p++, 0x002c3f, 0x504240);
    gDPSetCombine(p++, 0xffb3ff, 0xff65feff);
    gDPSetPrimColor(p++, 0, 1, 0x00, 0x00, 0xff, 0xff);
    gDPSetTextureImage(p++, G_IM_FMT_I, G_IM_SIZ_16b, 1, font);
    gDPSetTile(p++, G_IM_FMT_I, G_IM_SIZ_16b, 0, 0, 7, 0, G_TX_CLAMP, 0, 0, G_TX_CLAMP, 0, 0);
    gDPLoadBlock(p++, 7, 0, 0, 15, 0);
    gDPSetTile(p++, G_IM_FMT_I, G_IM_SIZ_8b, 1, 0, 3, 0, G_TX_CLAMP, 0, 0, G_TX_CLAMP, 0, 0);
    gDPSetTileSize(p++, 3, 0, 0, 28, 12);
    gSPTextureRectangle(p++, 16, 8, 32, 16, 3, 0, 0, 0x400, 0x400);
    gSPEndDisplayList(p++);
    run(dl, p);
    int carriedFill = 1, clearedFill = 1, carriedFont = 1;
    for (u32 x = 0; x < STALE_W; x++) {
        r = staleAt(staleImage, x, 0);
        if (x < 3) carriedFill &= r && r->task == 5;
        if (x < 3) clearedFill &= staleAt(staleImage, x, 1) == NULL;
        r = staleAt(staleImage, x, 2);
        if (x >= 4) carriedFont &= r && r->task == 5 && staleAt(staleImage, x, 3) != NULL;
    }
    staleExpect(carriedFill, "a fill that blends the old color keeps its mark");
    staleExpect(clearedFill, "a fill at alpha 255, which keeps only the old coverage bit, clears");
    staleExpect(carriedFont, "a font rectangle, whose blend reads the old color, keeps its mark");

    /* Task 7: sprites (picture_sprite.c). Black with alpha TEXEL0 stores without a blend or a depth test, so it
       clears (x 0 and 1 of rows 2 and 3; it reads only the old coverage). TEXEL0 * PRIMITIVE at
       alpha 0x80 blends the old color, so it keeps the mark (x 2 and 3). TEXEL0 * ENVIRONMENT at alpha 255 with
       the depth test reads the stale depth, so it keeps the mark (x 4 to 7 of rows 0 and 1). The texels are
       white and opaque. */
    p = dl;
    gSPSegment(p++, 0, 0);
    gDPSetDepthImage(p++, staleDepth);
    gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, font);
    gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 0, 0, 7, 0, G_TX_CLAMP, 0, 0, G_TX_CLAMP, 0, 0);
    gDPLoadBlock(p++, 7, 0, 0, 15, 0);
    gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, 0, 0, 0, G_TX_CLAMP, 0, 0, G_TX_CLAMP, 0, 0);
    gDPSetTileSize(p++, 0, 0, 0, 12, 12);
    gDPSetOtherMode(p++, 0x002cff, 0x005011c4);
    gDPSetCombine(p++, 0xffffff, 0xfffff3f9);
    gSPTextureRectangle(p++, 0, 8, 8, 16, 0, 0, 0, 0x400, 0x400);
    gDPSetOtherMode(p++, 0x002caf, 0x00504244);
    gDPSetCombine(p++, 0x119623, 0xff2fffff);
    gDPSetPrimColor(p++, 0, 0, 0xff, 0xff, 0xff, 0x80);
    gSPTextureRectangle(p++, 8, 8, 16, 16, 0, 0, 0, 0x400, 0x400);
    gDPSetOtherMode(p++, 0x002caf, 0x00504354);
    gDPSetCombine(p++, 0x129a25, 0xff37ffff);
    gDPSetEnvColor(p++, 0xff, 0xff, 0xff, 0xff);
    gDPSetPrimDepth(p++, 0, 0);
    gSPTextureRectangle(p++, 16, 0, 32, 8, 0, 0, 0, 0x400, 0x400);
    gSPEndDisplayList(p++);
    run(dl, p);
    int clearedSprite = 1, carriedSprite = 1, carriedDepth = 1;
    for (u32 y = 0; y < 2; y++) {
        for (u32 x = 0; x < 2; x++) clearedSprite &= staleAt(staleImage, x, y + 2) == NULL;
        for (u32 x = 2; x < 4; x++) carriedSprite &= (r = staleAt(staleImage, x, y + 2)) && r->task == 5;
        for (u32 x = 4; x < 8; x++) carriedDepth &= (r = staleAt(staleImage, x, y)) && r->task == 5;
    }
    staleExpect(clearedSprite, "a sprite without a blend or a depth test clears");
    staleExpect(carriedSprite, "a sprite that blends the old color keeps its mark");
    staleExpect(carriedDepth, "a sprite whose depth test read stale depth keeps the mark");

    /* The draws took place: with the trap released, the image can be read. */
    port_staleRelease();
    for (u32 y = 0; y < STALE_H; y++)
        for (u32 x = 0; x < STALE_W; x++) {
            int drawn = (y < 2 && x != 3) || y >= 2;
            if ((staleImage[y * STALE_W + x] != 0x5555) != drawn) {
                fprintf(stderr, "pixel (%u, %u) of the image is %04x\n", x, y, staleImage[y * STALE_W + x]);
                staleFailures++;
            }
        }
    if (staleFailures) fprintf(stderr, "%d failures\n", staleFailures);
    return staleFailures != 0;
}

/* A white, opaque 4 x 4 RGBA16 texture in tile 0, for the noise checks' sprites. */
static Gfx *noiseTexture(Gfx *p) {
    u8 *texels = (u8 *)RAM_AT(0x7000);
    for (unsigned i = 0; i < 32; i++) texels[i] = 0xff;
    gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, texels);
    gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 0, 0, 7, 0, G_TX_CLAMP, 0, 0, G_TX_CLAMP, 0, 0);
    gDPLoadBlock(p++, 7, 0, 0, 15, 0);
    gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, 0, 0, 0, G_TX_CLAMP, 0, 0, G_TX_CLAMP, 0, 0);
    gDPSetTileSize(p++, 0, 0, 0, 12, 12);
    return p;
}

/* The noise sprite: TEXEL0 * PRIMITIVE, noise RGB and alpha dither (picture_sprite.c), opaque. x0 and y0 are
   pixels; it covers 4 x 1. */
static Gfx *noiseSprite(Gfx *p, u32 x0, u32 y0) {
    gDPSetOtherMode(p++, 0x002caf, 0x00504244);
    gDPSetCombine(p++, 0x119623, 0xff2fffff);
    gDPSetPrimColor(p++, 0, 0, 0xff, 0xff, 0xff, 0xff);
    gSPTextureRectangle(p++, 4 * x0, 4 * y0, 4 * x0 + 16, 4 * y0 + 4, 0, 0, 0, 0x400, 0x400);
    return p;
}

/* The noise generator's advance is an effect of a stopped task. After a stop whose rest could have
   clocked the generator, the port's word is unknown: later draws go on, and each pixel that one stores
   with the word is stale under a record of its own, so a read of it stops by name. A stop whose rest
   has no noisy draw keeps the word known. Its own process: the word and the map are static. */
static int checkNoiseStale(Gfx *dl) {
    Gfx *p;
    const StaleStop *r;
    setenv("PORT_ORACLE_REPLAY", "test", 1);
    gScreenWidth = STALE_W;
    gScreenHeight = STALE_H;
    gFramebuffers[0] = staleImage;
    gFramebuffers[1] = staleOther;
    gZBuffer = staleDepth;
    gScreenCopy = staleSet;
    for (int i = 0; i < STALE_W * STALE_H; i++) staleImage[i] = staleOther[i] = staleDepth[i] = staleSet[i] = 0x5555;

    /* Task 1 stops at a one-cycle fill rectangle that no fill path draws (pixels 6 and 7 of row 3). Its rest
       has no noisy draw, so the word stays known. */
    p = dl;
    gSPSegment(p++, 0, 0);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, STALE_W, staleImage);
    gDPSetDepthImage(p++, staleDepth);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, STALE_W, STALE_H);
    gDPSetOtherMode(p++, 0, 0);
    gDPFillRectangle(p++, 6, 3, 7, 4);
    gSPEndDisplayList(p++);
    run(dl, p);
    staleExpect(port_staleMap() != NULL && staleAt(staleImage, 6, 3) != NULL, "task 1 stops and arms the trap");
    if (!port_staleMap()) return 1;

    /* Task 2: a noise sprite in row 0, pixels 0 to 3, with the word known: no mark. */
    p = dl;
    gSPSegment(p++, 0, 0);
    p = noiseTexture(p);
    p = noiseSprite(p, 0, 0);
    gSPEndDisplayList(p++);
    run(dl, p);
    int known = 1;
    for (u32 x = 0; x < 4; x++) known &= staleAt(staleImage, x, 0) == NULL;
    staleExpect(known, "a noisy draw with the word known stores clean pixels");

    /* Task 3 stops at the same fill rectangle; its rest draws a noise sprite in row 2 that the port skips. */
    p = dl;
    gSPSegment(p++, 0, 0);
    gDPSetOtherMode(p++, 0, 0);
    gDPFillRectangle(p++, 6, 3, 7, 4);
    p = noiseSprite(p, 0, 2);
    gSPEndDisplayList(p++);
    run(dl, p);
    r = staleAt(staleImage, 0, 2);
    staleExpect(r && r->task == 3 && r->noise == NULL, "the scan marks the noise sprite of the rest as usual");

    /* Task 4: a noise sprite in row 1, pixels 4 to 7. The word is unknown now, so each store is marked. */
    p = dl;
    gSPSegment(p++, 0, 0);
    p = noiseTexture(p);
    p = noiseSprite(p, 4, 1);
    gSPEndDisplayList(p++);
    run(dl, p);
    int marked = 1;
    for (u32 x = 4; x < 8; x++) {
        r = staleAt(staleImage, x, 1);
        marked &= r && r->noise && !strcmp(r->noise, "stopped at") && r->task == 3 &&
                  !strcmp(r->reason, "fill state") && !strcmp(r->what, "framebuffer") && r->image == (u32)(uintptr_t)staleImage;
    }
    staleExpect(marked, "a noisy draw with the word unknown marks each pixel under the record of the stop");
    staleExpect(staleAt(staleImage, 3, 1) == NULL, "the marks stay inside the draw");

    /* Task 5: a sprite without noise (black, alpha TEXEL0) over pixels 0 to 3 of row 0: not marked. Task 6: the
       environment fill blends the old color of pixels 4 and 5 of row 1 at alpha 0x80: the noise mark carries. */
    p = dl;
    gSPSegment(p++, 0, 0);
    p = noiseTexture(p);
    gDPSetOtherMode(p++, 0x002cff, 0x005011c4);
    gDPSetCombine(p++, 0xffffff, 0xfffff3f9);
    gSPTextureRectangle(p++, 0, 0, 16, 4, 0, 0, 0, 0x400, 0x400);
    gDPSetOtherMode(p++, 0x082c3f, 0x00504340);
    gDPSetCombine(p++, 0xffffff, 0xfffefb7d);
    gDPSetEnvColor(p++, 0xff, 0x00, 0x00, 0x80);
    gDPFillRectangle(p++, 4, 1, 6, 2);
    gSPEndDisplayList(p++);
    run(dl, p);
    known = 1;
    for (u32 x = 0; x < 4; x++) known &= staleAt(staleImage, x, 0) == NULL;
    staleExpect(known, "a draw without noise stores clean pixels while the word is unknown");
    r = staleAt(staleImage, 4, 1);
    staleExpect(r && r->noise && r->task == 3 && staleAt(staleImage, 5, 1) == r, "a blend carries the noise mark");

    /* A texture load of clean pixels goes on; a load of the marked pixels stops by name. */
    run(dl, staleLoad(dl, &staleImage[0]));
    staleExpect(port_staleMap() != NULL, "a load of clean pixels does not stop");
    {
        char want[96];
        snprintf(want, sizeof want, "a texture load of 8 bytes at 0x%08X", (unsigned)(u32)(uintptr_t)&staleImage[1 * STALE_W + 4]);
        staleExpect(staleLoadStops(dl, 0, want, "of a pixel drawn with the unknown noise generator word after picture "
                                                "task 3 (fill state)"),
                    "a load of a pixel drawn with the unknown word stops by name");
    }
    /* The draws took place: with the trap released, the image can be read (the memory is not readable while
       its page holds stale bytes). */
    port_staleRelease();
    staleExpect(staleImage[0] != 0x5555 && staleImage[STALE_W + 7] != 0x5555, "tasks 2 and 4 drew");
    if (staleFailures) fprintf(stderr, "%d failures\n", staleFailures);
    return staleFailures != 0;
}

/* The strip sprite of Windy to Barn Boys (000c0f 0f0a4004, TEXEL0 * PRIMITIVE) over the 8 x 4 image, with the
   tile of the load: S 0 to 7 and T 0 to 3, clamped, two words a line. */
static Gfx *unknownSprite(Gfx *p, u32 right) {
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, right, STALE_H);
    gDPSetOtherMode(p++, 0x000c0f, 0x0f0a4004);
    gDPSetCombine(p++, 0x119623, 0xff2fffff);
    gDPSetPrimColor(p++, 0, 0, 0xfb, 0x00, 0x00, 0xff);
    gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 2, 0, 0, 0, G_TX_CLAMP, 0, 0, G_TX_CLAMP, 0, 0);
    gDPSetTileSize(p++, 0, 0, 0, 28, 12);
    gSPTextureRectangle(p++, 0, 0, 4 * STALE_W, 4 * STALE_H, 0, 0, 0, 0x400, 0x400);
    return p;
}

/* The stale rule: a LOADTILE may read up to 4 bytes past the end of its source surface. Those
   TMEM bytes are unknown, and any later sample of them stops by name, in this task or a later
   one. Task 1 loads S 2 to 9 and T 0 to 3 of the other framebuffer, an image 8 wide: the last
   row reads S 8 and 9 of row 3, 4 bytes past the 64 bytes of the surface. The scissor clips
   the pixels 6 and 7 that would read them, and the task draws the rest. Task 2 loads nothing
   and draws the same sprite without that scissor: row 3 of pixels 6 and 7 reads the unknown
   texels, so the task stops by name. Its own process: the map is static. */
static int checkUnknownTexels(Gfx *dl) {
    Gfx *p;
    setenv("PORT_ORACLE_REPLAY", "test", 1);
    gScreenWidth = STALE_W;
    gScreenHeight = STALE_H;
    gFramebuffers[0] = staleImage;
    gFramebuffers[1] = staleOther;
    gZBuffer = staleDepth;
    gScreenCopy = staleSet;
    for (int i = 0; i < STALE_W * STALE_H; i++) {
        staleImage[i] = staleDepth[i] = staleSet[i] = 0x5555;
        staleOther[i] = (u16)(0x0843 * (i + 1) | 1);
    }
    p = dl;
    gSPSegment(p++, 0, 0);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, STALE_W, staleImage);
    gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, STALE_W, staleOther);
    gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 2, 0, 7, 0, G_TX_CLAMP, 0, 0, G_TX_CLAMP, 0, 0);
    gDPLoadTile(p++, 7, 2 * 4, 0, 9 * 4, 3 * 4);
    p = unknownSprite(p, 6);
    gSPEndDisplayList(p++);
    run(dl, p);
    staleExpect(port_staleMap() == NULL, "task 1 draws without a stop: the scissor clips the unknown texels");
    if (port_staleMap()) return 1;
    int drew = 1;
    for (u32 y = 0; y < STALE_H; y++)
        for (u32 x = 0; x < STALE_W; x++) drew &= (staleImage[y * STALE_W + x] != 0x5555) == (x < 6);
    staleExpect(drew, "task 1 draws pixels 0 to 5 of each row");

    p = dl;
    gSPSegment(p++, 0, 0);
    p = unknownSprite(p, STALE_W);
    gSPEndDisplayList(p++);
    run(dl, p);
    const StaleStop *r = staleAt(staleImage, 7, 3);
    staleExpect(port_staleMap() != NULL && r && r->task == 2 && !strcmp(r->reason, "texel loaded from past the surface"),
                "task 2 samples the unknown texels and stops by name");
    port_staleRelease();
    if (staleFailures) fprintf(stderr, "%d failures\n", staleFailures);
    return staleFailures != 0;
}

/* Target 2 (raster.h: the carried memory colour) as two triangles over the 8 x 4 image: identity matrices, a
   viewport of the image, an 8 x 4 CI8 texture in tiles 0 and 1 (the mode reads an RGBA16 lookup table), alpha 0x80. */
static Gfx *carryTrianglesAt(Gfx *p, int both);

static Gfx *carryTriangles(Gfx *p) {
    return carryTrianglesAt(p, 1);
}

static u32 carryModeHigh = 0x18ac3f; /* the othermode high word of carryTrianglesAt */
/* The right scissor of carryTrianglesAt. At STALE_W - 2 it clips each span of the first triangle, which is
   right-major with its major edge at x 8, by more than the pixel at the scissor. The pixel that such a span clocks
   last is not modelled (raster.c), so the triangle ends with the value lost. */
static unsigned carryRight = STALE_W;

/* both: the second triangle too. */
static Gfx *carryTrianglesAt(Gfx *p, int both) {
    u32 *matrix = (u32 *)RAM_AT(0xd000);
    Vp *viewport = (Vp *)RAM_AT(0xd100);
    Vtx *vertex = (Vtx *)RAM_AT(0xd200);
    u8 *texels = (u8 *)RAM_AT(0x7000);
    static const short corner[4][2] = {{-1, 1}, {1, 1}, {1, -1}, {-1, -1}};
    memset(matrix, 0, 64);
    matrix[0] = 0x00010000; /* integer parts, two to a word: 1 on the diagonal */
    matrix[2] = 0x00000001;
    matrix[5] = 0x00010000;
    matrix[7] = 0x00000001;
    *viewport = (Vp){{{STALE_W * 2, STALE_H * 2, G_MAXZ / 2, 0},
                      {STALE_W * 2, STALE_H * 2, G_MAXZ / 2, 0}}};
    for (unsigned i = 0; i < 4; i++) {
        vertex[i] = (Vtx){.v = {.ob = {corner[i][0], corner[i][1], 0}, .tc = {(short)(i == 1 || i == 2 ? 256 : 0),
                                (short)(i >= 2 ? 128 : 0)}, .cn = {0xff, 0xff, 0xff, 0xff}}};
    }
    u16 *palette = (u16 *)RAM_AT(0x7100);
    for (unsigned i = 0; i < 32; i++) texels[i] = (u8)(i * 8);
    for (unsigned i = 0; i < 256; i++) palette[i] = (u16)(i * 0x0101u | 1);
    gSPSegment(p++, 0, 0);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, STALE_W, staleImage);
    gDPSetDepthImage(p++, staleDepth);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, carryRight, STALE_H);
    gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, palette);
    gDPSetTile(p++, 0, 0, 0, 256, 7, 0, 0, 0, 0, 0, 0, 0);
    gDPLoadTLUTCmd(p++, 7, 255);
    gDPLoadTextureBlock(p++, texels, G_IM_FMT_CI, G_IM_SIZ_8b, 8, 4, 0, G_TX_WRAP, G_TX_WRAP, 3, 2, 0, 0);
    gDPSetTile(p++, G_IM_FMT_CI, G_IM_SIZ_8b, 1, 0, 1, 0, G_TX_WRAP, 2, 0, G_TX_WRAP, 3, 0);
    gDPSetTileSize(p++, 1, 0, 0, 28, 12);
    gSPMatrix(p++, matrix, G_MTX_PROJECTION | G_MTX_LOAD | G_MTX_NOPUSH);
    gSPMatrix(p++, matrix, G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
    gSPViewport(p++, viewport);
    gSPClipRatio(p++, FRUSTRATIO_2);
    gSPPerspNormalize(p++, 0xffff);
    gSPClearGeometryMode(p++, 0xffffffff);
    gSPSetGeometryMode(p++, G_SHADE);
    gSPTexture(p++, 0x8000, 0x8000, 0, G_TX_RENDERTILE, G_ON);
    gDPSetOtherMode(p++, carryModeHigh, 0x005041c8);
    gDPSetCombine(p++, 0x12fe25, 0xfffffbfd);
    gDPSetEnvColor(p++, 0xff, 0xff, 0xff, 0x80);
    gSPVertex(p++, vertex, 4, 0);
    if (both) {
        gSP2Triangles(p++, 0, 1, 2, 0, 0, 2, 3, 0);
    } else {
        gSP1Triangle(p++, 0, 1, 2, 0);
    }
    return p;
}

/* The number of pixels of the image whose record is a carried-value record with this text and task. */
static unsigned carryMarks(const char *carry, unsigned task) {
    unsigned n = 0;
    for (u32 y = 0; y < STALE_H; y++) {
        for (u32 x = 0; x < STALE_W; x++) {
            const StaleStop *r = staleAt(staleImage, x, y);
            n += r && r->carry && !strcmp(r->carry, carry) && r->task == task;
        }
    }
    return n;
}

/* raster.h: the carried memory colour of target 2 through the picture tasks. It is unknown at power-on and after a
   stop whose rest could change it: a target 2 draw then marks the store that used it under a record of the cause.
   A value read from a stale pixel carries that pixel's mark. A load of a marked pixel stops by name. Its own
   process: the value and the map are static. */
static int checkCarryStale(Gfx *dl) {
    Gfx *p;
    setenv("PORT_ORACLE_REPLAY", "test", 1);
    gScreenWidth = STALE_W;
    gScreenHeight = STALE_H;
    gFramebuffers[0] = staleImage;
    gFramebuffers[1] = staleOther;
    gZBuffer = staleDepth;
    gScreenCopy = staleSet;
    for (int i = 0; i < STALE_W * STALE_H; i++) staleImage[i] = staleOther[i] = staleDepth[i] = staleSet[i] = 0x5555;

    /* Task 1 stops at a one-cycle fill rectangle without image read (pixels 6 and 7 of row 3): the value stays
       unknown. */
    p = dl;
    gSPSegment(p++, 0, 0);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, STALE_W, staleImage);
    gDPSetDepthImage(p++, staleDepth);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, STALE_W, STALE_H);
    gDPSetOtherMode(p++, 0, 0);
    gDPFillRectangle(p++, 6, 3, 7, 4);
    gSPEndDisplayList(p++);
    run(dl, p);
    staleExpect(port_staleMap() != NULL && staleBoxIs(staleImage, 6, 3, 8, 4), "task 1 stops and arms the trap");
    if (!port_staleMap()) return 1;

    /* Task 2: target 2 with the value unknown since power-on. The first store that uses it is marked under the
       power-on record. The first store of a span after one whose last clocked pixel is not measured (raster.c)
       is marked under a record of task 2: the draw knew the value from the pixels that it clocked. The store
       clocked after pixel 6 or 7 of row 3 used a value read from that stale pixel: it carries the mark of
       task 1. */
    p = carryTriangles(dl);
    gSPEndDisplayList(p++);
    run(dl, p);
    unsigned powerOn = carryMarks("is unknown from", 0);
    staleExpect(powerOn >= 1 && powerOn < 8, "an unknown value marks the first store that uses it, not each store");
    unsigned fromTask1 = 0;
    for (u32 i = 0; i < STALE_W * STALE_H; i++) {
        const StaleStop *r = staleAt(staleImage, i % STALE_W, i / STALE_W);
        fromTask1 += r && r->task == 1 && !r->carry && i != 3 * STALE_W + 6 && i != 3 * STALE_W + 7;
    }
    staleExpect(fromTask1 >= 1, "a value read from a stale pixel carries its mark to the next store");

    /* Task 3 clears the image with a fill-cycle fill, which leaves the value, and stops at the same rectangle. Its
       rest has a one-cycle fill with image read outside the scissor: no pixel is marked, but the value is
       unknown after it. The fill gives full coverage, so the first pixel that task 4 clocks stores. */
    p = dl;
    gSPSegment(p++, 0, 0);
    gDPSetOtherMode(p++, 0x300000, 0);
    gDPSetFillColor(p++, 0x12355679);
    gDPFillRectangle(p++, 0, 0, STALE_W - 1, STALE_H - 1);
    gDPSetOtherMode(p++, 0, 0);
    gDPFillRectangle(p++, 6, 3, 7, 4);
    gDPSetOtherMode(p++, 0, 0x40);
    gDPFillRectangle(p++, 20, 20, 21, 21);
    gSPEndDisplayList(p++);
    run(dl, p);

    /* Task 4: target 2 again. The value is unknown under the stop of task 3. */
    p = carryTriangles(dl);
    gSPEndDisplayList(p++);
    run(dl, p);
    unsigned stopped = carryMarks("stopped at", 3);
    staleExpect(stopped >= 1 && stopped < 8, "after a stop whose rest could change the value, a draw marks its "
                                              "first store under the record of that stop");
    const u16 *marked = NULL;
    for (u32 i = 0; i < STALE_W * STALE_H && !marked; i++) {
        const StaleStop *r = staleAt(staleImage, i % STALE_W, i / STALE_W);
        if (r && r->carry && !strcmp(r->carry, "stopped at") && r->task == 3) marked = &staleImage[i];
    }
    if (marked) {
        char want[96];
        staleLoadSource = marked;
        snprintf(want, sizeof want, "a texture load of 8 bytes at 0x%08X", (unsigned)(u32)(uintptr_t)marked);
        staleExpect(staleLoadStops(dl, 0, want, "of a pixel drawn with the unknown carried memory colour after "
                                                "picture task 3 (fill state)"),
                    "a load of a pixel drawn with the unknown carried value stops by name");
    }

    /* Task 5 clears the image (a fill-cycle fill leaves the value) and draws target 2 again: it ends with the value
       known. Task 6 clears again and draws the first triangle with the right scissor at 6: each of its spans is
       clipped, a span that the port does not model, so the value becomes unknown in the middle of a draw that
       started with it known. The next store that uses it is marked under a record of task 6. */
    for (unsigned task = 5; task <= 6; task++) {
        p = dl;
        gSPSegment(p++, 0, 0);
        gDPSetOtherMode(p++, 0x300000, 0);
        gDPSetFillColor(p++, 0x12355679); /* full coverage: each covered pixel stores */
        gDPFillRectangle(p++, 0, 0, STALE_W - 1, STALE_H - 1);
        carryRight = task == 6 ? STALE_W - 2 : STALE_W;
        p = carryTrianglesAt(p, task == 5);
        gSPEndDisplayList(p++);
        run(dl, p);
    }
    carryRight = STALE_W;
    staleExpect(carryMarks("drew", 6) >= 1, "a value that a span of the draw makes unknown marks the next store under "
                                            "a record of that draw");
    port_staleRelease();
    staleExpect(staleImage[0] != 0x5555 && staleImage[STALE_W * STALE_H - 1] != 0x5555, "the triangles drew");
    if (staleFailures) fprintf(stderr, "%d failures\n", staleFailures);
    return staleFailures != 0;
}

/* raster.h: with no stop yet, the trap is not armed. A one-cycle setter leaves the carried value known; target 2
   triangle with the right scissor at 6 loses it at its clipped first span. That draw arms the trap and marks the
   next store that used the value under a record of the draw. Its own process. */
static int checkCarryArm(Gfx *dl) {
    Gfx *p;
    setenv("PORT_ORACLE_REPLAY", "test", 1);
    gScreenWidth = STALE_W;
    gScreenHeight = STALE_H;
    gFramebuffers[0] = staleImage;
    gFramebuffers[1] = staleOther;
    gZBuffer = staleDepth;
    gScreenCopy = staleSet;
    for (int i = 0; i < STALE_W * STALE_H; i++) staleImage[i] = staleOther[i] = staleDepth[i] = staleSet[i] = 0x5555;
    carryModeHigh = 0x08ac3f;
    p = carryTriangles(dl);
    gSPEndDisplayList(p++);
    run(dl, p);
    staleExpect(port_staleMap() == NULL, "the one-cycle setter draws without arming the trap");
    carryModeHigh = 0x18ac3f;
    carryRight = STALE_W - 2;
    p = carryTrianglesAt(dl, 0);
    gSPEndDisplayList(p++);
    run(dl, p);
    staleExpect(port_staleMap() != NULL && carryMarks("drew", 2) >= 1,
                "a draw that loses a known value arms the trap and marks the next store under a record of the draw");
    if (port_staleMap()) port_staleRelease();
    if (staleFailures) fprintf(stderr, "%d failures\n", staleFailures);
    return staleFailures != 0;
}

/* raster.h: a draw that learns the carried value and then loses it names itself, also when the value was unknown
   at its start. Each task draws one target 2 triangle with the right scissor at 6, so each of its spans is
   clipped and loses the value. At power-on, task 1 draws it. Its first store uses the unknown value of power-on.
   Its pixels give the value, but its last span loses it, so the draw ends with the value lost. Task 2 clears the
   image and draws the same: its first store is marked under a record of task 1, not of power-on. The value that
   its pixels gave is lost again at the end of a span: the next store is marked under a record of task 2. Its own
   process. */
static int checkCarryRelearn(Gfx *dl) {
    Gfx *p;
    setenv("PORT_ORACLE_REPLAY", "test", 1);
    gScreenWidth = STALE_W;
    gScreenHeight = STALE_H;
    gFramebuffers[0] = staleImage;
    gFramebuffers[1] = staleOther;
    gZBuffer = staleDepth;
    gScreenCopy = staleSet;
    for (int i = 0; i < STALE_W * STALE_H; i++) staleImage[i] = staleOther[i] = staleDepth[i] = staleSet[i] = 0x5555;
    for (unsigned task = 1; task <= 2; task++) {
        p = dl;
        gSPSegment(p++, 0, 0);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, STALE_W, staleImage);
        gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, STALE_W, STALE_H);
        gDPSetOtherMode(p++, 0x300000, 0);
        gDPSetFillColor(p++, 0x12355679); /* full coverage: each covered pixel stores */
        gDPFillRectangle(p++, 0, 0, STALE_W - 1, STALE_H - 1);
        carryRight = STALE_W - 2;
        p = carryTrianglesAt(p, 0);
        gSPEndDisplayList(p++);
        run(dl, p);
        if (task == 1)
            staleExpect(port_staleMap() != NULL && carryMarks("is unknown from", 0) >= 1,
                        "the first store of the draw uses the value of power-on");
    }
    staleExpect(carryMarks("drew", 1) >= 1 && carryMarks("is unknown from", 0) == 0,
                "a draw that ends with a value that it learned and lost names itself for the next draw");
    staleExpect(carryMarks("drew", 2) >= 1, "a value that the draw learned and then lost marks the next store under a "
                                            "record of that draw, also when it was unknown at the draw's start");
    if (port_staleMap()) port_staleRelease();
    if (staleFailures) fprintf(stderr, "%d failures\n", staleFailures);
    return staleFailures != 0;
}

/* The RT64 pipe's slots for images that are not screen-sized (live_rdp.c). Slot 0 is the shadow image, and slot
   1 + i the z row of camera i for as long as the row is the camera's. camera_initViews allocates new rows at each
   level load: thirty loads of one camera must not run out of slots, a freed row must map nowhere, and an image
   that is no camera's row must stop by name. */
static int liveFailures;

static void liveExpect(int ok, const char *what, unsigned load) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s (load %u)\n", what, load);
        liveFailures++;
    }
}

/* Like tools/play, supply only the RDP pipe. */
static int livePipe(int fds[2]) {
    char fd[32];
    if (pipe(fds)) return 1;
    snprintf(fd, sizeof fd, "%d%s", fds[1], gbi ? "" : ":rdp");
    return setenv("PORT_LIVE_RDP_FD", fd, 1) || unsetenv("PORT_PICTURE");
}

static int readLiveTask(int fd, unsigned task, u32 words[128], u32 *count, u32 *uploaded) {
    u32 h[6], textures[1024];
    if (read(fd, h, sizeof h) != sizeof h || h[0] != (gbi ? 0x31494247 : 0x31504452) || h[1] != task ||
        h[2] < 2 || h[2] > 128 || h[3] > sizeof textures) return 1;
    if (read(fd, words, h[2] * 4) != (ssize_t)(h[2] * 4) ||
        read(fd, textures, h[3]) != (ssize_t)h[3]) return 1;
    if (gbi && (h[4] != 0x450000 || h[5] != 0x500008 || h[3] < 0x808 || h[2] < 4 ||
                words[h[2] - 2] >> 24 != G_ENDDL)) return 1;
    *count = h[2] - (gbi ? 2 : 0);
    *uploaded = h[3] - (gbi ? 0x808 : 0);
    return 0;
}

/* A walker error must end play even if a software draw already stopped. */
static int liveOpcodeStops(Gfx *dl, int afterFill) {
    pid_t pid = fork();
    if (pid == 0) {
        int fds[2];
        if (livePipe(fds)) _exit(1);
        Gfx *p = dl;
        if (afterFill) {
            gDPFillRectangle(p++, 0, 0, 1, 1);
        }
        p->words.w0 = 0xeb000000;
        p->words.w1 = 0;
        p++;
        gSPEndDisplayList(p++);
        run(dl, p);
        _exit(0);
    }
    int status;
    return pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 2;
}

/* A software stop must not cut the RT64 packet or let later draws change game memory. */
static int checkLiveStop(Gfx *dl) {
    liveExpect(liveOpcodeStops(dl, 0), "unknown opcode exits 2", 0);
    liveExpect(liveOpcodeStops(dl, 1), "unknown opcode after a software stop exits 2", 0);
    int fds[2];
    if (livePipe(fds)) return 1;
    /* Read each task before the next one. Five data images can fill a pipe. */
    u32 packets[5][128], counts[5], uploads[5];
    /* The first fill lacks a fill color. The second is valid. */
    Gfx *p = dl;
    gScreenWidth = gScreenHeight = 4;
    gSPSegment(p++, 0, 0);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 4, gFramebuffers[1]);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, 4, 4);
    gDPSetOtherMode(p++, 0x300000, 0);
    gDPFillRectangle(p++, 0, 0, 1, 1);
    gDPPipeSync(p++);
    gDPSetFillColor(p++, 0x12341234);
    gDPFillRectangle(p++, 0, 2, 3, 3);
    gDPSetTextureFilter(p++, G_TF_BILERP);
    gSPEndDisplayList(p++);
    run(dl, p);
    if (readLiveTask(fds[0], 1, packets[0], &counts[0], &uploads[0])) return 1;
    liveExpect(gFramebuffers[1][0] == 0x5555 && gFramebuffers[1][8] == 0x5555,
               "neither fill writes game memory", 1);

    /* Only the low mode changes. RT64 keeps the filter from after the stop. */
    p = dl;
    gDPSetRenderMode(p++, G_RM_OPA_SURF, G_RM_OPA_SURF2);
    gSPEndDisplayList(p++);
    run(dl, p);
    if (readLiveTask(fds[0], 2, packets[1], &counts[1], &uploads[1])) return 1;

    /* A texture rectangle in fill mode stops software after it sets the first color and image. */
    p = dl;
    gDPSetOtherMode(p++, 0x300000, 0);
    gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 8, gFramebuffers[0]);
    gDPSetFillColor(p++, 0x24682468);
    gSPTextureRectangle(p++, 0, 0, 16, 4, 0, 0, 0, 4096, 1024);
    gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 4, gFramebuffers[1]);
    gDPSetFillColor(p++, 0x12341234);
    gDPFillRectangle(p++, 0, 2, 3, 3);
    gSPEndDisplayList(p++);
    run(dl, p);
    if (readLiveTask(fds[0], 3, packets[2], &counts[2], &uploads[2])) return 1;
    liveExpect(gFramebuffers[1][8] == 0x5555, "the fill after the texture rectangle stays on the GPU", 3);

    /* The tile replaces the first four texels of the block with row 1. A copy reads all five. */
    gFramebuffers[0][4] = 0xabcd;
    gFramebuffers[0][8] = 0x1357;
    p = dl;
    gDPFillRectangle(p++, 0, 2, 3, 3);
    gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, 0, 7, 0, 0, 0, 0, 0, 0, 0);
    gDPLoadBlock(p++, 7, 0, 0, 7, 0);
    gDPLoadTile(p++, 7, 0, 4, 12, 4);
    gDPSetTileSize(p++, 7, 0, 0, 12, 0);
    gDPSetScissor(p++, 0, 0, 0, 4, 1);
    gDPSetOtherMode(p++, 0x202cff, 0);
    gSPTextureRectangle(p++, 0, 0, 16, 4, 7, 0, 0, 4096, 1024);
    gSPEndDisplayList(p++);
    run(dl, p);
    if (readLiveTask(fds[0], 4, packets[3], &counts[3], &uploads[3])) return 1;
    liveExpect(gFramebuffers[1][8] == 0x2468, "software resumes with the fill color at the stop", 4);
    liveExpect(gFramebuffers[1][0] == 0x1357 && gFramebuffers[1][4] == 0xabcd,
               "software loads the tile and block from the image at the stop", 4);

    /* Fill mode rejects the first triangle of a single G_TRI2. RT64 needs both 40-word packets. */
    gScreenWidth = STALE_W;
    gScreenHeight = STALE_H;
    gFramebuffers[0] = staleImage;
    gZBuffer = staleDepth;
    carryModeHigh = 0x38ac3f;
    p = carryTriangles(dl);
    gDPSetOtherMode(p++, 0x300000, 0);
    gDPFillRectangle(p++, 0, 0, 1, 1);
    gSPEndDisplayList(p++);
    staleImage[0] = 0x5555;
    run(dl, p);
    liveExpect(staleImage[0] == 0x5555, "the fill after the triangles stays on the GPU", 5);
    close(fds[1]);
    if (readLiveTask(fds[0], 5, packets[4], &counts[4], &uploads[4])) return 1;
    for (unsigned task = 1; task <= 5; task++) {
        u32 *words = packets[task - 1], n = counts[task - 1], uploaded = uploads[task - 1];
        liveExpect(words[n - 2] >> 24 == G_RDPFULLSYNC, "RT64 receives the full sync", task);
        if (task == 1)
            liveExpect(n == 18 && words[6] >> 24 == G_FILLRECT && words[8] >> 24 == G_RDPPIPESYNC &&
                       words[10] >> 24 == G_SETFILLCOLOR && words[11] == 0x12341234 && words[12] >> 24 == G_FILLRECT &&
                       words[14] == 0xef302000, "RT64 receives both fills and the filter", task);
        if (task == 2)
            liveExpect(n == 4 && words[0] == 0xef302000 && words[1] == 0x0f0a4000,
                       "RT64 keeps the filter when the next task sets the render mode", task);
        if (task == 3)
            liveExpect(n == (gbi ? 16 : 14) && words[4] >> 24 == G_TEXRECT && words[n - 4] >> 24 == G_FILLRECT &&
                       (!gbi || (words[6] >> 24 == G_RDPHALF_1 && words[8] >> 24 == G_RDPHALF_2)),
                       "RT64 receives the texture rectangle once and the later fill", task);
        if (task == 4)
            liveExpect(n == (gbi ? 26 : 24) && !uploaded && words[4] == 0xfd100003 && words[5] == 0x200000 &&
                       words[8] == 0xfd100003 && words[9] == 0x200000,
                       "RT64 uses the later image for both block and tile loads", task);
        if (task == 5 && gbi)
            liveExpect(n >= 8 && n < 80 && words[n - 8] >> 24 == G_TRI2 && words[n - 4] >> 24 == G_FILLRECT,
                       "GBI receives TRI2 and the fill without raw triangles", task);
        if (task == 5 && !gbi)
            liveExpect(n == 122 && words[n - 86] >> 24 == 0xce && words[n - 46] >> 24 == 0xce &&
                       words[n - 4] >> 24 == G_FILLRECT, "RT64 receives both triangles and the later fill", task);
    }
    close(fds[0]);
    return liveFailures != 0;
}

/* Both copies must reach RAM and RT64 must get the draws and a regular VI packet, without any comparison frames. */
static int checkLivePlay(Gfx *dl) {
    int fds[2];
    if (livePipe(fds)) return 1;
    cameraRows[0] = (u16 *)RAM_AT(0xc000);
    if (checkCopy(dl) || checkScreenCopy(dl, 1)) return 1;
    port_liveVI(3, (u32)(uintptr_t)gFramebuffers[1], 0);
    close(fds[1]);
    for (unsigned task = 1; task <= 2; task++) {
        u32 words[128], n, uploaded;
        if (readLiveTask(fds[0], task, words, &n, &uploaded)) return 1;
        liveExpect(n >= 6 && words[n - 6] >> 24 == G_TEXRECT && words[n - 2] >> 24 == G_RDPFULLSYNC,
                   "RT64 receives the copy and full sync", task);
        if (task == 2) {
            unsigned images = 0;
            for (unsigned i = 0; i + 1 < n; i += 2) images += words[i] >> 24 == G_SETTIMG;
            liveExpect(images == 1 && !uploaded, "LOADTILE uses the GPU surface exactly once", task);
        }
    }
    u32 vi[6], want[] = {0x31304956, 3, 0x200000, 4, 4, 0};
    liveExpect(read(fds[0], vi, sizeof vi) == sizeof vi && !memcmp(vi, want, sizeof vi) &&
               read(fds[0], vi, sizeof vi) == 0, "RT64 receives one display packet", 3);
    close(fds[0]);
    return liveFailures != 0;
}

/* screen_drawTintEffect redraws its view from the framebuffer it draws into (Windy to Barn Boys task 48,155): after
   strips of 256 columns, a column of the rest, 36 texels from S 258 of the 292-wide image, 54 rows at a time. The
   column runs 2 texels past the width into the next row, and its last load (T 162 to 215) ends 4 bytes past the
   framebuffer. Software loads both by the rule of port_textureLoad, and RT64 play must take them from the GPU
   surface by the same rule, not end play. A load 32 texels past the width passes too. A load past the width that
   software would not load still ends play by name: one that starts at the width, runs 33 texels past it, ends more
   than 4 bytes past the surface, passes the 4 KiB of texture memory, has rows of another length than the tile's
   line, or starts on an odd byte of the framebuffer. */
enum { TINT_W = 292, TINT_H = 216 };

static Gfx *tintLoad(Gfx *p, u32 offset, u32 line, u32 left, u32 top, u32 right, u32 bottom) {
    gSPSegment(p++, 0, 0);
    gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, TINT_W, (u8 *)gFramebuffers[0] + offset);
    gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, line, 0, 7, 0, G_TX_CLAMP, 0, 0, G_TX_CLAMP, 0, 0);
    gDPLoadTile(p++, 7, left << 2, top << 2, right << 2, bottom << 2);
    return p;
}

static void tintImages(void) {
    gScreenWidth = TINT_W;
    gScreenHeight = TINT_H;
    gFramebuffers[0] = (u16 *)RAM_AT(0x200000);
    gFramebuffers[1] = (u16 *)RAM_AT(0x220000);
    for (u32 i = 0; i < TINT_W * TINT_H + 8; i++) {
        gFramebuffers[0][i] = (u16)(0x0843 * (i + 1) | 1);
        gFramebuffers[1][i] = 0x5555;
    }
}

/* One load in RT64 play, in its own process: reason NULL expects exit 0 without a live RT64 message, else exit 2
   with that name. */
static int tintLoadEnds(Gfx *dl, u32 offset, u32 line, u32 left, u32 top, u32 right, u32 bottom,
                        const char *reason) {
    int out[2];
    char text[4096];
    unsigned used = 0;
    ssize_t n;
    int status = 0;
    if (pipe(out)) return 0;
    fflush(stderr);
    pid_t pid = fork();
    if (pid == 0) {
        int fds[2];
        test_noCoreFile();
        dup2(out[1], 2);
        close(out[0]);
        if (livePipe(fds)) _exit(1);
        tintImages();
        Gfx *p = tintLoad(dl, offset, line, left, top, right, bottom);
        gSPEndDisplayList(p++);
        run(dl, p);
        _exit(0);
    }
    close(out[1]);
    while (used + 1 < sizeof text && (n = read(out[0], text + used, sizeof text - 1 - used)) > 0) used += (unsigned)n;
    text[used] = 0;
    close(out[0]);
    if (pid <= 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status)) return 0;
    if (!reason) return WEXITSTATUS(status) == 0 && !strstr(text, "live RT64");
    char want[96];
    snprintf(want, sizeof want, "live RT64 task 1: %s at ", reason);
    return WEXITSTATUS(status) == 2 && strstr(text, want) != NULL;
}

static int checkLiveTint(Gfx *dl) {
    liveExpect(tintLoadEnds(dl, 0, 16, 260, 0, TINT_W + 31, 0, NULL), "a load 32 texels past plays on", 0);
    liveExpect(tintLoadEnds(dl, 0, 1, TINT_W, 0, TINT_W + 3, 0, "load tile extent"),
               "a load from the width ends play", 0);
    liveExpect(tintLoadEnds(dl, 0, 16, 261, 0, TINT_W + 32, 0, "load tile extent"),
               "a load 33 texels past ends play", 0);
    liveExpect(tintLoadEnds(dl, 0, 9, 260, 162, 295, 215, "load tile GPU surface"),
               "a load 8 bytes past the surface ends play", 0);
    liveExpect(tintLoadEnds(dl, 0, 9, 258, 0, 293, 56, "load tile bounds"),
               "a column of 57 rows past 4 KiB of texture memory ends play", 0);
    liveExpect(tintLoadEnds(dl, 0, 10, 258, 0, 293, 53, "load tile layout"),
               "a column whose rows are not one tile line ends play", 0);
    liveExpect(tintLoadEnds(dl, 1, 9, 258, 0, 293, 53, "surface texture address"),
               "a column from an odd byte of the framebuffer ends play", 0);
    int fds[2];
    if (livePipe(fds)) return 1;
    tintImages();
    /* The game's words: TEXEL0 * PRIMITIVE, point sampled, the scissor of the view (x 2 to 290). */
    Gfx *p = dl;
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, TINT_W, gFramebuffers[1]);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 2, 0, 290, TINT_H);
    gDPSetCombineMode(p++, G_CC_MODULATEIA_PRIM, G_CC_MODULATEIA_PRIM);
    gDPSetPrimColor(p++, 1, 0, 0xfb, 0x00, 0x00, 0xff);
    gDPSetOtherMode(p++, 0xc0f, 0x0f0a4004);
    /* The first strip's load fills texture memory first, as in the game: the clamped column reads texel 36. */
    p = tintLoad(p, 0, 64, 2, 0, 257, 7);
    for (u32 top = 0; top < TINT_H; top += 162) {
        p = tintLoad(p, 0, 9, 258, top, 293, top + 53);
        gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 9, 0, 0, 0, G_TX_CLAMP, 0, 0, G_TX_CLAMP, 0, 0);
        gDPSetTileSize(p++, 0, 0, 0, 36 << 2, 54 << 2);
        gSPTextureRectangle(p++, 258 << 2, top << 2, 294 << 2, (top + 54) << 2, 0, 0, 0, 1 << 10, 1 << 10);
    }
    gSPEndDisplayList(p++);
    run(dl, p);
    close(fds[1]);
    u16 *drawn = gFramebuffers[1];
    liveExpect(drawn[258] != 0x5555 && drawn[289] != 0x5555 && drawn[215 * TINT_W + 258] != 0x5555 &&
               drawn[215 * TINT_W + 289] != 0x5555, "software draws both column loads inside the scissor", 1);
    liveExpect(drawn[290] == 0x5555 && drawn[215 * TINT_W + 291] == 0x5555 && drawn[257] == 0x5555,
               "the scissor clips the column", 1);
    u32 words[128], n, uploaded;
    if (readLiveTask(fds[0], 1, words, &n, &uploaded)) return 1;
    unsigned images = 0, loads = 0;
    for (unsigned i = 0; i + 1 < n; i += 2) {
        if (words[i] >> 24 == G_SETTIMG)
            images += words[i] == 0xfd100123 && words[i + 1] == 0x100000 && words[i + 2] >> 24 == G_LOADTILE;
        loads += words[i] == 0xf4408000 && words[i + 1] == 0x074940d4;
        loads += words[i] == 0xf4408288 && words[i + 1] == 0x0749435c;
    }
    liveExpect(images == 3 && loads == 2 && !uploaded,
               "RT64 loads both columns from the framebuffer's GPU slot with the game's words", 1);
    close(fds[0]);
    if (liveFailures) fprintf(stderr, "%d failures\n", liveFailures);
    return liveFailures != 0;
}

static int checkLiveSlots(void) {
    enum { EXTRA = 0x400000, ROW_BYTES = 296 * 2 };
    const u32 shadow = PORT_RAM_BASE + 0x100000;
    int pipefd[2];
    char out[4096];
    unsigned used = 0;
    ssize_t n;
    int status = 0;
    gScreenWidth = 292;
    gScreenHeight = 216;
    port_liveTarget(shadow, 64 * 64, 1);
    liveExpect(port_liveSurface(shadow + 64, 64) == EXTRA + 64, "shadow image in slot 0", 0);
    for (unsigned load = 0; load < 30; load++) {
        u32 row = PORT_RAM_BASE + 0x140000 + load * 0x400;
        cameraRows[0] = (u16 *)port_hostPtr(row);
        liveExpect(!port_liveSurface(row, 1), "a new row maps before it is a colour image", load);
        port_liveTarget(row, ROW_BYTES, 0);
        liveExpect(port_liveSurface(row, ROW_BYTES) == EXTRA + 0x10000, "camera 0's row in slot 1", load);
        liveExpect(!load || !port_liveSurface(row - 0x400, 1), "the freed row still maps", load);
    }
    for (unsigned c = 0; c < 4; c++) {
        cameraRows[c] = (u16 *)RAM_AT(0x150000 + c * 0x400);
        port_liveTarget((u32)(uintptr_t)cameraRows[c], ROW_BYTES, 0);
    }
    for (unsigned c = 0; c < 4; c++)
        liveExpect(port_liveSurface((u32)(uintptr_t)cameraRows[c] + 2, 2) == EXTRA + (c + 1) * 0x10000 + 2,
                   "four cameras", c);
    u32 second = (u32)(uintptr_t)cameraRows[1];
    cameraRows[1] = cameraRows[2] = cameraRows[3] = NULL;
    liveExpect(!port_liveSurface(second, 1), "a row of a camera that the layout no longer has still maps", 0);
    liveExpect(port_liveSurface(shadow, 1) == EXTRA, "shadow image after the rows changed", 0);
    if (pipe(pipefd) != 0) return 1;
    fflush(stderr);
    pid_t pid = fork();
    if (pid == 0) {
        test_noCoreFile();
        dup2(pipefd[1], 2);
        close(pipefd[0]);
        port_liveTarget(second, ROW_BYTES, 0);
        _exit(0);
    }
    close(pipefd[1]);
    while (used + 1 < sizeof out && (n = read(pipefd[0], out + used, sizeof out - 1 - used)) > 0) used += (unsigned)n;
    out[used] = 0;
    close(pipefd[0]);
    waitpid(pid, &status, 0);
    liveExpect(!(WIFEXITED(status) && WEXITSTATUS(status) == 0) &&
               strstr(out, "is not the shadow image or the z row of one of the 1 cameras"),
               "an image that is no camera's row stops by name", 0);
    if (liveFailures) fprintf(stderr, "%d failures\n", liveFailures);
    return liveFailures != 0;
}

int main(int argc, char **argv) {
    Gfx *dl = (Gfx *)RAM_AT(0x1000), *p = dl;
    int i;
    int enabled = argc == 2 && argv[1][0] == 'e';
    expectedAtSp = enabled ? 0x2468 : 0x5555;
    host_mapFixed(PORT_RAM_BASE, PORT_RAM_SIZE, 3, "test picture RAM");
    gFramebuffers[0] = color;
    gFramebuffers[1] = (u16 *)RAM_AT(0x4000);
    gZBuffer = depth;
    for (i = -1; i <= 35; i++) {
        color[i] = depth[i] = gFramebuffers[1][i] = 0x5555;
    }
    if (argc == 2 && argv[1][0] == 'l') return checkLiveSlots();
    if (argc == 2 && !strcmp(argv[1], "gbi-stop")) {
        gbi = 1;
        return checkLiveStop(dl);
    }
    if (argc == 2 && argv[1][0] == 'g') return checkLivePlay(dl);
    if (argc == 2 && !strcmp(argv[1], "stop")) return checkLiveStop(dl);
    if (argc == 2 && !strcmp(argv[1], "tint")) return checkLiveTint(dl);
    if (argc == 2 && argv[1][0] == 'z') return checkSpriteEdges(dl);
    if (argc == 2 && argv[1][0] == 'd') return checkSpriteDepthDelta(dl);
    if (argc == 2 && argv[1][0] == 's') return checkParticle(dl);
    if (argc == 2 && argv[1][0] == 'r') return checkRetainedFill(dl) || checkTexture(dl,1);
    if (argc == 2 && argv[1][0] == 'h') return checkHud(dl);
    if (argc == 2 && argv[1][0] == 'c') return checkCopy(dl);
    if (argc == 2 && argv[1][0] == 'f') return checkScreenCopy(dl, 0);
    if (argc == 2 && argv[1][0] == 't') return checkTexture(dl,0);
    if (argc == 2 && argv[1][0] == 'o') return checkEnvironment(dl, 0) || checkEnvironmentFade(dl);
    if (argc == 2 && argv[1][0] == 'p') return checkEnvironment(dl, 1) || checkPrimitiveFade(dl);
    if (argc == 2 && argv[1][0] == 'w') return checkImageWidth(dl);
    if (argc == 2 && argv[1][0] == 'b') return checkBounds(dl);
    if (argc == 2 && argv[1][0] == 'x') return checkStale(dl);
    if (argc == 2 && argv[1][0] == 'n') return checkNoiseStale(dl);
    if (argc == 2 && argv[1][0] == 'u') return checkUnknownTexels(dl);
    if (argc == 2 && argv[1][0] == 'k') return checkCarryStale(dl);
    if (argc == 2 && argv[1][0] == 'K') return checkCarryArm(dl);
    if (argc == 2 && argv[1][0] == 'L') return checkCarryRelearn(dl);
    gSPSegment(p++, 0, 0);
    gSPDisplayList(p++, gFrameSetupDL);
    gDPSetDepthImage(p++, depth);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 7, color);
    /* Lighting, matrices, vertex updates and texture descriptors do not
       participate in a fill. Leave their payload addresses unread, just as for
       a disabled draw path. */
    gSPNumLights(p++, 1);
    gSPPerspNormalize(p++, 0x200);
    gSPClipRatio(p++, FRUSTRATIO_3);
    gMoveWd(p++, 0x10, 0, 0);
    gSPMatrix(p++, (Mtx *)RAM_AT(0x6000), G_MTX_LOAD);
    gSPLookAtX(p++, (LookAt *)RAM_AT(0x6100));
    gSPModifyVertex(p++, 0, G_MWO_POINT_ST, 0x24001000);
    gDPSetBlendColor(p++, 0, 0, 0, 1);
    gDPSetPrimColor(p++, 0, 0, 1, 2, 3, 4);
    gDPSetEnvColor(p++, 2, 3, 4, 5);
    gSPTexture(p++, 0xffff, 0xffff, 0, 0, 0);
    gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 4, NULL);
    gDPSetTileSize(p++, 0, 0, 0, 12, 12);
    gDPSetOtherMode(p++, 0x300000, 0);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 2, 1, 5, 4);
    gDPSetFillColor(p++, 0x13572468u);
    gDPFillRectangle(p++, 1, 0, 4, 2);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 7, (u32)depth - PORT_RAM_BASE);
    gDPSetFillColor(p++, 0xaaaabbbbu);
    gDPFillRectangle(p++, 3, 3, 6, 3);
    gDPSetFillColor(p++, 0);
    gDPFillRectangle(p++, 5, 3, 6, 3); /* Starts exactly on the right scissor edge. */
    gDPFillRectangle(p++, 3, 4, 4, 4); /* Starts on the bottom edge. */
    gSPEndDisplayList(p++);
    run(dl, p);
    for (i = -1; i <= 28; i++) {
        u16 wantColor = 0x5555, wantDepth = 0x5555;
        if (enabled) {
            switch (i) {
            case 9: case 11: case 17: wantColor = 0x2468; break;
            case 10: case 16: case 18: wantColor = 0x1357; break;
            }
            if (i == 24 || i == 26) wantDepth = 0xaaaa;
            if (i == 25) wantDepth = 0xbbbb;
        }
        if (color[i] != wantColor || depth[i] != wantDepth || gFramebuffers[1][i] != 0x5555) {
            fprintf(stderr, "pixel %d: color %04x expected %04x, depth %04x expected %04x\n",
                    i, color[i], wantColor, depth[i], wantDepth);
            return 1;
        }
    }
    return eventError || events != 2 || port_rspPending();
}
