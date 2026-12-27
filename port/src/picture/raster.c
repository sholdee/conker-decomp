/* Subpixel and attribute arithmetic measured against the original boot draws.
   A pixel covers up to eight positions on the RDP's four quarter-pixel rows. */
#include "raster_mode.h"
#include "raster_threads.h"
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int32_t base, dx, de, dy;
} Plane;

static int signedY(uint32_t word) {
    return (int)((word & 0x3fff) ^ 0x2000) - 0x2000;
}

static int32_t lane(const uint32_t *words, unsigned index) {
    unsigned shift = index & 1 ? 0 : 16;
    return (int32_t)(((words[index/2] >> shift) << 16) | ((words[index/2+4] >> shift) & 65535));
}

static Plane attribute(const uint32_t *words, unsigned index) {
    Plane p = {lane(words,index), lane(words+2,index), lane(words+8,index), lane(words+10,index)};
    return p;
}

static int32_t threeQuarters(int32_t slope) {
    slope &= ~511;
    return slope - (slope >> 2);
}

/* The helpers of the pixel loop are always inlined: the loop has two copies (drawRows, drawLoggedRows), and a call
   for each pixel costs more than the copies. */

/* The major edge selects the first or the last quarter-row as the span
   anchor. Attributes originate on the integer pixel left of that edge. */
static inline __attribute__((always_inline)) int32_t spanBase(Plane p, int row, int late, int32_t edge) {
    int64_t value = ((int64_t)p.base + (int64_t)row*p.de) & ~INT64_C(511);
    if (late) value += (int64_t)threeQuarters(p.de) - threeQuarters(p.dy);
    value -= ((edge >> 8) & 255) * (int64_t)((p.dx >> 8) & ~1);
    return (int32_t)((uint32_t)value & ~1023u);
}

/* The rounded reciprocals (2^20 + bin/2) / bin for bin 64 to 128, the breakpoints of the divider. Black/white
   ramps across the 16,384 possible normalized inputs show that the seventh breakpoint (bin 70) rounds down in its
   table: it is one lower. test_raster_dither checks the table against the formula. */
static const int32_t reciprocals[65] = {
    16384, 16132, 15888, 15650, 15420, 15197, 14979, 14769, 14564, 14364, 14170, 13981, 13797, 13618, 13443, 13273,
    13107, 12945, 12788, 12633, 12483, 12336, 12193, 12053, 11916, 11782, 11651, 11523, 11398, 11275, 11155, 11038,
    10923, 10810, 10700, 10592, 10486, 10382, 10280, 10180, 10082, 9986, 9892, 9800, 9709, 9620, 9533, 9447,
    9362, 9279, 9198, 9118, 9039, 8962, 8886, 8812, 8738, 8666, 8595, 8525, 8456, 8389, 8322, 8257,
    8192,
};

int32_t port_rasterReciprocal(unsigned bin) {
    return bin >= 64 && bin <= 128 ? reciprocals[bin - 64] : 0;
}

/* The normalized divider mantissa is a straight-line interpolation between
   adjacent rounded reciprocals. The input lanes have sixteen integer bits, so w is 1 to 32,767 here, its
   normal 16,384 to 32,767 and bin 64 to 127. */
static int32_t dividedCoord(int32_t coordinate, int32_t w) {
    if (w <= 0) return INT32_MAX;
    unsigned shift = (unsigned)__builtin_clz((uint32_t)w) - 17;
    uint32_t normal = (uint32_t)w << shift;
    unsigned bin = normal >> 8;
    int32_t start = reciprocals[bin - 64];
    int32_t end = reciprocals[bin + 1 - 64];
    int32_t inverse = start + (((end-start)*(int32_t)(normal&255)) >> 8);
    int64_t scaled = (int64_t)coordinate * inverse;
    scaled = shift < 14 ? scaled >> (13-shift) : scaled * 2;
    return (int32_t)scaled;
}

static int32_t clampCoord(int32_t value) {
    return value < -32768 ? -32768 : value > 32767 ? 32767 : value;
}

static int32_t texDivide(int32_t coordinate, int32_t w) {
    return clampCoord(dividedCoord(coordinate,w));
}

unsigned port_rasterCompressZ(int z) {
    unsigned depth = z < 0 ? 0 : z > 0x3ffff ? 0x3ffff : (unsigned)z;
    unsigned exponent = 0;
    while (exponent < 7 && depth >= 0x40000 - (1u << (17-exponent))) exponent++;
    unsigned base = 0x40000 - (1u << (18-exponent));
    return exponent*8192 + ((depth-base) >> (exponent < 6 ? 6-exponent : 0))*4;
}

unsigned port_rasterExpandZ(unsigned packed) {
    unsigned exponent = packed >> 13;
    unsigned base = 0x40000 - (1u << (18-exponent));
    return base + (((packed>>2)&2047) << (exponent < 6 ? 6-exponent : 0));
}

unsigned port_rasterDepthTolerance(unsigned packed, unsigned storedLog, unsigned incomingDelta) {
    unsigned storedDelta=1u<<storedLog;
    unsigned precision=packed>>13;
    if (precision<3) {
        storedDelta*=2;
        if (storedDelta<(16u>>precision)) storedDelta=16u>>precision;
    }
    return 8*(incomingDelta>storedDelta ? incomingDelta : storedDelta);
}

static const uint8_t magicDither[4][4] = {
    {0,6,1,7}, {4,2,5,3}, {3,5,2,4}, {7,1,6,0}
};

/* One step of the generator. The zero state starts at the reference's power-on word, 3 (raster.h). */
static uint32_t noiseStep(PortRasterNoise *noise) {
    if (!noise->initialized) {
        noise->seed=3;
        noise->initialized=1;
    }
    noise->seed=noise->seed*214013+2531011;
    return noise->seed;
}

#ifdef PORT_NEED_ONLY
/* The step is x * a + c: the square of a step is again such a step, so n steps take log2(n) of them. */
void port_rasterNoiseSkip(PortRasterNoise *noise, uint64_t steps) {
    uint32_t a = 214013, c = 2531011;
    if (!steps) return;
    if (!noise->initialized) {
        noise->seed=3;
        noise->initialized=1;
    }
    for (; steps; steps >>= 1) {
        if (steps & 1) noise->seed = noise->seed*a + c;
        c *= a + 1;
        a *= a;
    }
}
#endif

void port_rasterDither(PortRasterNoise *noise, int *alpha, int *rgb) {
    *alpha=(int)((noiseStep(noise)>>16)&7);
    *rgb=(int)((noiseStep(noise)>>16)&511);
}

/* With noise alpha dither and magic-square RGB dither, each pixel takes one draw, for alpha only: three bits
   from the draw as in port_rasterDither, and the trailing pixel of a two-cycle span one draw (the cases
   open-xlu2shadeadnz-* of raster_table.tsv: the noise state after the draw is half the steps of noise in both
   paths). */
static void ditherAlpha(PortRasterNoise *noise, int *alpha) {
    *alpha=(int)((noiseStep(noise)>>16)&7);
}

/* With noise RGB dither and alpha dither off, each pixel takes one draw, for RGB only (the cases
   layout-rgbnoise-* of raster_table.tsv: the noise state after the draw is one step per clocked pixel). */
static void ditherRGB(PortRasterNoise *noise, int *rgb) {
    *rgb=(int)((noiseStep(noise)>>16)&511);
}

static inline __attribute__((always_inline)) unsigned quantize(unsigned color, unsigned threshold) {
    unsigned level = color>>3;
    return level + (level < 31 && (color&7) > threshold);
}

static int32_t projectedCoord(int32_t coordinate, int32_t w) {
    return dividedCoord(coordinate>>16, w>>16);
}

static inline __attribute__((always_inline)) int32_t textureCoord(int32_t coordinate, int32_t w) {
    return texDivide(coordinate>>16, w>>16);
}

static unsigned separation(int a, int b) { /* one less if a < b (the cases open-fogmip11-grad-*); paraLLEl-RDP: */
    return (unsigned)(a>b ? a-b : b-a-(a!=b)); /* parallel-rdp/shaders/texture.h lines 941 to 946 */
}

