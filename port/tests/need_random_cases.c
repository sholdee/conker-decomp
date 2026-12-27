/* Random picture tasks for port/src/picture/need_only.h.

   test_play_need random SEED STEPS   makes random tasks and random changes of the memory between them, and prints one
   line of hashes for each step. The CTest entry runs it with CONKER_FULL_PICTURE=1 and with the default, and compares
   the two outputs. The depth, the coverage, the noise word and the CPU's rows must be equal after each task, and both
   framebuffers each time that something reads their color: a full picture, or a screen effect of the CPU.
   test_play_need random SEED STEPS FAULT   the same, but the first redraw from step FAULT on with more than FAULT % 8
   draws into a framebuffer stops after so many. The second redraw gives the colors, and play then draws each picture in
   full. The outputs must be equal here too.
   test_play_need boxes SEED STEPS   the same tasks. Each task without color is also drawn again with three random
   boxes, and each time without a box. The two must leave the same (guardClip in need_only.h).

   Each part of a task uses the registers, the matrices and the texture memory that an earlier part or an earlier task
   left, if it does not set its own. The CPU changes the vertices, the textures, the matrices and the lists after each
   task. So a task that is drawn again from memory that its copy does not keep gives another picture. */
#include <ultra64.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "conker/actor.h"
#include "conker/boot.h"
#include "conker/camera.h"
#include "conker/colourfb.h"
#include "conker/cutscene.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/gfx.h"
#include "conker/heap.h"
#include "conker/level.h"
#include "conker/view.h"
#include "port/host.h"
#include "port/memory.h"
#include "../src/picture/raster.h"

extern u16 *gScreenCopy;
extern u8 gShadowTexBuffer[0x1040], gFont0Bitmaps[95][0xe0];
extern s32 gShadowTex;
extern void *gSkyData;
extern Mtx gIdentityMtx, gViewOrthoMtxs[4];
extern s8 gLoadedAltUcodeOffset;
extern u64 gAltUcodeText[], *gAltUcodeData;
extern int port_needFault, port_needFaultAfter; /* need_only.h */
extern int port_needBoxes, port_needClipped;
extern unsigned port_needWhole[16];
/* test_play_need.c. Returns whether RT64 got pixels from the CPU before the task. */
int sendRandomTask(Gfx *list, unsigned bytes);

enum { W = 292, H = 216, TEXTURES = 6, TEXTURE_BYTES = 4096, VERTICES = 192, LIST = 4096 };

/* The first steps are fixed tasks (fixedTasks): lists that the random part makes seldom. No game task is known that has
   one. */

/* Modes of the game (tests/raster_corpus.tsv): the packet, the othermode words and the combiner words. The last rows
   use the carried memory color (raster.h): one that leaves it, and three that read it. */
static const struct { u8 packet; u32 high, low, combineHigh, combineLow; } modes[] = {
    {0xcd, 0x082c3f, 0x00552078, 0x457e8a, 0x55fdf8fc},
    {0xcd, 0x082c3f, 0x00552230, 0x457e8a, 0x55fdf8fc}, {0xcd, 0x08ac3f, 0x00504a50, 0x457e8a, 0x55fdf8fc},
    {0xcf, 0x082c0f, 0x00504b50, 0x123224, 0xff67ffff}, {0xcf, 0x082c0f, 0x0f0a4004, 0xffffff, 0xfffcf279},
    {0xcf, 0x082c3f, 0x005049d8, 0x121824, 0x5531feff}, {0xcf, 0x082c3f, 0x00504a50, 0x121824, 0xff33ffff},
    {0xcf, 0x082c3f, 0x00504dd8, 0x121824, 0x5531feff}, {0xcf, 0x082c3f, 0x00552078, 0x121824, 0xff33ffff},
    {0xcf, 0x082caf, 0x00504350, 0x129a25, 0xff37ffff}, {0xcf, 0x082caf, 0x005049d8, 0xff99ff, 0xff31feff},
    {0xcf, 0x082caf, 0x00504b50, 0x121824, 0xff33ffff}, {0xcf, 0x08ac3f, 0x005049d8, 0x121824, 0x5531feff},
    {0xcf, 0x08ac3f, 0x00504e50, 0x121824, 0x5531feff}, {0xcf, 0x08ac3f, 0x00552078, 0x121824, 0x5531feff},
    {0xcf, 0x08ac3f, 0x00552e10, 0x121824, 0x5531feff}, {0xcf, 0x08ac3f, 0x0f0a3238, 0x127e24, 0x55fdf2f9},
    {0xcf, 0x08ac3f, 0x00552230, 0x121824, 0xff33ffff}, {0xcf, 0x082c3f, 0x00552078, 0x121824, 0x5531feff},
    {0xcf, 0x08ac3f, 0x005041c8, 0x12fe25, 0xfffffbfd}, {0xcf, 0x18ac3f, 0x005041c8, 0x12fe25, 0xfffffbfd},
    {0xcf, 0x182c3f, 0x005041c8, 0x12fe25, 0xfffffbfd}, {0xcf, 0x182caf, 0x005049f8, 0x12fec3, 0xf5fff238},
};
enum { MODES = sizeof(modes) / sizeof(modes[0]), CARRY_MODES = 4 };

/* Pairs of the texture rectangles and the fill rectangles (picture_sprite.c). */
static const struct { u32 high, low, combineHigh, combineLow; } sprites[] = {
    {0x002caf, 0x00504350, 0xff9bff, 0xff34fe7f}, {0x002caf, 0x00504240, 0xffffff, 0xfffcf279},
    {0x002caf, 0x00504240, 0x129a25, 0xff37ffff}, {0x002caf, 0x005049dc, 0xff9bff, 0xff36ff7f},
    {0x002caf, 0x0055207c, 0xffffff, 0xfffcfa7d}, {0x002c4f, 0x005041c8, 0x129a25, 0xff37ffff},
    {0x002caf, 0x00504840, 0xff9bff, 0xff377fbf}, {0x002c3f, 0x00504244, 0x129a25, 0xff37ffff},
    {0x002c3f, 0x00504244, 0xffffff, 0xfffcf279}, {0x002c3f, 0x0f0a4004, 0xffffff, 0xfffcf279},
};
enum { SPRITES = sizeof(sprites) / sizeof(sprites[0]) };
static const struct { u32 high, low, combineHigh, combineLow; } fills[] = {
    {0x002c0f, 0x0f0a4004, 0x357e6a, 0xffffffff}, {0x002c0f, 0x00504344, 0xffffff, 0xfffdf6fb},
    {0x002c3f, 0x0f0a4004, 0xffffff, 0xfffdf6fb},
};

/* The place and the depths of the triangles of rowTriangles: dx, z, and what the second and the third one add to z. A
   search over random numbers found these: with each of them, the third triangle needs the coverage of the second one. */
typedef struct { s16 dx, z, more[2][3]; } RowCase;
static const RowCase rowCases[] = {
    {3, -40, {{4, 1, 0}, {1, -4, -3}}}, {5, -21, {{2, 3, -1}, {-1, -4, 3}}}, {5, -49, {{0, -2, 1}, {1, -3, -3}}},
    {4, 13, {{2, -2, -1}, {1, -3, -3}}}, {4, 6, {{1, -4, 4}, {1, -4, -3}}}, {5, -6, {{1, 2, -2}, {1, 0, -3}}},
    {4, 31, {{2, 2, 3}, {1, 2, -3}}}, {6, -29, {{4, 1, 0}, {1, -4, -3}}}, {4, -26, {{3, 1, 1}, {1, -3, -3}}},
    {5, 21, {{2, 0, -4}, {1, -3, -3}}},
};
enum { ROW_CASES = sizeof(rowCases) / sizeof(rowCases[0]) };

static uint64_t state;
static u32 next(void) { /* splitmix64 */
    uint64_t z = state += 0x9e3779b97f4a7c15u;
    z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9u;
    z = (z ^ z >> 27) * 0x94d049bb133111ebu;
    return (u32)(z >> 32);
}
static unsigned below(unsigned n) {
    return next() % n;
}
static int once(unsigned n) { /* one time in n */
    return !below(n);
}

static u32 word(const void *p) {
    return (u32)(uintptr_t)p;
}

static uint64_t hash(uint64_t h, const void *at, unsigned bytes) {
    const u8 *p = at;
    for (unsigned i = 0; i < bytes; i++) h = (h ^ p[i]) * 0x100000001b3u;
    return h;
}

