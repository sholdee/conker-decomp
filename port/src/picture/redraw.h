/* A picture task that the software picture can draw again later, from a copy of all that the task reads (need_only.h).

   redrawSave copies the RAM, the hidden bits, the registers and texture memory before the task. The walker asks other
   files about addresses (the size of a linked object, the microcode, the shadow image), and the game can change what
   they look at. So the copy also records each answer in order, and the pages of each object outside the RAM.
   picture_redraw.c is picture.c compiled again: it takes the copy in place of the live memory and the
   answers in place of the questions.

   A copy has 4 GB of host addresses of its own (play_window.h), so only a 64-bit program can skip the color. The task's
   address word w is at base + w, so the low 32 bits of a pointer into the copy are the N64 address, as the walker needs
   them. Only the pages in use have memory.
   The carried memory color (raster.h) is not in the copy, because a task that uses it draws in full.

   The clip. A redraw needs the colors of a box only, so its triangles and sprites leave out the pixels of the
   framebuffer outside it, with their coverage and depth. Only a draw into a framebuffer in its own width does this
   (redrawClip). Such a pixel matters only if something reads it later. These are all reads of the software picture
   (tests/picture_reads.tsv counts them):
   - the lists, the data of the geometry commands and of a microcode. If they are in an image that a task can draw into,
     the picture is full (needScan);
   - a load of a texture or a palette. From a framebuffer or the frame copy: the picture is full. From the depth image:
     each camera of the game loads one row for the CPU, and each draw draws this row in its whole width (depthRows).
     This counts for a draw without depth too: it changes the coverage, and the depth test of a later draw reads that.
     After a load of more rows, the redraw is whole: it draws each pixel. The other images are drawn whole;
   - the color, the coverage and the depth of the pixel that a draw changes. In the framebuffer, that is the same pixel.
     A draw into another image, or in another width, finds the depth of another pixel. If its mode has a depth, the
     redraw is whole;
   - what the pixel before left: a draw that uses the noise word or the combined color is never clipped. With the
     carried memory color, the picture is full;
   - a texel that is not known (picture_texture.h): the software picture stops only if a pixel shows it. After a load of
     one, or a stop, the redraw is whole.
   The first draw of the task finds what makes a redraw whole. All this needs that the framebuffers and the depth image
   do not overlap: the game allocates three blocks (screenmodes.c).
   Included by picture.c only, after PictureState. */
#include "play_window.h"

enum { WHOLE_STOP = 1, WHOLE_TEXEL = 2, WHOLE_ROWS = 4, WHOLE_DEPTH = 8 };

typedef struct {
    uintptr_t base;
    u8 *hidden;
    u32 *pages;    /* for each 4 KiB page: the last task whose copy holds it */
    u32 *answers;
    unsigned answerCount, answerRoom, answerNext;
    unsigned depthLoads; /* the texture loads from the depth image that the redraw has still to do */
    int depthRows[2];    /* the first row and the end of the rows that they read */
    int whole;           /* why a redraw draws each pixel (above), or 0 */
    int slot;            /* the framebuffer that the task draws into */
    u32 list, bytes;
    u16 *framebuffers[2], *depth, *screenCopy; /* in this copy */
    PortRasterNoise noise;
    PictureState state;
    PortRasterNoise endNoise; /* at the end of the task */
    u32 endCommand;           /* the address of its last command */
#ifdef PORT_NEED_GUARD
    u8 *end;       /* what the task left (needGuard) */
    PictureState endState;
#endif
} Redraw;

/* Draws the task of r again. It writes only into the copy, so a second redraw needs redraw_back before it.
   The colors are right in box (left, top, right, bottom), or everywhere if box is NULL or the task needs the whole
   picture. */
void redraw_draw(Redraw *r, const int box[4]);
/* Makes the copy as it was before the last redraw. */
void redraw_back(Redraw *r);

static inline void *redrawAt(const Redraw *r, u32 word) {
    return word ? (void *)(r->base + word) : NULL;
}

/* Whether a load command reads a part of image, which has the size of the screen. range: the first and the last byte of
   the image that it reads. */