/* TEXEL0 and TEXEL1 of the mip chain at one pixel, and LOD_FRACTION. The
   first combiner cycle of a mip-mapped mode blends them. */
static inline __attribute__((always_inline))
void mipTexels(const PortRaster *r, const RasterMode *m, unsigned tile, unsigned maxLevel, const Plane p[3],
               const int32_t value[3], int xdir, uint32_t *texel0, uint32_t *texel1, unsigned *lodFraction) {
    int dividedS=projectedCoord(value[0],value[2]);
    int dividedT=projectedCoord(value[1],value[2]);
    int s=clampCoord(dividedS), t=clampCoord(dividedT);
    unsigned lod=0;
    for (unsigned i=0;i<2;i++) {
        int start=i ? dividedT : dividedS;
        int across=projectedCoord((int32_t)((uint32_t)value[i]+(uint32_t)(p[i].dx&~31)*xdir),
                                (int32_t)((uint32_t)value[2]+(uint32_t)(p[2].dx&~31)*xdir));
        int down=projectedCoord((int32_t)((uint32_t)value[i]+(uint32_t)(p[i].dy&~32767)),
                              (int32_t)((uint32_t)value[2]+(uint32_t)(p[2].dy&~32767)));
        /* LOD sees the signed 17-bit divider results before the sampler
           clamps them to 16 bits. Overflow at any of the three positions
           selects the coarsest mip, including a nonpositive W. */
        if (start < -65536 || start > 65535 || across < -65536 || across > 65535 ||
            down < -65536 || down > 65535) {
            lod=0x7fff;
            break;
        }
        unsigned horizontal=separation(across,start), vertical=separation(down,start);
        if (lod<horizontal) lod=horizontal;
        if (lod<vertical) lod=vertical;
    }
    /* Detail texturing inserts a finer tile before the regular mip chain.
       Magnification blends it into the base mip at the clamped level of detail. */
    int detail = m->detail; /* without detail and sharpen, minLevel does not change the LOD: */
    if (detail && lod<r->minLevel) lod=r->minLevel; /* paraLLEl-RDP, parallel-rdp/shaders/texture.h lines 962 to 966 */
    unsigned level=lod<32 ? 0 : 26-(unsigned)__builtin_clz(lod);
    unsigned fraction=lod<32 ? 0 : ((lod*8)>>level)&255;
    if (level>=maxLevel) {level=maxLevel;fraction=255;}
    if (detail && lod >= 32) tile++;
    if (detail && lod < 32) fraction = lod * 8;
    *texel0=r->sample(r->textureContext,(tile+level)&7,s,t);
    unsigned nextLevel = level + (level<maxLevel || (detail && lod<32));
    *texel1=r->sample(r->textureContext,(tile+nextLevel)&7,s,t);
    *lodFraction=fraction;
}

/* The values of the combiner operands at one pixel: red, green, blue and alpha. */
typedef int32_t Operands[OPERAND_COUNT][4];

static inline __attribute__((always_inline))
void setColor(Operands v, unsigned operand, unsigned alphaOperand, uint32_t rgba) {
    for (unsigned i = 0; i < 4; i++) v[operand][i] = (int32_t)((rgba >> (24 - 8 * i)) & 255);
    for (unsigned i = 0; i < 4; i++) v[alphaOperand][i] = v[operand][3];
}

static inline __attribute__((always_inline)) int32_t term(const RasterTerm *t, Operands v, unsigned channel) {
    return (((v[t->a][channel] - v[t->b][channel]) * v[t->c][channel] + 128) >> 8) + v[t->d][channel];
}

/* The value that the second cycle reads as COMBINED. The first cycle's
   result keeps 9 bits. Values 0x180 to 0x1ff are below 0 and read as 0.
   Values 0x100 to 0x17f are read as they are. Source: the cases overflow-a*,
   overflow-d* and ovfalpha-* of the synthetic table, which read it as A and
   as D, for RGB and alpha. A value above 255 as C is not measured: the cases
   overflow-c* also read TEXEL0 in the second cycle, and that differs. */
static inline __attribute__((always_inline)) int32_t firstCycleResult(int32_t value) {
    int32_t bits = value & 0x1ff;
    return bits >= 0x180 ? 0 : bits;
}

/* The result of the last cycle for the 16-bit target. It keeps 9 bits, as
   the first cycle's: values 0x180 to 0x1ff are below 0 and give 0, and
   values 0x100 to 0x17f give 255. So a result below -128 gives 255. Source:
   the cases lastcyc-* of the synthetic table (results from -255 to 510): RGB
   in one cycle and in the second of two cycles, and alpha in one cycle; and
   open-fog2tex-v6 and -v7. Alpha in the second of two cycles and the 8-bit
   target are not measured: combine() gives them the result as is, as before
   the rule. */
static inline __attribute__((always_inline)) int32_t lastCycleResult(int32_t value) {
    int32_t bits = firstCycleResult(value);
    return bits > 255 ? 255 : bits;
}

/* The shade colour and alpha that the combiner reads keep 9 bits, as the last cycle's result: modulo 0x200,
   values 0x100 to 0x17f give 255, and values 0x180 to 0x1ff are below 0 and give 0. Source: the cases shade-*
   of raster_table.tsv (shade values from -384 to about 1,270, RGB and alpha, in one cycle and as C of the
   two-cycle mip draw). Barn Boys task 1,525 has shade 394, 437 and 498 at one pixel. */
static inline __attribute__((always_inline)) int32_t shadeValue(int32_t value) {
    return lastCycleResult(value);
}

/* Each cycle computes ((A - B) * C + 128) >> 8, plus D, for RGB and alpha. The
   second cycle reads the first through COMBINED. */
static inline __attribute__((always_inline)) void combine(const RasterMode *m, Operands v, int32_t out[4]) {
    for (unsigned k = 0; k < (m->cycles == 2 ? 2u : 1u); k++) {
        const RasterCycle *c = &m->combine[k];
        for (unsigned i = 0; i < 3; i++) out[i] = term(&c->rgb, v, i);
        out[3] = term(&c->alpha, v, 3);
        if (k == 0 && m->cycles == 2)
            for (unsigned i = 0; i < 4; i++) out[i] = firstCycleResult(out[i]);
        else if (!m->target8)
            for (unsigned i = 0; i < (m->cycles == 2 ? 3u : 4u); i++) out[i] = lastCycleResult(out[i]);
        for (unsigned i = 0; i < 4; i++) v[OPERAND_COMBINED][i] = out[i];
        for (unsigned i = 0; i < 4; i++) v[OPERAND_COMBINED_ALPHA][i] = out[3];
    }
}

/* The blender cycles for one channel of the 16-bit target. */
static inline __attribute__((always_inline))
unsigned blendChannel(const RasterMode *m, const PortRaster *r, unsigned channel, unsigned i,
                      unsigned memory, unsigned carried, int alpha, int coverageBlend, unsigned samples,
                      unsigned oldCount, int deltaShift) {
    for (unsigned k = 0; k < (m->cycles == 2 ? 2u : 1u); k++) {
        /* The first of two cycles reads the carried memory colour (raster.h), and blends at alpha 255 too. */
        if (k == 0 && m->cycles == 2 && m->blender[0] == BLEND_ALPHA) {
            unsigned a = (unsigned)alpha >> 3;
            channel = (channel * a + carried * (32 - a)) >> 5;
            continue;
        }
        switch (m->blender[k]) {
        case BLEND_FOG: {
            unsigned fogWeight = (r->fog & 255) >> 3;
            unsigned fogColor = (r->fog >> (24 - 8 * i)) & 255;
            channel = (channel * fogWeight + fogColor * (32 - fogWeight)) >> 5;
            break;
        }
        case BLEND_ALPHA:
            /* With FORCE_BL, alpha 255 keeps the pixel colour. */
            if (alpha < 255) {
                unsigned a = (unsigned)alpha >> 3;
                channel = (channel * a + memory * (32 - a)) >> 5;
            }
            break;
        case BLEND_COVERAGE:
            if (coverageBlend) {
                unsigned a = (samples * 4) >> (deltaShift > 0 ? deltaShift : 0);
                unsigned b = (oldCount * 4) >> (deltaShift < 0 ? -deltaShift : 0);
                a &= ~3u;
                b = (b | 3) + 1;
                channel = (channel * a + memory * b) / (a + b);
            }
            break;
        default:
            break;
        }
    }
    return channel;
}

