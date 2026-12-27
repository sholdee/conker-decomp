/* Native RSP display-list execution and RDP draws on the game's memory. */
#include "picture.h"
#include "live_rdp.h"
#ifdef PORT_WIDE_VIEWS
#include "widescreen_views.h"
#define taskSpan(list, pc, bytes) (ramSpan(pc, bytes) || wide_listSpan(list, bytes))
#elif defined(PORT_REDRAW)
#define taskSpan(list, pc, bytes) 1 /* the task was drawn before */
#else
#define taskSpan(list, pc, bytes) ramSpan(pc, bytes)
#endif
#ifdef PORT_RT64_FEATURES
#include "play_side.h"
#include "play_slides.h"
#include "play_groups.h"
#ifdef PORT_RT64_INPROC
/* In-process play always watches, so that a CPU change reaches RT64 with the comparison and the groups off. */
#define watchSurfaces() (port_liveCompare() || port_groupsActive() || port_liveInProcess())
#else
#define watchSurfaces() (port_liveCompare() || port_groupsActive())
#endif
#else
#define watchSurfaces() port_liveCompare()
#endif
#include "picture_texture.h"
#include "picture_assets.h"
#include "picture_shadow.h"
#include "picture_sprite.h"
#include "geometry.h"
#include "raster.h"
#include "raster_threads.h"
#include "devreplay.h"
#include "stale.h"
#include <string.h>
#include "port/host.h"
#include "port/memory.h"
#include <stdint.h>

extern u16 *gFramebuffers[2], *gZBuffer, *gScreenCopy;
extern s32 gScreenWidth, gScreenHeight;
/* The oracle's STATE count. Weak, so the picture tests link without the oracle. */
unsigned port_oracleFrameCount(void) __attribute__((weak));
/* The first 4 KiB are reserved for boot and OS words. */
enum { BOOT_RAM_BYTES = 0x1000 };
static PortRasterNoise rasterNoise;
/* The carried memory colour (raster.h): unknown at power-on, because nothing measured gives it. */
static PortRasterCarry rasterCarry;
static u8 *hiddenCoverage; /* Two hidden RDP bits per RDRAM halfword. */
/* Play and comparison draw into game memory and send the same commands to RT64 (ADR 0020).
   Keep the original pipe-only path in the strict executable so its bytes stay unchanged. */
#define livePlay() (port_liveRDP() && (!port_liveCompare() || port_liveComparePlay()))
#ifdef PORT_RT64_LIVE
static int pipeOnly;
#define liveBoth() (port_liveRDP() && !pipeOnly)
#define liveOnly() pipeOnly
#else
#define liveBoth() port_liveCompare()
#define liveOnly() livePlay()
#endif

typedef struct {
    /* The RDP retains its registers, tiles and TMEM through task completions. */
    PortTexture texture;
    u32 imageCommand;
    u16 *depth;
    u32 blend, fog, primitiveDepth, primitiveDeltaZ;
    s16 convertK5;
    u8 minLevel;
    u32 primitive;
    int havePrimitive;
    u16 *target;
    u8 *shadow;
    u32 capacity, stride, fill, left, top, right, bottom;
    u32 modeHigh, modeLow, combineHigh, combineLow, environment;
    int haveScissor, haveFill, haveEnvironment;

    /* Microcode initialization and diagnostics belong to the current RSP task. */
    PortGeometry geometry;
    u32 segment[16];
    u16 segments;
    u64 changed;
    u32 firstAddress, firstX, firstY, oldValue, newValue;
    int dry; /* the scan of a stopped task's rest: no draw, no development mark */
    /* Stale picture memory: port_staleWritten while the trap is armed, else NULL. task and pc
       name the current command for a texture load of stale memory. */
    void (*written)(const void *at, unsigned bytes);
    u32 task, pc;
#if defined(PORT_RT64_FEATURES) || defined(PORT_REDRAW)
    unsigned depthInList;
#endif
} PictureState;
#ifdef PORT_NEED_ONLY
#include "redraw.h"
#ifndef PORT_REDRAW /* need_only.h: only RT64 play can skip the color */
static u8 *needDraw(PictureState *s);
static void needLoad(const PortTexture *texture, u32 w0, u32 w1);
static void needEnd(const PictureState *s);
#endif
#endif

#ifdef PORT_RT64_LIVE
/* After a software stop, the pipe still needs the rest of the task. Keep the registers and TMEM at
   the stop for the next software task. Only handle errors from software here: the walker and the
   pipe still need valid commands and addresses. */
static PictureState atStop;

/* Partial mode commands and deferred texture loads need the pipe's registers across tasks.
   Keep the tile descriptors too, so block and palette loads validate the pipe's source. */
static PictureState pipeState;
#define pipeRegisters(s) (livePlay() ? &pipeState : (s))

static const char *softwareResult(PictureState *s, const char *reason) {
    if (!reason || pipeOnly || !livePlay()) return reason;
    port_log("live RT64 task %u: software stopped at %08x (%s)", s->task, s->pc, reason);
#ifdef PORT_NEED_ONLY
    redrawStopped();
    needEnd(s);
#endif
    atStop = *s;
    pipeOnly = 1;
    return NULL;
}
#else
#define pipeRegisters(s) (s)
#define softwareResult(s, reason) (reason)
#endif

static int ramSpan(u32 address, u32 bytes) {
    return address >= PORT_RAM_BASE && address - PORT_RAM_BASE < PORT_RAM_SIZE &&
           bytes <= PORT_RAM_SIZE - (address - PORT_RAM_BASE);
}

/* The fill path writes both halves of a 32-bit pattern. One-cycle rendering
   quantizes the final 8-bit channels to RGBA16 using screen-space dithering. */
static u32 quantize(u32 channel, u32 threshold) {
    u32 level = channel >> 3;
    return level + (level < 31 && (channel & 7) > threshold);
}

static u16 ditherColor(u32 rgba, u32 x, u32 y, u16 coverage, int dither) {
    static const u8 magic[4][4] = {
        {0, 6, 1, 7}, {4, 2, 5, 3}, {3, 5, 2, 4}, {7, 1, 6, 0}
    };
    u32 threshold = dither ? magic[y & 3][x & 3] : 7;
    return (u16)((quantize(rgba >> 24, threshold) << 11) |
                 (quantize((rgba >> 16) & 255, threshold) << 6) |
                 (quantize((rgba >> 8) & 255, threshold) << 1) | coverage);
}

static const char *surfaceBounds(const PictureState *s, u32 right, u32 bottom) {
    if (!s->capacity || right > s->stride || (bottom - 1) * s->stride + right > s->capacity) {
        return "surface bounds";
    }
    return NULL;
}

static void recordValue(PictureState *s, unsigned x, unsigned y, const void *pixel, u32 oldValue, u32 newValue) {
    if (!s->changed) {
        s->firstAddress = (u32)(uintptr_t)pixel;
        s->firstX = x;
        s->firstY = y;
        s->oldValue = oldValue;
        s->newValue = newValue;
    }
    s->changed++;
}

static void recordChange(void *context, unsigned x, unsigned y, u16 *pixel, u16 oldValue, u16 newValue) {
    recordValue(context,x,y,pixel,oldValue,newValue);
}

static void recordShadowChange(void *context, unsigned x, unsigned y, u8 *pixel, u8 oldValue, u8 newValue) {
    recordValue(context,x,y,pixel,oldValue,newValue);
}

static PortShadowSurface shadowSurface(PictureState *s) {
    return (PortShadowSurface){s->shadow, s->left, s->top, s->right, s->bottom, recordShadowChange, s, s->written};
}

/* A pixel store. An unchanged value is still a write: it clears stale memory. If blendRead is
   set, the value blended the old pixel there: the store keeps the old pixel's stale mark (port_staleCarried). */
static void writePixel(PictureState *s, u32 x, u32 y, u32 index, u16 value, int blendRead) {
    if (s->written && blendRead) port_staleCarried(&s->target[index], 2, &s->target[index], NULL);
    else if (s->written) s->written(&s->target[index], 2);
#if defined(PORT_NEED_ONLY) && !defined(PORT_REDRAW)
    u8 *marks = needDraw(s);
    if (marks) marks[index] |= PORT_NEED_DRAWN; /* its color is drawn, but a redraw gives it too */
#endif
    if (s->target[index] == value) return;
    recordChange(s, x, y, &s->target[index], s->target[index], value);
    s->target[index] = value;
}

static u32 blendChannel(u32 color, u32 memory, u32 alpha) {
    u32 weight = alpha >> 3;
    return (color * weight + (memory << 3) * (32 - weight)) >> 5;
}

static void rectangleCarry(PictureState *s, u32 w0, u32 w1);
static PortRaster drawSurface(PictureState *s);

