#include <ultra64.h>
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/particle.h"
#include "conker/trail.h"
#include "version.h"

/* Spawns a ring of 25 (debug: 40) kind-2 particles (trail_spawnKind2Trail) of radius 80 around (x, y, z). */
void trail_spawnKind2Ring(f32 x, f32 y, f32 z, u8 owner) {
#if VERSION >= VERSION_US
    particle_emitOnCircle(x, y, z, 80.0f, 0, 3, 25, 2, 0, 0.0f, 0, owner);
#else
    particle_emitOnCircle(x, y, z, 80.0f, 0, 3, 40, 2, 0, 0.0f, 0, owner);
#endif
}

/*
 * Particle kind 2 spawn callback (gParticleKindCallbacks[2]): launches one trail from (x, y, z)
 * outward along `angle` and upward at a random pitch, faded out by trail_fadeKind2Trail.
 */
s32 trail_spawnKind2Trail(s32 shape, s16 index, f32 x, f32 y, f32 z, f32 originX, f32 originY,
                  f32 originZ, s32 angle, s32 baseAngle, f32 radius, s32 arg11, f32 arg12,
                  void *data, u8 owner) {
    u8 pad[4]; // matching: frame size
    EffectTemplate spawn;
    TrailMotion motion;
    TrailRender render;
    s32 count;
    s16 pitch;
    f32 speed;
    f32 pitchSin;
    f32 pitchCos;
    f32 angleSin;
    f32 angleCos;

#if VERSION >= VERSION_US
    count = 1; // matching: a do/while spawn loop; the for form schedules differently
#else
    count = math_random() % 3U;
#endif
    render.otherModeH = 0;
    render.setGeometryMode = 1;
    render.clearGeometryMode = 0x160600;
    render.renderMode = 3;
    render.combiner = 0x10;
    render.colorDither = 0x80;
    render.alphaDither = 0x20;
    render.primMode = 0;
    render.envMode = 9;
    spawn.kind = 1;
    spawn.flags = 1;
    motion.texture = 10;
    motion.shade = 0xFF;
    motion.flags = 40;
    motion.alpha = 0xFF;
    spawn.pos.x = x;
    spawn.pos.y = y;
    spawn.pos.z = z;

#if VERSION >= VERSION_US
    do {
#else
    while (count != 0) {
#endif
        pitch = (math_random() % 13U) - 63;
        pitchSin = math_cosBinAngleMasked(pitch);
        pitchCos = math_cosBinAngleMasked(pitch - 64);
        angleSin = math_cosBinAngleMasked(angle);
        angleCos = math_cosBinAngleMasked(angle - 64);
        speed = math_randomFloat() * 17.4f + 25.5f;
        spawn.itemCount = math_random() % 9U + 5;
        spawn.life = (math_random() & 0x3F) + 90;
        motion.halfWidth = math_randomFloat() * 20.2f + 24.7f;
        motion.gravity = math_randomFloat() * 0.2f + 0.4f;
        motion.velocity.x = speed * pitchSin * angleCos;
        motion.velocity.y = -speed * pitchCos;
        motion.velocity.z = speed * pitchSin * angleSin;
#if VERSION >= VERSION_US
        trail_createMotionTrail(&spawn, &motion, 0, 1, 5, 0, 0, 0, 0, 0, 0, &render, 0, owner, 0);
        count--;
    } while (count != 0);
#else
        trail_createMotionTrail(&spawn, &motion, 1, 5, 0, 0, 0, 0, 0, 0, &render, 0, 0, owner, 0);
        count--;
    }
#endif
    return 1;
}

/* MotionTrail fade handler: motion.alpha follows 8 * lifetime, capped at 0xFF. */
s32 trail_fadeKind2Trail(MotionTrail *trail) {
    TrailParams *params = trail->head.userData;
    s32 alpha = trail->head.tmpl.life << 3;

    if (alpha >= 0x100) {
        alpha = 0xFF;
    }
    params->motion.alpha = alpha;
    // matching: never true, but the original tests the low byte here
    if ((alpha & 0xFF) < 0) {
        return 0;
    }
    return 1;
}
