/* Callees of the game files of test_missing_args that its cases never reach (tests/test_missing_args.c). Each one
 * stops the test. They are defined without the game's headers, so their types do not matter. */
#include <stdio.h>
#include <stdlib.h>

#define UNREACHED(name)                                                                                                \
    void name(void);                                                                                                   \
    void name(void) {                                                                                                  \
        fputs("test_missing_args: unexpected call of " #name "\n", stderr);                                             \
        abort();                                                                                                       \
    }

float gFrameDelta;


UNREACHED(collision_probeFloorSurfABSet0Cached)
UNREACHED(effect_fadeAttachedBurstTrailByLife)
UNREACHED(effect_fadeImpactTrailByLife)
UNREACHED(effect_fadeSegmentTrailByLife)
UNREACHED(effect_fadeTrailByLife)
UNREACHED(effect_spawnImpactTrailBurst)
UNREACHED(effect_spawnTrailSpriteLarge)
UNREACHED(effect_spawnTrailSpriteSmall)
UNREACHED(particle_fadeMotionTrailByLife)
UNREACHED(particle_fadeTrailByLife)
UNREACHED(particle_spawnSampleKindMark)
UNREACHED(particle_splashBurst)
UNREACHED(particle_splashSpray)
UNREACHED(pipeexplode_fadeByLife)
UNREACHED(pipeexplode_spawnLandParticle)
UNREACHED(trail_fadeEmittedTrail)
UNREACHED(trail_fadeKind2Trail)
UNREACHED(trail_fadeMotionTrail)
UNREACHED(trail_ignoreGroundHit)
UNREACHED(trail_landSprayTrail)
UNREACHED(trail_spawnHitPuff)
UNREACHED(trail_spawnHitPuffAndEffect)
UNREACHED(trail_updateEmittedTrail)
UNREACHED(beam_actorBoundMessage)
UNREACHED(effect_handleAnchorLightEvent)
UNREACHED(math_random)
UNREACHED(sound_playAt)