static const char *fillRectangle(PictureState *s, u32 w0, u32 w1) {
    rectangleCarry(s, w0, w1);
    if (s->shadow) {
        if (!s->haveScissor || !s->haveFill || s->modeHigh!=0x302c3f || s->modeLow) return "shadow clear state";
        PortShadowSurface surface=shadowSurface(s);
        return port_shadowClear(&surface,w0,w1,s->fill);
    }
    u32 left = (w1 >> 14) & 1023, top = (w1 >> 2) & 1023;
    u32 right = ((w0 >> 14) & 1023) + 1, bottom = ((w0 >> 2) & 1023) + 1;
    int fillCycle = ((s->modeHigh >> 20) & 3) == 3 && (s->modeLow & ~4u) == 0 && s->haveFill;
    /* One-cycle environment RGBA blended with memory, with saved coverage and RGB dithering. */
    int environmentColor = s->modeHigh == 0x082c3f && s->modeLow == 0x00504340 &&
        s->combineHigh == 0xffffff && s->combineLow == 0xfffefb7d &&
        s->haveEnvironment;
    int fullCoverage = s->modeHigh == 0x000cff && s->modeLow == 0x0f0a4004;
    int primitiveColor = (fullCoverage || (s->modeHigh == 0x002cff && s->modeLow == 0x00504344)) &&
        s->combineHigh == 0xffffff && s->combineLow == 0xfffdf6fb &&
        s->havePrimitive && (!fullCoverage || (s->primitive & 255) == 255);
    /* Outside these states, a one-cycle fill rectangle of a measured fill pair draws as a texture rectangle with S, T
       and the steps at 0 (picture_sprite.c, port_spriteFillRectangle; the cases starfill-* and
       flashfill-* of rect_table.tsv). */
    if (!fillCycle && !environmentColor && !primitiveColor && s->target && s->haveScissor) {
        PortRaster raster = drawSurface(s);
        if (port_spriteFillAccepts(&raster)) {
            if ((s->modeLow & 48) && s->depth != gZBuffer) return "sprite state";
            if ((s->modeLow & 32) && s->primitiveDeltaZ) return "sprite primitive depth delta";
            return port_spriteFillRectangle(&raster, &s->texture, s->primitiveDepth, w0, w1);
        }
    }
    if (!s->target || !s->haveScissor || (!fillCycle && !environmentColor && !primitiveColor)) {
        return "fill state";
    }
    if ((w0 | w1) & 0x003003) {
        return "fractional rectangle";
    }
    if (!fillCycle) {
        /* Both lower-right coordinates are exclusive in one-cycle mode. */
        right--;
        bottom--;
    }
    if (left < s->left) {
        left = s->left;
    }
    if (top < s->top) {
        top = s->top;
    }
    /* In integral fill mode the RDP rejects a span starting on the right
       scissor edge, but includes that column when a span crosses it. */
    if (left >= s->right) {
        return NULL;
    }
    u32 clipRight = s->right + fillCycle;
    if (right > clipRight) {
        right = clipRight;
    }
    if (bottom > s->bottom) {
        bottom = s->bottom;
    }
    if (left >= right || top >= bottom) {
        return NULL;
    }

    const char *error = surfaceBounds(s, right, bottom);
    if (error) return error;

#if defined(PORT_NEED_ONLY) && !defined(PORT_REDRAW)
    u8 *marks = needDraw(s);
    if (marks) {
        /* need_only.h: the coverage of the loop below. The environment and the translucent primitive keep it. */
        int covers = fillCycle || ((primitiveColor ? s->primitive : s->environment) & 255) == 255;
        for (u32 y = top; y < bottom; y++)
            for (u32 x = left; x < right; x++)
                marks[y * s->stride + x] |= covers ? PORT_NEED_DRAWN | PORT_NEED_COVERED : PORT_NEED_DRAWN;
        for (u32 y = top; y < bottom && (fillCycle || fullCoverage); y++) {
            for (u32 x = left; x < right; x++) {
                u32 index = y * s->stride + x;
                u16 bit = fullCoverage || (((index & 1) ? s->fill : s->fill >> 16) & 1);
                hiddenCoverage[((u32)(uintptr_t)s->target-PORT_RAM_BASE)/2 + index] = bit ? 3 : 0;
                s->target[index] = (u16)((s->target[index] & ~1u) | bit);
            }
        }
        return NULL;
    }
#endif
    for (u32 y = top; y < bottom; y++) {
        for (u32 x = left; x < right; x++) {
            u32 index = y * s->stride + x;
            u16 value = (index & 1) ? (u16)s->fill : (u16)(s->fill >> 16);
            if (fullCoverage) hiddenCoverage[((u32)(uintptr_t)s->target-PORT_RAM_BASE)/2 + index] = 3;
            if (fillCycle) {
                hiddenCoverage[((u32)(uintptr_t)s->target - PORT_RAM_BASE)/2 + index] = (value & 1) ? 3 : 0;
            }
            if (!fillCycle) {
                u32 source = primitiveColor ? s->primitive : s->environment;
                u32 alpha = source&255;
                u16 old = s->target[index];
                if (alpha < 255) {
                    u32 r=blendChannel(source>>24,old>>11,alpha);
                    u32 g=blendChannel((source>>16)&255,(old>>6)&31,alpha);
                    u32 b=blendChannel((source>>8)&255,(old>>1)&31,alpha);
                    source=(r<<24)|(g<<16)|(b<<8);
                }
                value = ditherColor(source,x,y,fullCoverage ? 1 : old&1,environmentColor);
            }
            /* An alpha below 255 blends the old color. At 255 only its coverage bit is kept, and that read
               does not carry the mark. */
            int blendRead = !fillCycle && ((primitiveColor ? s->primitive : s->environment) & 255) < 255;
            writePixel(s, x, y, index, value, blendRead);
        }
    }
    return NULL;
}

static const char *loadTexture(PictureState *s, u32 w0, u32 w1, int upload) {
    u32 address = s->texture.address;

    u32 size = 0;
#if defined(PORT_NEED_ONLY) && !defined(PORT_REDRAW)
    needLoad(&s->texture, w0, w1);
#endif
    /* SETTIMG resolved its segmented address when the RSP emitted it. */
    if (!address) return "texture image address";
    enum PortTextureByteXor byteXor = PORT_TEXTURE_RAW;
    if (ramSpan(address, 1)) {
        size = PORT_RAM_SIZE - (address - PORT_RAM_BASE);
        /* IPL3 and libultra populate low RDRAM as CPU words. RDP loads
           address their bytes in console order, including palette loads. */
        if (address - PORT_RAM_BASE < BOOT_RAM_BYTES) {
            if (address & 3) return "boot texture word alignment";
            byteXor = PORT_TEXTURE_NATIVE32;
            size = BOOT_RAM_BYTES - (address - PORT_RAM_BASE);
        }
        u32 gradientBytes = s->texture.size == G_IM_SIZ_32b ? port_pictureGradientBytes(address) : 0;
        if (gradientBytes) {
            if ((address & 3) || gradientBytes > size) return "gradient texture address";
            size = gradientBytes;
            byteXor = PORT_TEXTURE_NATIVE32;
        }
        /* The software stores write host-order halfwords to each of these, gScreenCopy too (the frame copy of
           screen_drawFrameEcho, which the next frame loads back as a texture). */
        const u16 *surfaces[] = {gFramebuffers[0], gFramebuffers[1], gZBuffer, gScreenCopy};
        if (gScreenWidth > 0 && gScreenHeight > 0 &&
            (u32)gScreenWidth <= (PORT_RAM_SIZE / 2) / (u32)gScreenHeight) {
            u32 bytes = (u32)gScreenWidth * (u32)gScreenHeight * 2;
            for (unsigned i = 0; i < sizeof(surfaces) / sizeof(surfaces[0]); i++) {
                u32 base = (u32)(uintptr_t)surfaces[i];
                if (base && address >= base && address - base < bytes) {
                    if ((address & 1) || !ramSpan(base, bytes)) return "surface texture address";
                    byteXor = PORT_TEXTURE_NATIVE16;
                    size = bytes - (address - base);
                    break;
                }
            }
        }
    } else {
        size = port_pictureAssetBytes(address);
    }
    /* A load of stale memory stops by name: the trap stands aside during picture tasks. */
    if (s->written && ramSpan(address, 1) && (w0 >> 24) == G_LOADTILE) {
        /* A LOADTILE reads one row of the image for each row of its rectangle. */
        u32 left = ((w0 >> 12) & 4095) / 4, top = (w0 & 4095) / 4, right = ((w1 >> 12) & 4095) / 4,
            bottom = (w1 & 4095) / 4, width = s->texture.width;
        for (u32 y = top; right >= left && y <= bottom; y++)
            port_staleLoad(address + (y * width + left) * 2, (right - left + 1) * 2, s->task, s->pc, w0, w1);
    } else if (s->written && ramSpan(address, 1)) {
        port_staleLoad(address, port_textureLoadBytes(&s->texture, w0, w1, byteXor), s->task, s->pc, w0, w1);
    }
#ifdef PORT_NEED_ONLY
    redrawDepthLoad(&s->texture, w0, w1);
#endif
    const char *error = port_textureLoad(&s->texture, w0, w1, (const u8 *)port_hostPtr(address), size, byteXor);
#if defined(PORT_NEED_ONLY) && !defined(PORT_REDRAW)
    redrawTexels(&s->texture);
#endif
    /* command() already sent the GPU surface for a load tile. */
    if (!error && upload && port_liveRDP() && !(liveBoth() && (w0 >> 24) == G_LOADTILE)) {
        unsigned bytes = (w0 >> 24) == G_LOADTLUT ? (((w1 >> 14) & 1023) + 1) * 2 :
            ((((w1 >> 12) & 4095) + 1) * (s->texture.size == G_IM_SIZ_32b ? 4 : 2) + 7) & ~7u;
        port_liveTexture(s->imageCommand, address, bytes, byteXor);
    }
    return error;
}

/* Copy-cycle RGBA16, one whole row at four texels per clock. The snapped
   row can include one extra texel from the next TMEM word at the right edge. */
static const char *copyRow(PictureState *s, u32 w0, u32 w1, u32 st, u32 step) {
    PortTexture *tex = &s->texture;
    PortTile *tile = &tex->tiles[(w1 >> 24) & 7];
    if (!s->target || !s->haveScissor || !tile->sized || tile->format != G_IM_FMT_RGBA ||
        tile->size != G_IM_SIZ_16b || tile->addressMode || tile->left || tile->top || tile->bottom ||
        tile->line == 0 || (w0 & 0x003003) || (w1 & 0x00ffffff) || st || step != 0x10000400 ||
        s->left || s->top || s->bottom != 1 || (w0 & 4095) != 4) return "copy rectangle layout";
    u32 last = (w0 >> 14) & 1023;
    if (last > s->right) last = s->right;
    if (last >= s->capacity || last > s->stride || tile->base + last*2 + 2 > sizeof(tex->memory)) {
        return "copy rectangle bounds";
    }
    for (u32 i = 0; i <= last / 4; i++) {
        if (!tex->loaded[tile->base/8 + i]) return "unloaded copy texels";
    }
    if (port_textureUnknown(tex, tile->base, last*2 + 2)) return PORT_TEXTURE_UNKNOWN;
    for (u32 x = 0; x <= last; x++) {
        const u8 *p = &tex->memory[tile->base + 2*x];
        u16 value = (u16)((p[0] << 8) | p[1]);
        hiddenCoverage[((u32)(uintptr_t)s->target-PORT_RAM_BASE)/2 + x] = (value & 1) ? 3 : 0;
        writePixel(s, x, 0, x, value, 0);
    }
    return NULL;
}

