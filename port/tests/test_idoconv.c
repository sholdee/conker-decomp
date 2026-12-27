/*
 * IDO's float and double to unsigned conversion (port/src/platform/idoconv.c). The expected results follow
 * the US build's sequence (us.elf 0x15082514 to 0x1508259C, and the cvt.w.d form of
 * particle_updateSpiralFadeSound). The u8 and u16 columns are the low bits, as the destination's store keeps them.
 * Measured on the reference emulator: -4150.31 in a u16 gives 0xffff (the hit angle of collision_applyRayHit, Windy
 * to Barn Boys, STATE 73,941). The other negative inputs of the float-cast census (-62.05, -6.33, -5.18) are in the
 * table too. The inputs go through volatile, so the compiler folds nothing.
 */
#include "port/idoconv.h"
#include <math.h>
#include <stdio.h>

static const struct {
    float x;
    unsigned int ido;
} kFloat[] = {
    {-0.0f, 0}, {-0.5f, 0}, {-0.99f, 0},                      /* truncate to 0 */
    {-1.0f, 0xFFFFFFFFu}, {-1.5f, 0xFFFFFFFFu},               /* -1: all ones (x86 gives the same) */
    {-5.17578f, 0xFFFFFFFFu}, {-6.33203f, 0xFFFFFFFFu},       /* census: actordamagefx, bonegroundfx */
    {-62.0505f, 0xFFFFFFFFu}, {-4150.31f, 0xFFFFFFFFu},       /* census: rain; the measured hit angle */
    {-65536.0f, 0xFFFFFFFFu}, {-2147483648.0f, 0xFFFFFFFFu},
    {-3e9f, 0xFFFFFFFFu}, {-1e30f, 0xFFFFFFFFu},              /* invalid twice */
    {0.5f, 0}, {255.9f, 0xFF}, {256.0f, 0x100}, {258.5f, 0x102},
    {65535.5f, 0xFFFF}, {65536.0f, 0x10000}, {68128.0f, 0x10A20},
    {2147483520.0f, 0x7FFFFF80u},                             /* the largest float below 2^31 */
    {2147483648.0f, 0x80000000u}, {3e9f, 0xB2D05E00u},        /* invalid, then (x - 2^31) | 0x80000000 */
    {4294967040.0f, 0xFFFFFF00u},                             /* the largest float below 2^32 */
    {4294967296.0f, 0xFFFFFFFFu}, {6e9f, 0xFFFFFFFFu}, {1e30f, 0xFFFFFFFFu},
};

static const struct {
    double x;
    unsigned int ido;
} kDouble[] = {
    {-0.5, 0}, {-0.999999, 0}, {-1.0, 0xFFFFFFFFu}, {-62.0505, 0xFFFFFFFFu}, {-4150.31, 0xFFFFFFFFu},
    {-2147483648.5, 0xFFFFFFFFu},                             /* truncates to -2^31: valid, negative */
    {-2147483649.0, 0xFFFFFFFFu},                             /* invalid twice */
    {0.5, 0}, {258.5, 0x102}, {68128.0, 0x10A20},
    {2147483647.5, 0x7FFFFFFFu}, {2147483648.0, 0x80000000u}, {3e9, 0xB2D05E00u},
    {4294967295.0, 0xFFFFFFFFu}, {4294967295.5, 0xFFFFFFFFu}, {4294967296.0, 0xFFFFFFFFu}, {1e300, 0xFFFFFFFFu},
};

int main(void) {
    unsigned int i;
    int bad = 0;
    for (i = 0; i < sizeof(kFloat) / sizeof(kFloat[0]); i++) {
        volatile float x = kFloat[i].x;
        unsigned int got = port_idoF2U(x);
        if (got != kFloat[i].ido) {
            fprintf(stderr, "port_idoF2U(%g) = %#x, IDO gives %#x\n", (double)kFloat[i].x, got, kFloat[i].ido);
            bad = 1;
        }
    }
    for (i = 0; i < sizeof(kDouble) / sizeof(kDouble[0]); i++) {
        volatile double x = kDouble[i].x;
        unsigned int got = port_idoD2U(x);
        if (got != kDouble[i].ido) {
            fprintf(stderr, "port_idoD2U(%.17g) = %#x, IDO gives %#x\n", kDouble[i].x, got, kDouble[i].ido);
            bad = 1;
        }
    }
    {
        /* the infinities and NaN: invalid twice, all ones (the sequence as written; see idoconv.c) */
        volatile float specials[3];
        volatile double dspecials[3];
        specials[0] = INFINITY; specials[1] = -INFINITY; specials[2] = NAN;
        dspecials[0] = INFINITY; dspecials[1] = -INFINITY; dspecials[2] = NAN;
        for (i = 0; i < 3; i++) {
            if (port_idoF2U(specials[i]) != 0xFFFFFFFFu || port_idoD2U(dspecials[i]) != 0xFFFFFFFFu) {
                fprintf(stderr, "special value %u: not all ones\n", i);
                bad = 1;
            }
        }
    }
    if (!bad) {
        printf("idoconv: %u float and %u double cases and 3 special values equal IDO's sequence\n",
               (unsigned)(sizeof(kFloat) / sizeof(kFloat[0])), (unsigned)(sizeof(kDouble) / sizeof(kDouble[0])));
    }
    return bad;
}