static u8 *textures[TEXTURES];
static Vtx *vertices;
static Mtx *matrices;
static Vp *viewport;
enum { PART = 256 }; /* commands of a nested list: 32 loads of a palette need 4 each */
static Gfx *lists[2], *parts[8];
static u16 *oldRow, *newRow; /* the row of the CPU, and another one */
static unsigned slot, partCount;
static int loaded; /* the vertices of this microcode in this task */
static int image;  /* the last image of a list has room for the load of inherited() */

/* The CPU's changes between two tasks: a part of the vertices, the textures, the matrices, and the old lists. */
static void change(void) {
    for (unsigned i = 0; i < VERTICES; i++) {
        if (!once(3)) continue;
        Vtx *v = &vertices[i];
        const Vtx *near = &vertices[i / 3 * 3];
        int size = once(4) ? 3 : 90;
        v->v.ob[0] = (s16)(i % 3 ? near->v.ob[0] + (int)below((unsigned)size) - size / 2 : (int)below(W + 40) - 20);
        v->v.ob[1] = (s16)(i % 3 ? near->v.ob[1] + (int)below((unsigned)size) - size / 2 : (int)below(H + 40) - 20);
        v->v.ob[2] = (s16)(below(180) - 90);
        v->v.tc[0] = (s16)(below(64) << 6);
        v->v.tc[1] = (s16)(below(64) << 6);
        for (int k = 0; k < 4; k++) v->v.cn[k] = (u8)next();
    }
    for (unsigned i = 0; i < TEXTURES; i++)
        for (unsigned k = 0; once(2) && k < 64; k++) textures[i][below(TEXTURE_BYTES)] = (u8)next();
    for (unsigned k = 0; k < 8; k++) gFont0Bitmaps[0][below(0xe0)] = (u8)next(); /* a texture outside the RAM */
    /* Two projections in the RAM and one outside it. */
    for (int i = 0; i < 3; i++) {
        float move = (float)below(20) - 10;
        func_151EF954(i < 2 ? &matrices[i] : &gViewOrthoMtxs[0], move, W + move, H, 0, -100, 100, 1);
    }
    for (unsigned i = 0; i < 8; i++) memset(parts[i], (int)below(256), PART * sizeof(Gfx));
    ((u32 *)gSkyData)[below(128)] = next();
    memset((u8 *)port_hostPtr((u32)gShadowTex) + below(2048), (int)below(256), 2048);
    memset(lists[0], (int)below(256), LIST * sizeof(Gfx));
}

static Gfx *box(Gfx *p, u32 high, u32 low, int whole) {
    unsigned x = below(W - 8), y = below(H - 8), w = 1 + below(whole ? W - 1 - x : 40), h = 1 + below(whole ? H - 1 - y : 40);
    if (x + w > W - 1) w = W - 1 - x;
    if (y + h > H - 1) h = H - 1 - y;
    gDPSetOtherMode(p++, high, low);
    gDPFillRectangle(p++, x, y, x + w, y + h);
    return p;
}

/* A texture for tiles 0 to 6, with a palette for the modes that read one. */
static int palette; /* the last one had a palette */
static Gfx *textureFrom(Gfx *p, int withPalette, const void *from, unsigned texels) {
    palette = withPalette;
    if (palette) {
        gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, word(textures[below(TEXTURES)]));
        gDPTileSync(p++);
        gDPSetTile(p++, 0, 0, 0, 256, G_TX_LOADTILE, 0, 0, 0, 0, 0, 0, 0);
        gDPLoadSync(p++);
        gDPLoadTLUTCmd(p++, G_TX_LOADTILE, 255);
        gDPPipeSync(p++);
    }
    gDPSetTextureImage(p++, palette ? G_IM_FMT_CI : G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, word(from));
    image = 1;
    gDPSetTile(p++, palette ? G_IM_FMT_CI : G_IM_FMT_RGBA, G_IM_SIZ_16b, 0, 0, G_TX_LOADTILE, 0, 0, 0, 0, 0, 0, 0);
    gDPLoadSync(p++);
    gDPLoadBlock(p++, G_TX_LOADTILE, 0, 0, texels / 2 - 1, palette ? 512 : 256);
    gDPPipeSync(p++);
    for (int i = 0; i < 7; i++) {
        gDPSetTile(p++, palette ? G_IM_FMT_CI : G_IM_FMT_RGBA, palette ? G_IM_SIZ_8b : G_IM_SIZ_16b, palette ? 4 : 8, 0, i, 0,
                   G_TX_WRAP, 5, G_TX_NOLOD, G_TX_WRAP, 5, G_TX_NOLOD);
        gDPSetTileSize(p++, i, 0, 0, 31 << 2, 31 << 2);
    }
    return p;
}

static Gfx *texture(Gfx *p, int withPalette) {
    if (once(5)) return textureFrom(p, withPalette, gFont0Bitmaps[0], 112);
    return textureFrom(p, withPalette, textures[below(TEXTURES)], withPalette ? 1024 : 2048);
}

/* The shadow image as texels. A task draws into it too. */
static Gfx *shadow(Gfx *p) {
    return textureFrom(p, 0, port_hostPtr((u32)gShadowTex), 2048);
}

static Gfx *colors(Gfx *p) {
    if (once(2)) gDPSetPrimColor(p++, 0, below(256), below(256), below(256), below(256), below(256));
    if (once(2)) gDPSetEnvColor(p++, below(256), below(256), below(256), below(256));
    if (once(2)) gDPSetFogColor(p++, below(256), below(256), below(256), below(256));
    if (once(2)) gDPSetBlendColor(p++, below(256), below(256), below(256), below(256));
    if (once(2)) gDPSetPrimDepth(p++, below(0x7fff), 0);
    return p;
}

/* What each task and each microcode starts with. */
static Gfx *view(Gfx *p) {
    gSPViewport(p++, word(viewport));
    gSPPerspNormalize(p++, 0xffff);
    gSPMatrix(p++, word(&matrices[0]), G_MTX_PROJECTION | G_MTX_LOAD | G_MTX_NOPUSH);
    gSPMatrix(p++, word(&gIdentityMtx), G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
    loaded = 0;
    return p;
}

static Gfx *triangles(Gfx *p, int carry) {
    unsigned mode = carry ? MODES - 1 - below(CARRY_MODES) : below(MODES - CARRY_MODES);
    u8 packet = modes[mode].packet;
    /* Else the texels of an earlier part or task, if the mode reads the same kind. */
    if (once(3) || palette != (int)(modes[mode].high >> 15 & 1)) p = texture(p, modes[mode].high >> 15 & 1);
    gDPPipeSync(p++);
    gDPSetOtherMode(p++, modes[mode].high, modes[mode].low);
    if (once(4)) { /* the same words in parts */
        gSPSetOtherMode(p++, G_SETOTHERMODE_L, 0, 32, modes[mode].low);
        gSPSetOtherMode(p++, G_SETOTHERMODE_H, 4, 20, modes[mode].high & 0xfffff0);
    }
    gDPSetCombine(p++, modes[mode].combineHigh, modes[mode].combineLow);
    gSPClearGeometryMode(p++, 0xffffffff);
    gSPSetGeometryMode(p++, (packet & 1 ? G_ZBUFFER : 0) | G_SHADE | G_SHADING_SMOOTH);
    gSPTexture(p++, 0xffff, 0xffff, 0, G_TX_RENDERTILE, packet & 2 ? G_ON : G_OFF);
    if (once(4)) {
        unsigned from = below(3);
        gSPMatrix(p++, from < 2 ? word(&matrices[from]) : word(&gViewOrthoMtxs[0]), G_MTX_PROJECTION | G_MTX_LOAD | G_MTX_NOPUSH);
    }
    if (!loaded || !once(5)) gSPVertex(p++, word(&vertices[below(VERTICES / 3 - 10) * 3]), 30, 0); /* else the vertices before */
    loaded = 1;
    for (int i = 0, n = 1 + (int)below(4); i < n; i++) {
        int v = (int)below(10) * 3;
        gSP1Triangle(p++, v, v + 1, v + 2, 0);
    }
    return p;
}

/* A square of 32 pixels, with the texels that tile 0 has. */
static Gfx *square(Gfx *p, unsigned i, unsigned x, unsigned y) {
    gDPPipeSync(p++);
    gDPSetOtherMode(p++, sprites[i].high, sprites[i].low);
    gDPSetCombine(p++, sprites[i].combineHigh, sprites[i].combineLow);
    gSPTextureRectangle(p++, x << 2, y << 2, (x + 32) << 2, (y + 32) << 2, G_TX_RENDERTILE, 0, 0, 1024, 1024);
    return p;
}

static Gfx *renderTile(Gfx *p) {
    palette = 0;
    gDPPipeSync(p++);
    gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 8, 0, G_TX_RENDERTILE, 0, G_TX_WRAP, 5, G_TX_NOLOD, G_TX_WRAP, 5,
               G_TX_NOLOD);
    gDPSetTileSize(p++, G_TX_RENDERTILE, 0, 0, 31 << 2, 31 << 2);
    return p;
}