/* The noise generator's word (raster.h): below the scan. */
static int noisyMode(const PictureState *s);
static void loseNoise(PictureState *s, const StaleStop *cause);
static void unknownNoise(void *context, const void *at, unsigned bytes);
/* The carried memory colour (raster.h): below the scan. */
static unsigned carryRead(void *context, const void *at);
static void carryDropped(PictureState *s, int wasKnown, u32 w0, u32 w1);
static int readsCarry(const PictureState *s);
static int carryMode(const PictureState *s);
static void loseCarry(PictureState *s, const StaleStop *cause);
static void carriedMemory(void *context, const void *at, unsigned bytes, const PortRasterCarry *carry);

/* The triangle being drawn, when it reads the carried value (emitTriangle): a value that it knew and then lost
   (PortRasterCarry.lost) names it. */
typedef struct {
    int active;
    StaleStop cause;
} CarryDraw;
static CarryDraw carryDraw;

static PortRaster drawSurface(PictureState *s) {
#if defined(PORT_NEED_ONLY) && !defined(PORT_REDRAW)
    redrawSurface(s);
#endif
    return (PortRaster){
        .color = s->target, .color8 = s->shadow, .depth = s->depth,
        .coverage = s->shadow || !s->target ? NULL : hiddenCoverage + ((u32)(uintptr_t)s->target-PORT_RAM_BASE)/2,
        .stride = s->stride, .capacity = s->capacity, .left = s->left, .top = s->top,
        .right = s->right, .bottom = s->bottom, .modeHigh = s->modeHigh, .modeLow = s->modeLow,
        .combineHigh = s->combineHigh, .combineLow = s->combineLow, .primitive = s->primitive,
        .environment = s->environment, .blend = s->blend,
        .changed = recordChange, .changed8 = recordShadowChange, .changeContext = s, .fog = s->fog, .noise = &rasterNoise,
        .convertK5 = s->convertK5, .minLevel = s->minLevel, .written = s->written,
        .carried = s->written ? port_staleCarried : NULL, .unknownNoise = s->written ? unknownNoise : NULL,
        .carry = &rasterCarry, .carryRead = s->written ? carryRead : NULL,
        .carriedMemory = s->written ? carriedMemory : NULL,
#ifdef PORT_NEED_ONLY
#ifdef PORT_REDRAW
        .box = redrawClip(s->target, s->stride), .rows = redrawRows(),
#else
        .need = needDraw(s),
#endif
#endif
        .depthDelta = s->shadow || !s->depth ? NULL : hiddenCoverage + ((u32)(uintptr_t)s->depth-PORT_RAM_BASE)/2
    };
}

static const char *textureRectangle(PictureState *s, u32 w0, u32 w1, u32 st, u32 step) {
    rectangleCarry(s, w0, w1);
    if (s->shadow) {
        if (!s->haveScissor || s->modeHigh!=0x003c3f || s->modeLow!=0x0f0a4000 ||
            s->combineHigh!=0xffffff || s->combineLow!=0xfffcf87c) return "shadow filter state";
        PortShadowSurface surface=shadowSurface(s);
        return port_shadowSoften(&surface,&s->texture,w0,w1,st,step);
    }
    if (s->modeHigh == 0x202cff && s->modeLow == 0) return copyRow(s, w0, w1, st, step);
    PortRaster raster=drawSurface(s);
    /* A measured one-cycle sprite mode of picture_sprite.c, such as the
       shadow blob 002c0f 00504844, takes the sprite path too. A row that is
       measured over one tile format takes only that format: the HUD's I8 and
       RGBA rectangles of the overlay's pair stay on the HUD path below. */
    if (s->modeHigh == 0x002caf || s->modeHigh == 0x002cff ||
        port_spriteTileAccepts(&raster, &s->texture, (w1 >> 24) & 7)) {
        if (!s->haveScissor || !s->target || ((s->modeLow&48) && s->depth!=gZBuffer)) return "sprite state";
        /* The depth update of picture_sprite.c is measured with dz 0 only. */
        if ((s->modeLow&32) && s->primitiveDeltaZ) return "sprite primitive depth delta";
        return port_spriteRectangle(&raster,&s->texture,s->primitiveDepth,w0,w1,st,step);
    }
    int font = s->havePrimitive && s->combineHigh == 0xffb3ff && s->combineLow == 0xff65feff;
    int hud = s->haveEnvironment && s->combineHigh == 0x12d225 && s->combineLow == 0xffa7ffff;
    if (!s->target || !s->haveScissor || s->modeHigh != 0x002c3f ||
        (s->modeLow & ~4u) != 0x00504240 || (!font && !hud)) return "texture rectangle state";
    unsigned tile = (w1 >> 24) & 7;
    int rgba = s->texture.tiles[tile].format == G_IM_FMT_RGBA;
    PortI8Tile gray;
    PortRGBATile color;
    if (font && rgba) return "font tile format";
    const char *error = rgba ? port_textureRGBATile(&s->texture, tile, 0, &color) :
                               port_textureI8Tile(&s->texture, tile, &gray);
    if (error) return error;
    u32 x0 = (w1 >> 12) & 4095, y0 = w1 & 4095;
    u32 left = (x0 + 3) / 4, top = (y0 + 3) / 4;
    u32 right = (((w0 >> 12) & 4095) + 3) / 4, bottom = ((w0 & 4095) + 3) / 4;
    if (left < s->left) left = s->left;
    if (top < s->top) top = s->top;
    if (right > s->right) right = s->right;
    if (bottom > s->bottom) bottom = s->bottom;
    if (left >= right || top >= bottom) return NULL;
    error = surfaceBounds(s, right, bottom);
    if (error) return error;

#ifdef PORT_NEED_ONLY
    if (raster.need && !(rgba && color.unknown)) {
        for (u32 y = top; y < bottom; y++) {
            for (u32 x = left; x < right; x++) {
                u32 index = y * s->stride + x;
                hiddenCoverage[((u32)(uintptr_t)s->target - PORT_RAM_BASE)/2 + index] = 3;
                raster.need[index] |= PORT_NEED_DRAWN;
                s->target[index] |= 1;
            }
        }
        return NULL;
    }
#endif
    s32 s0 = (s16)(st >> 16), t0 = (s16)st;
    s32 ds = (s16)(step >> 16), dt = (s16)step;
    for (u32 y = top; y < bottom; y++) {
        s32 t = t0 + (((s32)(4*y-y0) * dt) >> 7);
        for (u32 x = left; x < right; x++) {
            s32 u = s0 + (((s32)(4*x-x0) * ds) >> 7);
            u32 sample = rgba ? port_textureRGBASample(&color,tile,u,t) :
                                port_textureI8Sample(&gray,u,t) * 0x01010101u;
            if (rgba && color.unknownSamples) return PORT_TEXTURE_UNKNOWN;
            u32 source = s->primitive;
            if (hud) {
                source = 0;
                for (unsigned shift = 0; shift < 32; shift += 8) {
                    u32 a = (s->environment >> shift) & 255, b = (sample >> shift) & 255;
                    source |= ((a*b+128) >> 8) << shift;
                }
            }
            u32 alpha = hud ? source & 255 : (((sample & 255)*(source & 255)+128) >> 8);
            u32 index = y * s->stride + x;
            u16 old = s->target[index];
            u32 r = blendChannel(source >> 24, old >> 11, alpha);
            u32 g = blendChannel((source >> 16) & 255, (old >> 6) & 31, alpha);
            u32 b = blendChannel((source >> 8) & 255, (old >> 1) & 31, alpha);
            hiddenCoverage[((u32)(uintptr_t)s->target - PORT_RAM_BASE)/2 + index] = 3;
            u16 pixel = ditherColor((r << 24) | (g << 16) | (b << 8), x, y, 1, 1);
            /* The blend reads the old color at every alpha: at 255 its weight is still 1/32. */
            writePixel(s, x, y, index, pixel, 1);
        }
    }
    return NULL;
}

static u32 addressOf(const PictureState *s, u32 address) {
    /* The game's dynamic quad vertices use the uncached RDRAM alias. */
    u32 offsetK1 = address-0xa0000000u;
    if (offsetK1<PORT_RAM_SIZE) return PORT_RAM_BASE+offsetK1;
    /* Native KSEG0 addresses also name linked game objects above 8 MiB. */
    if ((address & 0xe0000000) == PORT_RAM_BASE) return address;
    if (port_pictureAssetBytes(address)) return address;
    unsigned segment = address >> 24;
    if (segment >= 16 || !(s->segments & (1u << segment))) return 0;
    u32 offset = address & 0xffffff;
    if (s->segment[segment] > 0xffffffffu - offset) return 0;
    return s->segment[segment] + offset;
}

static u32 readableBytes(u32 address) {
    if (ramSpan(address, 1)) return PORT_RAM_SIZE - (address - PORT_RAM_BASE);
    return port_pictureAssetBytes(address);
}

/* PORT_RASTER_THREADS: the threads that may draw the rows of one triangle (raster.h). The pictures are the same for
   every value. Not set or 0: 1, every row on the calling thread. */
static unsigned rasterThreads(void) {
#ifdef PORT_REDRAW
    return 1;
#else
    static unsigned threads;
    if (!threads) {
        const char *value = host_getenv("PORT_RASTER_THREADS");
        unsigned long n = value && value[0] ? port_parseUnsigned(value) : 1;
        threads = n < 1 ? 1 : n > PORT_RASTER_MAX_THREADS ? PORT_RASTER_MAX_THREADS : (unsigned)n;
    }
    return threads;
#endif
}

