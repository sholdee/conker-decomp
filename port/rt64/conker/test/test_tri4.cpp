// Commands 0x10 to 0x1F against the field table of docs/formats/displaylist.md ("Commands 0x10-0x1F:
// four triangles"). The test encodes random indices by that table and decodes them with tri4.

#include "../rt64_conker_ucode.h"

#include <cstdio>
#include <random>

int main() {
    std::mt19937 random(1);
    unsigned failures = 0;
    for (unsigned n = 0; n < 100000; n++) {
        uint8_t want[4][3];
        for (auto &triangle : want) {
            for (auto &index : triangle) {
                index = uint8_t(random() & 31);
            }
        }
        // The high nibble of w0 is 1. Bits 28-31 of w1 hold nothing else.
        uint32_t w0 = 0x10000000u | (uint32_t(want[3][0]) << 23) | (uint32_t(want[3][1]) << 18) |
            (uint32_t(want[3][2] >> 2) << 15) | (uint32_t(want[2][0]) << 10) | (uint32_t(want[2][1]) << 5) | want[2][2];
        uint32_t w1 = (uint32_t(want[3][2] & 3) << 30) | (uint32_t(want[0][0]) << 25) | (uint32_t(want[0][1]) << 20) |
            (uint32_t(want[0][2]) << 15) | (uint32_t(want[1][0]) << 10) | (uint32_t(want[1][1]) << 5) | want[1][2];
        // The command byte is 0x10 to 0x1F: w0 bits 24-27 are index bits of triangle 4.
        if ((w0 >> 28) != 1) {
            return 2;
        }
        uint8_t got[4][3];
        RT64::Conker::tri4(w0, w1, got);
        for (unsigned t = 0; t < 4; t++) {
            for (unsigned i = 0; i < 3; i++) {
                if (got[t][i] != want[t][i]) {
                    if (failures++ < 5) {
                        printf("%08x %08x: triangle %u index %u is %u, not %u\n", w0, w1, t + 1, i, got[t][i], want[t][i]);
                    }
                }
            }
        }
    }
    printf("tri4: 100000 commands, %u wrong indices\n", failures);
    return failures ? 1 : 0;
}
