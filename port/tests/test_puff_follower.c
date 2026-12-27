/*
 * The puff copies of a puff follower. effect_updatePuffFollower builds a ParticleDef54 on the stack,
 * and particle_newQuadParticle copies a whole ParticleDef from it: 4 bytes more at 32 bits and 8 at
 * 64 bits. On the N64 those are stale stack bytes. They land in fadeStart and fadeRate, which no code
 * reads with the flags of these puffs. The port edit gives a whole ParticleDef with both fields 0.
 *
 * The test runs the game's projectilepuffs.c, built with the game's flags (and the address sanitizer in the 32-bit
 * Debug build). It fills the stack below the caller with a pattern first, and its perpendicular axes are not 0, so a
 * copy past the template gives a nonzero fadeStart or fadeRate. Each puff must have both fields 0, and the position
 * and the flags of the routine. Before the edit, the 32-bit Debug build stops in the copy and the others fail the
 * check.
 */
#include <ultra64.h>
#include "structs.h"
#include "effects.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/particle.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define PUFFS 5

/* The object of projectilepuffs.c: a ModelParticle, then the follower's state. */
typedef struct {
    ModelParticle particle;
    struct {
        f32 *target;
        Vec3f trailPos;
        f32 trailAge;
    } follow;
} Follower;

f32 gFrameDelta = 1.0f;
const Vec3f gZeroVec3f = { 0.0f, 0.0f, 0.0f };
const VtxColor gWhiteVtxColors[4];

static ParticleDef sPuffs[PUFFS];
static int sCalls;

/* The test moves the follower along x only. */
s32 math_vec3Normalize(Vec3f *v, Vec3f *out, f32 *length, f32 *invLength) {
    out->x = 1.0f, out->y = 0.0f, out->z = 0.0f;
    *length = v->x;
    *invLength = 1.0f / v->x;
    return 1;
}

s32 math_buildPerpendicularBasis(Vec3f *n, Vec3f *u, Vec3f *v) {
    (void)n;
    u->x = u->y = u->z = 1.1f; /* no half of these words is 0 */
    v->x = v->y = v->z = 1.1f;
    return 1;
}

void *particle_newQuadParticle(void *def, const void *colors, u8 updateFn1, u8 updateFn2, u8 expireFn, u8 vertexFn,
                               u8 flip, s32 maxLights, s32 lightMask, s32 motionSize, u8 owner, s32 list) {
    (void)colors, (void)updateFn1, (void)updateFn2, (void)expireFn, (void)vertexFn, (void)flip, (void)maxLights;
    (void)lightMask, (void)motionSize, (void)owner, (void)list;
    if (sCalls < PUFFS) {
        memcpy(&sPuffs[sCalls], def, sizeof(ParticleDef)); /* the copy of the game's particle_newQuadParticle */
    }
    sCalls++;
    return NULL;
}

/* Leaves a pattern in the stack that effect_updatePuffFollower then uses. */
__attribute__((noinline)) static void fill_stack(void) {
    volatile u8 pattern[0x2000];
    size_t i;

    for (i = 0; i < sizeof(pattern); i++) {
        pattern[i] = 0xA5;
    }
}

int main(void) {
    static Follower follower;
    static f32 target[6] = { 110.0f, 0.0f, 0.0f, 1.0f, 2.0f, 3.0f };
    int i;

    follower.follow.target = target;
    fill_stack();
    effect_updatePuffFollower((ProjectileParticle *)(void *)&follower);
    /* 110 units from the trail's start at one puff for each 20 */
    if (sCalls != PUFFS || follower.particle.pos.x != 110.0f || follower.particle.rot.z != 3.0f ||
        follower.follow.trailPos.x != 100.0f) {
        fprintf(stderr, "test_puff_follower: %d puffs, expected %d, or the follower did not move\n", sCalls, PUFFS);
        return 1;
    }
    for (i = 0; i < PUFFS; i++) {
        const ParticleDef *p = &sPuffs[i];
        if (p->fadeStart != 0 || p->fadeRate != 0) {
            fprintf(stderr, "test_puff_follower: puff %d: fadeStart %d and fadeRate %d, not 0\n", i, p->fadeStart,
                    p->fadeRate);
            return 1;
        }
        if (p->flags != 0xCC0008 || p->texture != 0x7A || p->renderModes != 0x4404 || p->pos.x != 20.0f * i ||
            p->viewportMask != 0xFF || p->material != 0) {
            fprintf(stderr, "test_puff_follower: puff %d is not the routine's template\n", i);
            return 1;
        }
    }
    printf("test_puff_follower: %d puffs with fadeStart and fadeRate 0\n", PUFFS);
    return 0;
}