static u32 sampleTriangleTile(void *context, unsigned tile, s32 s, s32 t) {
    PortRGBATile *views = context;
    return port_textureRGBASample(&views[tile],tile,s,t);
}

/* The framebuffer that target is, 0 or 1, or -1 for another image. */
static int framebufferSlot(const u16 *target) {
    return target == NULL ? -1 : target == gFramebuffers[0] ? 0 : target == gFramebuffers[1] ? 1 : -1;
}

static const char *emitTriangle(void *context, const uint32_t *words, unsigned count) {
    PictureState *s = context;
    if ((!s->target && !s->shadow) || !s->haveScissor || !s->stride) return "triangle target";
    if (gScreenWidth <= 0 || gScreenHeight <= 0 ||
        (u32)gScreenWidth > (PORT_RAM_SIZE/2)/(u32)gScreenHeight) return "triangle allocation";
    u32 capacity = (u32)gScreenWidth * (u32)gScreenHeight;
    if (!s->shadow && (s->depth!=gZBuffer || !ramSpan((u32)(uintptr_t)s->target,s->capacity*2) ||
                        !ramSpan((u32)(uintptr_t)s->depth,capacity*2))) return "triangle bounds";
    /* GBI already has the original geometry command, even after a software stop. */
    if (liveBoth() && !port_liveGBI()) port_liveWords(words, count);
    if (liveOnly()) {
        if (!port_liveGBI()) port_liveWords(words, count);
        return NULL;
    }
    PortRGBATile views[8];
    /* A combiner that reads no texel needs no tile (the cases layout-ci*-fog
       of raster_table.tsv: the reference draws the same pixels whatever the
       tile holds). */
    int textured = (words[0] & 0x02000000) ||
                   port_rasterTexelOverflow(s->modeHigh, s->modeLow, s->combineHigh, s->combineLow, words[0]);
    int needsTexture = textured && (!s->shadow || (s->fog & 255)>=8) &&
        port_rasterReadsTexels(s->modeHigh, s->combineHigh, s->combineLow, words[0]);
    unsigned base = (words[0] >> 16) & 7;
    unsigned levels = port_rasterTextureLevels(s->modeHigh, s->combineHigh, s->combineLow, words[0]);
    for (unsigned i=0; needsTexture && i<=levels; i++) {
        unsigned tile = (base+i)&7;
        unsigned lut = (s->modeHigh >> 14) & 3;
        const char *error=port_textureTriangleTile(&s->texture,tile,lut,&views[tile]);
        if (error) return softwareResult(s, error);
    }
    /* A draw that reads the carried value marks each store that used an unknown value: the trap arms for that,
       also with the value known at the start, because a span that the port does not model can make it unknown in
       the middle of the draw (raster.c). */
    if (readsCarry(s) && port_staleArm()) s->written = port_staleWritten;
    PortRaster raster=drawSurface(s);
    raster.capacity=s->capacity<capacity ? s->capacity : capacity;
    raster.sample=sampleTriangleTile;
    raster.textureContext=views;
    /* A sample of a tile changes only its count of marked bytes, and only when the tile has one. */
    raster.samplePure = needsTexture || !s->texture.anyUnknown;
    for (unsigned i=0; needsTexture && i<=levels; i++) if (views[(base+i)&7].unknown) raster.samplePure = 0;
    raster.threads = rasterThreads();
    DevReplay *dev = port_devReplay();
    raster.development = dev != NULL;
    int carryKnown = rasterCarry.known;
    /* A value that this draw knew (at its start, or from a pixel that it clocked) and a span of it makes unknown:
       marks name this draw. */
    carryDraw = (CarryDraw){.active = readsCarry(s),
                            .cause = {.task = s->task, .state = port_oracleFrameCount ? port_oracleFrameCount() : 0,
                                      .reason = "a span whose clocked pixel is not modelled", .pc = s->pc,
                                      .w0 = words[0], .w1 = words[1],
                                      .modes = {s->modeHigh, s->modeLow, s->combineHigh, s->combineLow},
                                      .carry = "drew"}};
    const char *error = port_rasterTriangle(&raster, words, count);
    carryDraw.active = 0;
    /* A sample of a texel loaded from past the end of its surface (picture_texture.c) stops the task after the
       draw: the scan of its rest marks what the draw wrote. */
    for (unsigned i=0; !error && needsTexture && i<=levels; i++)
        if (views[(base+i)&7].unknownSamples) error = PORT_TEXTURE_UNKNOWN;
    if (!error) carryDropped(s, carryKnown || rasterCarry.lost, words[0], words[1]);
    if (!error && raster.unmeasured) {
        const uint32_t modes[4] = {s->modeHigh, s->modeLow, s->combineHigh & 0xffffff, s->combineLow};
        port_devTriangle(dev, raster.unmeasured, modes, framebufferSlot(s->target));
        /* An unmeasured rule may clock the generator otherwise than the reference. */
        if (noisyMode(s)) {
            StaleStop cause = {.task = s->task, .state = port_oracleFrameCount ? port_oracleFrameCount() : 0,
                               .reason = raster.unmeasured, .pc = s->pc, .w0 = words[0], .w1 = words[1],
                               .modes = {s->modeHigh, s->modeLow, s->combineHigh, s->combineLow},
                               .noise = "drew in development past"};
            loseNoise(s, &cause);
        }
        /* It may leave the carried value otherwise than the reference too. */
        if (carryMode(s)) {
            StaleStop cause = {.task = s->task, .state = port_oracleFrameCount ? port_oracleFrameCount() : 0,
                               .reason = raster.unmeasured, .pc = s->pc, .w0 = words[0], .w1 = words[1],
                               .modes = {s->modeHigh, s->modeLow, s->combineHigh, s->combineLow},
                               .carry = "drew in development past"};
            loseCarry(s, &cause);
        }
    }
    /* One geometry command can emit several triangles. Keep emitting even if the first draw stops. */
    return softwareResult(s, error);
}

/* screen_drawImage loads strips of the current GPU framebuffer into
   the frame-echo image. Keep GPU ownership across the feedback pass.
   screen_drawTintEffect also loads its view from the framebuffer: strips
   of 256 columns, then a column of the rest from S 258 of the 292-wide
   image (Windy to Barn Boys task 48,155). That column runs 2 texels past
   the width, and its last load ends 4 bytes past the framebuffer. A load
   past the width or past its surface passes only as the software loads it
   (port_textureLoadTileCheck, and the even address of a surface texture in
   loadTexture): it starts inside the image, runs at most 32 texels past the
   width into the next row, and its last row ends at most 4 bytes past the
   surface. RT64's copy of the column from its framebuffer stops at the
   width, so the texels past it can differ from the RDP's next-row texels.
   The scissor (x 2 to 290) clips the pixels that read them in the game.
   Always inlined. The strict build has this check too, so a change here
   changes its port code (picture.c.o), not its game objects. */
static inline __attribute__((always_inline)) const char *liveLoadTile(PictureState *s, u32 w0, u32 w1) {
    if (s->texture.size != G_IM_SIZ_16b ||
        s->texture.format != G_IM_FMT_RGBA || ((w0 | w1) & 0x003003)) return "load tile layout";
    u32 width = (s->imageCommand & 4095) + 1;
    u32 left = (w0 >> 14) & 1023, x = (w1 >> 14) & 1023, y = (w1 >> 2) & 1023;
    if (left >= width || x >= width + 32 || left > x || ((w0 >> 2) & 1023) > y) return "load tile extent";
    u32 bytes = (y * width + x + 1) * 2, available = bytes;
    u32 address = port_liveSurface(s->texture.address, bytes);
    /* RT64 loads whatever its memory holds after the slot's surface, as the RDP loads whatever RDRAM holds there.
       The software marks those texels unknown (PORT_TEXTURE_UNKNOWN). */
    if (!address && bytes > PORT_TEXTURE_PAST_BYTES) {
        available = bytes - PORT_TEXTURE_PAST_BYTES;
        address = port_liveSurface(s->texture.address, available);
    }
    if (!address) return "load tile GPU surface";
    if (x >= width || available < bytes) {
        if (s->texture.address & 1) return "surface texture address";
        const char *error = port_textureLoadTileCheck(&s->texture, w0, w1, available);
        if (error) return error;
    }
#ifdef PORT_RT64_INPROC
    address = port_liveLoadAddress(s->texture.address, address);
#endif
    port_livePair(s->imageCommand, address);
    return NULL;
}

