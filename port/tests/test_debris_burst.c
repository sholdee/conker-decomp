/*
 * The debris burst copies. particle_spawnDebrisBurst and particle_spawnSurfaceDebrisBurst each
 * build a 0x78-byte ParticleSpawn78, and
 * particle_newModelParticleWithFloor copies a whole ParticleSpawn (0x7C bytes) from it. On the N64 the copy reads 4
 * stale stack bytes into the piece's sound, which no handler of these pieces reads. The port edits give a whole
 * template with sound 0.
 *
 * The test runs the game's burstconfigs.c, built with the game's flags (and the address sanitizer in Debug). It
 * fills the stack below the caller with a pattern first, so a copy past the template gives a nonzero sound in every
 * build. Each piece must have sound 0, the variant's model and the flags of the routine.
 */
#include <ultra64.h>
#include "structs.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/particle.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define PIECES 5

static ParticleSpawn sPieces[PIECES];
static int sCalls;
static u32 sRandom;

u32 math_random(void) {
    return sRandom++;
}

f32 math_randomFloat(void) {
    return 0.5f;
}

void math_dirFromBinAngles(s16 yaw, s16 pitch, f32 length, Vec3f *out) {
    (void)yaw, (void)pitch;
    out->x = length;
    out->y = 0.0f;
    out->z = 0.0f;
}

s32 math_getTriEdges(CollisionTri *tri, Vec3f *binormal, Vec3f *edgeOut, Vec3f *normal) {
    (void)tri;
    binormal->x = 1.0f, binormal->y = 0.0f, binormal->z = 0.0f;
    edgeOut->x = 0.0f, edgeOut->y = 0.0f, edgeOut->z = 1.0f;
    normal->x = 0.0f, normal->y = 1.0f, normal->z = 0.0f;
    return 1;
}

s32 math_vec3Normalize(Vec3f *v, Vec3f *out, f32 *length, f32 *invLength) {
    *out = *v;
    *length = 1.0f;
    *invLength = 1.0f;
    return 1;
}

f32 math_vec3Dot(Vec3f *a, Vec3f *b) {
    return a->x * b->x + a->y * b->y + a->z * b->z;
}

void math_dirFromBinAngleXZ(s16 angle, f32 length, f32 *x, f32 *z) {
    (void)angle;
    *x = length;
    *z = 0.0f;
}

void *particle_newModelParticle(ParticleSpawn *spawn, s32 maxLights, s32 lightMask, s32 extraSize, u8 owner, s32 list) {
    (void)maxLights, (void)lightMask, (void)extraSize, (void)owner, (void)list;
    if (sCalls < PIECES) {
        memcpy(&sPieces[sCalls], spawn, sizeof(ParticleSpawn)); /* the copy of particle_newModelParticleWithFloor */
    }
    sCalls++;
    return NULL;
}

/* Leaves a pattern in the stack that particle_spawnDebrisBurst then uses. */
__attribute__((noinline)) static void fill_stack(void) {
    volatile u8 pattern[0x2000];
    size_t i;

    for (i = 0; i < sizeof(pattern); i++) {
        pattern[i] = 0xA5;
    }
}

__attribute__((noinline)) static void spawn(void) {
    static DebrisBurst config;
    static const s32 models[1] = { 77 };
    static const f32 scales[1] = { 1.0f };

    config.countBase = PIECES;
    config.countRange = 0;
    config.scaleBase = 1.0f;
    fill_stack();
    particle_spawnDebrisBurst(&config, models, scales, 1, 10.0f, 0, 0xFF, 0);
}

__attribute__((noinline)) static void spawnSurface(void) {
    static SurfaceDebrisBurst config;
    static const s32 models[1] = { 77 };
    static const f32 scales[1] = { 1.0f };

    config.countBase = PIECES;
    config.countRange = 0;
    config.scaleBase = 1.0f;
    config.source.normal.y = 1.0f;
    fill_stack();
    particle_spawnSurfaceDebrisBurst(&config, models, scales, 1, 0xFF, 0);
}

/* Checks the PIECES pieces of one routine. */
static int check(const char *routine) {
    int i;

    if (sCalls != PIECES) {
        fprintf(stderr, "test_debris_burst: %s: %d pieces, expected %d\n", routine, sCalls, PIECES);
        return 1;
    }
    for (i = 0; i < PIECES; i++) {
        const ParticleSpawn *p = &sPieces[i];

        if (p->model != 77 || p->flags != 0x29E8 || p->radius != 1.0f || p->updateFn != 8 || p->matrixFn != 2) {
            fprintf(stderr, "test_debris_burst: %s: piece %d: wrong template\n", routine, i);
            return 1;
        }
        if (p->sound != 0) {
            fprintf(stderr, "test_debris_burst: %s: piece %d: sound is 0x%08X, so the copy read past the template\n",
                    routine, i, (unsigned)p->sound);
            return 1;
        }
    }
    printf("test_debris_burst: %s: %d pieces, sound 0 in each\n", routine, PIECES);
    return 0;
}

int main(void) {
    spawn();
    if (check("particle_spawnDebrisBurst")) {
        return 1;
    }
    sCalls = 0;
    memset(sPieces, 0, sizeof(sPieces));
    spawnSurface();
    return check("particle_spawnSurfaceDebrisBurst");
}
