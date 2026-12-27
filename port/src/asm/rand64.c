/*
 * C equivalents of conker/src/game/Math/Rand64/rand64.s (ADR 0008). port/tools/equiv (spec rand64.py) compares
 * them with the original routines, run in the equivalence tool's interpreter.
 *
 * The generator keeps a 64-bit state. One step: t = ((s & 1) << 32) | ((s >> 1) & 0xFFFFFFFF), then
 * t ^= (s & 0xFFFFF) << 12, then the new state is t ^ ((t >> 20) & 0xFFF). math_random returns the low 32 bits
 * of the state (the MIPS code sign-extends them into the register; the C type is u32).
 */
#include "port/rand64.h"

u64 gRandomState = 0xAB8D9F7781280783ull;
/* 1/65535, as the word 0x37800080 of the .rodata */
const f32 gRandomFloatScale = 1.5259022e-05f;

static u32 step(void) {
    u64 s = gRandomState;
    u64 t = ((s & 1) << 32) | ((s >> 1) & 0xFFFFFFFFull);
    t ^= (s & 0xFFFFFull) << 12;
    t ^= (t >> 20) & 0xFFF;
    gRandomState = t;
    return (u32)t;
}

u32 math_random(void) {
    return step();
}

/* The same routine as math_random. The game declares it u8, but the routine leaves the whole word in $v0, and the
   IDO callers use that word as an int (for example divu and slt). So the port returns all 32 bits, as the int that
   IDO's code sees (the port edit in conker/collision.h). */
s32 math_randomU8(void) {
    return (s32)step();
}

f32 math_randomFloat(void) {
    return (f32)(s32)(step() & 0xFFFF) * gRandomFloatScale;
}

/* daddiu of the sign-extended argument */
void math_seedRandom(s32 seed) {
    gRandomState = (u64)((s64)seed + 1);
}

/* An estimate of the length of (dx, dy, dz): with a >= b >= c the absolute values, a + b * 11 / 32 + c / 4.
   The MIPS code takes the product's low word and shifts it without sign, so the C does the same. */
s32 math_distance3D(s32 dx, s32 dy, s32 dz) {
    u32 a = dx < 0 ? 0u - (u32)dx : (u32)dx;
    u32 b = dy < 0 ? 0u - (u32)dy : (u32)dy;
    u32 c = dz < 0 ? 0u - (u32)dz : (u32)dz;
    u32 t;
    /* slt: signed compares, as the absolute value of INT_MIN stays negative */
    if ((s32)a < (s32)b) {
        t = a, a = b, b = t;
    }
    if ((s32)a < (s32)c) {
        t = a, a = c, c = t;
    }
    if ((s32)b < (s32)c) {
        t = b, b = c, c = t;
    }
    return (s32)(((b * 11u) >> 5) + (c >> 2) + a);
}
