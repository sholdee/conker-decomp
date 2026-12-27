#ifndef PORT_RASTER_H
#define PORT_RASTER_H
#include <stdint.h>

typedef uint32_t (*PortTextureSample)(void *context, unsigned tile, int32_t s, int32_t t);

/* The noise generator of the dither unit: a 32-bit word that each clocked pixel of a noise-dithered draw advances.
   The reference sets the word to 3 at power-on (RomOpen), and only noisy draws move it
   (measured). Every strict replay starts at a cold boot, so the zero state, seeded 3 at
   the first draw, is the reference's word.

   unknown: 1 once the port cannot know the reference's word, because a stopped task could have
   clocked the generator. The draws go on, and the stores whose value used the word are marked stale
   (PortRaster.unknownNoise). Nothing measured fixes the word again after power-on, so it stays 1. */
typedef struct {
    uint32_t seed;
    int initialized;
    int unknown;
} PortRasterNoise;

/* The carried memory colour. In two cycles, the first blender cycle reads the memory colour
   of the pixel clocked just before, not the pixel's own. At a span's first pixel that is the
   pixel one past the last pixel that the span before clocked, and at a draw's first pixel the
   last memory colour that an earlier draw read. So the value lives across draws and tasks.

   known: 0 until a measured event sets it, and again once a stopped task, an unknown command, an unfollowable rest
   or a draw whose effect on it is not modelled could have changed it. A draw with image read sets it (the memory
   colour one past its last span); a one-cycle draw without image read, a fill-cycle or copy-cycle rectangle and
   the commands that do not draw leave it. A two-cycle draw without image read gives it the value that the last
   two-cycle draw with image read left: the port does not keep that second value, so the draw leaves it unknown.
   color is the memory word that the reference read, and mark the stale record of that pixel then (0 if clean;
   the carryRead hook). While it is unknown, a draw that reads it still draws, and each store whose value used it
   is marked stale (PortRaster.carriedMemory). lost: 1 when the draw itself made a value that it knew unknown (a
   span that the port does not model, after the value was known at the draw's start or from a pixel that it
   clocked); 0 when the value was unknown before the draw. The caller must reset the carry (picture.c, loseCarry)
   after a draw that ends with lost set, or a later draw that leaves the value would be named as the cause. */
typedef struct {
    uint16_t color;
    uint8_t known, lost;
    unsigned mark;
} PortRasterCarry;

/* The carried value after a rectangle (fill, copy or texture) in these modes (raster.c). */
void port_rasterCarryRectangle(PortRasterCarry *carry, uint32_t modeHigh, uint32_t modeLow, int target8);

