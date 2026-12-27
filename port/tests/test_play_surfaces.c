/* Drive the pause picture through the same walker and task handoff as RT64 play, with the game's own
   screen_drawImage and screen_blurImage. The display lists and the pictures are synthetic.
   RT64 keeps its own copy of each screen surface. A surface that the CPU changes after RT64 drew it (the pause blur
   in gZBuffer) must reach RT64 as the software's bytes, or RT64 shows its old copy (ADR 0020). This runs with the
   frame comparison and the interpolation groups off, as free play with interpolation off. The image has the game's
   size, so screen_drawImage loads it in many tiles: each changed surface must reach the payload once per task, and
   every tile must load from that one copy. gScreenCopy (the frame echo's copy) takes the same path.
   Wide play: the software draws the wide camera into the original 292 columns, so its copy holds
   the whole wide picture, narrowed. RT64 stretches its own copy to the whole width, and must stretch the software's
   copy the same way: each rectangle onto the screen that reads the software's copy gets a stretch anchor in the side
   list. Every rectangle keeps the game's words, and at 4:3 no rectangle gets an anchor. */
#include <ultra64.h>
#include <stdint.h>
#include <string.h>
#include "conker/boot.h"
#include "conker/cutscene.h"
#include "conker/game.h"
#include "conker/gfx.h"
#include "conker/heap.h"
#include "conker/level.h"
#include "conker/screen.h"
#include "conker/view.h"
#include "port/host.h"
#include "port/memory.h"
#include "../rt64/inproc.h"
#include "../src/play/widescreen_views.h"

#define EXPECT(expr) do { if (!(expr)) port_fatal("play_surfaces line %d: %s", __LINE__, #expr); } while (0)

enum { W = 292, H = 216, BYTES = W * H * 2, SLOT = 0x100000, SCRATCH = 0x500000, COPY_SLOT = 0x1000, MAX_LOADS = 128 };

static unsigned received;
/* The image addresses of the texture loads of the last task, and its payload. */
static u32 loads[MAX_LOADS];
static unsigned loadCount;
static uint8_t payload[4 * BYTES];
static u32 payloadBytes;
/* The texture rectangles of the last task as RT64 gets them: the image of the last load and the target. */
typedef struct {
    u32 index, image, target, ulx, uly, lrx, lry, s, t, dsdx, dtdy;
} Rect;
static Rect rects[MAX_LOADS];
static unsigned rectCount;
/* The side list's anchors of the last task: each a stretch anchor on a texture rectangle, in flat order. */
static u32 stretched[MAX_LOADS];
static unsigned stretchCount;
static int otherAnchors;

void conker_gpu_vi(const uint32_t regs[14], const uint16_t *pixels, const uint32_t *comparison) {
    (void)regs;
    (void)pixels;
    (void)comparison;
    port_fatal("unexpected VI");
}

/* A CPU write of a framebuffer before a task (live_rdp.c): this test covers the other surfaces. */
void conker_gpu_write(uint32_t address, const uint16_t *pixels, uint32_t count) {
    (void)address;
    (void)pixels;
    (void)count;
}

void conker_gpu_task(const uint32_t header[6], const uint32_t *commands, const uint8_t *bytes,
                     const uint16_t *colors[2], uint32_t pixels, const ConkerSideList *side) {
    (void)colors;
    EXPECT(header[1] == ++received && pixels == W * H);
    loadCount = rectCount = stretchCount = 0;
    otherAnchors = 0;
    for (unsigned i = 0; side && side->anchors && i < side->anchorCount; i++) {
        const ConkerAnchor *a = &side->anchors[i];
        /* Named fields only: the struct's padding bytes hold no defined value. */
        const ConkerPlacement *p = &a->place;
        const int stretchOnly = p->stretch == 1 && !p->origin && !p->offset && !p->left && !p->top && !p->right &&
                                !p->bottom && !p->cut && !p->cutRight && !p->edge;
        if (!stretchOnly || a->index >= header[2] / 2 ||
            commands[2 * a->index] >> 24 != G_TEXRECT || (stretchCount && a->index <= stretched[stretchCount - 1]))
            otherAnchors++;
        else if (stretchCount < MAX_LOADS)
            stretched[stretchCount++] = a->index;
    }
    u32 target = 0;
    for (unsigned i = 0; i < header[2] / 2; i++) {
        const uint32_t *c = commands + 2 * i;
        if (c[0] >> 24 == G_SETCIMG) target = c[1];
        if (c[0] >> 24 == G_TEXRECT) {
            EXPECT(rectCount < MAX_LOADS && loadCount && i + 2 < header[2] / 2);
            EXPECT(c[2] >> 24 == G_RDPHALF_1 && c[4] >> 24 == G_RDPHALF_2);
            rects[rectCount++] = (Rect){i, loads[loadCount - 1], target, (c[1] >> 12) & 0xfff, c[1] & 0xfff,
                                        (c[0] >> 12) & 0xfff, c[0] & 0xfff, c[3] >> 16, c[3] & 0xffff,
                                        c[5] >> 16, c[5] & 0xffff};
        }
        if (c[0] >> 24 != G_SETTIMG) continue;
        EXPECT(loadCount < MAX_LOADS);
        loads[loadCount++] = c[1];
    }
    payloadBytes = header[3];
    EXPECT(payloadBytes <= sizeof(payload));
    memcpy(payload, bytes, payloadBytes);
}