/* A load from the image that an earlier task left, without a new one. */
static Gfx *inherited(Gfx *p) {
    gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 0, 0, G_TX_LOADTILE, 0, 0, 0, 0, 0, 0, 0);
    gDPLoadSync(p++);
    gDPLoadBlock(p++, G_TX_LOADTILE, 0, 0, 55, 256);
    return renderTile(p);
}

/* 32 by 32 depths, or colors of a framebuffer or the frame copy, as texels. */
static Gfx *surface(Gfx *p, const u16 *from, unsigned x, unsigned y) {
    gDPPipeSync(p++);
    gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(from + W * y));
    gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 8, 0, G_TX_LOADTILE, 0, 0, 5, 0, 0, 5, 0);
    gDPLoadSync(p++);
    gDPLoadTile(p++, G_TX_LOADTILE, x << 2, 0, (x + 31) << 2, 31 << 2);
    image = 1;
    return renderTile(p);
}

/* The last 30 depths of the image, and four bytes after it, as the first row of texels. */
static Gfx *lastRow(Gfx *p) {
    gDPPipeSync(p++);
    gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gZBuffer + W * (H - 1)));
    gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 8, 0, G_TX_LOADTILE, 0, 0, 5, 0, 0, 5, 0);
    gDPLoadSync(p++);
    gDPLoadTile(p++, G_TX_LOADTILE, (W - 30) << 2, 0, (W + 1) << 2, 0);
    image = 1;
    return renderTile(p);
}

/* 32 by 32 depths as texels, one row in each load. */
static Gfx *depthRows(Gfx *p, unsigned x, unsigned y) {
    gDPPipeSync(p++);
    for (unsigned i = 0; i < 32; i++) {
        gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, word(gZBuffer + W * (y + i) + x));
        gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 0, i * 8, G_TX_LOADTILE, 0, 0, 0, 0, 0, 0, 0);
        gDPLoadSync(p++);
        gDPLoadBlock(p++, G_TX_LOADTILE, 0, 0, 31, CALC_DXT(32, G_IM_SIZ_16b_BYTES));
    }
    image = 1;
    return renderTile(p);
}

/* A row of depths goes to the CPU (camera_copyZRow). */
static Gfx *cameraRow(Gfx *p, unsigned y) {
    gDPPipeSync(p++);
    gDPSetOtherMode(p++, 0x202cff, 0);
    gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, word(gZBuffer + y * W));
    image = 1;
    gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 0, 0, G_TX_LOADTILE, 0, 0, 0, 0, 0, 0, 0);
    gDPLoadSync(p++);
    gDPLoadBlock(p++, G_TX_LOADTILE, 0, 0, W - 1, CALC_DXT(W, G_IM_SIZ_16b_BYTES));
    gDPPipeSync(p++);
    gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, (W * 2 + 7) >> 3, 0, G_TX_RENDERTILE, 0, 0, 0, 0, 0, 0, 0);
    gDPSetTileSize(p++, G_TX_RENDERTILE, 0, 0, (W - 1) << 2, 0);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(camera_global_Cameras[0].HitsZBufferHoriDataPtr));
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, W, 1);
    gSPTextureRectangle(p++, 0, 0, W << 2, 1 << 2, G_TX_RENDERTILE, 0, 0, 4 << 10, 1 << 10);
    gDPPipeSync(p++);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[slot]));
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, W, H);
    return renderTile(p);
}

static Gfx *element(Gfx *p, int nested) {
    unsigned kind = below(16);
    p = colors(p);
    if (once(200)) { /* a fill in a mode that the software picture does not know: it stops, and RT64 gets the rest */
        gDPPipeSync(p++);
        return box(p, 0x002c3f, 0x00000001, 0);
    }
    if (kind < 8) return triangles(p, 0);
    if (kind == 8) { /* a fill of the framebuffer */
        gDPPipeSync(p++);
        gDPSetFillColor(p++, next());
        return box(p, G_CYC_FILL, 0, once(3));
    }
    if (kind == 9) {
        unsigned i = below(sizeof(fills) / sizeof(fills[0]));
        gDPPipeSync(p++);
        gDPSetCombine(p++, fills[i].combineHigh, fills[i].combineLow);
        return box(p, fills[i].high, fills[i].low, once(4));
    }
    if (kind == 10) { /* the primitive or environment color over the picture */
        gDPPipeSync(p++);
        int environment = once(2);
        gDPSetCombine(p++, 0xffffff, environment ? 0xfffefb7d : 0xfffdf6fb);
        return box(p, environment ? 0x082c3f : 0x002cff, environment ? 0x00504340 : 0x00504344, once(4));
    }
    if (kind == 11 || kind == 12) {
        unsigned i = below(SPRITES), x = below(W - 40), y = below(H - 40);
        /* The last corner is 4 bytes past the depth image. */
        if (once(100)) p = surface(p, gZBuffer, W - 30, H - 32);
        else if (once(8)) p = surface(p, gZBuffer, below(W - 32), below(H - 32));
        else if (once(8)) p = depthRows(p, below(W - 32), below(H - 32));
        else p = texture(p, 0);
        if (!once(8)) return square(p, i, x, y);
        /* the texels, for example depths, as new depths */
        gDPPipeSync(p++);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gZBuffer));
        p = square(p, i, x, y);
        gDPPipeSync(p++);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[slot]));
        return p;
    }
    if (kind == 13 && !nested && partCount < 8) { /* a nested list */
        Gfx *part = parts[partCount++], *end = element(part, 1);
        gSPEndDisplayList(end++);
        if (end > part + PART) port_fatal("play_need: a nested list has %u commands", (unsigned)(end - part));
        gSPDisplayList(p++, word(part));
        return p;
    }
    if (kind == 14 && !nested && once(4)) { /* the colors of the sky, 32-bit texels */
        gDPPipeSync(p++);
        gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_32b, 4, word(gSkyData));
        image = 0;
        gDPSetTile(p++, G_IM_FMT_RGBA, G_IM_SIZ_32b, 1, 0, G_TX_LOADTILE, 0, 0, 5, 0, 0, 2, 0);
        gDPLoadSync(p++);
        gDPLoadBlock(p++, G_TX_LOADTILE, 0, 0, 127, 0);
        gDPPipeSync(p++);
        return p;
    }
    if (kind == 14 && !nested && once(2)) { /* the CPU's row of depths, or the shadow image */
        int depths = once(2), loads = !depths && once(2);
        if (loads) p = square(shadow(p), below(SPRITES), below(W - 40), below(H - 40));
        gDPPipeSync(p++);
        gDPSetOtherMode(p++, 0x302c3f, 0);
        if (depths && once(2)) return cameraRow(p, below(H));
        if (!depths) {
            gDPSetColorImage(p++, G_IM_FMT_CI, G_IM_SIZ_8b, 64, (u32)gShadowTex);
            gDPSetFillColor(p++, 0xffffffff);
            gDPFillRectangle(p++, below(20), below(20), 30 + below(20), 30 + below(20));
        } else {
            gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(camera_global_Cameras[0].HitsZBufferHoriDataPtr));
            gDPSetFillColor(p++, next());
            gDPFillRectangle(p++, below(100), 0, 100 + below(100), 0);
        }
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[slot]));
        if (loads) p = square(shadow(p), below(SPRITES), below(W - 40), below(H - 40));
        return p;
    }
    if (kind == 15 && !nested && once(2)) { /* the other microcode, or a scissor */
        if (once(2)) {
            unsigned x = below(100), y = below(80);
            gDPSetScissor(p++, G_SC_NON_INTERLACE, x, y, x + 100 + below(90), y + 60 + below(70));
        } else {
            int other = once(2);
            gSPLoadUcodeEx(p++, word(other ? gAltUcodeText : gUcodeText), word(other ? gAltUcodeData : gUcodeData), 0x800);
            p = view(p);
        }
        return p;
    }
    gDPNoOp(p++);
    return p;
}

