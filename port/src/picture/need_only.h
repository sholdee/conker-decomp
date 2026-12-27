/* In RT64 play the player sees the picture of RT64. The game reads only the depth of the software picture, and its
   coverage decides some depth tests. So a task whose color nobody reads draws only the depth, the coverage and its high
   bit in the color word, and skips each pixel that changes none of them. Included by picture.c only.

   These tasks still draw the full picture: while the game is paused or asks for the pause (the frozen picture), with a
   screen effect (lens, grey screen, mosaic), in a cutscene whose script can start the grey screen or the mosaic, and
   when the display list reads a framebuffer, uses the frame copy (tint, frame echo) or the carried memory color
   (raster.h), draws into both framebuffers or none, or is in an image itself. Two more cases are full pictures: a draw
   before the list names its target, if the task before left a target that is not one of the two framebuffers, and a draw
   with a depth image that is not gZBuffer, also if the task before left it.
   N64 mode and the strict program do not hold this code. An oracle replay (PORT_ORACLE_REPLAY), a comparison with RT64
   (CONKER_LIVE_COMPARE), an AV capture, PORT_PICTURE_HASH and PORT_LIVE_VIDEO_FD draw the full picture, because they
   check the color or write it to a file.
   CONKER_FULL_PICTURE=1 always draws it. CONKER_FULL_PICTURE=0 skips the color in the replay too, with a test library
   in place of RT64. With the comparison, which RT64 itself needs for a replay, 0 is an error, because a picture
   without color is no reference for RT64's picture.
   The name starts with CONKER_, because the launcher removes each PORT_ variable.

   A framebuffer always holds real color. A task without color leaves there the color of the last full picture and
   writes only bit 0 of each word. So the game's CPU code never sees anything else. The places that it touches a
   framebuffer from are in tests/framebuffer_uses.tsv.

   The lost pixels. A task paints over the picture before it. Where it paints nothing, or blends, that picture stays
   visible. So a pixel whose color was left out is lost until a task surely paints over it. Each task without color
   first keeps a copy of all that it reads (redraw.h). The task is then drawn again from the copy, and the lost pixels
   take their color from it (needColor):
   - before a full picture, for each framebuffer that its list names. The other one stays as it is, with its copy;
   - before the CPU draws a screen effect into a framebuffer;
   - after a task without color that left lost pixels open. Their color also goes into the copy of this task. So each
     copy starts from the right colors, and the last copy of a framebuffer is always enough.
   A redraw writes only into its copy. The live framebuffer gets the color bits of the lost pixels, and no other memory
   of the game changes. Each redraw must end as its task did (redrawSame). If one does not, the port draws the task
   again from the same copy, with each pixel. Only a redraw that ends as its task did gives colors. In both cases, the
   log says so, the port draws the task that it has in full, and each later picture is full.

   RT64 keeps its own picture and a copy of the game's bytes. It takes only the pixels of a CPU write that differ from
   that copy. After a task without color, the old real color in the copy would hide a write of the same color, as black
   over black after a level change. So RT64 gets a fixed pattern in its copy (port_needTaken), and port_needPicture
   makes each later picture for RT64: a pixel that the CPU did not change keeps the value of the copy, and a changed one
   differs from it. The CPU can also write the color that a pixel already has. The two routines that do it in play
   report themselves: boot_clearFramebuffers and colourfb_toGreyscale (the __wrap_ functions below). No pixel of the
   pattern has a value that these two write: a clear sets bit 0, and the pattern has neither bit 0 nor a grey color.

   Known limits:
   - The mosaic can start on a picture without color if the first frame of its cutscene is a slow one (map 20 scene 21).
     It reads the right colors. Where it writes the color that a pixel already has, RT64 keeps its own pixel.
   - Any other CPU write of the color that the framebuffer already holds is not seen. No code in play does that.
   - If the CPU changes a part of a picture without color, the display shows it, and the CPU then writes the old color
     back, RT64 gets the pattern at these pixels until the next task. No code in play does that.
   - If any other CPU write gives a pixel exactly the value of the pattern, RT64 gets this pixel with another bit 0. The
     color is right. In play, this can happen only with the mosaic above.
   - If the second redraw does not end as its task did either, the lost pixels keep an older color. No run did this
     without a planted error. */
#include "conker/cutscene.h"
#include "conker/effect.h"
#include "conker/colourfb.h"

extern u8 gPauseRequested __attribute__((weak)), gPaused __attribute__((weak));
extern EffectHeader *gObjectLists[2][OBJ_TYPE_COUNT] __attribute__((weak));
extern SeqEvent *gSeqEventTracks[2][30] __attribute__((weak));
extern s32 level, gShadowTex;