static const char *command(PictureState *s, u32 w0, u32 w1) {
    unsigned op = w0 >> 24;
    if (op == G_MOVEWORD && ((w0 >> 16) & 255) == G_MW_SEGMENT) {
        unsigned offset = w0 & 65535;
        if ((offset & 3) || offset >= 64) return "segment";
        unsigned segment = offset / 4;
        s->segment[segment] = w1 < PORT_RAM_SIZE ? PORT_RAM_BASE + w1 : w1;
        s->segments |= (u16)(1u << segment);
        return NULL;
    }
    if (op == G_MTX || op == G_POPMTX || op == G_MOVEMEM || op == G_MOVEWORD ||
        op == G_GEOMETRYMODE || op == G_TEXTURE || op == G_VTX || op == G_MODIFYVTX ||
        op == G_TRI1 || op == G_TRI2 || op == G_QUAD || (op >= 16 && op < 32)) {
        unsigned bytes = port_geometryPayloadSize(w0);
        u32 address = bytes ? addressOf(s, w1) : 0;
        u32 readable = bytes ? readableBytes(address) : 0;
        /* A light move may come from a source shorter than its bytes. light_pickLights, light_reemitLights (from
           mathutil.c and worldobject.c:254) and projection.c move 48 bytes from the 8-byte Ambient
           &gViewAmbients[view][gDrawBufferIndex] into a light record, and gDrawBufferIndex alternates between 0
           and 1. The array is 64 bytes, so index 1 of view 1 has 40 readable bytes, index 0 and 1 of view 2 have
           32 and 24, and index 0 and 1 of view 3 have 16 and 8. A lit vertex load reads only bytes 0 to 2 of the
           ambient record, so only the readable bytes load, and the geometry marks the rest unknown: a later read
           of one stops by name (port_geometryLightPart; seen in a multiplayer game). After
           light_reemitLights with count byte 0, a lit load stops at "light count". Any other short payload stops
           here. */
        int part = bytes > readable && readable && op == G_MOVEMEM && (w0 & 255) == G_MV_LIGHT;
        if (bytes > readable && !part) return "geometry payload bounds";
        /* The geometry takes a short light move first, so RT64 gets only a move that it accepts. */
        if (part) {
            const char *error = port_geometryLightPart(&s->geometry, w0, (const void *)port_hostPtr(address), 0,
                                                       readable);
            if (error) return error;
        }
#ifdef PORT_RT64_LIVE
        if (!s->dry && port_liveGBI()) {
#ifdef PORT_RT64_FEATURES
            if (op == G_MTX)
                port_sideMatrix(port_liveIndex(), s->pc, w1, address,
                                s->segments & 2 ? s->segment[1] : 0,
                                s->segments & 8 ? s->segment[3] : 0, s->depthInList);
            else if (op == G_VTX) port_sideVertex(port_liveIndex(), s->pc, w0, w1);
            /* The silhouette's private texture viewport keeps the current player. */
            if (op == G_MOVEMEM && (w0 & 255) == G_MV_VIEWPORT && !s->shadow) port_sideViewport(address);
#endif
            if (bytes) port_liveGeometry(w0, address, bytes, part ? readable : bytes);
            else port_livePair(w0, w1);
        }
#endif
        if (part) return NULL;
        return port_geometryCommand(&s->geometry, w0, w1, (const void *)port_hostPtr(address), 0, emitTriangle, s);
    }
    switch (op) {
    case G_NOOP: /* F3DEX2 emits an all-zero RDP no-op, even when w1 carries a tag. */
    case G_RDPLOADSYNC:
    case G_RDPTILESYNC:
    case G_RDPPIPESYNC:
    case G_RDPFULLSYNC:
        return NULL;
    case G_SETCONVERT:
        s->convertK5 = (s16)((int)((w1&511)^256)-256);
        return NULL;
    case G_SETPRIMDEPTH:
        s->primitiveDepth = ((w1>>16)&0x7fff)<<3;
        s->primitiveDeltaZ = w1&0xffff;
        return NULL;
    case G_SETFOGCOLOR:
        s->fog = w1;
        return NULL;
    case G_SETBLENDCOLOR:
        s->blend = w1;
        return NULL;
    case G_SETZIMG:
        s->depth = (u16 *)port_hostPtr(addressOf(s, w1));
        return NULL;
    case G_SETTIMG: {
        u32 address = addressOf(s, w1);
        unsigned segment = w1 >> 24, offset = w1 & 0xffffff;
        /* An unbound microcode segment starts at physical zero. The boot
           page has an established RDP byte layout in native memory. */
        if (!address && segment < 16 && !(s->segments & (1u << segment)) && offset < BOOT_RAM_BYTES)
            address = PORT_RAM_BASE + offset;
        s->imageCommand = w0;
        port_textureImage(&s->texture, w0, address);
        return NULL;
    }
    case G_SETTILE:
        port_textureTile(&s->texture, w0, w1);
        return NULL;
    case G_SETTILESIZE:
        port_textureSize(&s->texture, w0, w1);
        return NULL;
    case G_SETPRIMCOLOR:
        s->minLevel = (w0>>8)&31;
        s->primitive = w1;
        s->havePrimitive = 1;
        return NULL;
    case G_SETENVCOLOR:
        s->environment = w1;
        s->haveEnvironment = 1;
        return NULL;
    case G_SETCOMBINE:
        s->combineHigh = w0 & 0xffffff;
        s->combineLow = w1;
        return NULL;
    case G_SETOTHERMODE_H:
    case G_SETOTHERMODE_L: {
        unsigned bits = (w0 & 255) + 1, skip = (w0 >> 8) & 255;
        if (bits+skip > 32 || (w0 & 0xff0000)) return "other mode bit field";
        u32 mask = (0xffffffffu >> (32-bits)) << (32-skip-bits);
        u32 *mode = op == G_SETOTHERMODE_H ? &s->modeHigh : &s->modeLow;
        *mode = (*mode & ~mask) | (w1 & mask);
        return NULL;
    }
    case G_RDPSETOTHERMODE:
        s->modeHigh = w0 & 0xffffff;
        s->modeLow = w1;
        return NULL;
    case G_SETCIMG: {
        u32 address = addressOf(s, w1);
        if (port_shadowTarget(address,w0)) {
            s->target=NULL;
            s->shadow=(u8 *)port_hostPtr(address);
            s->stride=PORT_SHADOW_SIDE;
            s->capacity=PORT_SHADOW_BYTES;
#ifdef PORT_REDRAW
            redrawKeep(s->shadow, PORT_SHADOW_BYTES);
#endif
            return NULL;
        }
        s->shadow=NULL;
        if (!address || (w0 & 0x00fff000) != (G_IM_SIZ_16b << 19)) {
            return "color image format";
        }
        if (address < PORT_RAM_SIZE) {
            address += PORT_RAM_BASE;
        }
        if ((address & 7) || !ramSpan(address, 2)) {
            return "color image address";
        }
        s->target = (u16 *)port_hostPtr(address);
        if (port_devReplay() && !s->dry) port_devTarget(port_devReplay(), framebufferSlot(s->target));
        /* gScreenCopy: the copy of the frame that screen_drawFrameEcho keeps (Windy task 7,288), the size of
           the screen (allocate_memory of gScreenWidth * gScreenHeight * 2 bytes). */
        if (s->target == gFramebuffers[0] || s->target == gFramebuffers[1] || s->target == gZBuffer ||
            s->target == gScreenCopy) {
            if (gScreenWidth <= 0 || gScreenHeight <= 0 ||
                (u32)gScreenWidth > (PORT_RAM_SIZE/2)/(u32)gScreenHeight) return "surface size";
            s->capacity = (u32)gScreenWidth * (u32)gScreenHeight;
        } else {
            s->capacity = port_pictureRowCapacity(s->target);
        }
        if (!s->capacity || !ramSpan(address, 2*s->capacity)) return "unknown color image";
#ifdef PORT_REDRAW
        redrawKeep(s->target, s->capacity * 2);
#endif
        s->stride = (w0 & 0x3ff) + 1;
        return NULL;
    }
    case G_SETSCISSOR:
        if (((w0 | w1) & 0x003003) || (w1 >> 24) != 0) {
            return "scissor mode or fraction";
        }
        s->left = (w0 >> 14) & 1023;
        s->top = (w0 >> 2) & 1023;
        s->right = (w1 >> 14) & 1023;
        s->bottom = (w1 >> 2) & 1023;
        s->haveScissor = 1;
        return NULL;
    case G_SETFILLCOLOR:
        s->fill = w1;
        s->haveFill = 1;
        return NULL;
    case G_LOADTILE: {
        /* Software replay: an RGBA16 rectangle of the image (port_textureLoad). */
        if (!port_liveRDP()) return loadTexture(s, w0, w1, 1);
        const char *live = liveLoadTile(pipeRegisters(s), w0, w1);
        if (liveBoth()) {
            /* Only the raw RDP comparison can drop a task that RT64 cannot draw. */
            if (live) {
                if (livePlay() || port_liveGBI()) {
                    port_log("live RT64 task %u: %s at %08x (%08x %08x)", s->task, live, s->pc, w0, w1);
                    host_exit(2);
                }
                port_liveDrop(live);
            }
            return softwareResult(s, loadTexture(s, w0, w1, 1));
        }
        return live;
    }
    case G_LOADTLUT:
    case G_LOADBLOCK:
#ifdef PORT_RT64_LIVE
        /* Share the load unless the two renderers retained different registers. Only the
           pipe's load can upload bytes. A failure on that path stops the walker. */
        if (livePlay()) {
            unsigned tile = (w1 >> 24) & 7;
            if (pipeOnly || s->imageCommand != pipeState.imageCommand ||
                s->texture.address != pipeState.texture.address ||
                memcmp(&s->texture.tiles[tile], &pipeState.texture.tiles[tile], sizeof(PortTile))) {
#ifdef PORT_NEED_ONLY
                Redraw *task = saving; /* a redraw does not do this load of RT64 */
                saving = NULL;
#endif
                const char *error = loadTexture(&pipeState, w0, w1, 1);
#ifdef PORT_NEED_ONLY
                saving = task;
#endif
                if (error || pipeOnly) return error;
                return softwareResult(s, loadTexture(s, w0, w1, 0));
            }
        }
#endif
        return loadTexture(s, w0, w1, 1);
    case G_FILLRECT:
        return liveOnly() ? NULL : softwareResult(s, fillRectangle(s, w0, w1));
    default:
        return "opcode";
    }
}

/* The memory that the rest of a stopped task's display list would have written. The scan
   walks the rest as the task does, from the command that stopped it, and follows only the images, the scissor
   and the modes. A rectangle (fill, texture, copy) marks its own rectangle in the color image. A triangle marks
   the scissor box: its pixels are what the task could not draw. A triangle or a texture rectangle also marks
   the depth image when the mode updates depth. A command that the scan does not know marks the scissor box of
   both images. If the scan cannot go on, it marks every surface that it knows (fallBack). */
typedef struct {
    Stale *map;
    StaleStop stop;
    struct { const char *what; u32 image; unsigned id; } ids[8];
    unsigned count;
    int noise; /* 1 if the rest could have clocked the noise generator */
    int carry; /* 1 if the rest could have changed the carried memory colour */
} StaleScan;