/* The carried memory colour (raster.h) takes the colour pixel at index, or becomes unknown past the image. */
static void carryFrom(const PortRaster *r, PortRasterCarry *carry, int64_t index) {
    if (index < 0 || index >= (int64_t)r->capacity) {
        *carry = (PortRasterCarry){.lost = carry->known || carry->lost};
        return;
    }
    carry->color = r->color[index];
    carry->known = 1;
    carry->mark = r->carryRead ? r->carryRead(r->changeContext, &r->color[index]) : 0;
}

/* A store of the 16-bit target, for the stale picture memory. color and depth are the pixels
   that its value read, or NULL. */
void port_rasterCarryRectangle(PortRasterCarry *carry, uint32_t modeHigh, uint32_t modeLow, int target8) {
    unsigned cycle = (modeHigh >> 20) & 3;
    /* Measured: fill and copy cycles, and one cycle without image read, leave it. Where
       a rectangle with image read takes it from is not measured, nor any 8-bit target. */
    if (!carry || (!target8 && (cycle >= 2 || (cycle == 0 && !((modeLow >> 6) & 1))))) return;
    *carry = (PortRasterCarry){0};
}

static void stored(const PortRaster *r, const void *at, const void *color, const void *depth) {
    if (r->carried && (color || depth)) r->carried(at, 2, color, depth);
    else if (r->written) r->written(at, 2);
}

/* The depth test: 1 if the pixel is not stored. samples is the coverage after coverage times alpha. */
static inline __attribute__((always_inline))
int depthFails(const RasterMode *m, int z, unsigned oldZ, unsigned tolerance, unsigned oldCount,
               unsigned samples) {
    if (!m->depthCompare) return 0;
    int coplanar=m->zMode==Z_DECAL;
    if (coplanar && (oldZ == 0x3ffff || z < (int)oldZ-(int)tolerance || z > (int)(oldZ+tolerance))) return 1;
    if (!coplanar && oldZ != 0x3ffff) {
        if (m->zMode==Z_OPAQUE && m->imageRead && oldCount+samples < 8 ? z > (int)(oldZ + tolerance) : z >= (int)oldZ)
            return 1;
    }
    return 0;
}

/* Whether a combiner term reads the value that the cycle before left (COMBINED or its alpha). */
static int readsCombined(const RasterTerm *t) {
    const uint8_t slots[4] = {t->a, t->b, t->c, t->d};
    for (unsigned i = 0; i < 4; i++)
        if (slots[i] == OPERAND_COMBINED || slots[i] == OPERAND_COMBINED_ALPHA) return 1;
    return 0;
}

/* The values of one triangle that every row reads (port_rasterTriangle). */
typedef struct {
    PortRaster *r;
    const uint32_t *w;
    RasterMode m;
    int noisy, readsCarry, measuredSetter, hoverSetter, sliverSetter, guessed, antialias;
    int yl, ym, yh, leftMajor, tile, late;
    int32_t majorStep, upperStep, lowerStep;
    Plane planes[7], alphaPlane;
    unsigned dz, logDz, lastBlender;
    int readDepth, texels, earlyDepth;
} Triangle;

typedef struct {
    unsigned worker, first, end;
} RowSpan;

/* A callback of a row that another thread drew: changed (pixel at), or stored (carried or written, at). */
enum { EVENT_CHANGED, EVENT_CARRIED, EVENT_WRITTEN };
typedef struct {
    const void *at, *color, *depth;
    uint16_t x, y, oldValue, newValue;
    uint8_t kind;
} RowEvent;

typedef struct {
    RowEvent *events;
    unsigned count, capacity;
} RowLog;

/* What rows change apart from the images: the carried value, whether a span clocked it, and the combiner's
   operands (COMBINED stays from one pixel to the next). log is NULL when the row calls the callbacks at once; a
   row on a pool thread records them there, and the calling thread makes the calls in row order. */
typedef struct {
    PortRasterCarry run;
    int clocked;
    Operands v;
    RowLog *log;
#ifdef PORT_NEED_ONLY
    uint64_t clocks; /* need: the pixels that the noise generator clocks */
#endif
} RowState;

static RowEvent *rowEvent(RowLog *log) {
    if (log->count == log->capacity) {
        unsigned capacity = log->capacity ? log->capacity * 2 : 4096;
        RowEvent *events = realloc(log->events, capacity * sizeof(RowEvent));
        if (!events) abort();
        log->events = events;
        log->capacity = capacity;
    }
    return &log->events[log->count++];
}

/* The callbacks of a row on a pool thread: recorded for the calling thread (replayEvents). */
static __attribute__((noinline)) void logChanged(RowLog *log, unsigned x, unsigned y, const uint16_t *pixel,
                                                 uint16_t oldValue, uint16_t newValue) {
    *rowEvent(log) = (RowEvent){.kind = EVENT_CHANGED, .at = pixel, .x = (uint16_t)x, .y = (uint16_t)y,
                                .oldValue = oldValue, .newValue = newValue};
}

static __attribute__((noinline)) void logStored(const PortRaster *r, RowLog *log, const void *at, const void *color,
                                                const void *depth) {
    if (r->carried && (color || depth))
        *rowEvent(log) = (RowEvent){.kind = EVENT_CARRIED, .at = at, .color = color, .depth = depth};
    else if (r->written)
        *rowEvent(log) = (RowEvent){.kind = EVENT_WRITTEN, .at = at};
}

static inline __attribute__((always_inline)) void rowChanged(const PortRaster *r, RowLog *log, unsigned x,
                                                             unsigned y, uint16_t *pixel, uint16_t oldValue,
                                                             uint16_t newValue) {
    if (log) logChanged(log, x, y, pixel, oldValue, newValue);
    else r->changed(r->changeContext, x, y, pixel, oldValue, newValue);
}

static inline __attribute__((always_inline)) void rowStored(const PortRaster *r, RowLog *log, const void *at,
                                                            const void *color, const void *depth) {
    if (log) logStored(r, log, at, color, depth);
    else stored(r, at, color, depth);
}

static void replayEvents(const PortRaster *r, const RowEvent *e, unsigned count) {
    for (unsigned i = 0; i < count; i++, e++) {
        if (e->kind == EVENT_CHANGED)
            r->changed(r->changeContext, e->x, e->y, (uint16_t *)(uintptr_t)e->at, e->oldValue, e->newValue);
        else if (e->kind == EVENT_CARRIED)
            r->carried(e->at, 2, e->color, e->depth);
        else
            r->written(e->at, 2);
    }
}

/* The rows without the color (need_only.h) are a second copy of the body, with need = 1. A program without them
   compiles the body as if they did not exist. */
#ifdef PORT_NEED_ONLY
#define NEED_PARAMETER , const int need
#define NEED_ARGUMENT(need) , need
#define NEEDS_COLOR !need &&
#define FIRST_PLANE (combines ? 0 : 6)
#else
#define NEED_PARAMETER
#define NEED_ARGUMENT(need)
#define NEEDS_COLOR
#define FIRST_PLANE 0
#endif

/* Draws rows first to end - 1 of the triangle. With a log, it records the callbacks there, and in spans which of
   them each row made (bandRows). The operands, the carried value and the planes are local copies while the rows
   draw: the stores of 8-bit coverage may alias any memory, so values behind a pointer would be read again at every
   pixel. */