enum { NEED_PIXELS = 1024 * 512 };
enum { GREY_NEW = 1, GREY_TAKEN };
enum { NEED_FULL = -1 };
static struct {
    int on;         /* -1: not read yet */
    int skipped[2]; /* the last task that drew into the framebuffer skipped its color */
    int cleared[2]; /* after that, the CPU wrote every pixel of it */
    int greyed[2];  /* after that, the CPU made it grey: GREY_NEW, then GREY_TAKEN when RT64 has the grey picture */
    int grey[2];    /* RT64 has the grey of its copy, also when the CPU clears the framebuffer or makes it grey again */
    int unseen;     /* one of these two happened since the last task */
    u16 *real[2];   /* the framebuffer at the end of that task */
    Redraw copies[3];
    int last[2], spare;  /* the copies of the last task without color of each framebuffer, and the next copy */
    int slot;            /* the framebuffer of the task that skips the color */
    u8 lost[2][NEED_PIXELS];  /* the color of the pixel is only in the last copy */
    u8 marks[NEED_PIXELS];    /* what the running task does with each pixel (raster.h) */
    unsigned carried;    /* tasks that are full for the carried memory color */
    int broken;          /* a redraw did not end as its task did */
} need = {.on = -1, .last = {0, 1}, .spare = 2};

static unsigned needPixels(void) {
    unsigned n = gScreenWidth > 0 && gScreenHeight > 0 ? (unsigned)gScreenWidth * (unsigned)gScreenHeight : 0;
    return n <= NEED_PIXELS ? n : 0;
}

/* colourfb_toGreyscale for one pixel. */
static u16 needGrey(u16 pixel) {
    unsigned green = pixel & 0x7c0;
    return (u16)((pixel & 0x7c1) | green << 5 | green >> 5);
}

static u16 needPattern(unsigned i) {
    u16 color = (u16)((i * 40503u ^ i >> 4) & 0xfffe);
    return color == needGrey(color) ? color ^ 0x0800 : color;
}

/* The slot of the framebuffer that holds address, or -1. */
static int needSlot(u32 address) {
    for (int i = 0; i < 2; i++)
        if (gFramebuffers[i] && address - (u32)(uintptr_t)gFramebuffers[i] < needPixels() * 2) return i;
    return -1;
}

#ifdef PORT_NEED_GUARD
/* The test programs keep what a task without color left, and compare it with each redraw: the depth, the coverage, the
   noise word, the registers and texture memory do not depend on the color. */
static void needGuardKeep(Redraw *r, const PictureState *s) {
    unsigned n = needPixels();
    u32 depth = ((u32)(uintptr_t)gZBuffer - PORT_RAM_BASE) / 2;
    u32 color = ((u32)(uintptr_t)gFramebuffers[need.slot] - PORT_RAM_BASE) / 2;
    if (!r->end) r->end = host_bufAlloc(NEED_PIXELS * 6);
    if (gZBuffer) {
        memcpy(r->end, gZBuffer, n * 2);
        memcpy(r->end + n * 2, hiddenCoverage + depth, n);
    }
    memcpy(r->end + n * 3, hiddenCoverage + color, n);
    memcpy(r->end + n * 4, gFramebuffers[need.slot], n * 2);
    r->endState = *s;
}

/* A test sets these: so many of the next redraws stop too early, after so many draws into a framebuffer (redrawStops).
   A negative port_needFaultAfter plants another error (redraw.h). */
int port_needFault, port_needFaultAfter;
int port_needClipped; /* the redraws of the running task with a box (needGuardBoxes) */