static int redrawReads(const PortTexture *texture, u32 w0, u32 w1, const u16 *image, u32 range[2]) {
    u32 start = (u32)(uintptr_t)image, first = texture->address, last = first;
    if (!start || !first || gScreenWidth <= 0 || gScreenHeight <= 0) return 0;
    if (w0 >> 24 == G_LOADTILE) {
        first += (((w0 & 4095) / 4) * texture->width + ((w0 >> 12) & 4095) / 4) * 2;
        last += (((w1 & 4095) / 4) * texture->width + ((w1 >> 12) & 4095) / 4) * 2 + 1;
    } else {
        last += port_textureLoadBytes(texture, w0, w1, PORT_TEXTURE_NATIVE16) - 1;
    }
    u32 end = start + (u32)gScreenWidth * (u32)gScreenHeight * 2 - 1;
    if (last < first || last < start || first > end) return 0;
    range[0] = first > start ? first - start : 0;
    range[1] = (last < end ? last : end) - start;
    return 1;
}

#ifdef PORT_REDRAW
static Redraw *redraw;
static const int *redrawBox;

/* What the redraw changes, as it was before: the registers, and each image that it can draw into, with its hidden bits.
   An image is its address, its size in bytes and its pixels. */
static struct {
    Redraw task;
    u8 *images;
    u32 used, room;
} kept;

static u32 keptBytes(const u32 image[2]) {
    return sizeof(u32[2]) + image[1] + (image[0] - PORT_RAM_BASE < PORT_RAM_SIZE ? image[1] / 2 : 0);
}

/* Before the first draw into an image. */
static void redrawKeep(const void *pixels, u32 bytes) {
    u32 image[2] = {(u32)(uintptr_t)pixels, bytes}, other[2];
    if (!pixels) return;
    for (u32 at = 0; at < kept.used; at += keptBytes(other)) {
        memcpy(other, kept.images + at, sizeof(other));
        if (other[0] == image[0] && other[1] >= bytes) return;
    }
    if (kept.room - kept.used < keptBytes(image)) {
        kept.room = kept.used + keptBytes(image) + 0x100000;
        kept.images = host_bufResize(kept.images, kept.room);
    }
    u8 *to = kept.images + kept.used;
    memcpy(to, image, sizeof(image));
    memcpy(to + sizeof(image), pixels, bytes);
    if (image[0] - PORT_RAM_BASE < PORT_RAM_SIZE)
        memcpy(to + sizeof(image) + bytes, redraw->hidden + (image[0] - PORT_RAM_BASE) / 2, bytes / 2);
    kept.used += keptBytes(image);
}

/* The images from at on, the last one first: a later one can hold draws into an earlier one. */
static void redrawImagesBack(Redraw *r, u32 at) {
    u32 image[2];
    if (at >= kept.used) return;
    const u8 *from = kept.images + at;
    memcpy(image, from, sizeof(image));
    redrawImagesBack(r, at + keptBytes(image));
    memcpy(redrawAt(r, image[0]), from + sizeof(image), image[1]);
    if (image[0] - PORT_RAM_BASE < PORT_RAM_SIZE)
        memcpy(r->hidden + (image[0] - PORT_RAM_BASE) / 2, from + sizeof(image) + image[1], image[1] / 2);
}

/* An answer that the task did not get counts too, so that redrawSame sees it. */
static u32 redrawAnswer(void) {
    unsigned i = redraw->answerNext++;
    return i < redraw->answerCount ? redraw->answers[i] : 0;
}

static void redrawDepthLoad(const PortTexture *texture, u32 w0, u32 w1) {
    u32 range[2];
    if (redrawReads(texture, w0, w1, redraw->depth, range)) redraw->depthLoads--;
}

static int redrawInto(const u16 *target) {
    return target && (target == redraw->framebuffers[0] || target == redraw->framebuffers[1]);
}

/* PortRaster.box: a draw into another image, or in another width, is never clipped. */
static const int *redrawClip(const u16 *target, u32 stride) {
    return redrawInto(target) && stride == (u32)gScreenWidth ? redrawBox : NULL;
}

#ifdef PORT_NEED_GUARD
/* A test plants redraws with another end (need_only.h). */
extern int port_needFault, port_needFaultAfter;
enum { PORT_FAULT_ANSWER = -1, PORT_FAULT_NOISE = -2 }; /* port_needFaultAfter: one answer more, another noise word */
static int redrawDraws; /* the draws of this redraw into a framebuffer */