static u32 word(const void *p) {
    return (u32)(uintptr_t)p;
}

static Gfx *list;

static Gfx *begin(void) {
    Gfx *p = list;
    gSPSegment(p++, 0, 0);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, W, H);
    return p;
}

static void run(Gfx *end) {
    static OSTask task;
    gSPEndDisplayList(end++);
    task.t.type = M_GFXTASK;
    task.t.data_ptr = (u64 *)list;
    task.t.data_size = (end - list) * sizeof(Gfx);
    task.t.ucode = gUcodeText;
    task.t.ucode_data = gUcodeData;
    task.t.ucode_data_size = 0x800;
    unsigned before = received;
    osSpTaskStartGo(&task);
    EXPECT(received == before + 1);
}

/* The GPU copies the last picture into a surface: the first paused frame for gZBuffer, the frame echo for
   gScreenCopy. */
static Gfx *copyInto(Gfx *p, u16 *surface) {
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(surface));
    return screen_drawImage(p, gFramebuffers[0], 0, 1);
}

/* The surface drawn back into the framebuffer, as game_drawScreenPass does with gZBuffer. */
static Gfx *drawBack(Gfx *p, u16 *surface) {
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gFramebuffers[1]));
    return screen_drawImage(p, surface, 0, 1);
}

/* The tiles of one drawBack: their loads, from the first, and the offset of each into the image. */
static unsigned tiles;
static u32 tileOffsets[MAX_LOADS / 2];

/* Whether the n tiles from load `first` read the image at `base`, one tile at each offset. */
static int tilesAt(unsigned first, u32 base) {
    if (first + tiles > loadCount) return 0;
    for (unsigned i = 0; i < tiles; i++)
        if (loads[first + i] != base + tileOffsets[i]) return 0;
    return 1;
}

/* Whether the payload holds the surface's bytes at a load address, as the big-endian halfwords the RDP reads. */
static int payloadHolds(u32 address, const u16 *surface) {
    if (address < SCRATCH || address - SCRATCH + BYTES > payloadBytes) return 0;
    const uint8_t *p = payload + (address - SCRATCH);
    for (unsigned j = 0; j < W * H; j++)
        if ((u16)(p[2 * j] << 8 | p[2 * j + 1]) != surface[j]) return 0;
    return 1;
}

/* Whether the rectangles of the last task that read the image at `base` are screen_drawImage's 1:1 tiles over
   columns first to last - 1 of every row band: each texel lands on its own column, and the bands cover the image's
   rows once. */
static int rectsCover(u32 base, u32 first, u32 last) {
    unsigned n = 0, rows = 0;
    for (unsigned i = 0; i < rectCount; i++) {
        const Rect *r = &rects[i];
        if (r->image - base >= BYTES) continue;
        n++;
        if (r->dsdx != 1 << 10 || r->dtdy != 1 << 10 || r->s != r->ulx * 8 || r->t != r->uly * 8) return 0;
        if (r->ulx < first * 4 || r->lrx > last * 4 || r->lrx <= r->ulx) return 0;
        /* A band starts at the first column and ends at the last, and its tiles join. */
        if (r->ulx == first * 4) rows += (r->lry - r->uly) / 4;
        else if (i == 0 || rects[i - 1].lrx != r->ulx || rects[i - 1].uly != r->uly) return 0;
        if (r->lrx != last * 4 && (i + 1 == rectCount || rects[i + 1].ulx != r->lrx)) return 0;
    }
    return n && rows == H;
}