static void needGuard(const Redraw *r, const int box[4]) {
    const int whole[4] = {0, 0, gScreenWidth, gScreenHeight};
    if (!box) box = whole;
    unsigned n = needPixels(), bad = 0;
    const u16 *depth = (const u16 *)r->end, *color = (const u16 *)(r->end + n * 4);
    const u8 *hidden = r->hidden + ((u32)(uintptr_t)r->depth - PORT_RAM_BASE) / 2;
    const u8 *coverage = r->hidden + ((u32)(uintptr_t)r->framebuffers[r->slot] - PORT_RAM_BASE) / 2;
    for (int y = box[1]; y < box[3]; y++) {
        for (int x = box[0]; x < box[2]; x++) {
            unsigned i = (unsigned)(y * gScreenWidth + x);
            bad += (r->depth && (r->depth[i] != depth[i] || hidden[i] != r->end[n * 2 + i])) ||
                   coverage[i] != r->end[n * 3 + i] || ((r->framebuffers[r->slot][i] ^ color[i]) & 1);
        }
    }
    if (bad) port_fatal("redraw: %u pixels with another depth or coverage", bad);
    if (r->noise.seed != r->endNoise.seed) port_fatal("redraw: another noise word");
    if (r->answerNext != r->answerCount) port_fatal("redraw: %u of %u answers", r->answerNext, r->answerCount);
    if (r->state.pc != r->endCommand) port_fatal("redraw: another last command");
    const PictureState *a = &r->state, *b = &r->endState;
    if (memcmp(&a->texture, &b->texture, sizeof(a->texture)) ||
        memcmp(&a->geometry, &b->geometry, sizeof(a->geometry)) ||
        a->modeHigh != b->modeHigh || a->modeLow != b->modeLow || a->combineHigh != b->combineHigh ||
        a->combineLow != b->combineLow || a->primitive != b->primitive || a->environment != b->environment ||
        a->fill != b->fill || a->fog != b->fog || a->blend != b->blend || a->right != b->right ||
        a->bottom != b->bottom)
        port_fatal("redraw: other registers");
}
#endif

#ifdef PORT_NEED_GUARD
/* The images of a copy: the RAM, the hidden bits and the shadow image. */
static void guardImages(const Redraw *r, u8 *images) {
    u32 shadow = (u32)gShadowTex;
    memcpy(images, redrawAt(r, PORT_RAM_BASE), PORT_RAM_SIZE);
    memcpy(images + PORT_RAM_SIZE, r->hidden, PORT_RAM_SIZE / 2);
    if (shadow && r->pages[shadow / REDRAW_PAGE])
        memcpy(images + PORT_RAM_SIZE * 3 / 2, redrawAt(r, shadow), PORT_SHADOW_BYTES);
    else memset(images + PORT_RAM_SIZE * 3 / 2, 0, PORT_SHADOW_BYTES);
}

enum { GUARD_BYTES = PORT_RAM_SIZE * 3 / 2 + PORT_SHADOW_BYTES };

static void guardBack(Redraw *r, const u8 *before, const Redraw *task) {
    static u8 *now;
    if (!now) now = host_bufAlloc(GUARD_BYTES);
    redraw_back(r);
    guardImages(r, now);
    if (memcmp(now, before, GUARD_BYTES) || memcmp(r, task, sizeof(*r)))
        port_fatal("redraw: the copy is not as it was before");
}

/* A redraw with a box and one without it leave the same, but for the pixels of the framebuffer and the depth image
   outside the box. whole, end: what the one without a box left. */
static void guardClip(const Redraw *r, const int box[4], u8 *whole, const Redraw *end) {
    static u8 *clip;
    if (!clip) clip = host_bufAlloc(GUARD_BYTES);
    guardImages(r, clip);
    u32 images[2] = {(u32)(uintptr_t)r->framebuffers[r->slot] - PORT_RAM_BASE,
                     (u32)(uintptr_t)r->depth - PORT_RAM_BASE};
    for (int y = 0; y < gScreenHeight; y++) {
        for (int x = 0; x < gScreenWidth; x++) {
            if (x >= box[0] && x < box[2] && y >= box[1] && y < box[3]) continue;
            for (int k = 0; k < 1 + (r->depth != NULL); k++) {
                u32 at = images[k] + (u32)(y * gScreenWidth + x) * 2, hidden = PORT_RAM_SIZE + at / 2;
                memcpy(whole + at, clip + at, 2);
                whole[hidden] = clip[hidden];
            }
        }
    }
    if (memcmp(clip, whole, GUARD_BYTES)) port_fatal("redraw: the box changes a pixel in it or another image");
    if (r->noise.seed != end->noise.seed || r->answerNext != end->answerNext || r->state.pc != end->state.pc ||
        memcmp(&r->state.texture, &end->state.texture, sizeof(end->state.texture)) ||
        memcmp(&r->state.geometry, &end->state.geometry, sizeof(end->state.geometry)))
        port_fatal("redraw: the box changes the end of the task");
}

/* The test programs go back after each redraw, compare the copy with the one from before it, and draw again. With a
   box, they also draw the task without one, and compare the two. */