static int sendList(Gfx *end) {
    gDPFullSync(end++);
    gSPEndDisplayList(end++);
    return sendRandomTask(lists[slot], (unsigned)((u8 *)end - (u8 *)lists[slot]));
}

/* reader: 1 to 5, a task that needs the full picture: it loads a framebuffer, uses the frame copy or a mode with the
   carried memory color, or draws into both framebuffers or none. */
static int task(int reader) {
    static int tasks;
    Gfx *p = lists[slot];
    partCount = 0;
    gSPSegment(p++, 0, 0);
    gDPPipeSync(p++);
    if (tasks++ && once(20)) { /* into the target that the task before left */
        gDPSetCombine(p++, fills[0].combineHigh, fills[0].combineLow);
        p = box(p, fills[0].high, fills[0].low, 0);
    }
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gZBuffer));
    gDPSetDepthImage(p++, word(gZBuffer));
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, W, H);
    if (!once(4)) {
        gDPSetOtherMode(p++, G_CYC_FILL, 0);
        gDPSetFillColor(p++, 0xfffcfffc);
        gDPFillRectangle(p++, 0, 0, W - 1, H - 1);
    }
    gDPPipeSync(p++);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(reader == 5 ? gZBuffer : gFramebuffers[slot]));
    if (reader != 5 && once(3)) { /* a background of the whole view, as most pictures have */
        gDPSetOtherMode(p++, G_CYC_FILL, 0);
        gDPSetFillColor(p++, next());
        gDPFillRectangle(p++, once(3) ? 1 + below(9) : 0, 0, W - 1, H - 1); /* the first columns can stay open */
    }
    p = view(p);
    if (image && once(8)) p = square(inherited(p), below(SPRITES), below(W - 40), below(H - 40));
    static int started;
    if (!started++) p = texture(p, 0);
    int readAt = (int)below(4);
    for (int i = 0, n = 1 + (int)below(12); reader != 5 && (i < n || i <= readAt); i++) {
        p = element(p, 0);
        if (i != readAt || !reader) continue;
        if (reader == 3) {
            p = triangles(p, 1);
            continue;
        }
        if (reader == 4) {
            gDPPipeSync(p++);
            gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[slot ^ 1]));
            continue;
        }
        p = surface(p, reader == 1 ? gFramebuffers[below(2)] : gScreenCopy, 0, below(H / 2));
        if (reader == 2 && once(2)) {
            gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gScreenCopy));
            gDPSetFillColor(p++, next());
            p = box(p, G_CYC_FILL, 0, 1);
            gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[slot]));
        }
    }
    if (once(20)) { /* an image that only the next task can load */
        gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(once(4) ? gZBuffer : gFramebuffers[below(2)]));
        image = 1;
    }
    return sendList(p);
}

/* Three triangles with nearly the same edge and depth, dx pixels to the right. */
static Gfx *rowTriangles(Gfx *p, const RowCase *c) {
    static const s16 corners[3][2] = {{27, 0}, {W - 5, 0}, {32, H}};
    for (int i = 0; i < 3; i++) {
        unsigned m = i == 1 ? 5 : 8;
        for (int k = 0; k < 3; k++) {
            Vtx *v = &vertices[i * 3 + k];
            v->v.ob[0] = (s16)(corners[k][0] + c->dx);
            v->v.ob[1] = corners[k][1];
            v->v.ob[2] = (s16)(c->z + (i ? c->more[i - 1][k] : 0));
            memset(v->v.tc, 0, sizeof(v->v.tc));
            memset(v->v.cn, 128, sizeof(v->v.cn));
        }
        gDPPipeSync(p++);
        gDPSetOtherMode(p++, modes[m].high, modes[m].low);
        gDPSetCombine(p++, modes[m].combineHigh, modes[m].combineLow);
        gSPClearGeometryMode(p++, 0xffffffff);
        gSPSetGeometryMode(p++, G_ZBUFFER | G_SHADE | G_SHADING_SMOOTH);
        gSPTexture(p++, 0xffff, 0xffff, 0, G_TX_RENDERTILE, G_ON);
        gSPVertex(p++, word(&vertices[i * 3]), 3, 0);
        gSP1Triangle(p++, 0, 1, 2, 0);
    }
    return p;
}

/* Words of the memory as pixels of the target: the fills write them in full. */
static Gfx *words(Gfx *p, const void *from, unsigned count, unsigned x) {
    const u32 *w = from;
    gDPPipeSync(p++);
    gDPSetOtherMode(p++, G_CYC_FILL, 0);
    for (unsigned i = 0; i < count; i++, x += 2) {
        const u16 *pixels = (const u16 *)&w[i];
        gDPPipeSync(p++);
        gDPSetFillColor(p++, (u32)pixels[0] << 16 | pixels[1]);
        gDPFillRectangle(p++, x, 0, x + 1, 0);
    }
    gDPPipeSync(p++);
    return p;
}

/* A triangle over the upper left half of the picture. */
static void corner(Vtx *v) {
    memset(v, 0, 3 * sizeof(*v));
    v[1].v.ob[0] = W;
    v[2].v.ob[1] = H;
    for (int i = 0; i < 3; i++) memset(v[i].v.cn, 255, sizeof(v[i].v.cn));
}

static Gfx *cornerMode(Gfx *p) {
    gDPPipeSync(p++);
    gDPSetOtherMode(p++, modes[0].high, modes[0].low);
    gDPSetCombine(p++, modes[0].combineHigh, modes[0].combineLow);
    gSPClearGeometryMode(p++, 0xffffffff);
    gSPSetGeometryMode(p++, G_ZBUFFER | G_SHADE | G_SHADING_SMOOTH);
    return p;
}

/* A thin square into the row of the CPU at x, y quarters of a pixel down, in a mode that adds to the coverage. */
static Gfx *rowSquare(Gfx *p, unsigned x, unsigned y) {
    gDPPipeSync(p++);
    gDPSetEnvColor(p++, 255, 255, 255, 255);
    gDPSetOtherMode(p++, sprites[5].high, sprites[5].low);
    gDPSetCombine(p++, sprites[5].combineHigh, sprites[5].combineLow);
    gSPTextureRectangle(p++, x << 2, y, (x + 32) << 2, 8, G_TX_RENDERTILE, 0, 0, 1024, 1024);
    return p;
}

/* The first or the second task of a pair:
   0: the depths of a triangle go into the first columns of the picture. Then the same with depths that the task wrote as
      texels. The second task paints over the other columns, so its redraw has a box of two columns.
   1: a load from the image that an earlier task left, a framebuffer, after a fill. A third task between the two paints
      this framebuffer. In each second group, the second task draws into the other framebuffer.
   2: a load from the image of the task before, which is not the same for the two renderers, since the software picture
      stopped before the last image.
   3: a fill of the target of the task before, the other framebuffer, with the color of its last full picture.
   4: the shadow image as texels, before and after a fill of it.
   5: a fill. The first one is a full picture. A clear of the CPU to the same color comes after the second one.
   6: as 0, with texels past the end of the depth image. The software picture stops there.
   7: a load that starts 8 bytes before the framebuffer and runs into it, after a fill.
   8: as 0, with a load that starts 8 bytes before the depth image.
   9: a fill of the target of the task before, the shadow image. This task is a full picture.
   10: as 0, with three triangles in place of one. The second one writes no depth, but it changes the coverage that the
      depth test of the third one reads (rowTriangles). A load of the depths follows, and the same again.
   11: as 1, but the software picture stops in the first task. Only the software picture, or only RT64, has the
      framebuffer as its image after it.
   12: a square into the row of depths of the CPU, and then this row as texels. The task clears no depth.
   13: a square with a depth, and then its depths as texels. Each load reads one row.
   14: a square with a depth, and a square behind it with a texel that is not known. The software picture stops at the
      first pixel of the second square that is not behind the first one. In each second group, there is no such pixel.
   15: a square with a depth, and a square behind it into the row of the CPU. Then this row as texels.
   16: vertices, or a nested list, in the depth image. A square with a depth changes the color of a vertex, or the color
      that the list sets for a later square.
   18: a square at each end of the row of depths of the CPU, whose coverage a task before left (part 2), and then this
      row as texels.
   19: the target that the task before left (part 2) is a row of the CPU, and the camera has another row now. A square
      into the old row, whose coverage counts, and then this row as texels. Or a list into the old row, which makes the
      picture of the task before the image of the next load. Another list was there.
   20: the target that the task before left is the frame copy (copyTask).
   17: vertices, or a nested list, in the other framebuffer, from the task before. The framebuffer shows an empty list
      before that (part 2). */