typedef struct {
    uint16_t *color, *depth;
    uint8_t *coverage; /* Low two coverage bits per color image pixel. */
    unsigned stride, capacity, left, top, right, bottom;
    uint32_t modeHigh, modeLow, combineHigh, combineLow, primitive, environment, blend;
    PortTextureSample sample;
    void *textureContext;
    /* 1 if a call of sample changes nothing (the texture memory has no byte marked unknown, picture_texture.h). A
       pixel that the depth test rejects may then skip its samples (raster.c). 0: every covered pixel samples. */
    int samplePure;
    /* The threads that may draw the rows of one triangle (raster_threads.h): 0 or 1 draws every row on the calling
       thread. The pixels and the callbacks are the same for every value. */
    unsigned threads;
    /* The smallest triangle, in estimated pixels, whose rows go to several threads; 0: the default, 1024. */
    unsigned threadPixels;
    void (*changed)(void *context, unsigned x, unsigned y, uint16_t *pixel,
                    uint16_t oldValue, uint16_t newValue);
    void *changeContext;
    uint32_t fog;
    PortRasterNoise *noise; /* Zero once, then retain across draws and tasks. */
    uint8_t *depthDelta; /* Low two dz exponent bits per depth image pixel. */
    uint8_t *color8;
    /* The 8-bit image has no hidden bits here, although the RDP writes them.
       Nothing reads them: the game reads the shadow image only as an I8 texture, and picture.c indexes
       hiddenCoverage only from s->target (a 16-bit image). A later 16-bit target at the shadow's
       address would need them. */
    void (*changed8)(void *context, unsigned x, unsigned y, uint8_t *pixel,
                     uint8_t oldValue, uint8_t newValue);
    int16_t convertK5;
    uint8_t minLevel; /* SETPRIMCOLOR minimum for detail magnification. */
    /* Development replay (devreplay.h). If set, a mode
       that is not yet measured on the reference still draws, and unmeasured
       names the rejection that the draw went past. Zero is the strict rule. */
    int development;
    const char *unmeasured;
    /* Stale picture memory (stale.h): called for each color, 8-bit color and depth store,
       also of an unchanged value, except a store that carried takes. NULL unless the trap is armed. */
    void (*written)(const void *at, unsigned bytes);
    /* Stale picture memory: called instead of written for a color or depth
       store whose value read memory. color is the color pixel that a blend
       read, depth the depth pixel that a depth test read (2 bytes each), or
       NULL. A mark there stays on the store. NULL unless the trap is armed. */
    void (*carried)(const void *at, unsigned bytes, const void *color, const void *depth);
    /* Stale picture memory: while noise->unknown is set, called after written or
       carried for each color store whose value used the noise generator, and for a
       pixel that a noise-dithered alpha kept from being stored (with its depth, if the
       mode updates depth). context is changeContext. NULL unless the trap is armed. */
    void (*unknownNoise)(void *context, const void *at, unsigned bytes);
    /* The carried memory colour (above). Zero once (unknown), then retain across draws and tasks. NULL: a draw
       that reads or changes it stops ("triangle carried memory colour"). */
    PortRasterCarry *carry;
    /* Stale picture memory: the record that marks the 2-byte colour pixel at, or 0. Called when the carried value
       is read from memory. context is changeContext. NULL unless the trap is armed. */
    unsigned (*carryRead)(void *context, const void *at);
    /* Stale picture memory: called after written or carried for each colour store whose value used the carried
       memory colour carry (unknown, or read from a marked pixel). context is changeContext. NULL unless the trap
       is armed. */
    void (*carriedMemory)(void *context, const void *at, unsigned bytes, const PortRasterCarry *carry);
#ifdef PORT_NEED_ONLY
    /* Not NULL (need_only.h): keeps the color and writes only the depth and the coverage with its high bit in the color
       word, and skips each pixel whose draw changes none of them. The noise word moves on as in a full draw. A draw
       that cannot do this draws in full. Each pixel of the target has a byte here. The draw sets PORT_NEED_DRAWN where it
       can store a color, and PORT_NEED_COVERED too where it is sure to store one without a read of the old color. */
    uint8_t *need;
    /* Left, top, right and bottom of the pixels that a redraw needs (redraw.h), or NULL. A draw whose pixels do not
       depend on each other draws only these. */
    const int *box;
    /* The first row and the end of the rows that such a draw also draws outside the box, or NULL. */
    const int *rows;
#endif
} PortRaster;

#ifdef PORT_NEED_ONLY
enum { PORT_NEED_DRAWN = 1, PORT_NEED_COVERED = 2 };
/* This PortRaster is larger than the one of port_platform. One function of each file that uses it has another name for
   the linker, so a program that mixes the two does not link. */
#define port_rasterTriangle port_rasterTriangleNeed
#define port_rasterDecode port_rasterDecodeNeed
#define port_spriteRectangle port_spriteRectangleNeed
#endif

void port_rasterDither(PortRasterNoise *noise, int *alpha, int *rgb);
#ifdef PORT_NEED_ONLY
/* Moves the noise word on by steps draws at once (need_only.h). */
void port_rasterNoiseSkip(PortRasterNoise *noise, uint64_t steps);
/* Whether a triangle in this mode reads the carried memory colour, or can leave a known one. */
int port_rasterCarry(uint32_t modeHigh, uint32_t modeLow);
#endif
unsigned port_rasterExpandZ(unsigned packed);
/* The packed depth word of an 18-bit depth, without the dz bits. */
unsigned port_rasterCompressZ(int z);
unsigned port_rasterDepthTolerance(unsigned packed, unsigned storedLog, unsigned incomingDelta);
/* The divider's rounded reciprocal of bin, 64 to 128 (raster.c), or 0 outside. */
int32_t port_rasterReciprocal(unsigned bin);

/* Host-order RDP triangle and image words. The scissor is in whole pixels,
   with exclusive right and bottom coordinates. Sets r->unmeasured. */
const char *port_rasterTriangle(PortRaster *r, const uint32_t *words, unsigned count);

/* The number of texture tiles after the base tile that a triangle with these
   modes and this first packet word reads. */
unsigned port_rasterTextureLevels(uint32_t modeHigh, uint32_t combineHigh, uint32_t combineLow, uint32_t word0);
/* Whether the combiner of a textured triangle reads TEXEL0 or TEXEL1. A
   triangle whose combiner reads no texel needs no texture tile. */
int port_rasterReadsTexels(uint32_t modeHigh, uint32_t combineHigh, uint32_t combineLow, uint32_t word0);
/* Whether this is the measured packet without texture words whose combiner reads TEXEL0 (raster_mode.c). It needs its
   tile as a textured packet does. */
int port_rasterTexelOverflow(uint32_t modeHigh, uint32_t modeLow, uint32_t combineHigh, uint32_t combineLow,
                             uint32_t word0);
#endif