static void needGuardBack(Redraw *r, const int box[4], const u8 *before, const Redraw *task) {
    static u8 *whole;
    static Redraw end;
    int fault = port_needFault;
    guardBack(r, before, task);
    port_needFault = 0;
    if (box) {
        if (!whole) whole = host_bufAlloc(GUARD_BYTES);
        redraw_draw(r, NULL);
        guardImages(r, whole);
        end = *r;
        guardBack(r, before, task);
    }
    redraw_draw(r, box);
    if (box) guardClip(r, box, whole, &end);
    port_needFault = fault;
}
#endif

/* Draws a task again. The first redraw is right in box, the second one everywhere. Returns 0 if both do not end as the
   task did. */
static int needDrawAgain(Redraw *r, const int box[4]) {
    for (int i = 0; i < 2; i++) {
        const int *in = i || r->whole ? NULL : box;
        if (i) redraw_back(r);
#ifdef PORT_NEED_GUARD
        static u8 *before;
        static Redraw task;
        int planted = port_needFault;
        port_needClipped += r == saving && in;
        if (!before) before = host_bufAlloc(GUARD_BYTES);
        guardImages(r, before);
        task = *r;
#endif
        redraw_draw(r, in);
#ifdef PORT_NEED_GUARD
        if (port_needFault == planted) {
            needGuardBack(r, in, before, &task);
            needGuard(r, in);
        }
#endif
        if (redrawSame(r)) return 1;
        need.broken = 1;
    }
    port_log("software picture: a second redraw did not end as its task did. Its pixels keep an older color (level %d)",
             level);
    return 0;
}

#ifdef PORT_NEED_GUARD
/* A test sets port_needBoxes: so many redraws of each task without color, each with another box. The guards above
   compare them. port_needWhole counts the tasks without color by the reason why a redraw is whole (0: it has a box). */
int port_needBoxes;
unsigned port_needWhole[16];

static void needGuardBoxes(Redraw *r) {
    static u32 seed = 1;
    port_needWhole[r->whole]++;
    for (int i = 0; i < port_needBoxes; i++) {
        int box[4], size[2] = {gScreenWidth, gScreenHeight};
        for (int k = 0; k < 2; k++) {
            seed = seed * 1664525 + 1013904223;
            int first = (int)((seed >> 8) % (u32)size[k]), most = seed >> 28 < 6 ? 3 : size[k];
            seed = seed * 1664525 + 1013904223;
            int end = first + 1 + (int)((seed >> 8) % (u32)most);
            box[k] = seed >> 28 < 3 ? 0 : first;
            box[k + 2] = end < size[k] ? end : size[k];
        }
        needDrawAgain(r, box);
        redraw_back(r);
    }
}
#endif

/* Gives lost pixels of a framebuffer their color: draws its last task without color again. all: each lost pixel.
   Else those that the running task (saving) left open. */
static void needColor(int slot, int all) {
    unsigned n = needPixels();
    int width = gScreenWidth, box[4] = {width, gScreenHeight, 0, 0};
    u8 *lost = need.lost[slot];
    for (unsigned i = 0; i < n; i++) {
        if (!lost[i] || (!all && (need.marks[i] & PORT_NEED_COVERED))) continue;
        int x = (int)i % width, y = (int)i / width;
        if (x < box[0]) box[0] = x;
        if (y < box[1]) box[1] = y;
        if (x >= box[2]) box[2] = x + 1;
        box[3] = y + 1;
    }
    if (!box[3]) return;
    Redraw *r = &need.copies[need.last[slot]];
    int right = needDrawAgain(r, box);
    for (int y = box[1]; y < box[3]; y++) {
        for (unsigned i = (unsigned)(y * width + box[0]); i < (unsigned)(y * width + box[2]); i++) {
            if (!lost[i] || (!all && (need.marks[i] & PORT_NEED_COVERED))) continue;
            lost[i] = 0;
            if (!right) continue;
            u16 *live = &gFramebuffers[slot][i], *real = &need.real[slot][i];
            u16 *before = all ? live : &saving->framebuffers[slot][i];
            if ((*before ^ *real) & 0xfffe) continue; /* the CPU wrote this pixel after the last task */
            u16 color = r->framebuffers[slot][i] & 0xfffe;
            *live = color | (*live & 1);
            *before = color | (*before & 1);
            if (all) *real = *live;
        }
    }
}

/* After a redraw that did not end as its task did. */
static void needStop(void) {
    if (!need.broken || !need.on) return;
    port_log("software picture: a redraw did not end as its task did. Each picture is full from here (level %d)",
             level);
    needColor(0, 1);
    needColor(1, 1);
    need.on = 0;
    need.slot = NEED_FULL;
}

