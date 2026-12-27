/* A texture-only triangle with the RGBA16 lookup table enabled.
   The cycle is the same as the texture-only cycle without the table. It
   forwards the filtered texel, dithers it and writes full coverage.
   Depth comparison and depth writes are off.

   The expected pixels come from the reference RDP. test_raster_tlut.py
   --reference draws the same packet from a 4-bit color-index texture. Its
   palette entry is 0x8a4b, which the lookup table expands to 8c4a29ff. */
#include "../src/picture/raster.h"
#include <stdio.h>

enum { STRIDE = 24, ROWS = 5, LEFT = 4, WIDTH = 16, HEIGHT = 4 };

/* One 4 x 4 period of the magic-square dither, rows 0 to 3, x & 3 = 0 to 3. */
static const uint16_t expected[4][4] = {
    {0x928d, 0x8a4b, 0x928b, 0x8a4b},
    {0x8a4b, 0x924b, 0x8a4b, 0x924b},
    {0x924b, 0x8a4b, 0x924b, 0x8a4b},
    {0x8a4b, 0x928b, 0x8a4b, 0x928d},
};

static uint32_t sample(void *context, unsigned tile, int32_t s, int32_t t) {
    (void)context; (void)tile; (void)s; (void)t;
    return 0x8c4a29ff;
}

int main(void) {
    uint16_t color[STRIDE*ROWS] = {0}, depth[STRIDE*ROWS];
    uint8_t coverage[STRIDE*ROWS] = {0};
    for (unsigned i = 0; i < STRIDE*ROWS; i++) depth[i] = 0xfffc;
    PortRasterNoise noise = {0};
    PortRaster r = {.color=color, .depth=depth, .coverage=coverage, .noise=&noise, .sample=sample,
                    .stride=STRIDE, .capacity=STRIDE*ROWS, .left=2, .top=0, .right=STRIDE, .bottom=ROWS,
                    .modeHigh=0x08ac0f, .modeLow=0x0f0a4004, .combineHigh=0xffffff, .combineLow=0xfffcf279};
    /* Rows 0 to 3, columns 4 to 19. Texture W is 0x4000. */
    uint32_t words[44] = {0xcf800010, 0x00100000, (LEFT+WIDTH) << 16, 0, LEFT << 16, 0, (LEFT+WIDTH) << 16, 0,
                          0x00ff00ff, 0x00ff00ff};
    words[25] = 0x40000000;
    const char *error = port_rasterTriangle(&r, words, 44);
    if (error) {
        fprintf(stderr, "RGBA16 lookup-table texture-only triangle: %s\n", error);
        return 1;
    }
    int failed = 0;
    for (unsigned y = 0; y < ROWS; y++) {
        for (unsigned x = 0; x < STRIDE; x++) {
            int inside = y < HEIGHT && x >= LEFT && x < LEFT+WIDTH;
            unsigned i = y*STRIDE + x;
            uint16_t want = inside ? expected[y&3][x&3] : 0;
            if (color[i] != want || coverage[i] != (inside ? 3 : 0) || depth[i] != 0xfffc) {
                fprintf(stderr, "(%u,%u): color %04x coverage %u depth %04x, expected color %04x\n",
                        x, y, color[i], coverage[i], depth[i], want);
                failed = 1;
            }
        }
    }
    return failed;
}
