/* What the C versions of the collision routines share (port/src/asm; shared.c defines the functions). */
#ifndef PORT_SRC_ASM_SHARED_H
#define PORT_SRC_ASM_SHARED_H

#include <ultra64.h>
#include "structs.h"

/* Single-precision add with VR4300 directed underflow. */
f32 addSingle(f32 a, f32 b, unsigned rounding);

/* The low word of a product, and a left shift, as the MIPS code does them: no overflow, no sign trouble. */
#define MUL(a, b) ((s32)((u32)(a) * (u32)(b)))

/* cvt.w.s in the game's rounding mode (round to nearest even), as the MXCSR also rounds. */
static inline s32 cvtws(f32 f) {
    s32 r;
    __asm__("cvtss2si %1, %0" : "=r"(r) : "x"(f));
    return r;
}

/* trunc.w.s: cvttss2si. Out of range and NaN, the N64 traps (E) and the host raises invalid and gives 0x80000000. A
   C cast there is undefined, and Clang's sanitizer stops at it. */
static inline s32 truncws(f32 f) {
    s32 r;
    __asm__("cvttss2si %1, %0" : "=r"(r) : "x"(f));
    return r;
}

/* The quotient of MIPS `div`, computed explicitly where a C division faults on the host. `div` never traps. For a
   divisor of 0 the manual leaves the result undefined, but the N64 gives a fixed value, and the game state can
   depend on it. LO is -1 for a dividend of 0 or more and 1 for a negative one. Source: the expected values of the
   test ROM nemu64-test (src/tests/arithmetic/div.rs), for the dividends 0x01234567, 0 and 0xF1234567. The
   reference emulator also gives -1 for a dividend of 0 (frame 1139 of the attract run).
   INT_MIN / -1 gives INT_MIN, as `div` does. This keeps original behavior; it is not a fix
   (port/docs/research/hasm-equiv.md). */
static inline s32 divN64(s32 n, s32 d) {
    if (d == 0) {
        return n < 0 ? 1 : -1;
    }
    if (d == -1) {
        return (s32)(0u - (u32)n);
    }
    return n / d;
}

#define SHL8(a) ((s32)((u32)(a) << 8))

/* Swaps two vertices (x, y, z). */
#define SWAP_VTX(xa, ya, za, xb, yb, zb) \
    do {                                 \
        s32 t_;                          \
        t_ = xa, xa = xb, xb = t_;       \
        t_ = ya, ya = yb, yb = t_;       \
        t_ = za, za = zb, zb = t_;       \
    } while (0)

/* The .bss of propboxquery.s: gSurfSetA (40 entries), then gSurfSetB (8) (propboxquery.c). */
extern u16 gPortSurfSets[48];

/* Keep a float operation (or a conversion) at the point where the original does it, when a later test can return
   before its result is used, so that its flags and traps are the N64's. GCC 13 at -O2 moves such an operation past
   the test. */
static inline void keepFloat(f32 f) {
    __asm__ volatile("" : : "x"(f));
}

static inline void keepInt(s32 i) {
    __asm__ volatile("" : : "r"(i));
}

/* The test of one triangle at (x, z) for collision_gatherGroundTris, collision_gatherPropGroundTris and
   collision_gatherActorGroundTris (shared.c). */
s32 groundTestTri(s32 x, s32 z, s16 *bounds, MeshTri *tri, s32 count, u32 vtxBase, s32 owner);
#ifdef PORT_64BIT
s32 groundTestActorTri(s32 x, s32 z, s16 *bounds, VtxTri *tri, s32 count, u32 vtxBase, s32 owner);
#endif

/* A load and a store of one slot of gObjectBlocks. levelobjects.c allocates the array with alignment class 0, so the
   heap aligns it to 4 bytes only, and at 64 bits a slot can be 4 mod 8: a load through void ** assumes 8 there, and
   the sanitizer stops at it. BlockSlot is the same pointer type with the alignment that the heap gives (4 bytes). */
typedef void *BlockSlot __attribute__((aligned(4)));

static inline void *blockSlotLoad(void *const *slot) {
    return *(const BlockSlot *)slot;
}

static inline void blockSlotStore(void **slot, void *value) {
    *(BlockSlot *)slot = value;
}

/* A write of collision_findPropsInBox or collision_castRayWorld to entry `i` of gPortSurfSets (shared.c). */
void surfSetWrite(s32 i, s32 value);

#endif