static inline __attribute__((always_inline)) void drawRowsBody(const Triangle *T, RowState *st, int first, int end,
                                                               RowSpan *spans, unsigned worker, RowLog *log
                                                               NEED_PARAMETER) {
    PortRaster *r = T->r;
    const uint32_t *w = T->w;
    const RasterMode m = T->m;
    const int noisy = T->noisy, readsCarry = T->readsCarry, measuredSetter = T->measuredSetter;
    const int hoverSetter = T->hoverSetter, sliverSetter = T->sliverSetter, guessed = T->guessed;
    const int antialias = T->antialias, yl = T->yl, ym = T->ym, yh = T->yh, leftMajor = T->leftMajor;
    const int tile = T->tile, late = T->late;
    const int32_t majorStep = T->majorStep, upperStep = T->upperStep, lowerStep = T->lowerStep;
    Plane planes[7];
    for (unsigned k = 0; k < 7; k++) planes[k] = T->planes[k];
    const Plane alphaPlane = T->alphaPlane;
    const unsigned dz = T->dz, logDz = T->logDz, lastBlender = T->lastBlender;
    const int readDepth = T->readDepth, texels = T->texels, earlyDepth = T->earlyDepth;
#ifdef PORT_NEED_ONLY
    /* No cycle blends with the old color, but for the coverage form on a partly covered pixel. */
    const int covers = lastBlender != BLEND_ALPHA &&
                       (m.cycles != 2 || (m.blender[0] != BLEND_ALPHA && m.blender[0] != BLEND_COVERAGE));
#endif
    Operands v;
    memcpy(v, st->v, sizeof v);
    PortRasterCarry run = st->run;
    int clocked = st->clocked;
    for (int y = first; y < end; y++) {
        if (spans) {
            spans[y - first] = (RowSpan){worker, log->count, log->count};
            if (y > first) spans[y - first - 1].end = log->count;
        }
        int row=y-(yh>>2);
        if (4*y+3<yh || 4*y>=yl) continue;
        int32_t major=(int32_t)((w[4]&~1u)+(uint32_t)majorStep*(uint32_t)(row*4));
        int32_t edge=(int32_t)((uint32_t)major + (late ? (uint32_t)majorStep*3 : 0));
        int32_t base[7], xi=edge>>16;
        for (unsigned k=0;k<7;k++) base[k]=spanBase(planes[k],row,late,edge);
        int32_t alphaBase = spanBase(alphaPlane,row,late,edge);
        int64_t lo[4],hi[4];
        int insideRight=0, insideLeft=0;
        for (int iy=0;iy<4;iy++) {
            int yy=y*4+iy;
            int64_t a=(int64_t)major+iy*(int64_t)majorStep;
            int64_t b=yy<ym ? (int32_t)w[6]+(int64_t)upperStep*(yy-(yh&~3)) :
                              (int32_t)w[2]+(int64_t)lowerStep*(yy-ym);
            /* Horizontal rejection examines both edges on all four subrows,
               including the tail after YL and the rows preceding YH. */
            insideRight |= (a>>16)<r->right || (b>>16)<r->right;
            insideLeft |= (a>>16)>=r->left || (b>>16)>=r->left;
            lo[iy]=leftMajor?a:b;
            hi[iy]=yy<yh || yy>=yl ? lo[iy] : (leftMajor?b:a);
        }
        /* The pixels whose eight sample positions all lie inside their subrow's span: x * 65536 plus the first
           sample's offset reaches lo, and plus the last sample's offset stays below hi, on all four subrows. A
           subrow outside YH to YL has lo equal to hi, so it leaves this range empty. */
        int64_t fullLo=INT64_MIN, fullHi=INT64_MAX;
        for (int iy=0;iy<4;iy++) {
            int64_t first=(lo[iy]-(iy&1)*16384+65535)>>16, end=(hi[iy]-(2+(iy&1))*16384+65535)>>16;
            if (fullLo<first) fullLo=first;
            if (fullHi>end) fullHi=end;
        }
        int64_t minX=INT64_MAX, maxX=INT64_MIN, clockEnd=INT64_MIN, clockStart=INT64_MAX;
        int64_t sliverStart=INT64_MAX, sliverEnd=INT64_MIN;
        int unmeasuredSpan = 0, admitted = 0, unmeasuredSliver = 0, unmeasuredEmpty = 0;
        for (unsigned iy=0;iy<4;iy++) {
            int yy=4*y+(int)iy;
            if (yy<yh || yy>=yl) continue;
            admitted = 1;
            /* The RDP compares quarter-pixel edges when admitting a span.
               A subpixel sliver can advance dither even with no covered samples. */
            if ((lo[iy]>>14)>(hi[iy]>>14)) { unmeasuredEmpty = 1; continue; }
            if (!noisy && lo[iy]>=hi[iy]) {
                /* A sliver subrow: its edges meet, in order to the quarter pixel, and it covers nothing. The span
                   clocks its pixel too (the cases carry-sliver-*; paraLLEl-RDP, parallel-rdp/shaders/span_setup.comp
                   line 194 and lines 209 to 213, reads the same). Measured: a sliver with equal edges at YH in a
                   row with drawn subrows (the apex), and a row of slivers with equal edges on one pixel. */
                unmeasuredSliver |= yy!=yh || lo[iy]!=hi[iy];
                unmeasuredEmpty |= lo[iy]!=hi[iy] || (sliverStart!=INT64_MAX && sliverStart!=lo[iy]>>16);
                if (sliverStart>(lo[iy]>>16)) sliverStart=lo[iy]>>16;
                if (sliverEnd<(hi[iy]>>16)+1) sliverEnd=(hi[iy]>>16)+1;
                continue;
            }
            /* Which pixel a noise-dithered draw leaves after a sliver subrow is not measured. */
            unmeasuredSpan |= noisy && lo[iy]>=hi[iy];
            int64_t first=lo[iy]>>16, end=((hi[iy]-(noisy ? 0 : 1))>>16)+1;
            if (first<minX) minX=first;
            if (maxX<end) maxX=end;
            /* The last clocked pixel holds the edge: the noise-dithered span's end. */
            if (clockStart>first) clockStart=first;
            if (clockEnd<(hi[iy]>>16)+1) clockEnd=(hi[iy]>>16)+1;
        }
        /* Measured only in the setters of the cases and inside the scissor: in another mode, or with a sliver or its
           pixel outside the scissor on either major, the sliver leaves the value unknown, as before. */
        if (sliverStart!=INT64_MAX &&
            (!sliverSetter || sliverStart<(int64_t)r->left || sliverEnd>(int64_t)r->right+1))
            unmeasuredSliver = unmeasuredEmpty = 1;
        /* In a row with drawn subrows, a measured sliver widens the clocked pixels, and another one leaves the
           value unknown, as before. A row with nothing to draw clocks the pixel of its slivers if they are
           measured. */
        if (minX<maxX && unmeasuredSliver) unmeasuredSpan = 1;
        if (minX>=maxX ? !unmeasuredEmpty : !unmeasuredSliver) {
            if (clockStart>sliverStart) clockStart=sliverStart;
            if (clockEnd<sliverEnd) clockEnd=sliverEnd;
        }
        if (minX>=maxX || !insideRight || !insideLeft) {
            /* A row with admitted subrows but nothing to draw (a sliver at a vertex) still clocks its pixels on the
               reference, and a setter leaves the memory colour of the last one, the pixel that holds the edge (the
               cases carry-sliver-*). Another mode, a row with a crossed subrow or with slivers on two pixels, a
               sliver outside the scissor and a row wholly outside the scissor are not measured: the value is
               unknown. A span with pixels to draw wholly outside the scissor clocks nothing (the cases
               carry-prior*3-*). */
            if (admitted && minX>=maxX && (m.imageRead || readsCarry) && !m.target8) {
                PortRasterCarry edge = {.lost = run.known || run.lost};
                /* The slivers widened clockStart and clockEnd only if they are measured: inside the scissor. */
                if (m.imageRead && r->carry && sliverSetter && clockStart<clockEnd && insideRight && insideLeft)
                    carryFrom(r, &edge, (int64_t)y*r->stride + (leftMajor ? clockEnd-1 : clockStart));
                run = edge;
                clocked = 1;
            }
            continue;
        }
        if (!leftMajor && (clockStart<(int64_t)r->left || clockEnd>(int64_t)r->right+1)) unmeasuredSpan = 1;
        /* A draw that reads the carried value clocks the pixel of its measured sliver subrow too. In another mode
           clockStart is minX: no sliver widened it. */
        if (readsCarry) minX=clockStart;
        if (minX<(int64_t)r->left) minX=r->left;
        if (minX>r->right) minX=r->right;
        if (clockStart>r->right) clockStart=r->right;
        if (noisy && maxX<=r->left) maxX=(int64_t)r->left+1;
        if (clockEnd<=r->left) clockEnd=(int64_t)r->left+1;
        if (clockEnd>(int64_t)r->right+1) clockEnd=(int64_t)r->right+1;
        /* The span's last clocked pixel (one past its last written pixel, or the partly covered pixel that holds
           the edge): its memory colour before the span is the carried value of the next span. */
        /* A draw that reads the carried value clocks the span's pixels to clockEnd, from its major edge: a right-major
           span starts at that pixel. */
        if (readsCarry) maxX=clockEnd;
        PortRasterCarry trailing = {0};
        if (m.imageRead && !m.target8 && r->carry && measuredSetter && !unmeasuredSpan && (leftMajor || !hoverSetter))
            carryFrom(r, &trailing, (int64_t)y*r->stride + (leftMajor ? clockEnd-1 : clockStart));
        /* A span that reaches the right scissor still clocks its final pixel.
           A span wholly outside the scissor is rejected before dithering. */
        int64_t right=(int64_t)r->right+noisy;
        if (maxX>right) maxX=right;
#ifdef PORT_NEED_ONLY
        if (need) {
            if (noisy && minX<maxX) st->clocks += (uint64_t)(maxX-minX) + (m.cycles == 2);
            if (!m.depthUpdate && m.coverageDestination == COVERAGE_SAVE) {
                for (int64_t x = minX > r->left ? minX : r->left; x < maxX && x < r->right; x++)
                    r->need[(int64_t)y*r->stride+x] |= PORT_NEED_DRAWN;
                continue;
            }
        }
#endif
        for (int64_t column=minX; column<maxX; column++) {
            unsigned x=(unsigned)((noisy || readsCarry) && !leftMajor ? maxX-1-(column-minX) : column);
            /* The carried value of this pixel, and the memory colour that the next pixel reads. */
            PortRasterCarry carried = run;
            if (NEEDS_COLOR readsCarry && x < r->right) carryFrom(r, &run, (int64_t)y*r->stride+x);
            int dither=-1, alphaDither=0;
            if (NEEDS_COLOR noisy) {
                /* Both draws advance before the coverage and depth tests. Alpha
                   takes three bits from the first, RGB takes three bits each
                   from the second. A zero-coverage span endpoint also advances.
                   With alpha dither off, only the RGB draw advances. */
                if (m.alphaDither == ALPHA_DITHER_OFF) ditherRGB(r->noise,&dither);
                else if (m.rgbDither != DITHER_NOISE) ditherAlpha(r->noise,&alphaDither);
                else port_rasterDither(r->noise,&alphaDither,&dither);
            }
            if (x>=r->right) continue;
            int ox=0,oy=0;
            unsigned samples=0;
            if ((int64_t)x>=fullLo && (int64_t)x<fullHi) samples=8;
            else for(int iy=0;iy<4;iy++) {
                for(int ix=iy&1;ix<4;ix+=2) {
                    int64_t pos=(int64_t)x*65536+ix*16384;
                    if(pos>=lo[iy] && pos<hi[iy]) {
                        if(!samples) {ox=ix;oy=iy;}
                        samples++;
                    }
                }
            }
            if(!samples || (!antialias && (ox||oy))) continue;
            uint32_t index=(unsigned)y*r->stride+x;
#ifdef PORT_NEED_ONLY
            /* The combiner runs only for coverage times alpha. */
            const int combines = !need || m.coverageTimesAlpha;
            if (!combines && !m.depthUpdate) {
                /* The store would leave the coverage as it is, whatever the depth test says. */
                int full=((r->color[index]&1)*4)+(r->coverage[index]&3)==7;
                if (m.coverageDestination==COVERAGE_FULL ? full : m.coverageDestination==COVERAGE_WRAP ? samples==8 :
                    samples==8 && full) {
                    r->need[index] |= PORT_NEED_DRAWN | (covers && !m.depthCompare ? PORT_NEED_COVERED : 0);
                    continue;
                }
            }
#endif
            int32_t a[7];
            for(unsigned k=FIRST_PLANE;k<7;k++) {
                int32_t step=k==6 ? planes[k].dx : (planes[k].dx&~31);
                a[k]=(int32_t)((uint32_t)base[k]+((uint32_t)x-(uint32_t)xi)*(uint32_t)step);
            }
            int z=(((a[6]>>10)*4 + ox*(planes[6].dx>>10) + oy*(planes[6].dy>>10))>>5);
            /* Z correction has a 19-bit result. The two out-of-range quarters
               clamp to the far and near plane after wrapping the gradient sum. */
            z &= 0x7ffff;
            if (z>=0x60000) z=0;
            else if (z>=0x40000) z=0x3ffff;
            unsigned oldCount=m.target8 ? 0 : ((r->color[index]&1)*4)+(r->coverage[index]&3);
            unsigned packedZ=!readDepth ? 0xfffc : r->depth[index];
            unsigned oldZ=port_rasterExpandZ(packedZ);
            unsigned oldDzLog = ((packedZ & 3)*4) + (r->depthDelta && readDepth ? r->depthDelta[index] & 3 : 0);
            unsigned tolerance=port_rasterDepthTolerance(packedZ,oldDzLog,dz);
            int deltaShift = (int)logDz-(int)oldDzLog;
            deltaShift = deltaShift < -4 ? -4 : deltaShift > 4 ? 4 : deltaShift;
            /* Without a depth read, the coverage blend weighs memory as if its
               dz were the largest, 15 (the cases open-aaopa1nz-* of
               raster_table.tsv, over memory coverage 0 to 7 and five memory
               depths, where the packet has no depth words and dz is 1). The
               pixel's own dz still counts: with the dz exponents 13 to 15 the
               shift is above -4 (the cases open-aaopa2tlut14-zd*, the full
               packet with a depth slope; with -4 for every dz, five differ). */
            if (!readDepth) deltaShift = (int)logDz - 15 < -4 ? -4 : (int)logDz - 15;
            if (earlyDepth && depthFails(&m, z, oldZ, tolerance, oldCount, samples)) continue;
#ifdef PORT_NEED_ONLY
            if (!combines) goto store;
#endif
            uint32_t texel0=0, texel1=0;
            unsigned lodFraction=0;
            if (texels && m.lod) {
                mipTexels(r,&m,(unsigned)tile,(w[0]>>19)&7,planes+3,a+3,leftMajor?1:-1,&texel0,&texel1,&lodFraction);
            } else if (texels) {
                int32_t s=textureCoord(a[3],a[5]), t=textureCoord(a[4],a[5]);
                if (m.usesTexel0) texel0=r->sample(r->textureContext,(unsigned)tile,s,t);
                if (m.usesTexel1) texel1=r->sample(r->textureContext,(tile+1)&7,s,t);
            }
            int alphaValue = (int32_t)((uint32_t)alphaBase + ((uint32_t)x-(uint32_t)xi)*(uint32_t)(alphaPlane.dx&~31));
            int shadeAlpha=((alphaValue>>14)*4+ox*(alphaPlane.dx>>14)+oy*(alphaPlane.dy>>14))>>4;
            shadeAlpha = shadeValue(shadeAlpha);
            for(unsigned k=0;k<3;k++) {
                int color=((a[k]>>14)*4+ox*(planes[k].dx>>14)+oy*(planes[k].dy>>14))>>4;
                v[OPERAND_SHADE][k]=shadeValue(color);
            }
            v[OPERAND_SHADE][3]=shadeAlpha;
            for (unsigned i = 0; i < 4; i++) v[OPERAND_SHADE_ALPHA][i] = shadeAlpha;
            setColor(v, OPERAND_TEXEL0, OPERAND_TEXEL0_ALPHA, texel0);
            setColor(v, OPERAND_TEXEL1, OPERAND_TEXEL1_ALPHA, texel1);
            for (unsigned i = 0; i < 4; i++) v[OPERAND_LOD_FRACTION][i] = (int32_t)lodFraction;
            int32_t combined[4];
            combine(&m, v, combined);
            int alpha = combined[3];
            unsigned coverageAlpha=(unsigned)alpha;
            alpha += m.alphaDither == ALPHA_DITHER_NOISE ? alphaDither :
                     m.alphaDither == ALPHA_DITHER_PATTERN ? magicDither[y&3][x&3] : 0;
            if (alpha>255) alpha=255;
            if (m.coverageTimesAlpha) {
                unsigned maskAlpha=coverageAlpha;
                if (maskAlpha==255) maskAlpha=256;
                samples=(samples*maskAlpha+4)>>8;
                if (!samples) continue;
            }
#ifdef PORT_NEED_ONLY
        store:
#endif
            if (!earlyDepth && depthFails(&m, z, oldZ, tolerance, oldCount, samples)) continue;
            if (m.target8) {
                /* The 8-bit target keeps one channel: red on even pixels and
                   green on odd pixels. */
                unsigned channel=(x&1) ? 1 : 0;
                unsigned shift=24-channel*8;
                unsigned value=(unsigned)combined[channel];
                if (m.blender[0] == BLEND_FOG) {
                    unsigned weight=(r->fog&255)>>3;
                    value=(value*weight+((r->fog>>shift)&255)*(32-weight))>>5;
                }
                if (value<248 && (value&7)>magicDither[y&3][x&3]) value=(value&~7u)+8;
                if (r->changed8 && r->color8[index] != value)
                    r->changed8(r->changeContext,x,y,&r->color8[index],r->color8[index],(uint8_t)value);
                if (r->written) r->written(&r->color8[index],1);
                r->color8[index]=(uint8_t)value;
                /* The store also writes hidden bits on the RDP. The port
                   keeps none for the 8-bit image (raster.h), and the table
                   does not compare them. */
                continue;
            }
            /* Without a depth compare, the partly covered pixel blends as if
               its depth passed (the cases open-aaopa1nz-* of raster_table.tsv). */
            int blend=antialias && lastBlender != BLEND_PASS && oldCount+samples<8 &&
                      (!m.depthCompare || z+(int)tolerance>=(int)oldZ);
            unsigned cvg=m.coverageDestination==COVERAGE_FULL ? 7 : m.coverageDestination==COVERAGE_WRAP ? (samples+oldCount)&7 :
                         m.coverageDestination==COVERAGE_SAVE ? oldCount : !antialias ? 7 : (blend ? oldCount+samples : samples-1);
#ifdef PORT_NEED_ONLY
            const int keeps = (blend && lastBlender == BLEND_COVERAGE) || (m.colorOnCoverage && oldCount+samples<8);
            if (r->need) r->need[index] |= PORT_NEED_DRAWN | (covers && !keeps ? PORT_NEED_COVERED : 0);
            if (need) {
                r->color[index]=(uint16_t)((r->color[index]&~1u) | (cvg>>2));
                r->coverage[index]=(uint8_t)(cvg&3);
                if (m.depthUpdate) {
                    r->depth[index]=(uint16_t)(port_rasterCompressZ(z) | (logDz>>2));
                    if (r->depthDelta) r->depthDelta[index]=(uint8_t)(logDz&3);
                }
                continue;
            }
#endif
            unsigned old=r->color[index], packed=0;
            for (unsigned i=0;i<3;i++) {
                unsigned shift=11-i*5;
                int value=combined[i];
                unsigned channel=value<0 ? 0 : value>255 ? 255 : (unsigned)value;
                unsigned carriedChannel = carried.known ? ((carried.color>>shift)&31)*8 : 0;
                channel=blendChannel(&m,r,channel,i,((old>>shift)&31)*8,carriedChannel,alpha,blend,samples,oldCount,
                                     deltaShift);
                unsigned limit = dither < 0 ? magicDither[y&3][x&3] : ((unsigned)dither>>(3*i))&7;
                packed |= quantize(channel,limit) << shift;
            }
            uint16_t result=(uint16_t)(packed | (cvg>>2));
            if (m.colorOnCoverage && oldCount+samples<8)
                result=(uint16_t)((r->color[index]&~1u) | (cvg>>2));
            uint16_t depth=(uint16_t)(port_rasterCompressZ(z) | (logDz>>2));
            if (r->changed && r->color[index] != result)
                rowChanged(r,log,x,(unsigned)y,&r->color[index],r->color[index],result);
            if (r->changed && m.depthUpdate && r->depth[index] != depth)
                rowChanged(r,log,x,(unsigned)y,&r->depth[index],r->depth[index],depth);
            /* The memory that the stored value read: the old color, if a blend used it or the color was kept,
               and the old depth, if the depth test read it or the coverage blend weighed its dz. */
            int readColor = m.colorOnCoverage && oldCount+samples<8;
            for (unsigned k = readsCarry; k < (m.cycles == 2 ? 2u : 1u); k++)
                readColor |= (m.blender[k] == BLEND_ALPHA && alpha < 255) || (m.blender[k] == BLEND_COVERAGE && blend);
            const void *colorRead = readColor ? &r->color[index] : NULL;
            const void *depthRead = readDepth && (m.depthCompare || blend) ? &r->depth[index] : NULL;
            rowStored(r, log, &r->color[index], colorRead, depthRead);
            /* The dithered channels and the dithered alpha's blend used the word; a color kept on coverage did
               not. The 8-bit target, depth and coverage do not use it. */
            if (guessed && !(m.colorOnCoverage && oldCount+samples<8))
                r->unknownNoise(r->changeContext, &r->color[index], 2);
            /* The first cycle's blend used the carried value: an unknown value, or a mark that it read, marks. */
            if (readsCarry && r->carriedMemory && !(m.colorOnCoverage && oldCount+samples<8) &&
                (!carried.known || carried.mark))
                r->carriedMemory(r->changeContext, &r->color[index], 2, &carried);
            r->color[index]=result;
            r->coverage[index]=(uint8_t)(cvg&3);
            if (m.depthUpdate) {
                rowStored(r, log, &r->depth[index], NULL, depthRead);
                r->depth[index]=depth;
                if (r->depthDelta) r->depthDelta[index]=(uint8_t)(logDz&3);
            }
        }
        if (m.imageRead && !m.target8 && minX<maxX) {
            clocked = 1;
            /* A value that the draw knew (at its start, from a pixel that it clocked or a span before) and that this
               span makes unknown is this draw's loss. */
            run = trailing.known ? trailing : (PortRasterCarry){.lost = run.known || run.lost};
        }
        /* A two-cycle noise-dithered draw clocks one trailing pixel per span. It takes the draws of a pixel: with
           alpha dither off, one RGB draw (the cases noise2rgb-* of raster_table.tsv). */
        if (NEEDS_COLOR noisy && m.cycles == 2 && minX<maxX) {
            int unusedAlpha,unusedRGB;
            if (m.alphaDither == ALPHA_DITHER_OFF) ditherRGB(r->noise,&unusedRGB);
            else if (m.rgbDither != DITHER_NOISE) ditherAlpha(r->noise,&unusedAlpha);
            else port_rasterDither(r->noise,&unusedAlpha,&unusedRGB);
        }
    }
    if (spans && end > first) spans[end - first - 1].end = log->count;
    memcpy(st->v, v, sizeof v);
    st->run = run;
    st->clocked = clocked;
}