static int redrawStops(const u16 *target, unsigned op) {
    int draws = op == G_FILLRECT || op == G_TEXRECT || op == G_TRI1 || op == G_TRI2 || op == G_QUAD ||
                (op >= 16 && op < 32);
    if (!port_needFault || port_needFaultAfter < 0 || !draws || !redrawInto(target)) return 0;
    if (redrawDraws++ < port_needFaultAfter) return 0;
    port_needFault--;
    return 1;
}
#endif

/* PortRaster.rows. */
static const int *redrawRows(void) {
    return redraw->depthLoads ? redraw->depthRows : NULL;
}

#define port_hostPtr(word) redrawAt(redraw, word)
#define port_pictureAssetBytes(address) ((void)(address), redrawAnswer())
#define port_pictureGradientBytes(address) ((void)(address), redrawAnswer())
#define port_pictureRowCapacity(pixels) ((void)(pixels), redrawAnswer())
#define port_pictureUcode(text, data) ((void)(text), (void)(data), (int)redrawAnswer())
#define port_shadowTarget(address, cimg) ((void)(address), (void)(cimg), (int)redrawAnswer())
#define gFramebuffers redraw->framebuffers
#define gZBuffer redraw->depth
#define gScreenCopy redraw->screenCopy
#else
enum { REDRAW_PAGE = 4096 };
static Redraw *saving; /* the copy of the running task, or NULL */

/* The software picture stops. */
static void redrawStopped(void) {
    if (saving) saving->whole |= WHOLE_STOP;
}

/* Before a triangle or a sprite. */
static void redrawSurface(const PictureState *s) {
    if (!saving || !(s->modeLow & (Z_CMP | Z_UPD))) return;
    if (s->target != gFramebuffers[saving->slot] || s->stride != (u32)gScreenWidth) saving->whole |= WHOLE_DEPTH;
}

/* After a load. A later load can take the last texel away that is not known. */
static void redrawTexels(const PortTexture *texture) {
    static const u8 known[sizeof(texture->unknown)];
    if (saving && texture->anyUnknown && memcmp(texture->unknown, known, sizeof(known))) saving->whole |= WHOLE_TEXEL;
}

/* Keeps the rows of a load from the depth image. */
static void redrawDepthLoad(const PortTexture *texture, u32 w0, u32 w1) {
    u32 range[2], row = (u32)gScreenWidth * 2;
    if (!saving || !redrawReads(texture, w0, w1, gZBuffer, range)) return;
    int first = (int)(range[0] / row), end = (int)(range[1] / row) + 1, *rows = saving->depthRows;
    if (end - first > 1) saving->whole |= WHOLE_ROWS;
    if (!saving->depthLoads++) rows[0] = first, rows[1] = end;
    if (first < rows[0]) rows[0] = first;
    if (end > rows[1]) rows[1] = end;
}

static u32 savedAnswer(u32 answer) {
    if (!saving) return answer;
    if (saving->answerCount == saving->answerRoom) {
        saving->answerRoom = saving->answerRoom ? saving->answerRoom * 2 : 1024;
        saving->answers = host_bufResize(saving->answers, saving->answerRoom * sizeof(u32));
    }
    return saving->answers[saving->answerCount++] = answer;
}

/* Copies the pages of an object outside the RAM, before the task can change them. */
static void savePages(u32 address, u32 bytes) {
    if (!saving || !bytes || address - PORT_RAM_BASE < PORT_RAM_SIZE) return;
    for (u32 page = address / REDRAW_PAGE; page <= (address + bytes - 1) / REDRAW_PAGE; page++) {
        u32 *task = &saving->pages[page];
        if (*task == saving->state.task) continue;
        void *to = redrawAt(saving, page * REDRAW_PAGE);
        if (!*task && !play_commitWindow(to, REDRAW_PAGE)) port_fatal("no memory for the copy of a page");
        *task = saving->state.task;
        memcpy(to, port_hostPtr(page * REDRAW_PAGE), REDRAW_PAGE);
    }
}

static u32 savedAsset(u32 address) {
    u32 bytes = savedAnswer(port_pictureAssetBytes(address));
    savePages(address, bytes);
    return bytes;
}

