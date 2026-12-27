/* A single RDP subscanline can advance noise while covering no sample. */
#include "../src/picture/raster.h"
#include <stdio.h>

static uint32_t sample(void *ctx, unsigned tile, int32_t s, int32_t t) {
    (void)ctx; (void)tile; (void)s; (void)t;
    return 0;
}

static int checkSpan(uint32_t leftEdge, uint32_t rightEdge, uint32_t expectedSeed) {
    uint16_t color[4] = {0}, depth[4] = {0};
    uint8_t coverage[4] = {0};
    PortRasterNoise noise = {.seed=3, .initialized=1};
    PortRaster r = {.color=color, .depth=depth, .coverage=coverage, .sample=sample,
                    .stride=4, .capacity=4, .right=4, .bottom=1, .noise=&noise,
                    .modeHigh=0x082caf, .modeLow=0x00504b50,
                    .combineHigh=0x121824, .combineLow=0xff33ffff};
    /* YH = YM = 0, YL = 1 quarter pixel. Both vertical edges are reversed. */
    uint32_t words[44] = {0xcf000001, 0, leftEdge, 0, rightEdge, 0, leftEdge};
    const char *error = port_rasterTriangle(&r, words, 44);
    if (error || noise.seed != expectedSeed || color[1]) {
        fprintf(stderr, "span %x..%x: %s, seed %08x, color %04x\n",
                leftEdge, rightEdge, error ? error : "completed", noise.seed, color[1]);
        return 1;
    }
    return 0;
}

/* The divider's table (raster.c) holds the rounded reciprocals (2^20 + bin/2) / bin, with bin 70 one lower. */
static int checkReciprocals(void) {
    for (unsigned bin = 64; bin <= 128; bin++) {
        int32_t expected = (int32_t)((1048576 + bin/2) / bin) - (bin == 70);
        if (port_rasterReciprocal(bin) != expected) {
            fprintf(stderr, "reciprocal of bin %u: %d, expected %d\n", bin, port_rasterReciprocal(bin), expected);
            return 1;
        }
    }
    return 0;
}

/* port_rasterNoiseSkip against the single steps, from power-on and from a known word. One dither takes two steps. */
static int checkNoiseSkip(void) {
    for (unsigned start = 0; start < 2; start++) {
        PortRasterNoise one = {.seed=start * 0x12345, .initialized=(int)start}, sum = one;
        for (unsigned steps = 0; steps < 600; steps++) {
            PortRasterNoise skipped = {.seed=start * 0x12345, .initialized=(int)start};
            port_rasterNoiseSkip(&skipped, 2 * steps);
            port_rasterNoiseSkip(&sum, steps ? 1 : 0);
            port_rasterNoiseSkip(&sum, steps ? 1 : 0);
            if (skipped.seed != one.seed || !skipped.initialized != !one.initialized || sum.seed != one.seed) {
                fprintf(stderr, "noise skip of %u steps: %08x and %08x, expected %08x\n", 2 * steps, skipped.seed,
                        sum.seed, one.seed);
                return 1;
            }
            int alpha, rgb;
            port_rasterDither(&one, &alpha, &rgb);
        }
    }
    return 0;
}

int main(void) {
    /* Edges in one quarter advance the measured serial generator twice.
       A gap across the quarter boundary suppresses the whole span. */
    return checkSpan(0x13800, 0x11800, 0x1c1cc695) ||
           checkSpan(0x14000, 0x13ffe, 3) || checkReciprocals() || checkNoiseSkip();
}