static int needScreenEffect(void) {
    return &gObjectLists && (gObjectLists[0][OBJ_TYPE_SCREEN_EFFECT] || gObjectLists[1][OBJ_TYPE_SCREEN_EFFECT]);
}

/* The grey screen and the mosaic start from an event of a cutscene's script (cutscene_handleEvent2: type 5, value 0x65
   with the parameters 0 and 11, and value 0x60 with 0). The game runs the next frame before the scheduler finishes this
   picture, so an effect of that frame reads this picture. So every picture of a cutscene with such an event is full. */
static int needScript(void) {
    static struct { SeqEvent *track; s32 level; u16 count; u8 id; int found; } seen[2];
    int found = 0;
    if (!&gSeqEventTracks) return 0;
    for (int scene = 0; scene < 2; scene++) {
        if (gCutsceneStates[scene] != 1 || !gSeqTrackEventCounts[scene]) continue;
        SeqEvent *first = gSeqEventTracks[scene][0];
        u16 count = gSeqTrackEventCounts[scene][0];
        if (seen[scene].track != first || seen[scene].count != count ||
            seen[scene].id != gCutsceneIds[scene] || seen[scene].level != level) {
            seen[scene].track = first;
            seen[scene].count = count;
            seen[scene].id = gCutsceneIds[scene];
            seen[scene].level = level;
            seen[scene].found = 0;
            for (unsigned t = 0; t < 30 && t < gSeqTrackCounts[scene]; t++) {
                const SeqEvent *event = gSeqEventTracks[scene][t];
                for (unsigned i = 4; event && i < gSeqTrackEventCounts[scene][t]; i++)
                    seen[scene].found |= event[i].type == 5 && !event[i].u.cmd.unk4 &&
                        ((u8)event[i].value == 0x60 || ((u8)event[i].value == 0x65 && event[i].u.cmd.unk5 == 11));
            }
        }
        found |= seen[scene].found;
    }
    return found;
}

/* The names below: bit 0 for the first framebuffer, bit 1 for the second one. */
static int needName(u32 address) {
    int slot = needSlot(address);
    return slot < 0 ? 0 : 1 << slot;
}

static int needFrameCopy(u32 address) {
    u32 copy = (u32)(uintptr_t)gScreenCopy;
    return copy && address - copy < needPixels() * 2;
}

/* The images that a task can draw into. */
typedef struct {
    u32 at, bytes;
} NeedImage;
enum { NEED_IMAGES = 9 };

static void needImages(NeedImage images[NEED_IMAGES]) {
    u32 screen = needPixels() * 2, row = (((u32)gScreenWidth + 7) & ~7u) * 2;
    images[0] = (NeedImage){(u32)(uintptr_t)gFramebuffers[0], screen};
    images[1] = (NeedImage){(u32)(uintptr_t)gFramebuffers[1], screen};
    images[2] = (NeedImage){(u32)(uintptr_t)gZBuffer, screen};
    images[3] = (NeedImage){(u32)(uintptr_t)gScreenCopy, screen};
    images[4] = (NeedImage){(u32)gShadowTex, PORT_SHADOW_BYTES};
    for (int i = 0; i < 4; i++) images[5 + i] = (NeedImage){(u32)(uintptr_t)port_pictureRowBuffer(i), row};
}

/* Whether these bytes meet one of them. */
static int needImage(const NeedImage images[NEED_IMAGES], u32 address, u32 bytes) {
    for (unsigned i = 0; bytes && i < NEED_IMAGES; i++)
        if (images[i].at && address < images[i].at + images[i].bytes && images[i].at < address + bytes) return 1;
    return 0;
}

/* full: the list loads a framebuffer, uses the frame copy or the carried memory color, or draws into both framebuffers
   or none, or this walk cannot follow it. Else the list draws into framebuffer slot only.
   names: the framebuffers that the list loads or draws into. Both, if this walk cannot follow it. */
typedef struct {
    int full, slot, names;
    int carry; /* a triangle uses the carried memory color */
} NeedScan;

/* A load command of the list from texture. */
static void needScanLoad(NeedScan *scan, const PortTexture *texture, u32 w0, u32 w1) {
    u32 range[2];
    for (int i = 0; i < 2; i++)
        if (redrawReads(texture, w0, w1, gFramebuffers[i], range)) scan->names |= 1 << i, scan->full = 1;
    if (redrawReads(texture, w0, w1, gScreenCopy, range)) scan->full = 1;
}