static const char *imageName(u32 image, int depth) {
    if (image == (u32)(uintptr_t)gFramebuffers[0] || image == (u32)(uintptr_t)gFramebuffers[1]) return "framebuffer";
    if (image == (u32)(uintptr_t)gZBuffer) return "z-buffer";
    if (gScreenCopy && image == (u32)(uintptr_t)gScreenCopy) return "frame copy";
    for (int i = 0; i < 4; i++) {
        if (image == (u32)(uintptr_t)port_pictureRowBuffer(i)) return "camera z row";
    }
    return depth ? "depth image" : "color image";
}

static void staleRect(StaleScan *c, u32 image, int depth, u32 pixelBytes, u32 stride, u32 capacity,
                      u32 left, u32 top, u32 right, u32 bottom) {
    const char *what = imageName(image, depth);
    unsigned i;
    if (!image) return;
    for (i = 0; i < c->count && (c->ids[i].what != what || c->ids[i].image != image); i++) {
    }
    if (i == c->count) {
        if (i == sizeof(c->ids) / sizeof(c->ids[0])) i--;
        else c->count++;
        c->stop.what = what;
        c->stop.image = image;
        c->ids[i].what = what;
        c->ids[i].image = image;
        c->ids[i].id = stale_record(c->map, &c->stop);
        if (!c->ids[i].id) {
            port_fatal("stale picture memory: the %u records are full at picture task %u (%s); the map cannot name "
                       "the %s at 0x%08X", c->map->capacity - 1, (unsigned)c->stop.task, c->stop.reason, what,
                       (unsigned)image);
        }
    }
    stale_markRect(c->map, c->ids[i].id, image, pixelBytes, stride, capacity, left, top, right, bottom);
}

static u32 screenPixels(void) {
    return gScreenWidth > 0 && gScreenHeight > 0 && (u32)gScreenWidth <= (PORT_RAM_SIZE/2)/(u32)gScreenHeight ?
        (u32)gScreenWidth * (u32)gScreenHeight : 0;
}

/* Marks a box of the current images, clipped to the scissor. A draw (draw set) never writes the scissor's bottom
   row, and writes its right column only in the fill or copy cycle (measured on the reference RDP). A
   command that the scan does not know keeps both edges. */
static void staleBox(StaleScan *c, PictureState *s, u32 left, u32 top, u32 right, u32 bottom, int color, int depth,
                     int draw) {
    /* 1: the box keeps the scissor's right column (bottom row). */
    int rightEdge = !draw || ((s->modeHigh >> 20) & 3) >= 2, bottomEdge = !draw;
    if (!s->haveScissor) left = top = 0, right = bottom = 1024;
    if (left < s->left) left = s->left;
    if (top < s->top) top = s->top;
    if (s->haveScissor && right > s->right + rightEdge) right = s->right + rightEdge;
    if (s->haveScissor && bottom > s->bottom + bottomEdge) bottom = s->bottom + bottomEdge;
    if (color && s->shadow) staleRect(c, (u32)(uintptr_t)s->shadow, 0, 1, s->stride, s->capacity, left, top, right, bottom);
    else if (color && s->target) staleRect(c, (u32)(uintptr_t)s->target, 0, 2, s->stride, s->capacity, left, top, right, bottom);
    if (depth && s->depth && !s->shadow) {
        staleRect(c, (u32)(uintptr_t)s->depth, 1, 2, s->stride, screenPixels(), left, top, right, bottom);
    }
}

static void fallBack(StaleScan *c, PictureState *s, const char *how) {
    u32 pixels = screenPixels(), width = gScreenWidth > 0 ? (u32)gScreenWidth : 0;
    c->stop.how = how;
    c->count = 0;
    if (s->shadow) staleRect(c, (u32)(uintptr_t)s->shadow, 0, 1, s->stride, s->capacity, 0, 0, s->stride, s->capacity);
    else if (s->target) staleRect(c, (u32)(uintptr_t)s->target, 0, 2, s->stride, s->capacity, 0, 0, s->stride, s->capacity);
    if (s->depth) staleRect(c, (u32)(uintptr_t)s->depth, 1, 2, width, pixels, 0, 0, width, 1024);
    staleRect(c, (u32)(uintptr_t)gFramebuffers[0], 0, 2, width, pixels, 0, 0, width, 1024);
    staleRect(c, (u32)(uintptr_t)gFramebuffers[1], 0, 2, width, pixels, 0, 0, width, 1024);
    staleRect(c, (u32)(uintptr_t)gZBuffer, 1, 2, width, pixels, 0, 0, width, 1024);
    if (gScreenCopy) staleRect(c, (u32)(uintptr_t)gScreenCopy, 0, 2, width, pixels, 0, 0, width, 1024);
    for (int i = 0; i < 4; i++) {
        u16 *row = port_pictureRowBuffer(i);
        if (row) staleRect(c, (u32)(uintptr_t)row, 0, 2, width, port_pictureRowCapacity(row), 0, 0, width, 1);
    }
}

/* The noise generator (raster.h). The rest of a stopped task draws nothing in the port, but on
   the reference its noisy pixels clock the generator. So after a stop whose rest could have
   clocked it, the port's word is not the reference's: loseNoise keeps the first cause, and
   unknownNoise marks each pixel that a later draw stores with the word, under one record for
   each image. Nothing measured fixes the word again after power-on, so it stays unknown. */
static struct {
    StaleStop cause;
    struct { u32 image; unsigned id; } ids[8];
    unsigned count;
} noiseLoss;

/* A mode that could clock the generator: noise RGB or alpha dither, or the combiner's noise input in either cycle.
   The cycle type is not looked at, except by the scan's fill rectangle: a fill-cycle fill with the noise dither
   bits does not move the reference's word (measured). */
static int noisyMode(const PictureState *s) {
    return ((s->modeHigh >> 6) & 3) == 2 || ((s->modeHigh >> 4) & 3) == 2 || ((s->combineHigh >> 20) & 15) == 7 ||
           ((s->combineHigh >> 5) & 15) == 7;
}

static void loseNoise(PictureState *s, const StaleStop *cause) {
    if (rasterNoise.unknown) return;
    rasterNoise.unknown = 1;
    noiseLoss.cause = *cause;
    noiseLoss.count = 0;
    /* A development draw can lose the word before a task stops: the trap arms, and the rest of this task marks. */
    if (port_staleArm()) s->written = port_staleWritten;
}

static void unknownNoise(void *context, const void *at, unsigned bytes) {
    PictureState *s = context;
    Stale *map = port_staleMap();
    u32 address = (u32)(uintptr_t)at, found;
    /* A mark that the store carried from what it read stays. */
    if (!map || stale_find(map, address, bytes, &found)) return;
    int depth = s->depth && !s->shadow && address - (u32)(uintptr_t)s->depth < screenPixels() * 2;
    u32 image = depth ? (u32)(uintptr_t)s->depth : s->shadow ? (u32)(uintptr_t)s->shadow : (u32)(uintptr_t)s->target;
    unsigned i;
    for (i = 0; i < noiseLoss.count && noiseLoss.ids[i].image != image; i++) {
    }
    if (i == noiseLoss.count) {
        StaleStop stop = noiseLoss.cause;
        if (i == sizeof(noiseLoss.ids) / sizeof(noiseLoss.ids[0])) i--;
        else noiseLoss.count++;
        stop.what = imageName(image, depth);
        stop.image = image;
        noiseLoss.ids[i].image = image;
        noiseLoss.ids[i].id = stale_record(map, &stop);
        if (!noiseLoss.ids[i].id) {
            port_fatal("stale picture memory: the %u records are full at picture task %u; the map cannot name the "
                       "%s at 0x%08X drawn with the unknown noise generator word", map->capacity - 1,
                       (unsigned)s->task, stop.what, (unsigned)image);
        }
    }
    stale_mark(map, noiseLoss.ids[i].id, address, bytes);
}

/* The carried memory colour (raster.h). The port's value is the reference's only after a measured
   event set it. A stopped task's rest, a command that the scan does not know or a rest that it cannot
   follow could change it: loseCarry makes it unknown and keeps the cause. While it is unknown,
   carriedMemory marks each pixel that a later draw stores with it, under one record for each image
   and loss. It becomes known again at the next draw with image read that the port draws. */
static struct {
    StaleStop cause;
    struct { u32 image; unsigned id; } ids[8];
    unsigned count;
} carryLoss = {.cause = {.reason = "power-on", .carry = "is unknown from"}};

/* A draw in this mode could change the carried value: every draw but a fill-cycle or copy-cycle one and a
   one-cycle one without image read (raster.h), and every draw to the 8-bit target. */
static int carryMode(const PictureState *s) {
    unsigned cycle = (s->modeHigh >> 20) & 3;
    return s->shadow || !(cycle >= 2 || (cycle == 0 && !(s->modeLow & 0x40)));
}

/* The first of two blender cycles reads the carried value: the memory form IN * IN_A + MEM * (1 - IN_A). */
static int readsCarry(const PictureState *s) {
    u32 low = s->modeLow;
    return ((s->modeHigh >> 20) & 3) == 1 && ((low >> 30) & 3) == 0 && ((low >> 26) & 3) == 0 &&
           ((low >> 22) & 3) == 1 && ((low >> 18) & 3) == 0;
}

static void loseCarry(PictureState *s, const StaleStop *cause) {
    rasterCarry = (PortRasterCarry){0};
    carryLoss.cause = *cause;
    carryLoss.count = 0;
    if (port_staleArm()) s->written = port_staleWritten;
}

/* A draw that the port drew made a value that it knew unknown (raster.h: an effect that is not modelled): later
   marks name this draw. */
static void carryDropped(PictureState *s, int wasKnown, u32 w0, u32 w1) {
    if (!wasKnown || rasterCarry.known) return;
    StaleStop cause = {.task = s->task, .state = port_oracleFrameCount ? port_oracleFrameCount() : 0,
                       .reason = "a draw whose effect on the carried value is not modelled", .pc = s->pc,
                       .w0 = w0, .w1 = w1, .modes = {s->modeHigh, s->modeLow, s->combineHigh, s->combineLow},
                       .carry = "drew"};
    loseCarry(s, &cause);
}

