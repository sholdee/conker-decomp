/*
 * The two glows of the bone burst. effect_spawnBoneBurst gives flare_spawnGlow a 0x5C-byte
 * GlowShape and the size 0x78. On the N64 the copy reads 0x1C bytes past the shape. The caller then writes the burst
 * data over all of them but pad5C, and no code reads pad5C. The port copies the shape from a whole GlowParams.
 *
 * The test runs the game's followeffects.c and glow.c, built with the game's flags (and the address sanitizer for
 * the caller in Debug). It fills the stack below the caller with a pattern first, so a copy past the shape gives
 * pad5C a nonzero word. It checks both glows: the size of the glow, the shape, a zero pad5C and the burst data.
 */
#include <ultra64.h>
#include "structs.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/flare.h"
#include "conker/particle.h"
#include "effects.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define GLOWS 2

static union {
    GlowObj obj;
    BurstGlow burst;
    u8 bytes[sizeof(GlowObj) + 0x20];
} sGlows[GLOWS];
static union {
    BurstEffect effect;
    u8 bytes[sizeof(BurstEffect) + 0x20];
} sBurst;
static s32 sMotionSize[GLOWS];
static int sCalls;

const Vec3f gZeroVec3f;
const VtxColor gWhiteVtxColors[4];

u32 math_random(void) { return 0; }

void *effect_newTimedEffect(s16 timer, s8 expireCallback, s8 tickCallback, s8 drawCallback, u8 flags, u8 callbackSet,
                            s32 dataSize, u8 owner, s32 list) {
    (void)timer, (void)expireCallback, (void)tickCallback, (void)drawCallback, (void)flags, (void)callbackSet;
    (void)dataSize, (void)owner, (void)list;
    return &sBurst.effect;
}

/* No sparks: the burst goes on without them. */
void *particle_newQuadParticle(void *def, const void *colors, u8 updateFn1, u8 updateFn2, u8 expireFn, u8 vertexFn,
                               u8 flip, s32 maxLights, s32 lightMask, s32 dataSize, u8 owner, s32 list) {
    (void)def, (void)colors, (void)updateFn1, (void)updateFn2, (void)expireFn, (void)vertexFn, (void)flip;
    (void)maxLights, (void)lightMask, (void)dataSize, (void)owner, (void)list;
    return NULL;
}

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

/* Leaves a pattern in the stack that effect_spawnBoneBurst then uses. */
__attribute__((noinline)) static void fill_stack(void) {
    volatile u8 pattern[0x2000];
    size_t i;

    for (i = 0; i < sizeof(pattern); i++) {
        pattern[i] = 0xA5;
    }
}

__attribute__((noinline)) static void spawn(Actor *actor) {
    fill_stack();
    effect_spawnBoneBurst(actor, 0, 0);
}

int main(void) {
    static Actor actor;
    int i;

    actor.unique_id = 7;
    spawn(&actor);
    if (sCalls != GLOWS) {
        fprintf(stderr, "test_burst_glow: %d glows, expected %d\n", sCalls, GLOWS);
        return 1;
    }
    for (i = 0; i < GLOWS; i++) {
        const GlowShape *shape = &sGlows[i].obj.params.shape;
        const u8 *pad = sGlows[i].obj.params.pad5C;
        const BurstGlowData *data = &sGlows[i].burst.data;

        if (sMotionSize[i] != offsetof(GlowParams, anim) + sizeof(BurstGlowData)) {
            fprintf(stderr, "test_burst_glow: glow %d: size 0x%X\n", i, (unsigned)sMotionSize[i]);
            return 1;
        }
        if (shape->width1 != 50.3f || shape->height0 != 30.9f || shape->fadeRate != 0.000001f || shape->scale != 1.0f ||
            shape->screenX[3] != -1 || shape->type != 0xF || shape->handler != -1 || shape->attach != NULL) {
            fprintf(stderr, "test_burst_glow: glow %d: wrong shape\n", i);
            return 1;
        }
        if (pad[0] != 0 || pad[1] != 0 || pad[2] != 0 || pad[3] != 0) {
            fprintf(stderr, "test_burst_glow: glow %d: pad5C is %02X %02X %02X %02X, so the copy read past the shape\n",
                    i, pad[0], pad[1], pad[2], pad[3]);
            return 1;
        }
        if (data->owner != &actor || data->ownerId != 7 || data->burst != &sBurst.effect || data->index != i ||
            data->targetScale != 1.0f || data->textureTimer != 0) {
            fprintf(stderr, "test_burst_glow: glow %d: wrong burst data\n", i);
            return 1;
        }
        if ((void *)sBurst.effect.data.glows[i] != &sGlows[i]) {
            fprintf(stderr, "test_burst_glow: glow %d: the burst does not keep it\n", i);
            return 1;
        }
    }
    printf("test_burst_glow: 2 glows of 0x%X bytes, the shape copied, pad5C zero\n", (unsigned)sMotionSize[0]);
    return 0;
}