/* If the lists or the data of the geometry are in an image, this walk cannot follow them: they can have an older color,
   and the task can change them. The image and the target that the task before left count too, if the list uses them
   before it names its own. If that target is no framebuffer, the walk cannot follow either: it can be a row that no
   camera has now, and the copy does not hold the coverage of each image. The same goes for a depth image that is not
   gZBuffer: a sprite reads it in each mode. Only the segments of state change. */
static NeedScan needScan(PictureState *s, const Gfx *list, u32 bytes) {
    static const NeedScan unknown = {.full = 1, .slot = NEED_FULL, .names = 3};
    ListFrame stack[PORT_LIST_DEPTH];
    PictureState mode = {.modeHigh = s->modeHigh, .modeLow = s->modeLow};
    unsigned depth = 0, budget = PORT_RAM_SIZE / sizeof(Gfx), named = 0;
    NeedScan scan = {.slot = NEED_FULL};
    NeedImage images[NEED_IMAGES];
    needImages(images);
    int oldTarget = needName((u32)(uintptr_t)s->target);
    u32 depthImage = (u32)(uintptr_t)s->depth;
    int oldOther = s->target != gFramebuffers[0] && s->target != gFramebuffers[1];
    scan.names = needName((u32)(uintptr_t)s->depth);
    scan.full = scan.names != 0;
    while (bytes >= sizeof(Gfx) && budget--) {
        if (needImage(images, (u32)(uintptr_t)list, sizeof(Gfx))) return unknown;
        u32 w0 = list->words.w0, w1 = list->words.w1, op = w0 >> 24;
        list++;
        bytes -= sizeof(Gfx);
        /* The game's microcode has 16 more commands for triangles. */
        int triangles = op == G_TRI1 || op == G_TRI2 || op == G_QUAD || (op >= 16 && op < 32);
        if (triangles && !scan.carry && port_rasterCarry(mode.modeHigh, mode.modeLow)) scan.carry = scan.full = 1;
        if (triangles || op == G_TEXRECT || op == G_FILLRECT) {
            if (oldOther || (depthImage && depthImage != (u32)(uintptr_t)gZBuffer)) return unknown;
            scan.names |= oldTarget;
        }
        switch (op) {
        case G_ENDDL:
            if (!depth) {
                /* The names hold more than the target if the list loads a framebuffer or draws into both. */
                if (scan.slot < 0 || scan.names != 1 << scan.slot) scan.full = 1;
                return scan;
            }
            depth--;
            list = stack[depth].next;
            bytes = stack[depth].remaining;
            break;
        case G_DL: {
            u32 address = addressOf(s, w1), push = (w0 >> 16) & 255;
            if (readableBytes(address) < sizeof(Gfx) || (address & 7) || push > 1) return unknown;
            if (!push && depth == PORT_LIST_DEPTH) return unknown;
            if (!push) {
                stack[depth].next = list;
                stack[depth++].remaining = bytes;
            }
            list = (const Gfx *)port_hostPtr(address);
            bytes = readableBytes(address);
            break;
        }
        case G_VTX:
        case G_MTX:
        case G_MOVEMEM:
            if (needImage(images, addressOf(s, w1), port_geometryPayloadSize(w0))) return unknown;
            break;
        case G_RDPHALF_1: /* a microcode load follows its data */
            if (bytes >= sizeof(Gfx) && list->words.w0 >> 24 == G_LOAD_UCODE &&
                needImage(images, w1, (list->words.w0 & 0xfff) + 1)) return unknown;
            break;
        case G_MOVEWORD:
            if (((w0 >> 16) & 255) == G_MW_SEGMENT && command(s, w0, w1)) return unknown;
            break;
        case G_SETOTHERMODE_H:
        case G_SETOTHERMODE_L:
        case G_RDPSETOTHERMODE:
            if (command(&mode, w0, w1)) return unknown;
            break;
        case G_LOADTILE:
        case G_LOADBLOCK:
        case G_LOADTLUT:
            needScanLoad(&scan, named ? &mode.texture : &s->texture, w0, w1);
            /* After a stop of the software picture, the two renderers can hold other images. */
            if (!named) needScanLoad(&scan, &pipeState.texture, w0, w1);
            break;
        case G_SETTIMG:
        case G_SETZIMG: {
            u32 address = addressOf(s, w1);
            scan.names |= needName(address);
            if (needName(address) || needFrameCopy(address)) scan.full = 1;
            if (op == G_SETZIMG) depthImage = address;
            if (op != G_SETTIMG) break;
            port_textureImage(&mode.texture, w0, address);
            named = 1;
            break;
        }
        case G_SETCIMG: {
            u32 address = addressOf(s, w1);
            int into = needSlot(address);
            oldTarget = oldOther = 0;
            if (needFrameCopy(address)) scan.full = 1;
            if (into < 0) break;
            if (address != (u32)(uintptr_t)gFramebuffers[into] || (int)(w0 & 0x3ff) + 1 != gScreenWidth) scan.full = 1;
            scan.names |= 1 << into;
            scan.slot = into;
            break;
        }
        default:
            break;
        }
    }
    return unknown;
}