static void copyTask(unsigned sprite, int part);
static void fixedTask(int kind, unsigned sprite, int part) {
    if (kind == 20) {
        copyTask(sprite, part);
        return;
    }
    Gfx *p = lists[slot];
    /* the same in each seed */
    if (kind == 10 || kind == 16 || kind == 17) func_151EF954(&matrices[0], 0, W, H, 0, -100, 100, 1);
    if (kind == 10) {
        memset(textures[0], 0xff, TEXTURE_BYTES);
    }
    partCount = 0;
    gSPSegment(p++, 0, 0);
    gDPPipeSync(p++);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, W, H);
    if (kind == 9 && part) {
        gDPSetOtherMode(p++, 0x302c3f, 0);
        gDPSetFillColor(p++, 0xffffffff);
        gDPFillRectangle(p++, 5, 5, 60, 60);
        gDPPipeSync(p++);
    }
    if (kind == 3 && part) {
        gDPSetOtherMode(p++, G_CYC_FILL, 0);
        gDPSetFillColor(p++, 0x10011001);
        gDPFillRectangle(p++, 0, 0, W - 1, H - 1);
        gDPPipeSync(p++);
    }
    Gfx loads[2], *load = loads;
    gDPSetTextureImage(load++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, part ? word(textures[0]) : word(gFramebuffers[1]));
    gSPEndDisplayList(load++);
    if (kind == 19 && !part) {
        gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, W, 1);
        if (sprite % 2) {
            p = words(p, loads, 4, 0);
        } else {
            memset(textures[0], 0xff, TEXTURE_BYTES);
            p = rowSquare(textureFrom(p, 0, textures[0], 2048), 0, sprite / 2 % 4);
        }
        gDPPipeSync(p++);
        gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, W, H);
    }
    gDPSetDepthImage(p++, word(gZBuffer));
    gDPSetOtherMode(p++, G_CYC_FILL, 0);
    if (kind == 16 && !part) {
        memset(gZBuffer, 0xff, W * H * 2);
        const Gfx list[] = {gsDPSetPrimColor(0, 0, 0, 0, 0, 0), gsSPEndDisplayList()};
        if (sprite % 2) memcpy(gZBuffer + 20, list, sizeof(list));
        else corner((Vtx *)(gZBuffer + 16));
    } else if (kind != 12) {
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gZBuffer));
        gDPSetFillColor(p++, kind >= 14 ? 0xffffffff : 0xfffcfffc); /* 14: these depths are texels with an alpha of 1 */
        gDPFillRectangle(p++, 0, 0, W - 1, H - 1);
        gDPPipeSync(p++);
    }
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[slot]));
    gDPSetFillColor(p++, part && kind != 7 ? 0xffffffff : part || kind == 3 ? 0x35ad35ad : 0x10011001);
    int open = kind == 0 || kind == 6 || kind == 8 || kind == 10 || (kind >= 12 && part == 1);
    gDPFillRectangle(p++, open && part ? 2 : 0, 0, W - 1, H - 1);
    p = view(p);
    /* After 6 and 14, no texel that is not known stays for the next pair. */
    if (!part || kind == 6 || kind == 14) p = texture(p, 0);
    if ((kind == 0 || kind == 8 || kind == 12) && !part) {
        static const s16 corners[3][2] = {{0, 0}, {W, 0}, {0, H * 2}};
        for (int i = 0; i < 3; i++) {
            vertices[i].v.ob[0] = corners[i][0];
            vertices[i].v.ob[1] = corners[i][1];
            vertices[i].v.ob[2] = (s16)(i * 40 - 40);
        }
        gDPPipeSync(p++);
        gDPSetOtherMode(p++, modes[0].high, modes[0].low);
        gDPSetCombine(p++, modes[0].combineHigh, modes[0].combineLow);
        gSPClearGeometryMode(p++, 0xffffffff);
        gSPSetGeometryMode(p++, G_ZBUFFER | G_SHADE | G_SHADING_SMOOTH);
        gSPVertex(p++, word(vertices), 3, 0);
        gSP1Triangle(p++, 0, 1, 2, 0);
    }
    if ((kind == 0 || kind == 8) && !part) {
        if (kind == 8) p = square(textureFrom(p, 0, (u8 *)gZBuffer - 8, 2048), sprite, 0, 140);
        p = square(surface(p, gZBuffer, 28, 40), sprite, 0, 40);
        gDPPipeSync(p++);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gZBuffer));
        p = square(p, sprite, 100, 90);
        gDPPipeSync(p++);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[slot]));
        p = square(surface(p, gZBuffer, 100, 90), sprite, 0, 90);
    }
    if (kind == 7 && part) p = square(textureFrom(p, 0, (u8 *)gFramebuffers[slot] - 8, 2048), sprite, 10, 10);
    if (kind == 12 && !part) {
        const u16 *row = camera_global_Cameras[0].HitsZBufferHoriDataPtr;
        gDPPipeSync(p++);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(row));
        gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, W, 1);
        p = square(p, sprite, 0, 0);
        gDPPipeSync(p++);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[slot]));
        gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, W, H);
        p = square(textureFrom(p, 0, row, W), 1, 0, 40);
    }
    if (kind == 18 && part != 1) {
        const u16 *row = camera_global_Cameras[0].HitsZBufferHoriDataPtr;
        memset(textures[0], 0xff, TEXTURE_BYTES);
        p = textureFrom(p, 0, textures[0], 2048);
        gDPPipeSync(p++);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(row));
        gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, W, 1);
        if (part) {
            gDPSetOtherMode(p++, G_CYC_FILL, 0);
            gDPSetFillColor(p++, sprite % 2 ? 0x07c007c0 : 0x07c107c1);
            gDPFillRectangle(p++, 0, 0, W - 1, 0);
        } else {
            p = rowSquare(rowSquare(p, 0, sprite % 4), W - 32, sprite % 4);
        }
        gDPPipeSync(p++);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[slot]));
        gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, W, H);
        if (!part) p = square(textureFrom(p, 0, row, W * 2), 1, 0, 40);
    }
    if (kind == 19 && part == 2) {
        gDPPipeSync(p++);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(oldRow));
        gDPSetOtherMode(p++, G_CYC_FILL, 0);
        gDPSetFillColor(p++, sprite / 2 % 2 ? 0x07c007c0 : 0x07c107c1);
        gDPFillRectangle(p++, 0, 0, W - 1, 0);
        if (sprite % 2) p = words(p, loads, 4, 0);
    }
    if (kind == 19 && !part && sprite % 2) {
        gSPDisplayList(p++, word(oldRow));
        p = square(inherited(p), 1, 0, 40);
    } else if (kind == 19 && !part) {
        p = square(textureFrom(p, 0, oldRow, W), 1, 0, 40);
    }
    if (kind >= 13 && kind < 17 && !part) {
        memset(textures[0], 0xff, TEXTURE_BYTES);
        p = textureFrom(p, 0, textures[0], 2048);
        gDPSetPrimColor(p++, 0, 0, 255, 255, 255, 255);
        gDPSetPrimDepth(p++, 15000, 0);
        gDPSetOtherMode(p++, 0x002c0f, 0x0055307c);
        gDPSetCombine(p++, 0xffb3ff, 0xff64fe7f);
        unsigned at[] = {16, kind == 15 ? 0 : 30, 48, 62};
        if (kind == 16) memcpy(at, (unsigned[]){22, 0, 24, 1}, sizeof(at));
        gSPTextureRectangle(p++, at[0] << 2, at[1] << 2, at[2] << 2, at[3] << 2, G_TX_RENDERTILE, 0, 0, 1024, 1024);
    }
    if (kind == 15 && !part) {
        const u16 *row = camera_global_Cameras[0].HitsZBufferHoriDataPtr;
        gDPPipeSync(p++);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(row));
        gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, W, 1);
        gDPSetOtherMode(p++, G_CYC_FILL, 0);
        gDPSetFillColor(p++, 0x35ad35ad);
        gDPFillRectangle(p++, 0, 0, W - 1, 0);
        gDPPipeSync(p++);
        gDPSetPrimDepth(p++, 20000, 0);
        gDPSetOtherMode(p++, 0x002c0f, 0x00504354);
        gDPSetCombine(p++, 0xffb3ff, 0xff64fe7f);
        gSPTextureRectangle(p++, 16 << 2, 0, 48 << 2, 1 << 2, G_TX_RENDERTILE, 0, 0, 1024, 1024);
        gDPPipeSync(p++);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[slot]));
        gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, W, H);
        p = square(textureFrom(p, 0, row + 16, 64), 1, 0, 40);
    }
    if (kind == 16 && !part && sprite % 2) {
        gSPDisplayList(p++, word(gZBuffer + 20));
        gDPSetPrimDepth(p++, 5000, 0);
        gDPSetOtherMode(p++, 0x002c0f, 0x00504354);
        gSPTextureRectangle(p++, 0, 40 << 2, 32 << 2, 72 << 2, G_TX_RENDERTILE, 0, 0, 1024, 1024);
    } else if (kind == 16 && !part) {
        p = cornerMode(p);
        gSPVertex(p++, word(gZBuffer + 16), 3, 0);
        gSP1Triangle(p++, 0, 1, 2, 0);
    }
    if (kind == 17) {
        Gfx nested[2], *end = nested;
        if (part != 2) {
            gSP1Triangle(end++, 0, 1, 2, 0);
        }
        gSPEndDisplayList(end++);
        int list = sprite % 2;
        corner(vertices);
        if (part != 1) {
            p = words(p, list || part ? (const void *)nested : vertices, part ? 2 : list ? 4 : 12, 0);
        } else {
            p = cornerMode(p);
            gSPVertex(p++, list ? word(vertices) : word(gFramebuffers[slot ^ 1]), 3, 0);
            if (list) {
                gSPDisplayList(p++, word(gFramebuffers[slot ^ 1]));
            } else {
                gSP1Triangle(p++, 0, 1, 2, 0);
            }
        }
    }
    if (kind == 13 && !part) p = square(depthRows(p, 28, 40), sprite, 0, 100);
    if (kind == 14 && !part) {
        p = lastRow(p);
        gDPSetPrimDepth(p++, 20000, 0);
        gDPSetOtherMode(p++, 0x002c0f, 0x00504354);
        gDPSetCombine(p++, 0xffb3ff, 0xff64fe7f);
        if (sprite % 2) {
            gSPTextureRectangle(p++, 0, 30 << 2, 32 << 2, 94 << 2, G_TX_RENDERTILE, 0, 0, 1024, 1024);
        } else {
            gSPTextureRectangle(p++, 16 << 2, 30 << 2, 48 << 2, 62 << 2, G_TX_RENDERTILE, 0, 0, 1024, 1024);
        }
    }
    if (kind == 10 && !part) {
        const RowCase *c = &rowCases[sprite % ROW_CASES];
        for (int i = 0; i < 2; i++) {
            p = textureFrom(p, 0, textures[0], 2048);
            p = rowTriangles(p, c);
            gDPPipeSync(p++);
            p = square(depthRows(p, 28, 40), sprite, 0, i ? 100 : 40);
        }
    }
    if ((kind == 1 || kind == 2 || kind == 11) && part) {
        p = square(inherited(p), sprite, 10, 10);
        if (kind == 2) p = square(texture(p, 0), sprite, 50, 10);
    }
    if (kind == 1 && !part) gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[slot]));
    if (kind == 2 && !part) {
        gDPPipeSync(p++);
        p = box(p, 0x002c3f, 0x00000001, 0); /* the stop */
        gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, word(gFont0Bitmaps[0]));
    }
    if (kind == 11 && !part) {
        if (sprite % 4 < 2) gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[slot]));
        gDPPipeSync(p++);
        p = box(p, 0x002c3f, 0x00000001, 0); /* the stop */
        gDPSetTextureImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, sprite % 4 < 2 ? 1 : W,
                           sprite % 4 < 2 ? word(gFont0Bitmaps[0]) : word(gFramebuffers[slot]));
    }
    if (kind == 6 && !part) {
        p = square(surface(p, gZBuffer, W - 30, H - 32), sprite, 0, 40);
        gDPPipeSync(p++);
        gDPSetFillColor(p++, 0x7c017c01);
        p = box(p, G_CYC_FILL, 0, 0);
    }
    if (kind == 4) {
        memset(port_hostPtr((u32)gShadowTex), 0, 4096);
        p = square(shadow(p), sprite, 10, 10);
        gDPPipeSync(p++);
        gDPSetOtherMode(p++, 0x302c3f, 0);
        gDPSetColorImage(p++, G_IM_FMT_CI, G_IM_SIZ_8b, 64, (u32)gShadowTex);
        gDPSetFillColor(p++, 0xffffffff);
        gDPFillRectangle(p++, 5, 5, 60, 60);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[slot]));
        p = square(shadow(p), sprite, 50, 10);
    }
    if (kind == 9 && !part) {
        gDPPipeSync(p++);
        gDPSetColorImage(p++, G_IM_FMT_CI, G_IM_SIZ_8b, 64, (u32)gShadowTex);
    }
    sendList(p);
}

