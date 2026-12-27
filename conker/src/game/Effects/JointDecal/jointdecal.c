#include <ultra64.h>
#include "conker/camera.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/particle.h"
#include "conker/view.h"
#include "version.h"

struct Queue *gGroundDecalQueue = NULL; /* ground decals (effect_spawnJointStepEffects); game/View/ViewOrtho/viewortho.c makes it at level setup */

/* matching: the joint owner is passed as s32; a pointer parameter changes register allocation */

/*
 * Spawns the effects for one of obj's joints (side 0: joint 0x11, side 1: joint 0x1A): a sound,
 * two particle bursts and, when the ground below is found, a ground decal.
 */
void effect_spawnJointStepEffects(Actor *obj, u8 side, u8 owner) {
    Vec3f pos;
    s32 joint;
    s32 yaw;
    CollisionHit ground;
    Vec3f probe;
    SpriteDef desc;
    QuadSprite *decal;
    f32 size;

    /* the current camera's unk380 angle, degrees -> 256-step angle */
    yaw = camera_global_Cameras[gCurrentView].TrueCameraAngle * 0.7111111283f;
    if (obj == NULL) {
        return;
    }
    if (obj->type == ACTOR_TYPE_NONE || obj->type == ACTOR_TYPE_FADING_OUT) {
        return;
    }
    if (obj->ob_matrix_ptr == NULL) {
        return;
    }
    switch (side) {
    case 0:
        joint = 0x11;
        break;
    case 1:
        joint = 0x1A;
        break;
    }
    // matching: an integer cast keeps ob_matrix_ptr out of a0 (a pointer argument is loaded straight into a0)
    math_getBoneTranslation((s32)obj->ob_matrix_ptr, joint, &pos);
    pos.y = obj->floorY;
    math_shakeIfPlayerInZone(5, 0x4022);
#if VERSION >= VERSION_US
    effect_spawnQuadEffect(-1, pos.x, pos.y + 6.0f, pos.z, 25, 18, 0, owner, 1);
#else
    effect_spawnQuadEffect(-1, pos.x, pos.y + 6.0f, pos.z, 25, 18, 0, owner, 0);
#endif
    particle_emitOnRandomCircle(pos.x, pos.y, pos.z, math_randomFloat() * 50.0f + 40.0f, yaw + 60, yaw - 60,
                  math_random() % 11U + 30, 5, 0, 0.0f, 0, owner);
    collision_initHitFromObject(&ground, obj);
    probe.x = pos.x;
    probe.y = pos.y + 100.0f;
    probe.z = pos.z;
    if (collision_probeFloorSurfABSet0Cached(&probe, 0, pos.y - 100.0f, &ground) != 0) {
        size = math_randomFloat() * 200.0f + 200.0f;
        desc.texture = 0x2A;
        desc.handlerSet = 0;
        desc.flags = 0x7340;
        desc.lifetime = 300;
        desc.frame = 0;
        desc.frameSpeed = math_random() % 2001U + 2000;
        desc.alpha = 0xFF;
        desc.colorLevel = 0xFF;
        desc.rgba[0] = 0;
        desc.rgba[1] = 0;
        desc.rgba[2] = 0;
        desc.rgba[3] = 0xFF;
        desc.primMode = 0;
        desc.envMode = 0xD;
        desc.viewportMask = 0xFF;
        desc.material = 0;
        desc.renderModes = 0x170002;
        decal = particle_spawnSurfaceQuadSpriteNoModel(&desc, 0, 0, &ground.tri, pos.x, ground.height, pos.z, size, size,
                              math_random() & 0xFF, (math_random() & 1) * 2 + (math_random() & 1), 4, owner, 0);
        if (decal != NULL && effect_pushQueue(gGroundDecalQueue, decal, 1) == 0) {
            effect_destroyObject(&decal->header);
        }
    }
    particle_emitOnRandomCircle(pos.x, pos.y, pos.z, math_randomFloat() * 40.0f + 60.0f, yaw + 60, yaw - 60,
                  math_random() % 7U + 6, 6, 0, 0.0f, 0, owner);
}

