/* The texture unit clamps to 16 bits. The LOD comparison retains 17 bits. */
#include "../src/picture/raster.h"
#include <stdio.h>

typedef struct {
    unsigned tile[2], count;
    int32_t s, t;
} Samples;

static uint32_t sample(void *context, unsigned tile, int32_t s, int32_t t) {
    Samples *result = context;
    if (result->count < 2) result->tile[result->count] = tile;
    result->count++;
    result->s = s;
    result->t = t;
    return 0xffffffff;
}

static uint32_t lanes(int s, int t) {
    return ((uint32_t)s << 16) | (uint16_t)t;
}

static int check(int s, int t, int dxS, int dyT, int sampleS, int sampleT, unsigned tile) {
    uint16_t color = 0, depth = 0xfffc;
    uint8_t coverage = 0, delta = 0;
    PortRasterNoise noise = {0};
    Samples result = {0};
    PortRaster r = {.color=&color, .depth=&depth, .coverage=&coverage, .depthDelta=&delta,
                    .sample=sample, .textureContext=&result, .noise=&noise,
                    .stride=1, .capacity=1, .right=1, .bottom=1,
                    .modeHigh=0x1dac3f, .modeLow=0x0c192230,
                    .combineHigh=0x26a004, .combineLow=0x151092ff};
    /* One pixel, two mip levels, W=0x2000: the divided coordinates are 4*S and 4*T. */
    uint32_t words[44] = {0xcf900004, 0x00040000, 0, 0, 0, 0, 1u << 16};
    words[24] = lanes(s,t);
    words[25] = 0x20000000;
    words[26] = lanes(dxS,0);
    words[32] = words[34] = lanes(0,dyT);
    const char *error = port_rasterTriangle(&r,words,44);
    unsigned next = tile == 0 ? 1 : tile;
    if (error || result.count != 2 || result.tile[0] != tile || result.tile[1] != next ||
        result.s != sampleS || result.t != sampleT) {
        fprintf(stderr,"S/T %d,%d selected tiles %u,%u at %d,%d (%u samples)\n",
                s,t,result.tile[0],result.tile[1],result.s,result.t,result.count);
        return 1;
    }
    return 0;
}

int main(void) {
    return check(8192,0,0,0,32767,0,0) || check(0,-8193,0,0,0,-32768,0) ||
           check(16383,0,1,0,32767,0,3) || check(0,-16384,0,-1,0,-32768,3) ||
           check(-16385,0,0,0,-32768,0,3) || check(0,16384,0,0,0,32767,3);
}