/* The start of a task with a picture in framebuffer 0. The depth image is the one that the task before left. */
static Gfx *boxStart(void) {
    slot = 0;
    partCount = 0;
    Gfx *p = lists[0];
    gSPSegment(p++, 0, 0);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, W, H);
    return p;
}

/* The same with the depth image of the game. */
static Gfx *boxTask(void) {
    Gfx *p = boxStart();
    gDPSetDepthImage(p++, word(gZBuffer));
    return p;
}

static Gfx *fillImage(Gfx *p, const u16 *to, u32 color, unsigned left) {
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(to));
    gDPSetOtherMode(p++, G_CYC_FILL, 0);
    gDPSetFillColor(p++, color);
    gDPFillRectangle(p++, left, 0, W - 1, H - 1);
    gDPPipeSync(p++);
    return p;
}

/* The frame copy has a coverage from a full picture (part 2). A square with a depth goes into it before the list names
   an image: the coverage there decides which depth it leaves, and so whether the square after it shows in the
   framebuffer. */
static void copyTask(unsigned sprite, int part) {
    Gfx *p = boxTask();
    if (part == 2) {
        unsigned z = port_rasterCompressZ(15000 * 8) | 2; /* a large dz */
        p = fillImage(p, gZBuffer, z << 16 | z, 0);
        p = fillImage(p, gFramebuffers[0], 0x7c017c01, 0);
        p = fillImage(p, gScreenCopy, sprite % 2 ? 0x07c107c1 : 0x07c007c0, 0);
    } else if (part) {
        p = fillImage(p, gFramebuffers[0], 0x35ad35ad, 2);
    } else {
        memset(textures[0], 0xff, TEXTURE_BYTES);
        p = textureFrom(p, 0, textures[0], 2048);
        for (int i = 0; i < 2; i++) {
            gDPSetPrimColor(p++, 0, 0, 255, 255, 255, i ? 255 : 64);
            gDPSetPrimDepth(p++, i ? 15050 : 15100, 0);
            gDPSetOtherMode(p++, 0x002c0f, i ? 0x00504354 : 0x0055307c);
            gDPSetCombine(p++, 0xffb3ff, 0xff64fe7f);
            gSPTextureRectangle(p++, 0, 40 << 2, 32 << 2, 72 << 2, G_TX_RENDERTILE, 0, 0, 1024, 1024);
            gDPPipeSync(p++);
            if (!i) p = fillImage(p, gFramebuffers[0], 0x10011001, 0);
        }
    }
    sendList(p);
}