/* The rows on the calling thread, with the callbacks made at once. */
static __attribute__((noinline)) void drawRows(const Triangle *T, RowState *st, int first, int end) {
    drawRowsBody(T, st, first, end, NULL, 0, NULL NEED_ARGUMENT(0));
}

#ifdef PORT_NEED_ONLY
/* need_only.h: the depth and the coverage alone, without the color. */
static __attribute__((noinline)) void drawNeedRows(const Triangle *T, RowState *st, int first, int end) {
    drawRowsBody(T, st, first, end, NULL, 0, NULL NEED_ARGUMENT(1));
}
#endif

/* The rows on a pool thread, with the callbacks recorded in the thread's log. */
static __attribute__((noinline)) void drawLoggedRows(const Triangle *T, RowState *st, int first, int end,
                                                     RowSpan *spans, unsigned worker) {
    drawRowsBody(T, st, first, end, spans, worker, st->log NEED_ARGUMENT(0));
}

/* The rows of a triangle drawn on several threads: each thread's state, and for each row the thread that drew it
   and its callbacks in that thread's log. */

typedef struct {
    const Triangle *T;
    int yFirst;
    RowState states[PORT_RASTER_MAX_THREADS];
    RowSpan *spans;
} Band;

static RowLog bandLogs[PORT_RASTER_MAX_THREADS];
static RowSpan *bandSpans;
static unsigned bandSpanCapacity;