static void rectangleCarry(PictureState *s, u32 w0, u32 w1) {
    int wasKnown = rasterCarry.known;
    port_rasterCarryRectangle(&rasterCarry, s->modeHigh, s->modeLow, s->shadow != NULL);
    carryDropped(s, wasKnown, w0, w1);
}

static unsigned carryRead(void *context, const void *at) {
    (void)context;
    Stale *map = port_staleMap();
    u32 found;
    const StaleStop *stop = map ? stale_find(map, (u32)(uintptr_t)at, 2, &found) : NULL;
    return stop ? (unsigned)(stop - map->records) : 0;
}

static void carriedMemory(void *context, const void *at, unsigned bytes, const PortRasterCarry *carry) {
    PictureState *s = context;
    Stale *map = port_staleMap();
    u32 address = (u32)(uintptr_t)at, found;
    /* A mark that the store carried from its own pixel stays. */
    if (!map || stale_find(map, address, bytes, &found)) return;
    if (carry->known) {
        stale_mark(map, carry->mark, address, bytes);
        return;
    }
    if (carryDraw.active && carry->lost) {
        /* The draw knew the value: this draw lost it. */
        carryDraw.active = 0;
        carryLoss.cause = carryDraw.cause;
        carryLoss.count = 0;
    }
    u32 image = s->target ? (u32)(uintptr_t)s->target : (u32)(uintptr_t)s->shadow;
    unsigned i;
    for (i = 0; i < carryLoss.count && carryLoss.ids[i].image != image; i++) {
    }
    if (i == carryLoss.count) {
        StaleStop stop = carryLoss.cause;
        if (i == sizeof(carryLoss.ids) / sizeof(carryLoss.ids[0])) i--;
        else carryLoss.count++;
        stop.what = imageName(image, 0);
        stop.image = image;
        if (!stop.carry) stop.carry = "stopped at";
        carryLoss.ids[i].image = image;
        carryLoss.ids[i].id = stale_record(map, &stop);
        if (!carryLoss.ids[i].id) {
            port_fatal("stale picture memory: the %u records are full at picture task %u; the map cannot name the "
                       "%s at 0x%08X drawn with the unknown carried memory colour", map->capacity - 1,
                       (unsigned)s->task, stop.what, (unsigned)image);
        }
    }
    stale_mark(map, carryLoss.ids[i].id, address, bytes);
}

/* One command of the scan. Returns NULL, or why the scan cannot go on. */
static const char *scanCommand(StaleScan *c, PictureState *s, u32 w0, u32 w1) {
    unsigned op = w0 >> 24;
    int depth = (s->modeLow & 0x20) != 0; /* Z_UPD */
    u32 left = ((w1 >> 12) & 4095) / 4, top = (w1 & 4095) / 4;
    u32 right = (((w0 >> 12) & 4095) + 3) / 4 + 1, bottom = ((w0 & 4095) + 3) / 4 + 1;
    if ((op >= 5 && op <= 7) || (op >= 16 && op < 32) || (op >= 0xc8 && op <= 0xcf)) {
        staleBox(c, s, 0, 0, 1024, 1024, 1, depth, 1);
        c->noise |= noisyMode(s);
        c->carry |= carryMode(s);
        return NULL;
    }
    switch (op) {
    case G_TEXRECT:
    case G_TEXRECTFLIP:
        staleBox(c, s, left, top, right, bottom, 1, depth, 1);
        c->noise |= noisyMode(s);
        c->carry |= carryMode(s);
        return NULL;
    case G_FILLRECT:
        staleBox(c, s, left, top, right, bottom, 1, 0, 1);
        c->noise |= ((s->modeHigh >> 20) & 3) != 3 && noisyMode(s);
        c->carry |= carryMode(s);
        return NULL;
    case G_MOVEWORD:
        return ((w0 >> 16) & 255) == G_MW_SEGMENT ? command(s, w0, w1) : NULL;
    case G_SETCIMG:
    case G_SETZIMG:
    case G_SETSCISSOR:
    case G_SETOTHERMODE_H:
    case G_SETOTHERMODE_L:
    case G_RDPSETOTHERMODE:
    case G_SETCOMBINE:
        return command(s, w0, w1);
    case G_NOOP: case G_RDPLOADSYNC: case G_RDPTILESYNC: case G_RDPPIPESYNC: case G_RDPFULLSYNC:
    case G_SETCONVERT: case G_SETPRIMDEPTH: case G_SETFOGCOLOR: case G_SETBLENDCOLOR: case G_SETTIMG:
    case G_SETTILE: case G_SETTILESIZE: case G_SETPRIMCOLOR: case G_SETENVCOLOR:
    case G_SETFILLCOLOR: case G_LOADTILE: case G_LOADTLUT: case G_LOADBLOCK: case G_MTX: case G_POPMTX:
    case G_MOVEMEM: case G_GEOMETRYMODE: case G_TEXTURE: case G_VTX: case G_MODIFYVTX: case G_RDPHALF_2:
        return NULL;
    default:
        staleBox(c, s, 0, 0, 1024, 1024, 1, 1, 0);
        c->noise = 1;
        c->carry = 1;
        return NULL;
    }
}

/* The scan of a stopped task. list, bytes, stack and depth are the walker's state after the stopping
   command (w0, w1). walked is 0 if the task stopped before its walk. */
static void scanRest(Stale *map, PictureState *s, unsigned number, const char *reason, u32 pc, u32 w0, u32 w1,
                     const Gfx *list, u32 bytes, ListFrame *stack, unsigned depth, int walked) {
    StaleScan c = {.map = map, .stop = {.task = number, .state = port_oracleFrameCount ? port_oracleFrameCount() : 0, .reason = reason,
                   .pc = pc, .w0 = w0, .w1 = w1, .modes = {s->modeHigh, s->modeLow, s->combineHigh, s->combineLow}}};
    unsigned budget = PORT_RAM_SIZE / sizeof(Gfx);
    /* A task that never walked, or whose list ran out or looped, has no rest that the scan can follow. */
    const char *why = !walked || !strcmp(reason, "list bounds") || !strcmp(reason, "list command limit") ? reason : NULL;
    /* The RDP keeps its registers across tasks: the next task starts from the state at the stop, as before. */
    static PictureState saved;
    saved = *s;
    s->dry = 1;
    while (!why && budget--) {
        unsigned op = w0 >> 24;
        if (op == G_ENDDL) {
            if (!depth) break;
            depth--;
            list = stack[depth].next;
            bytes = stack[depth].remaining;
        } else if (op == G_DL) {
            u32 address = addressOf(s, w1), push = (w0 >> 16) & 255;
            if (readableBytes(address) < sizeof(Gfx) || (address & 7) || push > 1 || (!push && depth == PORT_LIST_DEPTH)) {
                why = "a display list that the scan cannot follow";
                break;
            }
            if (!push) {
                stack[depth].next = list;
                stack[depth++].remaining = bytes;
            }
            list = (const Gfx *)port_hostPtr(address);
            bytes = readableBytes(address);
        } else if (op == G_RDPHALF_1) {
            /* A microcode load: the scan follows the images, which do not depend on the microcode. */
            if (bytes < sizeof(Gfx) || list->words.w0 >> 24 != G_LOAD_UCODE) {
                why = "a microcode continuation that the scan cannot follow";
                break;
            }
            list++;
            bytes -= sizeof(Gfx);
        } else {
            why = scanCommand(&c, s, w0, w1);
            if (op == G_TEXRECT || op == G_TEXRECTFLIP) {
                if (bytes < 2*sizeof(Gfx)) break;
                list += 2;
                bytes -= 2*sizeof(Gfx);
            }
        }
        if (why || bytes < sizeof(Gfx)) break;
        w0 = list->words.w0;
        w1 = list->words.w1;
        list++;
        bytes -= sizeof(Gfx);
    }
    if (budget == (unsigned)-1) why = "the scan's command limit";
    if (why) fallBack(&c, s, why);
    *s = saved;
    /* A rest that the scan could not follow could have clocked the generator too. */
    if (c.noise || why) {
        StaleStop stop = c.stop;
        stop.noise = "stopped at";
        loseNoise(s, &stop);
    }
    /* And the carried memory colour. */
    if (c.carry || why) {
        StaleStop stop = c.stop;
        stop.carry = "stopped at";
        loseCarry(s, &stop);
    }
}

static void pictureTask(const OSTask *task);
#if defined(PORT_NEED_ONLY) && !defined(PORT_REDRAW)
#include "need_only.h"
#endif

/* Host code writes the game's images here: the trap of stale memory stands aside. */
void port_pictureTask(const OSTask *task) {
    port_staleSuspend();
    pictureTask(task);
    port_staleResume();
}

