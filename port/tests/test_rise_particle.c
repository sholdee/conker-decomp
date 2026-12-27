/* effect_spawnSegmentParticle and effect_spawnDriftParticle copy a RiseMotion behind the head of a SpriteParticle. The head is
   0xA8 bytes on the N64 and 0xC8 bytes at 64 bits, because it holds pointers. With the literal offset 0xA8, the copy overwrites
   the end of the head at 64 bits, and the particle moves with a wrong size and sway. The 32-bit builds pass either way. */
#include <stdio.h>
#include <string.h>
#include <ultra64.h>
#include "effects.h"
#include "conker/blood.h"
#include "conker/effect.h"
#include "conker/math.h"
#include "conker/particle.h"

#define FILL 0xEE
#define DATA_OFFSET __builtin_offsetof(SpriteParticle, data)

/* The particle, full of one value, so that the test sees each byte that a routine writes. */
static union {
    SpriteParticle particle;
    u8 bytes[DATA_OFFSET + sizeof(RiseMotion)];
} gBlock;
static ParticleDesc gDesc;
static int gCreated;

/* Stubs for the creator and the random numbers. */
void *particle_newSpriteParticle(ParticleDesc *desc, u8 kind, s32 dataSize) {
    if (kind != 2 || dataSize != sizeof(RiseMotion)) {
        return NULL;
    }
    gDesc = *desc;
    gCreated++;
    memset(&gBlock, FILL, sizeof(gBlock));
    return &gBlock;
}

u32 math_random(void) {
    return 12345;
}

f32 math_randomFloat(void) {
    return 0.5f;
}

/* The segment routine leaves the ceiling unset, as the original does, so its ceiling is not compared (0). */
static int check(const char *name, f32 maxRiseSpeed, f32 swayPerSpeed, f32 ceiling) {
    RiseMotion motion;
    int changed = 0;

    if (gCreated != 1) {
        fprintf(stderr, "%s: %d particles, expected 1\n", name, gCreated);
        return 1;
    }
    gCreated = 0;
    for (size_t i = 0; i < DATA_OFFSET; i++) {
        changed += gBlock.bytes[i] != FILL;
    }
    memcpy(&motion, &gBlock.bytes[DATA_OFFSET], sizeof(motion));
    if (changed != 0 || motion.baseSize != gDesc.size.width || motion.maxRiseSpeed != maxRiseSpeed ||
        motion.swayPerSpeed != swayPerSpeed || motion.widthPhase != 0 || motion.swayPhaseX != 0) {
        fprintf(stderr, "%s: %d bytes of the head overwritten, size %g, speed limit %g, sway %g; expected 0, %g, %g, %g\n", name,
                changed, motion.baseSize, motion.maxRiseSpeed, motion.swayPerSpeed, gDesc.size.width, maxRiseSpeed,
                swayPerSpeed);
        return 1;
    }
    /* The last fields: the copy is complete. The fixed random numbers give both directions the same sway. */
    if (!(motion.swayX > 0) || motion.swayZ != motion.swayX || (ceiling != 0 && motion.ceiling != ceiling)) {
        fprintf(stderr, "%s: sway %g and %g, ceiling %g, expected %g\n", name, motion.swayX, motion.swayZ, motion.ceiling, ceiling);
        return 1;
    }
    return 0;
}

int main(void) {
    static BloodStrip strip;
    Vec3f from = { 1.0f, 2.0f, 3.0f };
    Vec3f to = { 4.0f, 6.0f, 8.0f };
    int failed;

    strip.power = 0.5f;
    effect_spawnSegmentParticle(&from, &to, &from, &to, 0.5f, &strip);
    failed = check("segment particle", 3.5f, 0.2857143f, 0);
    effect_spawnDriftParticle(1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f);
    failed |= check("drift particle", 4.0f, 0.25f, 1000.0f);
    return failed;
}
