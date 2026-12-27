/* particle_movePhysics fills a stack Actor for collision_resolveActorWalls and never writes its character_type, drawtype
   and inwater. collision_setProbeHeights reads them: drawtype 5 sets the middle height (gProbeMidHeight) to 0, and a
   tank or poo-ball type changes both heights. The N64's stale bytes never take those paths at a measured call, and the
   port gives 0, which takes the default heights too. A PC build read what an earlier call left on the
   stack, which was drawtype 5 in a Windows replay. So the test fills the stack with 5, calls the
   real routine with a wall-probing particle, and looks at the probe that reaches the wall code. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ultra64.h>
#include "structs.h"
#include "effects.h"
#include "conker/collision.h"
#include "conker/particle.h"

f32 gFrameDelta = 1.0f;

static int gCalls;
static Actor gProbe;
static f32 gFrom[3];

/* The floor probe finds no floor, so only the wall probe runs. */
s32 collision_probeFloorSurfABSet0Cached(Vec3f *pos, u16 mask, f32 bottom, CollisionHit *hit) {
    (void)pos, (void)mask, (void)bottom, (void)hit;
    return 0;
}

/* Keeps a copy of the probe and reports no wall. */
s32 collision_resolveActorWalls(f32 x, f32 y, f32 z, Actor *obj, s32 arg4, s32 secondPass) {
    (void)arg4, (void)secondPass;
    gCalls++;
    gProbe = *obj;
    gFrom[0] = x;
    gFrom[1] = y;
    gFrom[2] = z;
    return 0;
}

/* The routine's file names these in its tables and other routines. This test never calls them. */
f32 math_atan2(f32 y, f32 x) {
    (void)y, (void)x;
    abort();
}
u32 math_random(void) {
    abort();
}
s32 particle_floorShatter(ModelParticle *particle, f32 x, f32 y, f32 z, f32 floorHeight, void *surface) {
    (void)particle, (void)x, (void)y, (void)z, (void)floorHeight, (void)surface;
    abort();
}
s32 particle_wallShatter(ModelParticle *particle, CollisionProbe *probe, f32 x, f32 y, f32 z) {
    (void)particle, (void)probe, (void)x, (void)y, (void)z;
    abort();
}
#define NOT_CALLED(name) \
    void name(void) {    \
        abort();         \
    }
NOT_CALLED(sound_playAt)
NOT_CALLED(effect_bounceOnGround)
NOT_CALLED(effect_bounceOffTriangle)
NOT_CALLED(blood_onDebrisFloorHit)
NOT_CALLED(pipeexplode_onChunkFloorHit)
NOT_CALLED(blood_onChunkLand)
NOT_CALLED(blood_onGorePartLand)
NOT_CALLED(prop_burstPieceOnFloor)
NOT_CALLED(prop_onPieceFloorHit)

/* Leaves 5 in the stack memory that the next call uses. */
static __attribute__((noinline)) void fillStack(void) {
    volatile u8 bytes[8192];

    for (size_t i = 0; i < sizeof(bytes); i++) {
        bytes[i] = 5;
    }
}

int main(void) {
    static ModelParticle particle;
    int failed = 0;
    s32 result;

    particle.flags = 4; /* collide with the floor and the walls; no gravity, no motion */
    particle.pos.x = 10.0f;
    particle.pos.y = 20.0f;
    particle.pos.z = 30.0f;
    particle.radius = 4.0f;

    fillStack();
    result = particle_movePhysics(&particle);
    if (result != 1 || gCalls != 1) {
        fprintf(stderr, "result %d, %d wall probes; expected 1, 1\n", (int)result, gCalls);
        return 1;
    }
    if (gProbe.character_type != 0 || gProbe.drawtype != 0 || gProbe.inwater != 0) {
        fprintf(stderr, "probe character_type %d, drawtype %d, inwater %d; expected 0, 0, 0\n", gProbe.character_type,
                gProbe.drawtype, gProbe.inwater);
        failed = 1;
    }
    /* The fields that the routine writes. */
    if (gProbe.type != ACTOR_TYPE_PROJECTILE || gProbe.xpos != 10.0f || gProbe.ypos != 20.0f || gProbe.zpos != 30.0f ||
        gProbe.bodyRadius != 4.0f || gProbe.bodyHeight != 4.0f || gProbe.floorY != -10000.0f || gProbe.noshove != 0 ||
        gFrom[0] != 10.0f || gFrom[1] != 20.0f || gFrom[2] != 30.0f || particle.hitFlags != 0) {
        fprintf(stderr, "probe type %d at (%g, %g, %g) radius %d height %d floor %g noshove %d from (%g, %g, %g), "
                        "hit flags %d\n", (int)gProbe.type, gProbe.xpos, gProbe.ypos, gProbe.zpos, (int)gProbe.bodyRadius,
                (int)gProbe.bodyHeight, gProbe.floorY, (int)gProbe.noshove, gFrom[0], gFrom[1], gFrom[2],
                (int)particle.hitFlags);
        failed = 1;
    }
    return failed;
}