/* The load in the list also reads the data (port_geometryLoadUcode). */
static int savedUcode(const u64 *text, const u64 *data) {
    int ucode = (int)savedAnswer((u32)port_pictureUcode(text, data));
    if (ucode >= 0) savePages((u32)(uintptr_t)data, PORT_GEOMETRY_UCODE_DATA);
    return ucode;
}

static int savedShadowTarget(u32 address, u32 cimg) {
    int shadow = (int)savedAnswer((u32)port_shadowTarget(address, cimg));
    if (shadow) savePages(address, PORT_SHADOW_BYTES);
    return shadow;
}

static void saveHidden(Redraw *r, const void *pixels, u32 bytes) {
    u32 at = ((u32)(uintptr_t)pixels - PORT_RAM_BASE) / 2;
    if (pixels) memcpy(r->hidden + at, hiddenCoverage + at, bytes / 2);
}

/* Takes the addresses of count copies and the memory for the RAM. Returns 0 if there are not enough, and keeps none. */
static int redrawRoom(Redraw *copies, int count) {
    int taken = 0, enough = 1;
    while (enough && taken < count) {
        void *window = play_reserveWindow();
        if (!window) break;
        copies[taken++].base = (uintptr_t)window;
        enough = play_commitWindow((u8 *)window + PORT_RAM_BASE, PORT_RAM_SIZE);
    }
    if (!enough || taken < count) {
        while (taken) play_releaseWindow((void *)copies[--taken].base);
        return 0;
    }
    for (int i = 0; i < count; i++) {
        copies[i].pages = host_bufAlloc((1u << 20) * sizeof(u32));
        copies[i].hidden = host_bufAlloc(PORT_RAM_SIZE / 2);
    }
    return 1;
}

/* Copies what the task of s reads, before it draws into framebuffer slot. */
static void redrawSave(Redraw *r, int slot, const PictureState *s, const Gfx *list, u32 bytes) {
    u32 surface = (u32)gScreenWidth * (u32)gScreenHeight * 2;
    for (int i = 0; i < 2; i++) r->framebuffers[i] = redrawAt(r, (u32)(uintptr_t)gFramebuffers[i]);
    r->depth = redrawAt(r, (u32)(uintptr_t)gZBuffer);
    r->screenCopy = redrawAt(r, (u32)(uintptr_t)gScreenCopy);
    memcpy(redrawAt(r, PORT_RAM_BASE), port_hostPtr(PORT_RAM_BASE), PORT_RAM_SIZE);
#ifdef PORT_NEED_GUARD
    /* The test programs put wrong values into all that this copy does not get. */
    for (u32 i = 0; i < PORT_RAM_SIZE / 2; i++) r->hidden[i] = hiddenCoverage[i] ^ 3;
    for (u32 page = 0; page < 1u << 20; page++)
        if (r->pages[page]) memset(redrawAt(r, page * REDRAW_PAGE), 0xa5, REDRAW_PAGE);
#endif
    saveHidden(r, gFramebuffers[slot], surface);
    saveHidden(r, gZBuffer, surface);
    for (int i = 0; i < 4; i++) saveHidden(r, port_pictureRowBuffer(i), (((u32)gScreenWidth + 7) & ~7u) * 2);
    r->list = (u32)(uintptr_t)list;
    r->bytes = bytes;
    r->noise = rasterNoise;
    r->state = *s;
    r->answerCount = r->depthLoads = 0;
    r->slot = slot;
    r->whole = 0;
    saving = r;
    redrawTexels(&s->texture);
    savedAnswer(s->geometry.ucode); /* asked before the copy */
    savePages(r->list, bytes);
}

/* The end of the task. */
static void redrawEnd(Redraw *r, const PictureState *s) {
    r->endNoise = rasterNoise;
    r->endCommand = s->pc;
}

/* Whether the redraw ended as the task did: with the same noise word, after all answers, at the same command. */
static int redrawSame(const Redraw *r) {
    return r->noise.seed == r->endNoise.seed && r->answerNext == r->answerCount && r->state.pc == r->endCommand;
}

#define port_pictureAssetBytes savedAsset
#define port_pictureGradientBytes(address) savedAnswer(port_pictureGradientBytes(address))
#define port_pictureRowCapacity(pixels) savedAnswer(port_pictureRowCapacity(pixels))
#define port_pictureUcode savedUcode
#define port_shadowTarget savedShadowTarget
#endif