static void bandRows(void *context, unsigned worker, unsigned first, unsigned end) {
    Band *band = context;
    drawLoggedRows(band->T, &band->states[worker], band->yFirst + (int)first, band->yFirst + (int)end,
                   band->spans + first, worker);
}

/* Rows of a triangle may go to several threads only when no row reads what another row of it left: not with the
   noise generator (one sequence across the spans), the carried colour read or set from a pixel (readsCarry, and
   measuredSetter, which holds hoverSetter and sliverSetter), COMBINED in the first cycle (the pixel before's
   value), a sample that changes its view (samplePure), the 8-bit target or development replay. Each row must also
   touch only its own pixels: the scissor keeps it inside its image row, and a depth image that the draw uses is
   the colour image itself or lies apart from it. Each row's callbacks are then made in row order, as one thread
   makes them. The carried value can only go from known to lost (the run fold), whichever row clocks it. The
   triangle must be large enough to pay for the threads: about threadPixels pixels, from its rows and its width at
   YM. */
enum { THREAD_PIXELS = 1024 };
static int bandable(const Triangle *T, unsigned rows) {
    const PortRaster *r = T->r;
    const RasterMode *m = &T->m;
    if (r->threads < 2 || rows < 2 || T->noisy || T->readsCarry || T->measuredSetter || m->target8 ||
        r->unmeasured || r->development || (!r->samplePure && T->texels) || r->right > r->stride ||
        readsCombined(&m->combine[0].rgb) || readsCombined(&m->combine[0].alpha))
        return 0;
    if (r->depth && r->depth != r->color && (T->readDepth || m->depthUpdate)) {
        uintptr_t color = (uintptr_t)r->color, depth = (uintptr_t)r->depth;
        uintptr_t bytes = (uintptr_t)r->bottom * r->stride * sizeof(uint16_t);
        if (color < depth + bytes && depth < color + bytes) return 0;
    }
    int64_t majorAtMiddle = (int64_t)(int32_t)(T->w[4] & ~1u) + (int64_t)T->majorStep * (T->ym - (T->yh & ~3));
    int64_t width = (majorAtMiddle - (int64_t)(int32_t)(T->w[2] & ~1u)) >> 16;
    if (width < 0) width = -width;
    unsigned threshold = r->threadPixels ? r->threadPixels : THREAD_PIXELS;
    return (width + 1) * (int64_t)rows >= 2 * (int64_t)threshold;
}