static void pictureTask(const OSTask *task) {
    static u32 number;
#ifndef PORT_REDRAW
    const char *opt = host_getenv("PORT_PICTURE");
    if (!livePlay() && (!opt || opt[0] != '1' || opt[1] != '\0')) {
        return;
    }
#endif
    if (!liveOnly() && !hiddenCoverage) hiddenCoverage = host_bufAlloc(PORT_RAM_SIZE/2);
    const Gfx *list = (const Gfx *)task->t.data_ptr;
    ListFrame stack[PORT_LIST_DEPTH];
    unsigned depth = 0;
    u32 bytes = task->t.data_size, pc = (u32)(uintptr_t)list, w0 = 0, w1 = 0;
    static PictureState state;
#ifdef PORT_REDRAW
    state = redraw->state;
#endif
    state.segments = 0;
    state.changed = 0;
    state.written = port_staleMap() ? port_staleWritten : NULL;
    const char *reason = "list bounds";
    int ucode = port_pictureUcode(task->t.ucode, task->t.ucode_data);
    port_geometryInit(&state.geometry, (unsigned)ucode);
    number++;
    state.task = number;
#ifdef PORT_RT64_COMPARE
    if (watchSurfaces()) port_liveCompareTask(0, 0);
#endif
#ifdef PORT_RT64_INPROC
    port_liveTaskStart();
#endif
    int walked = 0;
    if (ucode < 0 || ucode >= 8) {
        reason = "unknown microcode";
    } else if (!(pc & 7) && !(bytes & 7) && taskSpan(list, pc, bytes)) {
#if defined(PORT_NEED_ONLY) && !defined(PORT_REDRAW)
        needStart(&state, list, bytes);
#endif
#ifdef PORT_RT64_LIVE
        if (port_liveGBI()) port_liveUcode(task->t.ucode, task->t.ucode_data, task->t.ucode_data_size, 0);
#endif
        walked = 1;
        /* A cyclic list can branch forever without growing the RSP stack. */
        unsigned budget = PORT_RAM_SIZE / sizeof(Gfx);
        while (bytes >= sizeof(Gfx) && budget--) {
            pc = state.pc = (u32)(uintptr_t)list;
#ifdef PORT_WIDE_CAPACITY_TEST
            if (!depth) wide_measureCommand(pc, port_liveIndex(), wide_uploaded());
#endif
            w0 = list->words.w0;
            w1 = list->words.w1;
#if defined(PORT_REDRAW) && defined(PORT_NEED_GUARD)
            if (redrawStops(state.target, w0 >> 24)) break;
#endif
#ifdef PORT_RT64_FEATURES
            unsigned opcode = w0 >> 24;
            int draw = opcode == G_TEXRECT || opcode == G_FILLRECT || opcode == G_SETSCISSOR ||
                       (opcode == G_MTX && (w0 & G_MTX_PROJECTION));
            /* Take the first index before any of the three TEXRECT pairs. */
            u32 index = draw ? port_liveIndex() : 0;
#endif
            list++;
            bytes -= sizeof(Gfx);
            if (w0 >> 24 == G_ENDDL) {
                if (!depth) {
                    reason = "end";
                    break;
                }
                depth--;
                list = stack[depth].next;
                bytes = stack[depth].remaining;
            } else if (w0 >> 24 == G_DL) {
                u32 address = addressOf(&state, w1);
                u32 span = readableBytes(address);
                u32 push = (w0 >> 16) & 255;
                if (span < sizeof(Gfx) || (address & 7) || push > 1 || (!push && depth == PORT_LIST_DEPTH)) {
                    reason = "display list";
                    break;
                }
                if (!push) {
                    stack[depth].next = list;
                    stack[depth++].remaining = bytes;
                }
                list = (const Gfx *)port_hostPtr(address);
                bytes = span;
#ifdef PORT_RT64_FEATURES
                port_sideCall(depth, address, push == G_DL_NOPUSH);
#endif
            } else if (w0 >> 24 == G_RDPHALF_1) {
                if (bytes < sizeof(Gfx) || list->words.w0 >> 24 != G_LOAD_UCODE) {
                    reason = "microcode continuation";
                    break;
                }
                int next = port_pictureUcode((const u64 *)port_hostPtr(list->words.w1),(const u64 *)port_hostPtr(w1));
                if (next < 0 || next >= 8) {
                    reason = "unknown microcode";
                    break;
                }
                /* The load copies the new build's data over the state that it does not keep (geometry.c).
                   port_pictureUcode matched w1 to gUcodeData or gAltUcodeData: the game's microcode buffer,
                   which holds the build's 0x6C0 bytes of data from the ROM (cutscene_loadMicrocodes). */
                port_geometryLoadUcode(&state.geometry, (unsigned)next, (const uint8_t *)port_hostPtr(w1),
                                       (list->words.w0 & 0xfff) + 1);
#ifdef PORT_RT64_LIVE
                if (port_liveGBI()) port_liveUcode((const u64 *)port_hostPtr(list->words.w1),
                    (const u64 *)port_hostPtr(w1), (list->words.w0 & 0xfff) + 1, list->words.w0);
#endif
                list++;
                bytes -= sizeof(Gfx);
            } else if (w0 >> 24 == G_TEXRECT) {
                if (bytes < 2*sizeof(Gfx) || list[0].words.w0 >> 24 != G_RDPHALF_1 ||
                    list[1].words.w0 >> 24 != G_RDPHALF_2) {
                    reason = "texture rectangle continuation";
                    break;
                }
                if (port_liveGBI()) {
#if defined(PORT_RT64_INPROC) && defined(PORT_WIDE_VIEWS)
                    port_liveRect();
#endif
                    port_livePair(w0, w1);
                    port_livePair(list[0].words.w0, list[0].words.w1);
                    port_livePair(list[1].words.w0, list[1].words.w1);
                } else if (liveBoth()) {
                    u32 words[] = {w0, w1, list[0].words.w1, list[1].words.w1};
                    port_liveWords(words, 4);
                }
                if (liveOnly()) {
                    u32 words[] = {w0, w1, list[0].words.w1, list[1].words.w1};
                    if (!port_liveGBI()) port_liveWords(words, 4);
                    reason = NULL;
                } else {
                    reason = softwareResult(&state, textureRectangle(&state, w0, w1, list[0].words.w1, list[1].words.w1));
                }
                if (reason) break;
                list += 2;
                bytes -= 2*sizeof(Gfx);
            } else {
#ifdef PORT_RT64_FEATURES
                state.depthInList = depth;
#endif
                reason = command(&state, w0, w1);
                if (reason) break;
                if (port_liveRDP()) {
                    unsigned op = w0 >> 24;
#ifdef PORT_RT64_LIVE
                    /* The walker already resolved the image address and validated the mode mask. */
                    if (livePlay() && op == G_SETTIMG) {
                        pipeState.imageCommand = w0;
                        port_textureImage(&pipeState.texture, w0, state.texture.address);
                    } else if (livePlay() && (op == G_SETTILE || op == G_SETTILESIZE || op == G_RDPSETOTHERMODE ||
                                              op == G_SETOTHERMODE_H || op == G_SETOTHERMODE_L)) {
                        command(&pipeState, w0, w1);
                    }
#endif
                    if (op == G_SETOTHERMODE_H || op == G_SETOTHERMODE_L) {
                        const PictureState *regs = pipeRegisters(&state);
                        port_livePair(0xef000000 | regs->modeHigh, regs->modeLow);
                    } else if (op == G_SETCIMG || op == G_SETZIMG) {
                        u32 host = op == G_SETZIMG ? (u32)(uintptr_t)state.depth :
                            (state.shadow ? (u32)(uintptr_t)state.shadow : (u32)(uintptr_t)state.target);
                        if (op == G_SETCIMG)
                            port_liveTarget(host, state.capacity * (state.shadow ? 1 : 2), !!state.shadow);
                        u32 address = port_liveSurface(host, 1);
                        if (!address) liveError("live RT64 task %u unmapped target %08x", number, host);
                        port_livePair(w0, address);
                    } else if (op >= G_RDPLOADSYNC && op != G_SETTIMG) {
#ifdef PORT_RT64_FEATURES
                        if (op == G_SETTILESIZE) port_slideTile(port_liveIndex(), pc);
#endif
                        port_livePair(w0, w1);
                    }
                }
            }
#ifdef PORT_RT64_FEATURES
            if (draw && port_liveGBI() && livePlay())
                port_sideDraw(index, pc, w0, w1, state.geometry.ucode, stack, depth);
#endif
            reason = "list bounds";
        }
        if (budget == (unsigned)-1) reason = "list command limit";
    }
#ifdef PORT_REDRAW
    redraw->state = state;
    return;
#elif defined(PORT_NEED_ONLY)
    needEnd(&state);
#endif
    if (livePlay()) {
        if (w0 >> 24 != G_ENDDL || depth) {
            port_log("live RT64 task %u: %s at %08x (%08x %08x)", number, reason, pc, w0, w1);
            port_log("ucode=%u mode=%08x", state.geometry.ucode, state.geometry.mode);
            host_exit(2);
        }
#ifdef PORT_RT64_COMPARE
        if (watchSurfaces()) port_liveCompareTask(1, pipeOnly);
#endif
        port_liveTask(number);
#ifdef PORT_RT64_LIVE
        if (pipeOnly) {
            state = atStop;
            pipeOnly = 0;
        }
#endif
        return;
    }
    /* The comparison sends only the words up to a software stop. */
    if (liveBoth()) {
#ifdef PORT_RT64_COMPARE
        port_liveCompareTask(1, w0 >> 24 != G_ENDDL || depth);
#endif
        port_liveTask(number);
        if (!port_liveCompare() && w0 >> 24 == G_ENDDL && !depth) return;
    }
    DevReplay *dev = port_devReplay();
    if (dev) {
        char line[640];
        int ended = reason != NULL && !strcmp(reason, "end");
        /* A stopped task may have drawn into its current image without setting it. */
        if (!ended) port_devTarget(dev, framebufferSlot(state.target));
        if (port_devTaskEnd(dev, number, ended ? NULL : reason, line, sizeof line)) port_log("development %s", line);
    }
    if (reason == NULL || strcmp(reason, "end") != 0) {
        Stale *map = port_staleArm();
        if (map) scanRest(map, &state, number, reason, pc, w0, w1, list, bytes, stack, depth, walked);
    }
    if (host_getenv("PORT_LIVE_VIDEO_FD") && !host_getenv("PORT_LIVE_STATE") &&
        w0 >> 24 == G_ENDDL && !depth) return;
    port_log("picture task %u: %s at %08x (%08x %08x), %llu pixel changes",
             number, reason, pc, w0, w1, (unsigned long long)state.changed);
    if (state.changed) {
        port_log("picture task %u: first change (%u,%u) at %08x: %04x -> %04x",
                 number, state.firstX, state.firstY, state.firstAddress, state.oldValue, state.newValue);
    }
}