/* What both runs must have the same. full: 1, both framebuffers have their color, 2, only this one. */
static void report(unsigned step, const char *what, int written, int full) {
    const u16 *row = camera_global_Cameras[0].HitsZBufferHoriDataPtr;
    uint64_t depth = hash(1, gZBuffer, W * H * 2), rows = hash(1, row, W * 2);
    rows = hash(rows, port_hostPtr((u32)gShadowTex), 4096);
    u8 bits[W * H / 4] = {0};
    for (unsigned i = 0; i < W * H * 2; i++) bits[i / 8] |= (u8)((gFramebuffers[i / (W * H)][i % (W * H)] & 1) << i % 8);
    printf("%u %s %d %016llx %016llx %016llx", step, what, written, (unsigned long long)depth, (unsigned long long)rows,
           (unsigned long long)hash(1, bits, sizeof(bits)));
    if (full == 1) printf(" %016llx", (unsigned long long)hash(1, gFramebuffers[slot ^ 1], W * H * 2));
    if (full) printf(" %016llx", (unsigned long long)hash(1, gFramebuffers[slot], W * H * 2));
    printf("\n");
}

/* Two full pictures that paint nothing, so both framebuffers show the colors from before. */
static void lookAtBoth(unsigned step, const char *what) {
    gPaused = 1;
    for (int i = 0; i < 2; i++) {
        slot ^= 1;
        Gfx *p = lists[slot];
        gSPSegment(p++, 0, 0);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[slot]));
        sendList(p);
    }
    gPaused = 0;
    report(step, what, 0, 1);
}

/* Which tasks a redraw can clip (redraw.h). whole: the reasons why each redraw is whole, or FULL, a full picture. */
enum { STOP = 1, TEXEL = 2, ROWS = 4, DEPTH = 8, FULL = -1 };

static void boxRule(const char *name, int whole, Gfx *end) {
    const char *setting = host_getenv("CONKER_FULL_PICTURE");
    int off = setting && setting[0] == '1'; /* no count changes in a run with full pictures */
#ifndef PORT_64BIT
    off = 1; /* each picture is full (redraw.h) */
#endif
    int boxes = port_needBoxes, clipped = port_needClipped;
    unsigned before[16], tasks = 0;
    memcpy(before, port_needWhole, sizeof(before));
    port_needBoxes = 8;
    sendList(end);
    port_needBoxes = boxes;
    for (int k = 0; k < 16; k++) {
        tasks += port_needWhole[k] - before[k];
        if (port_needWhole[k] != before[k] && k != whole)
            port_fatal("play_need: %s: whole redraw %x", name, (unsigned)k);
    }
    if (!off && tasks != (whole != FULL)) port_fatal("play_need: %s: a full picture", name);
    if (tasks && (port_needClipped > clipped) != !whole) port_fatal("play_need: %s: another box", name);
}

static Gfx *boxSquare(Gfx *p, const u16 *target, unsigned width, int depth) {
    p = textureFrom(p, 0, textures[0], 2048);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, width, word(target));
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, width, target == gZBuffer || target == gFramebuffers[0] ? H : 1);
    gDPSetEnvColor(p++, 200, 100, 50, 255);
    p = square(p, 7, 10, 0); /* without noise, so that a box can clip it */
    if (depth) {
        gDPPipeSync(p++);
        gDPSetOtherMode(p++, 0x002c0f, depth == 1 ? 0x00504354 : 0x0055307c);
        gDPSetCombine(p++, 0xffb3ff, 0xff64fe7f);
        gSPTextureRectangle(p++, 60 << 2, 0, 92 << 2, 32 << 2, G_TX_RENDERTILE, 0, 0, 1024, 1024);
    }
    gDPPipeSync(p++);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[0]));
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, W, H);
    return p;
}

/* A list, or the data of a command, in an image that a task can draw into. */
static void boxReads(u16 *image) {
    static const char *const names[] = {"vertices", "a matrix", "a viewport", "a light", "a nested list"};
    for (int i = 0; i < 5; i++) {
        Gfx *p = boxSquare(boxTask(), gFramebuffers[0], W, 0);
        if (i == 0) gSPVertex(p++, word(image), 1, 0);
        if (i == 1) gSPMatrix(p++, word(image), G_MTX_MODELVIEW | G_MTX_LOAD | G_MTX_NOPUSH);
        if (i == 2) gSPViewport(p++, word(image));
        if (i == 3) gSPLight(p++, word(image), 1);
        if (i == 4) {
            memcpy(image, (Gfx[]){gsSPEndDisplayList()}, sizeof(Gfx));
            gSPDisplayList(p++, word(image));
        }
        boxRule(names[i], FULL, p);
    }
}

static void boxRules(void) {
    const u16 *row = camera_global_Cameras[0].HitsZBufferHoriDataPtr;
    boxRule("a sprite", 0, boxSquare(boxTask(), gFramebuffers[0], W, 1));
    boxRule("a camera's row", 0, cameraRow(boxSquare(boxTask(), gFramebuffers[0], W, 0), 100));
    boxRule("rows of depths, one in each load", 0, depthRows(boxSquare(boxTask(), gFramebuffers[0], W, 0), 28, 40));
    Gfx *p = boxSquare(boxTask(), gFramebuffers[0], W, 0);
    boxRule("rows of depths in one load", ROWS, surface(p, gZBuffer, 28, 40));
    p = boxSquare(boxTask(), gFramebuffers[0], W, 0);
    boxRule("rows of depths in a load that starts before them", ROWS, textureFrom(p, 0, (u8 *)gZBuffer - 8, 2048));
    boxRule("a sprite into the depth image", 0, boxSquare(boxTask(), gZBuffer, W, 0));
    boxRule("a sprite with a depth into the depth image", DEPTH, boxSquare(boxTask(), gZBuffer, W, 2));
    /* The software picture has no mode that writes a depth without a depth test, so it stops too. */
    p = textureFrom(boxTask(), 0, textures[0], 2048);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gZBuffer));
    gDPSetOtherMode(p++, 0x002c0f, 0x0055307c & ~Z_CMP);
    gDPSetCombine(p++, 0xffb3ff, 0xff64fe7f);
    gSPTextureRectangle(p++, 60 << 2, 0, 92 << 2, 32 << 2, G_TX_RENDERTILE, 0, 0, 1024, 1024);
    gDPPipeSync(p++);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[0]));
    boxRule("a sprite that only writes a depth into the depth image", STOP | DEPTH, p);
    boxRule("a sprite into the row", 0, boxSquare(boxTask(), row, W, 0));
    boxRule("a sprite with a depth test into the row", DEPTH, boxSquare(boxTask(), row, W, 1));
    boxRule("the depth image with other rows", 0, boxSquare(boxTask(), gZBuffer, W / 2, 0));
    /* Vertices next to the depth image, and in its first and its last bytes. */
    const struct { const char *name; const u16 *at; int whole; } reads[] = {
        {"vertices before the depth image", gZBuffer - 8, 0},
        {"vertices in its first bytes", gZBuffer - 4, FULL},
        {"vertices in its last bytes", gZBuffer + W * H - 4, FULL},
        {"vertices behind it", gZBuffer + W * H, 0}};
    for (unsigned i = 0; i < sizeof(reads) / sizeof(reads[0]); i++) {
        Gfx *end = boxSquare(boxTask(), gFramebuffers[0], W, 0);
        gSPVertex(end++, word(reads[i].at), 1, 0);
        boxRule(reads[i].name, reads[i].whole, end);
    }
    boxReads(gFramebuffers[0] + W);
    boxReads(gFramebuffers[1] + W);
    boxReads(gZBuffer + W);
    boxReads(gScreenCopy + W);
    boxReads(camera_global_Cameras[0].HitsZBufferHoriDataPtr);
    boxReads(port_hostPtr((u32)gShadowTex));
    for (int inside = 0; inside < 2; inside++) { /* the live pipe takes the data only behind the text */
        if (inside) camera_global_Cameras[0].HitsZBufferHoriDataPtr = (u16 *)gAltUcodeData;
        p = boxSquare(boxTask(), gFramebuffers[0], W, 0);
        gSPLoadUcodeEx(p++, word(gAltUcodeText), word(gAltUcodeData), 0x800);
        gSPLoadUcodeEx(p++, word(gUcodeText), word(gUcodeData), 0x800);
        boxRule("the data of a microcode", inside ? FULL : 0, p);
        camera_global_Cameras[0].HitsZBufferHoriDataPtr = oldRow;
    }
    p = boxSquare(boxTask(), gFramebuffers[0], W, 0);
    boxRule("a texel that is not known", TEXEL, lastRow(p));
    boxRule("such a texel from the task before", TEXEL, boxSquare(boxTask(), gFramebuffers[0], W, 0));
    boxRule("the task after it", 0, boxSquare(boxTask(), gFramebuffers[0], W, 0));
    p = boxTask();
    gDPSetDepthImage(p++, word(row));
    boxRule("another depth image", FULL, boxSquare(p, gFramebuffers[0], W, 0));
    boxRule("another depth image from the task before", FULL, boxSquare(boxStart(), gFramebuffers[0], W, 0));
    boxRule("the depth image of the game again", 0, boxSquare(boxTask(), gFramebuffers[0], W, 0));
    boxRule("the same from the task before", 0, boxSquare(boxStart(), gFramebuffers[0], W, 0));
    boxRule("a stop", STOP, box(boxSquare(boxTask(), gFramebuffers[0], W, 0), 0x002c3f, 0x00000001, 0));
    /* A full picture leaves a framebuffer with other rows as the target. */
    for (int depth = 0; depth < 2; depth++) {
        p = boxTask();
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W / 2, word(gFramebuffers[0]));
        boxRule("other rows", FULL, p);
        p = textureFrom(boxTask(), 0, textures[0], 2048);
        p = square(p, 7, 40, 20);
        if (depth) {
            gDPPipeSync(p++);
            gDPSetOtherMode(p++, 0x002c0f, 0x00504354);
            gDPSetCombine(p++, 0xffb3ff, 0xff64fe7f);
            gSPTextureRectangle(p++, 60 << 2, 20 << 2, 92 << 2, 52 << 2, G_TX_RENDERTILE, 0, 0, 1024, 1024);
        }
        gDPPipeSync(p++);
        gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[0]));
        boxRule("the rows that the task before left", depth ? DEPTH : 0, p);
    }
}