/* avout.c reports a clear of both framebuffers here, before boot_clearFramebuffers does it. The first clear, at the
   boot, comes from the same source file as the routine and does not pass here. No task ran before it. */
void __real_port_staleWritten(const void *at, unsigned bytes);
void __wrap_port_staleWritten(const void *at, unsigned bytes);
void __wrap_port_staleWritten(const void *at, unsigned bytes) {
    for (int i = 0; i < 2; i++)
        if (at == gFramebuffers[i] && bytes == needPixels() * 2) {
            need.cleared[i] = need.unseen = 1;
            memset(need.lost[i], 0, needPixels());
        }
    __real_port_staleWritten(at, bytes);
}

void __real_colourfb_toGreyscale(void *start, void *end);
void __wrap_colourfb_toGreyscale(void *start, void *end);
void __wrap_colourfb_toGreyscale(void *start, void *end) {
    for (int i = 0; i < 2; i++)
        /* A picture that is grey already does not change. */
        if (start == gFramebuffers[i] && (need.greyed[i] != GREY_TAKEN || need.cleared[i]))
            need.greyed[i] = GREY_NEW, need.unseen = 1;
    __real_colourfb_toGreyscale(start, end);
}

/* Before the lens, the grey screen and the mosaic read the framebuffer. */
void port_needEffects(void *framebuffer) {
    for (int i = 0; i < 2; i++)
        if (framebuffer == gFramebuffers[i] && needScreenEffect()) needColor(i, 1);
    needStop();
}

void __real_colourfb_drawScreenEffects(void *framebuffer);
void __wrap_colourfb_drawScreenEffects(void *framebuffer);
/* Weak: the test program with rt64_reads.c has its own, which calls port_needEffects too. */
__attribute__((weak)) void __wrap_colourfb_drawScreenEffects(void *framebuffer) {
    port_needEffects(framebuffer);
    __real_colourfb_drawScreenEffects(framebuffer);
}

/* The end of a task that has the framebuffer as its target. copy holds its pixels and goes to RT64. */
void port_needTaken(unsigned slot, u16 *copy, unsigned pixels) {
    need.cleared[slot] = need.greyed[slot] = need.grey[slot] = 0;
    need.skipped[slot] = need.slot == (int)slot;
    if (!need.skipped[slot]) return;
    if (!need.real[slot]) need.real[slot] = host_bufAlloc(NEED_PIXELS * 2);
    memcpy(need.real[slot], copy, pixels * 2);
    for (unsigned i = 0; i < pixels; i++) copy[i] = needPattern(i);
}

/* now holds the pixels of the framebuffer, and copy what RT64 got at the end of the last task. Makes now the picture
   for RT64, at the start of a task or, with shown, for the display. Returns whether the CPU changed the framebuffer. */
int port_needPicture(unsigned slot, const u16 *copy, u16 *now, unsigned pixels, int shown) {
    static int told;
    if (!need.skipped[slot]) return memcmp(copy, now, pixels * 2) != 0;
    const u16 *real = need.real[slot];
    int every = need.cleared[slot], changed = 0;
    if (!every && need.greyed[slot] == GREY_NEW) {
        /* In a shown picture, RT64 makes its own picture grey if each pixel is the grey of its copy. If the CPU changed
           more, or the grey picture was never shown, RT64 takes each pixel of the CPU. */
        every = !shown;
        for (unsigned i = 0; !every && i < pixels; i++) every = now[i] != needGrey(real[i]);
        if (!every) need.greyed[slot] = GREY_TAKEN, need.grey[slot] = 1;
    }
    int grey = need.greyed[slot] == GREY_TAKEN;
    unsigned parts = 0;
    for (unsigned i = 0; i < pixels; i++) {
        u16 taken = need.grey[slot] ? needGrey(copy[i]) : copy[i];
        if (!every && now[i] == (grey ? needGrey(real[i]) : real[i])) {
            now[i] = taken;
        } else {
            if (now[i] == taken) now[i] ^= 1; /* no part of the color */
            parts++;
        }
        changed |= now[i] != copy[i];
    }
    if (parts && !need.cleared[slot] && !told) {
        told = 1;
        port_log("software picture: the CPU changed a part of a picture without color (level %d)", level);
    }
    return changed;
}