/* Spawns one particle at (x, y, z) flying off along `yaw` at a random pitch; it slows down by 0.95 per frame. */
#ifdef NATIVE_PORT /* port: phase 6, callback parameter class (question 49): gParticleKindCallbacks calls this through EmitterCallback, whose arg12 is f32 (unused); on x86-64 the classes pick the registers */
s32 effect_spawnJointSpark(s32 shape, s32 index, f32 x, f32 y, f32 z, f32 originX, f32 originY, f32 originZ, s32 yaw,
                  s32 baseAngle, f32 radius, s32 argB, f32 argC, void *data, u8 owner) {
#else
s32 effect_spawnJointSpark(s32 shape, s32 index, f32 x, f32 y, f32 z, f32 originX, f32 originY, f32 originZ, s32 yaw,
                  s32 baseAngle, f32 radius, s32 argB, s32 argC, void *data, u8 owner) {
#endif
    f32 speed;
    SparkParticle *particle;
    ParticleDesc68 desc;
    s32 pad; // matching: unused stack slot
    f32 damping;
    s16 pitch;
    f32 cosYaw;
    f32 sinYaw;
    f32 cosPitch;
    f32 sinPitch;

    cosYaw = math_cosBinAngleMasked(yaw - 0x40);
    sinYaw = math_cosBinAngleMasked(yaw);
    desc.texture = 0x29;
    desc.renderMode = 0xE03;
    desc.setGeometryMode = 0x200005;
    desc.clearGeometryMode = 0;
    desc.timer = math_random() % 36U + 70;
    desc.frame = 0;
    desc.frameRate = 0;
    desc.r2 = 0xB0;
    desc.g2 = 0xA0;
    desc.b2 = 0x2A;
    desc.r = 0x40;
    desc.g = 0xB;
    desc.b = 0x6A;
    desc.a = 0xFF;
    desc.alpha = math_random() % 52U + 90;
    desc.brightness = 0xFF;
    desc.primColorMode = 3;
    desc.envColorMode = 3;
    desc.size.width = desc.size.height = math_randomFloat() * 165.0f + 800.0f;
    desc.pos.x = x;
    desc.pos.y = y;
    desc.pos.z = z;
    pitch = math_random() % 11U - 12;
    cosPitch = math_cosBinAngleMasked(pitch - 0x40);
    sinPitch = math_cosBinAngleMasked(pitch);
    speed = math_randomFloat() * 11.0f + 15.0f;
    desc.flags = 0xE05;
    desc.vel.x = speed * sinPitch * cosYaw;
    desc.vel.y = -speed * cosPitch;
    desc.vel.z = speed * sinPitch * sinYaw;
    desc.gravity = 0.0f;
    if (math_random() & 1) {
        desc.flags |= 0x40;
    }
    if (math_random() & 1) {
        desc.flags |= 0x80;
    }
    desc.updateFunc = 2;
    desc.deathFunc = -1;
    desc.fadeStart = 22;
    desc.fadeRate = 11;
    desc.scaleStart = 1;
    desc.scaleRate = 1.02f;
    damping = 0.95f;
    /* port: the particle copies a whole ParticleDesc (0x70 bytes), 8 past desc. The N64 copies stale stack bytes
       into minSize, unk6A and maxSize, which the particle code reads only with PARTICLE_MIN_SIZE and
       PARTICLE_MAX_SIZE, and these sparks have neither; give 0 (question 77) */
#ifdef NATIVE_PORT
    {
        ParticleDesc full;

        bcopy(&desc, &full, sizeof(desc));
        bzero((u8 *)&full + sizeof(desc), sizeof(full) - sizeof(desc));
        particle = particle_newOwnedSpriteParticle(&full, 0, sizeof(damping), owner, 1);
    }
#else
    particle = particle_newOwnedSpriteParticle(&desc, 0, sizeof(damping), owner, 1);
#endif
    if (particle != NULL) {
        memcpy(&particle->damping, &damping, sizeof(damping));
    }
    return 1;
}

/* Per-frame update of a effect_spawnJointSpark particle: damps its horizontal velocity once per elapsed frame. */
s32 effect_dampJointSparkXZ(SparkParticle *particle, Vec3f *prevPos) {
    s32 i;
    f32 *damping; // matching: reading particle->damping directly changes the loop code

    damping = &particle->damping;
    for (i = gFrameTicks; i != 0; i--) {
        particle->head.desc.vel.x *= *damping;
        particle->head.desc.vel.z *= *damping;
    }
    return 1;
}

/* Init callback: 50 frames of life, fading out over all of them at 5 alpha per frame. */
void effect_startDecalFade(FadeQuadSprite *sprite) {
    sprite->quad.def.flags |= 1;
    sprite->fadeStart = sprite->quad.def.lifetime = 50;
    sprite->fadeStep = 5;
    particle_setQuadSpriteFuncs(&sprite->quad, 6, sprite->quad.expireFn);
}

/* Update callback: once life drops below fadeStart, caps alpha at life * fadeStep. */
s32 effect_updateFadeQuadSprite(FadeQuadSprite *sprite) {
    s16 alpha;

    if (sprite->quad.def.lifetime < sprite->fadeStart) {
        alpha = sprite->quad.def.lifetime * sprite->fadeStep;
        if (alpha < sprite->quad.def.alpha) {
            sprite->quad.def.alpha = alpha;
        }
    }
    return 1;
}

/* Spawns one piece at (x, y, z) thrown along `yaw` at a random pitch, with random spin and size. */
#ifdef NATIVE_PORT /* port: phase 6, callback parameter class (question 49): gParticleKindCallbacks calls this through EmitterCallback, whose arg12 is f32 (unused); on x86-64 the classes pick the registers */
s32 effect_spawnJointPiece(s32 shape, s32 index, f32 x, f32 y, f32 z, f32 originX, f32 originY, f32 originZ, s32 yaw,
                  s32 baseAngle, f32 radius, s32 arg11, f32 arg12, void *data, u8 owner) {
#else
s32 effect_spawnJointPiece(s32 shape, s32 index, f32 x, f32 y, f32 z, f32 originX, f32 originY, f32 originZ, s32 yaw,
                  s32 baseAngle, f32 radius, s32 arg11, s32 arg12, void *data, u8 owner) {
#endif
    s16 pitch;
    f32 cosYaw;
    f32 sinYaw;
    f32 cosPitch;
    f32 sinPitch;
    f32 speed;
    ParticleSpawn piece;
    f32 scale;

    cosYaw = math_cosBinAngleMasked(yaw - 0x40);
    sinYaw = math_cosBinAngleMasked(yaw);

#if VERSION >= VERSION_US
    piece.flags = 0x9E8;
#else
    piece.flags = 0xBE8;
#endif
    piece.rot.x = 0.0f;
    piece.rot.y = 0.0f;
    piece.rot.z = 0.0f;
    piece.scale.x = 1.0f;
    piece.scale.y = 1.0f;
    piece.scale.z = 1.0f;
    piece.pos.x = x;
    piece.pos.y = y;
    piece.pos.z = z;
    piece.elasticity = 0.2f;

    pitch = math_random() % 13U - 52;
    cosPitch = math_cosBinAngleMasked(pitch - 0x40);
    sinPitch = math_cosBinAngleMasked(pitch);

    speed = math_randomFloat() * 9.0f + 3.0f;
    piece.vel.x = speed * sinPitch * cosYaw;
    piece.vel.y = -speed * cosPitch;
    piece.vel.z = speed * sinPitch * sinYaw;

    piece.rotVel.x = math_randomFloat() * 50.0f + -25.0f;
    piece.rotVel.y = 0.0f;
    piece.rotVel.z = math_randomFloat() * 50.0f + -25.0f;
    piece.lifetime = math_random() % 68U + 38;

    piece.gravity = math_randomFloat() * -0.1f + -0.3f;
    piece.radius = 1.0f;

    scale = math_randomFloat() * 18.80000114f + 5.6f;
    piece.model = 31;
    piece.variant = 0;
    piece.zone = 0;
    piece.sizeXZ = scale;
    piece.alpha = 0xFF;
    piece.updateFn = 1;
    piece.update2Fn = 0;
    piece.floorHitFn = 0;
    piece.floorType3Fn = 0;
    piece.wallHitFn = 0;
    piece.destroyFn = 0;
    piece.squashFn = 0;
    piece.matrixFn = 0;
    piece.lightMode = 0;
    piece.owner = 0;
    piece.ownerId = 0;
    piece.fadeStart = 1;
    piece.fadeRate = 0xFF;
    piece.sizeY = scale;

    particle_newModelParticle(&piece, 3, 0xFF, 0, owner, 0);
    return 1;
}