/* Whether the stretch anchors of the last task are exactly the rectangles that read the image at `base`, and no
   other anchor exists. */
static int stretchedAt(u32 base) {
    unsigned n = 0;
    if (otherAnchors) return 0;
    for (unsigned i = 0; i < rectCount; i++) {
        if (rects[i].image - base >= BYTES) continue;
        if (n >= stretchCount || stretched[n] != rects[i].index) return 0;
        n++;
    }
    return n && n == stretchCount;
}

static int noAnchors(void) {
    return !stretchCount && !otherAnchors;
}

int main(void) {
    host_mapFixed(PORT_RAM_BASE, PORT_RAM_SIZE, 3, "play surfaces RAM");
    gHeapEnd = PORT_RAM_BASE + 0x400000;
    heap_init();
    gLoadedUcode = 4;
    gUcodeData = gUcodeText + 1;
    gScreenWidth = W;
    gScreenHeight = H;
    for (int b = 0; b < 2; b++) gFramebuffers[b] = allocate_memory(BYTES, 1, 2, 0);
    gZBuffer = allocate_memory(BYTES, 1, 2, 0);
    gScreenCopy = allocate_memory(BYTES, 1, 2, 0);
    list = allocate_memory(2048 * sizeof(Gfx), 1, 2, 0);
    for (unsigned i = 0; i < W * H; i++) gFramebuffers[0][i] = (u16)((i * 2654435761u >> 16) | 1);

    /* The first paused frame: the GPU copies the last picture into gZBuffer and draws it back. Every load comes
       from RT64's own surfaces. */
    Gfx *p = copyInto(begin(), gZBuffer);
    p = drawBack(p, gZBuffer);
    run(p);
    EXPECT(!memcmp(gZBuffer, gFramebuffers[0], BYTES));
    tiles = loadCount / 2;
    EXPECT(tiles > 8 && loadCount == 2 * tiles && tiles <= MAX_LOADS / 2);
    for (unsigned i = 0; i < tiles; i++) tileOffsets[i] = loads[i] - SLOT;
    EXPECT(tilesAt(0, SLOT) && tilesAt(tiles, 3 * SLOT) && payloadBytes < BYTES);

    /* No CPU change: the next frame still draws RT64's copy. */
    run(drawBack(begin(), gZBuffer));
    EXPECT(loadCount == tiles && tilesAt(0, 3 * SLOT) && payloadBytes < BYTES);

    /* The CPU blurs gZBuffer between two tasks. Every tile must load the blurred bytes, from one copy. */
    static u16 sharp[W * H];
    memcpy(sharp, gZBuffer, BYTES);
    screen_blurImage(gZBuffer);
    EXPECT(memcmp(sharp, gZBuffer, BYTES));
    run(drawBack(begin(), gZBuffer));
    EXPECT(loadCount == tiles && tilesAt(0, loads[0]) && payloadHolds(loads[0], gZBuffer));
    EXPECT(payloadBytes < 2 * BYTES);
    /* At 4:3 the rectangles keep the game's words: the whole image, 1:1, with no anchor. */
    EXPECT(rectCount == tiles && rectsCover(loads[0], 0, W) && noAnchors());

    /* The blurred image stays in RDRAM after the last blur. RT64's copy is still the sharp one. */
    run(drawBack(begin(), gZBuffer));
    EXPECT(loadCount == tiles && tilesAt(0, loads[0]) && payloadHolds(loads[0], gZBuffer));
    EXPECT(payloadBytes < 2 * BYTES);

    /* The frame echo: the GPU copies the picture into gScreenCopy and draws it back from RT64's copy. */
    run(drawBack(copyInto(begin(), gScreenCopy), gScreenCopy));
    EXPECT(!memcmp(gScreenCopy, gFramebuffers[0], BYTES));
    EXPECT(loadCount == 2 * tiles && tilesAt(0, SLOT) && tilesAt(tiles, COPY_SLOT));

    /* The CPU changes both surfaces before the next task, which draws both. Each reaches the payload once. */
    screen_blurImage(gZBuffer);
    screen_blurImage(gScreenCopy);
    EXPECT(memcmp(gScreenCopy, gFramebuffers[0], BYTES));
    run(drawBack(drawBack(begin(), gZBuffer), gScreenCopy));
    u32 zbase = loads[0], copyBase = loads[tiles];
    EXPECT(loadCount == 2 * tiles && tilesAt(0, zbase) && tilesAt(tiles, copyBase) && zbase != copyBase);
    EXPECT(payloadHolds(zbase, gZBuffer) && payloadHolds(copyBase, gScreenCopy));
    EXPECT(payloadBytes < 3 * BYTES);

    /* A GPU draw into gScreenCopy makes its RT64 copy current again. gZBuffer still comes from the payload. */
    run(drawBack(drawBack(copyInto(begin(), gScreenCopy), gZBuffer), gScreenCopy));
    EXPECT(loadCount == 3 * tiles && tilesAt(0, SLOT) && tilesAt(2 * tiles, COPY_SLOT));
    EXPECT(tilesAt(tiles, loads[tiles]) && payloadHolds(loads[tiles], gZBuffer) && payloadBytes < 2 * BYTES);

    /* A GPU draw into gZBuffer makes RT64's copy current again (the next pause starts with this copy). */
    run(drawBack(copyInto(begin(), gZBuffer), gZBuffer));
    EXPECT(loadCount == 2 * tiles && tilesAt(0, SLOT) && tilesAt(tiles, 3 * SLOT));
    run(drawBack(begin(), gZBuffer));
    EXPECT(loadCount == tiles && tilesAt(0, 3 * SLOT) && payloadBytes < BYTES);

    /* One task loads a changed surface, draws into it, then loads it again: the first draw reads the payload, the
       second RT64's copy. */
    screen_blurImage(gZBuffer);
    static u16 blurred[W * H];
    memcpy(blurred, gZBuffer, BYTES);
    run(drawBack(copyInto(drawBack(begin(), gZBuffer), gZBuffer), gZBuffer));
    EXPECT(loadCount == 3 * tiles && tilesAt(0, loads[0]) && payloadHolds(loads[0], blurred));
    EXPECT(tilesAt(tiles, SLOT) && tilesAt(2 * tiles, 3 * SLOT));

    /* Wide play. */
    wide_start(1, 146, 81);
    EXPECT(wide_enabled());
    /* The first paused frame draws RT64's own copy, with the game's words and no anchor. */
    run(drawBack(copyInto(begin(), gZBuffer), gZBuffer));
    EXPECT(loadCount == 2 * tiles && tilesAt(tiles, 3 * SLOT));
    EXPECT(rectsCover(SLOT, 0, W) && rectsCover(3 * SLOT, 0, W) && noAnchors());
    /* A blurred frame: every rectangle that reads the payload keeps the game's words over the whole image and gets
       a stretch anchor. */
    screen_blurImage(gZBuffer);
    run(drawBack(begin(), gZBuffer));
    EXPECT(loadCount == tiles && tilesAt(0, loads[0]) && payloadHolds(loads[0], gZBuffer));
    EXPECT(rectCount == tiles && rectsCover(loads[0], 0, W) && stretchedAt(loads[0]));
    /* Both changed surfaces in one task, as at the start of a frame echo: each rectangle onto the screen is
       stretched. */
    screen_blurImage(gZBuffer);
    screen_blurImage(gScreenCopy);
    run(drawBack(drawBack(begin(), gZBuffer), gScreenCopy));
    EXPECT(loadCount == 2 * tiles && rectCount == 2 * tiles && stretchCount == 2 * tiles && !otherAnchors);
    EXPECT(rectsCover(loads[0], 0, W) && rectsCover(loads[tiles], 0, W));
    /* The same rectangles into another image than the screen keep the game's words and get no anchor. */
    screen_blurImage(gZBuffer);
    Gfx *p2 = begin();
    gDPSetColorImage(p2++, G_IM_FMT_RGBA, G_IM_SIZ_16b, W, word(gScreenCopy));
    run(screen_drawImage(p2, gZBuffer, 0, 1));
    EXPECT(loadCount == tiles && payloadHolds(loads[0], gZBuffer) && rectsCover(loads[0], 0, W) && noAnchors());
    /* RT64's copy again after a GPU draw into gZBuffer: the game's words and no anchor. */
    run(drawBack(copyInto(begin(), gZBuffer), gZBuffer));
    EXPECT(tilesAt(tiles, 3 * SLOT) && rectsCover(3 * SLOT, 0, W) && noAnchors());
    wide_start(0, 146, 81);
    EXPECT(!wide_enabled());
    return 0;
}