#ifdef PORT_NEED_ONLY
int port_rasterCarry(uint32_t modeHigh, uint32_t modeLow) {
    /* The modes of measuredSetter and hoverSetter below, and of readsCarry. */
    uint32_t high = modeHigh & 0xffffff;
    return ((high & 0xefffff) == 0x08ac3f && modeLow == 0x005041c8) || (high == 0x182c3f && modeLow == 0x005041c8) ||
           (high == 0x182caf && modeLow == 0x005049f8) || (((high >> 20) & 3) == 1 && (modeLow & 0xcccc0000) == 0x00400000);
}

static unsigned within(unsigned value, int low, int high) {
    return value < (unsigned)low ? (unsigned)low : value > (unsigned)high ? (unsigned)high : value;
}
#endif

const char *port_rasterTriangle(PortRaster *r, const uint32_t *w, unsigned count) {
    r->unmeasured = NULL;
    const char *error = port_rasterGate(r, w, count);
    if (error && r->development && port_rasterDevelopmentGate(error)) {
        r->unmeasured = error;
        error = NULL;
    }
    if (error) return error;
    RasterMode m;
    port_rasterDecode(&m, r, w[0]);
    error = port_rasterUnsupported(&m);
    if (error && r->development && port_rasterDevelopmentFeature(error)) {
        if (!r->unmeasured) r->unmeasured = error;
        error = NULL;
    }
    if (error) return error;
    if (r->unmeasured) {
        error = port_rasterDevelopmentSurface(r, &m);
        if (error) return error;
    }
    int noisy = m.rgbDither == DITHER_NOISE || m.alphaDither == ALPHA_DITHER_NOISE;
    /* The carried memory colour (raster.h). A draw whose first blender cycle reads it walks each span from its
       major edge and takes, at each clocked pixel, the memory colour of the pixel clocked before. */
    int readsCarry = m.cycles == 2 && m.blender[0] == BLEND_ALPHA && !m.target8;
    if (readsCarry && !r->carry) return "triangle carried memory colour";
    /* Which pixel a draw with image read leaves is measured only for this mode, its one-cycle form (the cases
       carry-prior*) and its two-cycle form without the TLUT (notlut-prior*): on full-row spans, and on rows that
       YH, YM or YL cuts (the cases carry-rows-*). In a cut row only the subrows from YH up to YL count, each with
       its own edge on either side of YM; the subrows past YH or YL add nothing to the span (also read in
       paraLLEl-RDP, parallel-rdp/shaders/span_setup.comp lines 158 to 213). A sliver subrow at the apex, and a row
       of slivers on one pixel with nothing to draw, clock their pixels too (the cases carry-sliver-*: see the span
       loop). Another mode with image read, another sliver subrow, a row with nothing to draw and a crossed subrow,
       or a right-major span clipped by the scissor leave it unknown. A triangle cut by the top or bottom scissor is
       not measured either (no game draw of these modes crosses the bottom scissor). */
    int measuredSetter = ((r->modeHigh & 0xefffff) == 0x08ac3f || (r->modeHigh & 0xffffff) == 0x182c3f) &&
                         r->modeLow == 0x005041c8 &&
                         (r->combineHigh & 0xffffff) == 0x12fe25 && r->combineLow == 0xfffffbfd;
    /* The same pixel after a left-major span of the noise-dithered two-cycle hoverboard mode aaxlu2texenv (the
       cases open-aaxlu2texenv-*-carry*, over a memory pattern). After a right-major span of it, the next span's
       first clocked pixel holds the major edge with no sample in every case, so the value it leaves is not
       measured. What the draw leaves after its last span is not measured either. */
    int hoverSetter = (r->modeHigh & 0xffffff) == 0x182caf && r->modeLow == 0x005049f8 &&
                      (r->combineHigh & 0xffffff) == 0x12fec3 && r->combineLow == 0xf5fff238;
    /* The setters in which the cases carry-sliver-* measure the sliver subrows (see the span loop). */
    int sliverSetter = measuredSetter;
    measuredSetter |= hoverSetter;
    RowState state = {.run = {0}};
    if (r->carry)
        state.run = (PortRasterCarry){.color = r->carry->color, .known = r->carry->known, .mark = r->carry->mark};
    /* The generator word is unknown (raster.h): the stores whose value used it are marked. */
    int guessed = noisy && r->unknownNoise && r->noise->unknown;
    int antialias = m.antialias;
    int yl=signedY(w[0]), ym=signedY(w[1]>>16), yh=signedY(w[1]);
    int leftMajor=(w[0]>>23)&1, tile=(w[0]>>16)&7;
    int32_t majorStep=((int32_t)w[5]>>2)&~1, upperStep=((int32_t)w[7]>>2)&~1;
    int32_t lowerStep=((int32_t)w[3]>>2)&~1;
    int late = (majorStep<0)==leftMajor;
    Plane planes[7];
    for (unsigned k=0;k<3;k++) {
        planes[k]=attribute(w+8,k);
        planes[k+3]=!m.hasTexture ? (Plane){0} : attribute(w+24,k);
    }
    unsigned depthAt = m.hasTexture ? 40 : 24;
    int hasDepth=m.hasDepth;
    planes[6]=!hasDepth ? (Plane){0} : (Plane){(int32_t)w[depthAt],(int32_t)w[depthAt+1],
                                               (int32_t)w[depthAt+2],(int32_t)w[depthAt+3]};
    Plane alphaPlane = attribute(w+8,3);
    unsigned zx=(uint16_t)(planes[6].dx>>16), zy=(uint16_t)(planes[6].dy>>16);
    unsigned slope=(zx & 32768 ? zx^65535 : zx) + (zy & 32768 ? zy^65535 : zy);
    unsigned dz=1, logDz=0;
    while(dz<=slope && logDz<15) {dz*=2;logDz++;}
    /* Depth memory is read only by a mode that compares or updates depth. A packet without depth words
       compares as a flat triangle at depth 0 with dz 0 (the cases open-aaxlu2fognz-z* of raster_table.tsv,
       over memory depths 0 to 0x4000 with the stored dz bits 0 and 3, also after a packet with depth
       words). A depth update without depth words is not measured: it stops by name in
       port_rasterUnsupported ("depth update without depth words"). */
    int readDepth = m.depthCompare || m.depthUpdate;
    unsigned lastBlender = m.blender[m.cycles == 2 ? 1 : 0];
    /* If the first blender cycle gives the pixel a fog weight of zero, the
       8-bit target does not depend on the texture, so no texel is read. */
    int fogOnly = m.target8 && m.blender[0] == BLEND_FOG && (r->fog & 255) < 8 && !m.coverageTimesAlpha;
    int texels = (m.usesTexel0 || m.usesTexel1) && !fogOnly;
    /* The depth test before the texels and the combiner, for a pixel that it rejects: only where the test does not
       read the combiner's alpha (coverage times alpha), a sample changes nothing (samplePure), and the first cycle
       does not read COMBINED, the value that the last combined pixel leaves for the next one. The pixel then skips
       work whose result it would not store, and every stored pixel is as before. */
    int earlyDepth = m.depthCompare && !m.coverageTimesAlpha && (r->samplePure || !texels) &&
                     !readsCombined(&m.combine[0].rgb) && !readsCombined(&m.combine[0].alpha);
    Operands *v = &state.v;
    for (unsigned op = 0; op < OPERAND_COUNT; op++)
        for (unsigned i = 0; i < 4; i++) (*v)[op][i] = 0;
    setColor(*v, OPERAND_PRIMITIVE, OPERAND_PRIMITIVE_ALPHA, r->primitive);
    setColor(*v, OPERAND_ENVIRONMENT, OPERAND_ENVIRONMENT_ALPHA, r->environment);
    for (unsigned i = 0; i < 4; i++) {
        (*v)[OPERAND_ONE][i] = 256;
        (*v)[OPERAND_K5][i] = r->convertK5;
    }
#ifdef PORT_NEED_ONLY
    if (r->box && !noisy && !readsCarry && !measuredSetter && !m.target8 && (r->samplePure || !texels) &&
        !readsCombined(&m.combine[0].rgb) && !readsCombined(&m.combine[0].alpha)) {
        /* The rows of the box above r->rows, r->rows in their whole width, and the rows of the box below them. */
        const int *box = r->box, none[2] = {0, 0}, *rows = r->rows ? r->rows : none;
        const int parts[3][4] = {{box[0], box[1], box[2], rows[0] < box[3] ? rows[0] : box[3]},
                                 {0, rows[0], (int)r->right, rows[1]},
                                 {box[0], rows[1] > box[1] ? rows[1] : box[1], box[2], box[3]}};
        for (unsigned i = 0; i < 3; i++) {
            PortRaster part = *r;
            part.box = NULL;
            part.left = within(r->left, parts[i][0], parts[i][2]);
            part.top = within(r->top, parts[i][1], parts[i][3]);
            part.right = within(r->right, parts[i][0], parts[i][2]);
            part.bottom = within(r->bottom, parts[i][1], parts[i][3]);
            if (parts[i][1] >= parts[i][3] || part.left >= part.right || part.top >= part.bottom) continue;
            error = port_rasterTriangle(&part, w, count);
            if (error) return error;
        }
        return NULL;
    }
#endif
    Triangle T = {.r = r, .w = w, .m = m, .noisy = noisy, .readsCarry = readsCarry, .measuredSetter = measuredSetter,
                  .hoverSetter = hoverSetter, .sliverSetter = sliverSetter, .guessed = guessed, .antialias = antialias,
                  .yl = yl, .ym = ym, .yh = yh, .leftMajor = leftMajor, .tile = tile, .late = late,
                  .majorStep = majorStep, .upperStep = upperStep, .lowerStep = lowerStep, .alphaPlane = alphaPlane,
                  .dz = dz, .logDz = logDz, .lastBlender = lastBlender, .readDepth = readDepth, .texels = texels,
                  .earlyDepth = earlyDepth};
    for (unsigned k = 0; k < 7; k++) T.planes[k] = planes[k];
    /* The rows that the triangle can touch: 4 * y + 3 from YH, and 4 * y below YL. */
    int yFirst = yh >> 2, yEnd = (int)(((int64_t)yl + 3) >> 2);
    if (yFirst < (int)r->top) yFirst = (int)r->top;
    if (yEnd > (int)r->bottom) yEnd = (int)r->bottom;
    unsigned rows = yEnd > yFirst ? (unsigned)(yEnd - yFirst) : 0;
#ifdef PORT_NEED_ONLY
    /* Not without the color: the 8-bit target, the trap of stale memory, development replay, a sample that changes its
       view, and an alpha compare (not supported today). */
    int need = r->need != NULL;
    if (need && (m.target8 || r->written || r->development || r->unmeasured || (!r->samplePure && texels) ||
                 m.alphaCompare)) need = 0;
    if (need) {
        drawNeedRows(&T, &state, (int)r->top, (int)r->bottom);
        if (noisy)
            port_rasterNoiseSkip(r->noise, state.clocks *
                                 (m.alphaDither == ALPHA_DITHER_OFF || m.rgbDither != DITHER_NOISE ? 1 : 2));
        /* The carried color is not known. */
        state.run = (PortRasterCarry){0};
    } else
#endif
    if (bandable(&T, rows)) {
        static Band band;
        if (rows > bandSpanCapacity) {
            RowSpan *spans = realloc(bandSpans, rows * sizeof(RowSpan));
            if (!spans) abort();
            bandSpans = spans;
            bandSpanCapacity = rows;
        }
        band.T = &T;
        band.yFirst = yFirst;
        band.spans = bandSpans;
        unsigned threads = r->threads < PORT_RASTER_MAX_THREADS ? r->threads : PORT_RASTER_MAX_THREADS;
        for (unsigned i = 0; i < threads; i++) {
            band.states[i] = state;
            band.states[i].log = &bandLogs[i];
            bandLogs[i].count = 0;
        }
        port_rasterRows(bandRows, &band, rows, threads);
        /* A row without callbacks is skipped first: the log of its thread can have no buffer yet. */
        for (unsigned i = 0; i < rows; i++) {
            const RowSpan *span = &bandSpans[i];
            if (span->end == span->first) continue;
            replayEvents(r, bandLogs[span->worker].events + span->first, span->end - span->first);
        }
        for (unsigned i = 0; i < threads; i++)
            if (band.states[i].clocked) {
                state.run = band.states[i].run;
                state.clocked = 1;
                break;
            }
    } else {
        drawRows(&T, &state, (int)r->top, (int)r->bottom);
    }
    PortRasterCarry run = state.run;
    int clocked = state.clocked;
    /* What the draw leaves (raster.h): the colour one past its last span with image read; unknown in two cycles
       without image read, after any draw on the 8-bit target, after a noise-dithered draw with image read (its trailing pixel is
       not measured) or a draw with image read that clocked no span; as it was otherwise. */
    if (r->carry) {
        if (m.target8 || (m.imageRead && (noisy || !clocked)) || (!m.imageRead && m.cycles == 2))
            *r->carry = (PortRasterCarry){0};
        else if (m.imageRead)
            *r->carry = run;
    }
    return 0;
}