/* Whether the CPU cleared a framebuffer or made it grey since the last call. The hash of a framebuffer misses it if
   the pixels stay as they were. */
int port_needUnseen(void) {
    int unseen = need.unseen && (need.skipped[0] || need.skipped[1]);
    need.unseen = 0;
    return unseen;
}

static int needOn(void) {
    const char *full = host_getenv("CONKER_FULL_PICTURE");
    if (full && strcmp(full, "0") && strcmp(full, "1")) port_fatal("CONKER_FULL_PICTURE must be 0 or 1");
    if (full && full[0] == '0' && host_getenv("CONKER_LIVE_COMPARE"))
        port_fatal("CONKER_FULL_PICTURE=0 does not go with CONKER_LIVE_COMPARE: the comparison needs the color");
    if (!livePlay() || !port_liveInProcess()) return 0;
    /* These write the color to a file. */
    if (host_getenv("PORT_ORACLE_AV_OUT") || host_getenv("PORT_PICTURE_HASH") || host_getenv("PORT_LIVE_VIDEO_FD"))
        return 0;
    if (full ? full[0] == '1' : host_getenv("PORT_ORACLE_REPLAY") || host_getenv("CONKER_LIVE_COMPARE")) return 0;
    if (!redrawRoom(need.copies, 3)) {
        port_log("software picture: no 4 GB of addresses for a copy, so each picture is full");
        return 0;
    }
    port_log("software picture: without color where nobody reads it");
    return 1;
}

static void needStart(PictureState *s, const Gfx *list, u32 bytes) {
    if (need.on < 0) need.on = needOn();
    need.slot = NEED_FULL;
    if (!need.on) return;
    NeedScan scan = needScan(s, list, bytes);
    s->segments = 0;
    int reader = s->written || port_devReplay() || (&gPaused && (gPaused || gPauseRequested)) || needScreenEffect() ||
                 needScript();
    if (!reader && !scan.full) {
        need.slot = scan.slot;
        memset(need.marks, 0, needPixels());
        redrawSave(&need.copies[need.spare], need.slot, s, list, bytes);
        return;
    }
    if (!reader && scan.carry) {
        need.carried++; /* in the log at 1, 2, 4, 8 and so on */
        if (!(need.carried & (need.carried - 1)))
            port_log("software picture: %u tasks in full for the carried memory color (level %d)", need.carried, level);
    }
    for (int i = 0; i < 2; i++)
        if (scan.names >> i & 1) needColor(i, 1);
    needStop();
}

/* The end of a task, before its result goes to RT64. */
static void needEnd(const PictureState *s) {
    if (!saving) return;
    int last = need.last[need.slot];
    redrawEnd(saving, s);
#ifdef PORT_NEED_GUARD
    needGuardKeep(saving, s);
    needGuardBoxes(saving);
#endif
    needColor(need.slot, 0);
    for (unsigned i = 0; i < needPixels(); i++) need.lost[need.slot][i] |= need.marks[i] & PORT_NEED_DRAWN;
    need.last[need.slot] = need.spare;
    need.spare = last;
    saving = NULL;
    /* needColor takes a difference from this for a write of the CPU, and none can come while a task runs. */
    if (need.broken) memcpy(need.real[need.slot], gFramebuffers[need.slot], needPixels() * 2);
    needStop();
}

/* Before each draw. The marks of the current target (raster.h) if the draw skips the color, or NULL. */
static u8 *needDraw(PictureState *s) {
    if (need.on <= 0 || !s->target || s->shadow) return NULL;
    int slot = s->target == gFramebuffers[0] ? 0 : s->target == gFramebuffers[1] ? 1 : -1;
    if (slot < 0) return NULL;
    return need.slot == slot ? need.marks : NULL;
}

/* The scan before the task finds each load from a framebuffer, so this message shows a hole in it. */
static void needLoad(const PortTexture *texture, u32 w0, u32 w1) {
    static int told;
    u32 range[2];
    if (told || need.on <= 0 || need.slot < 0) return;
    if (!redrawReads(texture, w0, w1, gFramebuffers[0], range) &&
        !redrawReads(texture, w0, w1, gFramebuffers[1], range)) return;
    told = 1;
    port_log("software picture: a texture load from a framebuffer in a task without color (level %d)", level);
}
