/* A shade-primitive triangle with the full coverage destination.
   Othermode 0x082c3f / 0x00552278 differs from 0x00552078 only in the
   coverage destination. Partial edge pixels then store full coverage, so
   the coverage bit of the color word is set.

   The expected words come from the reference RDP. test_raster_full_coverage.py
   --reference draws the same packet and reads this table from this file. */
#include "../src/picture/raster.h"
#include <stdio.h>

enum { STRIDE = 24, ROWS = 9 };

/* BEGIN EXPECTED */
static const uint16_t expected[ROWS][STRIDE] = {
    {0x0000,0x0000,0x4211,0x4211,0xa30d,0xa30d,0xa30d,0x9b0d,0xa30d,0xa30d,0xa30d,0x9b0d,0xa30d,0xa30d,0xa30d,0x9b0d,0xa30d,0xa30d,0xa30d,0x9b0d,0x4211,0x4211,0x4211,0x4211},
    {0x0000,0x0000,0x4211,0x4211,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0x4211,0x4211,0x4211,0x4211,0x4211},
    {0x0000,0x0000,0x4211,0x4211,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211},
    {0x0000,0x0000,0x4211,0x4211,0x9b0d,0xa30d,0xa30d,0xa30d,0x9b0d,0xa30d,0xa30d,0xa30d,0x9b0d,0xa30d,0xa30d,0xa30d,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211},
    {0x0000,0x0000,0x4211,0x4211,0xa30d,0xa30d,0xa30d,0x9b0d,0xa30d,0xa30d,0xa30d,0x9b0d,0xa30d,0xa30d,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211},
    {0x0000,0x0000,0x4211,0x4211,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211},
    {0x0000,0x0000,0x4211,0x4211,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0xa30d,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211},
    {0x0000,0x0000,0x4211,0x4211,0x9b0d,0xa30d,0xa30d,0xa30d,0x9b0d,0xa30d,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211},
    {0x0000,0x0000,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211,0x4211},
};
/* END EXPECTED */

/* This cycle reads no texel. The rasterizer still requires a sampler. */
static uint32_t sample(void *context, unsigned tile, int32_t s, int32_t t) {
    (void)context; (void)tile; (void)s; (void)t;
    return 0;
}

/* Stale picture memory: the written hook sees each color and depth store. */
static uint16_t *colorImage, *depthImage;
static uint8_t colorStored[STRIDE*ROWS], depthStored[STRIDE*ROWS];
static unsigned badStores;

static unsigned writtenStores, carriedStores, readStores;

static void written(const void *at, unsigned bytes) {
    const uint16_t *pixel = at;
    writtenStores++;
    if (bytes == 2 && pixel >= colorImage && pixel < colorImage + STRIDE*ROWS) colorStored[pixel - colorImage]++;
    else if (bytes == 2 && pixel >= depthImage && pixel < depthImage + STRIDE*ROWS) depthStored[pixel - depthImage]++;
    else badStores++;
}

/* A store whose value read memory reports the pixels that it read,
   which are the same pixel of the color and the depth image. */
static void carried(const void *at, unsigned bytes, const void *color, const void *depth) {
    const uint16_t *pixel = at;
    size_t i = pixel >= depthImage && pixel < depthImage + STRIDE*ROWS ? (size_t)(pixel - depthImage) :
               (size_t)(pixel - colorImage);
    carriedStores++;
    if (depth) readStores++;
    if ((color && color != &colorImage[i]) || (depth && depth != &depthImage[i])) badStores++;
    writtenStores--;
    written(at, bytes);
}

int main(void) {
    uint16_t color[STRIDE*ROWS], depth[STRIDE*ROWS];
    colorImage = color;
    depthImage = depth;
    uint8_t coverage[STRIDE*ROWS], delta[STRIDE*ROWS] = {0};
    /* The reference fills columns 2 and up with 0x4211 and the depth image with 0xfffc. */
    for (unsigned i = 0; i < STRIDE*ROWS; i++) {
        color[i] = i % STRIDE < 2 ? 0 : 0x4211;
        coverage[i] = (color[i] & 1) ? 3 : 0;
        depth[i] = i % STRIDE < 2 ? 0 : 0xfffc;
    }
    PortRasterNoise noise = {0};
    PortRaster r = {.color=color, .depth=depth, .coverage=coverage, .depthDelta=delta, .noise=&noise, .sample=sample,
                    .stride=STRIDE, .capacity=STRIDE*ROWS, .left=2, .top=0, .right=STRIDE, .bottom=ROWS,
                    .modeHigh=0x082c3f, .modeLow=0x00552278, .combineHigh=0x457e8a, .combineLow=0x55fdf8fc,
                    .primitive=0x000000ff, .environment=0x000000ff, .written=written, .carried=carried};
    /* Rows 0 to 7. The left edge is at x = 4. The right edge moves from
       x = 20 to x = 8, so most rows end in a partly covered pixel. */
    uint32_t words[28] = {0xcd800020, 0x00200000, 0, 0, 4u << 16, 0, 20u << 16, 0xfffe8000,
                          0x00a00060, 0x003000c0};
    const char *error = port_rasterTriangle(&r, words, 28);
    if (error) {
        fprintf(stderr, "full-coverage shade-primitive triangle: %s\n", error);
        return 1;
    }
    int failed = badStores != 0;
    for (unsigned y = 0; y < ROWS; y++) {
        for (unsigned x = 2; x < STRIDE; x++) {
            uint16_t have = color[y*STRIDE + x], want = expected[y][x];
            unsigned i = y*STRIDE + x;
            if (have != want) {
                fprintf(stderr, "(%u,%u): %04x, expected %04x\n", x, y, have, want);
                failed = 1;
            }
            /* The mode updates depth: each stored pixel stores both, once, and each changed pixel was stored. */
            if (colorStored[i] > 1 || colorStored[i] != depthStored[i] || (have != 0x4211 && !colorStored[i])) {
                fprintf(stderr, "(%u,%u): %u color and %u depth stores\n", x, y, colorStored[i], depthStored[i]);
                failed = 1;
            }
        }
    }
    /* The mode compares depth, so every store read the depth pixel: each one keeps a mark there. */
    if (writtenStores || !carriedStores || readStores != carriedStores) {
        fprintf(stderr, "a depth-tested draw: %u plain stores, %u stores that read memory (%u read depth)\n",
                writtenStores, carriedStores, readStores);
        failed = 1;
    }

    /* A packet without depth in an opaque mode (alpha 255, no antialiasing): the stores read nothing, so they
       clear. The texture words are 0, and the sampler gives 0. */
    uint32_t flat[40] = {0};
    for (unsigned i = 0; i < 24; i++) flat[i] = words[i];
    flat[0] = 0xce800020;
    writtenStores = carriedStores = readStores = 0;
    r.modeHigh = 0x18ac3f;
    r.modeLow = 0x0f0a4000;
    r.combineHigh = 0x127e05;
    r.combineLow = 0xfffff3f8;
    error = port_rasterTriangle(&r, flat, 40);
    if (error || !writtenStores || carriedStores || badStores) {
        fprintf(stderr, "an opaque draw: %s, %u plain stores, %u stores that read memory\n", error ? error : "drawn",
                writtenStores, carriedStores);
        failed = 1;
    }
    return failed;
}
