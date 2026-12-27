/* Edge slopes of the native triangle setup. The microcode limits each slope
   with VCR and 0x0100. The expected words are the reference emulator's (cxd4
   RSP, the attract oracle) for the same screen positions: G_MODIFYVTX screen
   positions in task 1,069 of the Barn recording. Its VCR makes the integer
   half of a steep negative slope 2 * integer + 257, not -257.
   The cases include horizontal edges and edges one to four quarter-pixels
   tall. */
#include "../src/picture/geometry.h"
#include <stdio.h>
#include <string.h>

static uint32_t words[8];

static const char *capture(void *ctx, const uint32_t *w, unsigned count) {
    (void)ctx;
    if (count < 8) return "short triangle";
    memcpy(words, w, sizeof(words));
    return NULL;
}

int main(void) {
    static const struct { int16_t xy[3][2]; uint32_t expected[8]; } cases[] = {
        {{{400, 100}, {-1600, 100}, {420, 101}},
         {0x00800065, 0x00640064, 0x00640000, 0x0013fff6, 0xfe700000, 0x0100fc0e, 0xfe700000, 0x0100ff83}},
        {{{400, 101}, {-1600, 101}, {420, 100}},
         {0x00800065, 0x00650064, 0x00640000, 0xf161007d, 0x00690000, 0xf13903f2, 0x00690000, 0xffec000a}},
        {{{400, 101}, {143, 101}, {420, 100}},
         {0x00800065, 0x00650064, 0x00640000, 0xfeff0010, 0x00690000, 0xfed7008a, 0x00690000, 0xffec000a}},
        {{{400, 100}, {1600, 100}, {420, 101}},
         {0x00000065, 0x00640064, 0x00640000, 0x0013fff6, 0x01900000, 0xf7c9024e, 0x01900000, 0xf7a1004b}},
        {{{400, 100}, {-1600, 101}, {420, 300}},
         {0x0000012c, 0x00650064, 0xfe700000, 0x000a267b, 0x00640000, 0x00001998, 0x00640000, 0xf16103e8}},
        {{{400, 100}, {-1600, 103}, {420, 300}},
         {0x0000012c, 0x00670064, 0xfe700000, 0x000a409e, 0x00640000, 0x00001998, 0x00640000, 0xfbcb55fc}},
        {{{400, 100}, {-630, 104}, {420, 300}},
         {0x0000012c, 0x00680064, 0xff628000, 0x00055b34, 0x00640000, 0x00001998, 0x00640000, 0xfefd8080}},
        {{{-410, 1755}, {1784, -263}, {921, -782}},
         {0x008006db, 0xfef9fcf2, 0x01be0000, 0xfffeea00, 0x00e6831c, 0xffff79cb, 0x00e56b34, 0x0001a999}},
    };
    int failed = 0;
    for (unsigned c = 0; c < sizeof(cases)/sizeof(cases[0]); c++) {
        static PortGeometry g;
        port_geometryInit(&g, 0);
        for (unsigned i = 0; i < 3; i++) {
            PortGeomVertex *v = &g.vertex[i];
            v->clip[3] = v->invW = 0x10000;
            v->xy[0] = cases[c].xy[i][0];
            v->xy[1] = cases[c].xy[i][1];
        }
        g.valid = 7;
        memset(words, 0, sizeof(words));
        const char *err = port_geometryCommand(&g, 0x05000204, 0, NULL, 0, capture, NULL);
        if (err) {
            fprintf(stderr, "case %u: %s\n", c, err);
            return 1;
        }
        /* Compare the left-major bit, the y and x of each edge and the slopes. */
        words[0] &= 0x0080ffff;
        for (unsigned k = 0; k < 8; k++) {
            if (words[k] != cases[c].expected[k]) {
                fprintf(stderr, "case %u word %u: %08x, reference %08x\n", c, k, words[k], cases[c].expected[k]);
                failed = 1;
            }
        }
    }
    return failed;
}
