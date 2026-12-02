#include <ultra64.h>
#include "version.h"
#include "conker/actor.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/particle.h"
#include "conker/script.h"

/* matching: no header declares particle_spawnImpactMark (emissionsource.c): followeffects.c and sightbeam.c were compiled with other views */
void particle_spawnImpactMark(f32 size, u8 alpha, CollisionTri *surface, Vec3f *position, s16 duration, u8 lit, u8 arg6, u8 r, u8 g,
                   u8 b, u8 owner, s32 list);

/* Spawns an impact burst at pos: a ground splash when there is floor just below, effects, an optional variant-specific effect pair and particles. */
#if VERSION >= VERSION_US
void effect_spawnImpactBlast(Actor *owner, Actor *obj, Vec3f *pos, u8 variant, s32 arg4, u8 fxOwner, s32 fxList) {
#else
void effect_spawnImpactBlast(Actor *owner, Actor *obj, Vec3f *pos, u8 variant, u8 fxOwner, s32 fxList) {
#endif
    Vec3f impact;
    u8 hitGround;
    Vec3f top;
    CollisionHit hit;
#if VERSION >= VERSION_US
    s32 effectA;
    s32 effectB;
#endif

    if (owner == NULL) {
        return;
    }

    hitGround = FALSE;
    particle_spawnLightFlash(pos, fxOwner, fxList);

    top.x = pos->x;
    top.y = pos->y + 100.0f;
    top.z = pos->z;
    collision_initHitFromObject(&hit, obj);

    if (collision_probeFloorSurfABSet0Cached(&top, 0, pos->y - 100.0f, &hit) && (hit.flags & 1)) {
        impact.x = top.x;
        hitGround = TRUE;
        impact.y = hit.height;
        impact.z = top.z;
        particle_spawnImpactMark(math_randomFloat() * 125.0f + 204.0f, math_random() % 101U + 155, &hit.tri, &impact,
                      math_random() % 302U + 500, 0, 1, 0, 0, 0, fxOwner, 0);
    }

    particle_startRandomEmitter(hitGround ? &impact : pos, math_random() % 62U + 120, fxOwner, fxList);
    particle_startPlayerRumbles(pos, 506.0f, 1013.0f, 0.0009871669f, 15, 20, fxOwner, fxList);
    particle_startPlayerCameraWobbles(pos, 506.0f, 1013.0f, 0.0009871669f, 5, fxOwner, fxList);
    particle_spawnBlastSpray(pos, fxOwner, fxList);

    if (variant != 0) {
#if VERSION >= VERSION_US
        if (variant == 2) {
            effectA = HIT_42;
            effectB = HIT_41;
        } else {
            effectA = HIT_2B;
            effectB = HIT_2A;
        }
        particle_runAttackPairAt(pos, 0, owner, obj, 0, effectA, effectB, arg4);
#else
        /* debug has no variant 2 (HIT_41 and HIT_42 are not in debug) */
        particle_runAttackPairAt(pos, 0, owner, obj, 0, HIT_2B, HIT_2A);
#endif
    }

    actor_playImpactSound(0, pos->x, pos->y, pos->z, 1);
    particle_spawnGrowFade(pos, math_randomFloat() * 4.0f + 12.0f, 1.6409999f, math_random() % 56U + 200, 0.0f, fxOwner, fxList);
}
