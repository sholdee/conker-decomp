/*
 * The throne room glows. level_setupThroneRoom gives flare_spawnGlow a 0x5C-byte GlowShape and
 * the size 0x7C. On the N64 the copy reads 0x20 bytes past the shape. Only pad5C keeps them, and a probe of the
 * reference found no read of pad5C. The port copies the shape and reserves space through the end of the flicker.
 *
 * The test runs the game's levelsetupthroneroom.c and glow.c, built with the game's flags (and the address
 * sanitizer in Debug). It fills the stack below the caller with a pattern first, so a copy past the shape gives
 * pad5C a nonzero word in every build. It checks the 4 glows: the size of the glow, the shape, a zero pad5C and the
 * flicker that the caller copies after the spawn.
 */
#include <ultra64.h>
#include "structs.h"
#include "conker/flare.h"
#include "conker/level.h"
#include "conker/particle.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define GLOWS 4

static union {
    GlowObj obj;
    u8 bytes[sizeof(GlowObj) + 0x20];
} sGlows[GLOWS];
static s32 sMotionSize[GLOWS];
static int sCalls;

void *particle_newQuadParticleWhite(void *def, u8 updateFn1, u8 updateFn2, u8 expireFn, u8 vertexFn, u8 flip,
                                    s32 motionSize, u8 owner, s32 list) {
    (void)def, (void)updateFn1, (void)updateFn2, (void)expireFn, (void)vertexFn, (void)flip, (void)owner, (void)list;
    if (sCalls == GLOWS) {
        return NULL;
    }
    memset(&sGlows[sCalls], 0xAA, sizeof(sGlows[sCalls]));
    sMotionSize[sCalls] = motionSize;
    return &sGlows[sCalls++].obj;
}

/* Leaves a pattern in the stack that level_setupThroneRoom then uses. */
__attribute__((noinline)) static void fill_stack(void) {
    volatile u8 pattern[0x2000];
    size_t i;

    for (i = 0; i < sizeof(pattern); i++) {
        pattern[i] = 0xA5;
    }
}

__attribute__((noinline)) static void spawn(void) {
    fill_stack();
    level_setupThroneRoom();
}

int main(void) {
    int i;

    spawn();
    if (sCalls != GLOWS) {
        fprintf(stderr, "test_throne_glow: %d spawns, expected %d\n", sCalls, GLOWS);
        return 1;
    }
    for (i = 0; i < GLOWS; i++) {
        const GlowParams *p = &sGlows[i].obj.params;
        const u8 *pad = sGlows[i].bytes + offsetof(GlowObj, params) + offsetof(GlowParams, pad5C);

        if (sMotionSize[i] != offsetof(GlowParams, anim) + sizeof(p->anim.flicker)) {
            fprintf(stderr, "test_throne_glow: glow %d: size 0x%X\n", i, (unsigned)sMotionSize[i]);
            return 1;
        }
        if (p->shape.width1 != 175.5f || p->shape.height0 != 115.4000015259f || p->shape.fadeRate != 9.999999975e-07f ||
            p->shape.scale != 1.0f || p->shape.type != 0 || p->shape.handler != -1 || p->shape.attach != NULL) {
            fprintf(stderr, "test_throne_glow: glow %d: wrong shape\n", i);
            return 1;
        }
        if (pad[0] != 0 || pad[1] != 0 || pad[2] != 0 || pad[3] != 0) {
            fprintf(stderr, "test_throne_glow: glow %d: pad5C is %02X %02X %02X %02X, so the copy read past the shape\n",
                    i, pad[0], pad[1], pad[2], pad[3]);
            return 1;
        }
        if (p->anim.flicker.base != 1.0420000553f || p->anim.flicker.period != 7.0f ||
            p->anim.flicker.rate != 0.7023000121f) {
            fprintf(stderr, "test_throne_glow: glow %d: wrong flicker\n", i);
            return 1;
        }
    }
    printf("test_throne_glow: 4 glows of 0x%X bytes, the shape copied, pad5C zero\n", (unsigned)sMotionSize[0]);
    return 0;
}
