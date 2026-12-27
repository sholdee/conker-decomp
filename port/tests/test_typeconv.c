/*
 * Tests of the generic byte-order converter (port/src/data/typeconv.c) with the table that port/tools/gentypes.py
 * generates from the DWARF of the game's types (ADR 0013). LevelHeader and LevelMusic are in
 * conker/include/structs.h; the expected offsets are the ones its comments give.
 */
#include "port/typeconv.h"

#include <stdio.h>
#include <string.h>

static int gFailures;
#define CHECK(c) ((c) ? (void)0 : (void)(fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c), gFailures++))

static unsigned short u16At(const unsigned char *p) {
    unsigned short v;
    memcpy(&v, p, 2);
    return v;
}

int main(void) {
    unsigned char h[0x4C];
    unsigned i;
    unsigned w = 0x11223344u;
    CHECK(port_typeFind("LevelHeader") >= 0);
    CHECK(port_typeFind("NoSuchType") < 0);
    for (i = 0; i < sizeof(h); i++) {
        h[i] = (unsigned char)i;
    }
    CHECK(port_convertType("LevelHeader", h, 1) == 0x4C);
    CHECK(u16At(h + 0x00) == 0x0001); /* farPlane, u16 */
    CHECK(h[4] == 4 && h[5] == 5);   /* unk4 and backgroundRed, u8: as they were */
    CHECK(u16At(h + 0x1A) == 0x1A1B); /* bonePoolSize */
    CHECK(u16At(h + 0x2C) == 0x2C2D); /* music: LevelMusic.song, through the nested type */
    CHECK(u16At(h + 0x36) == 0x3637); /* music.mutedChannels2 */
    CHECK(h[0x38] == 0x38);           /* music.mode, u8 */
    port_convertScalars(&w, 4, 1);
    CHECK(w == 0x44332211u);
    if (gFailures != 0) {
        fprintf(stderr, "test_typeconv: %d failures\n", gFailures);
        return 1;
    }
    puts("test_typeconv: pass");
    return 0;
}