static void fixedTasks(void) {
    boxRules();
    enum { KINDS = 21 };
    for (unsigned i = 0; i < KINDS * SPRITES; i++) {
        unsigned kind = KINDS - 1 - i % KINDS; /* old-shadow first, before a copy has the pages of the shadow image */
        static const char *const names[] = {"depth-texels", "old-image", "two-images", "old-target", "shadow-image",
                                            "same-clear", "past-the-end", "before-image", "before-depth",
                                            "old-shadow", "row-coverage", "stopped-image", "row-target",
                                            "sprite-rows", "stop-behind", "row-behind", "depth-vertices",
                                            "color-vertices", "row-coverage-before",
                                            "old-row", "old-copy"};
        const char *what = names[kind];
        unsigned other = i / KINDS % 2;
        if (kind == 3) { /* a full picture of 0x1001 */
            slot = other;
            gPaused = 1;
            fixedTask(5, 0, 0);
            gPaused = 0;
        }
        if (kind >= 17) {
            slot = kind == 19;
            gPaused = kind == 17;
            fixedTask((int)kind, i / KINDS, 2);
            gPaused = 0;
            if (kind == 19) camera_global_Cameras[0].HitsZBufferHoriDataPtr = newRow;
        }
        for (int part = 0; part < 2; part++) {
            slot = kind == 3 ? (unsigned)part ^ other : (kind == 1 || kind == 11) && other ? !part : 0;
            if (kind == 17) slot = (unsigned)part;
            gPaused = kind == 5 && !part;
            fixedTask((int)kind, i / KINDS, part);
            gPaused = 0;
            if (kind == 5 && part) boot_clearFramebuffers(0x10, 0, 0); /* 0x1001, the fill of the first task */
            /* A task that loads a framebuffer is a full picture. */
            report(i, what, 0, (kind == 1 || kind == 11) && part ? 2 : 0);
            if ((kind == 1 || kind == 11) && !part) fixedTask(5, 0, 1);
        }
        lookAtBoth(i, what);
        camera_global_Cameras[0].HitsZBufferHoriDataPtr = oldRow;
    }
}

void needRandom(unsigned seed, unsigned steps, unsigned fault) {
    state = seed;
    static Camera camera;
    static ScreenEffect effect;
    camera_global_Cameras = &camera;
    gScreenLayout = 0;
    camera.HitsZBufferHoriDataPtr = oldRow = allocate_memory(((W + 7) & ~7) * 2, 1, 2, 0);
    newRow = allocate_memory(((W + 7) & ~7) * 2, 1, 2, 0);
    memset(newRow, 0, W * 2);
    gZBuffer = (u16 *)allocate_memory(W * H * 2 + 64, 1, 2, 0) + 16; /* vertices can start before it */
    gShadowTex = (s32)((word(gShadowTexBuffer) + 63) & ~63u);
    static LevelHeader sky;
    sky.skyMode = 2;
    gLevelHeader = &sky;
    gSkyData = allocate_memory(4096, 1, 2, 0);
    memset(gSkyData, 0x33, 4096);
    gLoadedAltUcodeOffset = 1;
    gAltUcodeData = gAltUcodeText + 1;
    for (int i = 0; i < TEXTURES; i++) textures[i] = allocate_memory(TEXTURE_BYTES, 1, 2, 0);
    for (int i = 0; i < 8; i++) parts[i] = allocate_memory(PART * sizeof(Gfx), 1, 2, 0);
    vertices = allocate_memory(VERTICES * sizeof(Vtx), 1, 2, 0);
    matrices = allocate_memory(2 * sizeof(Mtx), 1, 2, 0);
    viewport = allocate_memory(sizeof(Vp), 1, 2, 0);
    lists[0] = allocate_memory(LIST * sizeof(Gfx), 1, 2, 0);
    lists[1] = lists[0]; /* the next list overwrites the one before */
    *viewport = (Vp){{{W * 2, H * 2, 511, 0}, {W * 2, H * 2, 511, 0}}};
    for (unsigned i = 0; i < TEXTURES * TEXTURE_BYTES; i++) textures[i / TEXTURE_BYTES][i % TEXTURE_BYTES] = (u8)next();
    memset(vertices, 0, VERTICES * sizeof(Vtx));
    float identity[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    guMtxF2L(identity, &gIdentityMtx);
    for (int i = 0; i < 9; i++) change();
    for (int b = 0; b < 2; b++) memset(gFramebuffers[b], 0x11, W * H * 2);
    memset(gScreenCopy, 0x22, W * H * 2);
    memset(gZBuffer, 0, W * H * 2);
    memset(camera.HitsZBufferHoriDataPtr, 0, W * 2);
    effect.desc.drawIndex = -1;
    fixedTasks();
    slot = 0;
    for (unsigned step = 0; step < steps; step++) {
        const char *what = "task";
        if (fault && step == fault) port_needFault = 1, port_needFaultAfter = (int)(fault % 8);
        change();
        if (!once(6)) slot ^= 1; /* a slow frame draws into the same framebuffer again */
        int reader = once(9) ? 1 + (int)below(5) : 0, full = reader;
        if (once(9)) gPaused = 1, full = 1, what = "pause";
        int written = task(reader);
        gPaused = 0;
        if (reader) what = (const char *[]){"load", "copy", "carry", "both", "none"}[reader - 1];
        if (once(8)) { /* an effect of the CPU that starts now: it moves blocks of the picture */
            u16 *pixels = gFramebuffers[slot];
            gObjectLists[0][OBJ_TYPE_SCREEN_EFFECT] = (EffectHeader *)&effect;
            colourfb_drawScreenEffects(pixels);
            gObjectLists[0][OBJ_TYPE_SCREEN_EFFECT] = NULL;
            unsigned size = 2 + below(9);
            for (unsigned i = W * 40; i < W * 160; i++) pixels[i] = pixels[i / W / size * size * W + i % W / size * size];
            full = 1;
            what = "effect";
        }
        if (once(12)) { /* the CPU paints a part of a framebuffer */
            unsigned from = below(W * (H - 20)), color = next(), same = 0;
            for (unsigned i = from; i < from + W * 9; i++) {
                u16 *pixel = &gFramebuffers[below(2)][i];
                same += !((*pixel ^ color) & 0xfffe);
                *pixel = (u16)color;
            }
            /* The rule does not see such a write (need_only.h, known limits). */
            if (same) fprintf(stderr, "step %u: the CPU wrote %u pixels with the color that they have\n", step, same);
        }
        if (once(40)) boot_clearFramebuffers((int)below(256), (int)below(256), (int)below(256));
        /* A full picture has the right color in the framebuffers that its list names, and an effect in this one. */
        int none = reader == 5 && strcmp(what, "effect");
        report(step, what, written, !full || none ? 0 : reader == 4 ? 1 : 2);
    }
    lookAtBoth(steps, "end");
}
