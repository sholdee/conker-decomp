#include <ultra64.h>
#include <math.h>
#include "conker/actor.h"
#include "conker/attach.h"
#include "conker/blood.h"
#include "conker/camera.h"
#include "conker/collision.h"
#include "conker/cont.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/light.h"
#include "conker/math.h"
#include "conker/model.h"
#include "conker/particle.h"
#include "conker/script.h"
#include "conker/sound.h"
#include "conker/view.h"
#include "conker/weapon.h"
#include "libc/string.h"
#include "version.h"

/* The point functions of particle_attachPointEmitter's emitters, indexed by ObjEmitter.posFunc (ObjEmitter.posFuncArg is
 * their second argument). Debug's table has no prototype: it passes posFuncArg, an attachment there, as it is. */
#if VERSION >= VERSION_US
static void (*gEmitterPointFuncs[])(Actor *obj, s16 arg1, Vec3f *out) = {
#else
static void (*gEmitterPointFuncs[])() = {
#endif
    weapon_getSide0JointPos, weapon_getSide1JointPos, effect_getBonePointPos, weapon_getLauncherMuzzlePos, weapon_getGunMuzzlePos, weapon_getForwardProjectileStart, weapon_getAttachmentPos,
};
/* The guns' muzzle points and the bones they are on, for particle_getGunAxes (by gun). */
const Vec3f *gGunMuzzlePoints[] = { &gGunMuzzleStart, &gSecondGunMuzzle };
u8 *gGunMuzzleBones[] = { &gGunMuzzleBone, &gSecondGunMuzzleBone };

/* Spawns the impact effects (sound, sparks, debris, decal) of a hit at pos travelling along dir. */
void particle_spawnHitImpact(Vec3f *pos, Vec3f *dir, CollisionTri *surface, u8 kind, u8 owner, s32 list) {
    Vec3f hitPos;
    CollisionTri hitSurface;
    u8 hit;
    s32 surfaceId;
    u8 solid;
    s32 particleType;
    s32 big;

    if (kind >= 6) {
        return;
    }
    switch (kind) {
        case 4:
            particleType = 12;
            break;
        case 2:
            particleType = 87;
            break;
        case 3:
            particleType = 88;
            break;
        case 0:
            particleType = 52;
            break;
        case 1:
            particleType = 77;
            break;
        case 5:
        default:
            particleType = 0;
            break;
    }
    if (surface == NULL) {
        s32 hitVerts;
        f32 hitDist;

        if (collision_castRayWorld(pos->x - dir->x, pos->y - dir->y, pos->z - dir->z, dir->x, dir->y, dir->z,
                          &hitVerts, &hitSurface, &hitPos.x, &hitPos.y, &hitPos.z, &hitDist, &surfaceId, 0, 0.0f)) {
            hit = 1;
        } else {
            hit = 0;
            surfaceId = -1;
        }
    } else {
        surfaceId = -1;
        hitPos = *pos;
        hitSurface = *surface;
        hit = 1;
    }
    solid = math_isObjectHidden(surfaceId);
    if ((math_random() & 1) || !solid) {
        big = 1;
    } else {
        big = 0;
    }
    if (kind == 1) {
        s32 sfx;

        if (big) {
            sfx = (math_random() % 3U) + 0x459;
            if (gScreenLayout == 0) {
                sound_addDynamicSound(sfx, pos->x, pos->y, pos->z, 0x4000, 1200, 800,
                              (SoundRecordCallback)sound_delayedPlayCallback, (void *)40, 0, 0, 0);
                sfx = 0x106;
            }
        } else {
            sfx = 0xB0;
        }
        sound_startVoiceAt(0, sfx, 0x6590, (math_random() % 500U) - 250, 0, 0, pos->x, pos->y, pos->z, 500, 800);
    }
    if (math_randomFloat() < gLayoutDetailScale) {
        TrailBurst sparks;

        sparks.countBase = 5 >> gLayoutDetailShift;
        sparks.countRange = 4 >> gLayoutDetailShift;
        sparks.pos = *pos;
        sparks.sizeBase = 8.25f;
        sparks.sizeRange = 5.859999657f;
        sparks.gravityBase = 0.0f;
        sparks.gravityRange = 0.0f;
        sparks.speedBase = 7.0f;
        sparks.speedRange = 16.0f;
        sparks.angles.yawBase = 0;
        sparks.angles.yawRange = 255;
        sparks.angles.pitchBase = -61;
        sparks.angles.pitchRange = 80;
        sparks.capacityBase = 3;
        sparks.capacityRange = 1;
        sparks.lifeBase = 12;
        sparks.lifeRange = 10;
        sparks.headerFlags = 1;
        sparks.flags = 4;
        sparks.primMode = 2;
        sparks.envMode = 3;
        sparks.colorBase.red = 255;
        sparks.colorBase.green = 255;
        sparks.colorBase.blue = 255;
        sparks.colorBase.alpha = 255;
        sparks.colorRange.red = 0;
        sparks.colorRange.green = 0;
        sparks.colorRange.blue = 0;
        sparks.colorRange.alpha = 0;
        sparks.color2Base.red = 255;
        sparks.color2Base.green = 255;
        sparks.color2Base.blue = 255;
        sparks.color2Base.alpha = 255;
        sparks.color2Range.red = 0;
        sparks.color2Range.green = 0;
        sparks.color2Range.blue = 0;
        sparks.color2Range.alpha = 0;
        sparks.colorLevelBase = 255;
        sparks.colorLevelRange = 0;
        sparks.renderMode = 1;
        sparks.combiner = 36;
        sparks.setGeometryMode = 0x200005;
        sparks.clearGeometryMode = 0x60600;
        sparks.fadeStart = 10;
        sparks.fadeRate = 25;
        sparks.shrinkStart = 1;
        sparks.shrinkPaused = 0;
        sparks.shrinkFactor = 1.0f;
        sparks.moveFn = -1;
        sparks.shapeFn = 0;
        sparks.unk72 = -1;
        sparks.unk73 = -1;
        particle_spawnTrailBurst(&sparks, owner, list);
    }
    if (particleType != 0 && gScreenLayout < 2) {
        ParticleSpawn p;

        p.pos = *pos;
        math_getHeadingElevation(dir, &p.rot.y, &p.rot.x);
        p.radius = 1.0f;
        p.elasticity = 1.0f;
        p.sizeY = 0.6499999762f;
        p.sizeXZ = 0.6499999762f;
        p.rot.z = 0.0f;
        p.scale.x = 1.0f;
        p.scale.y = 1.0f;
        p.scale.z = 1.0f;
        p.model = particleType;
        p.variant = 0;
        p.zone = 0;
        p.alpha = 255;
        p.update2Fn = 0;
        p.floorHitFn = 0;
        p.floorType3Fn = 0;
        p.wallHitFn = 0;
        p.destroyFn = 0;
        p.squashFn = 0;
        p.matrixFn = 2;
        p.lightMode = 0;
        p.owner = NULL;
        p.ownerId = 0;
        p.fadeStart = 12;
        p.fadeRate = 21;
        if (big) {
            Vec3f unitDir;
            f32 length;
            f32 invLength;
            f32 speed;

            if (math_vec3Normalize(dir, &unitDir, &length, &invLength)) {
                speed = math_randomFloat() * 12.0f + 3.0f;
                p.lifetime = (math_random() % 11U) + 30;
                p.vel.x = -unitDir.x * speed;
                p.vel.y = -unitDir.y * speed;
                p.vel.z = -unitDir.z * speed;
                p.rotVel.x = (math_randomFloat() * 203280.0f + -101640.0f) * 9.999999747e-05f;
                p.rotVel.y = (math_randomFloat() * 203280.0f + -101640.0f) * 9.999999747e-05f;
                p.rotVel.z = (math_randomFloat() * 203280.0f + -101640.0f) * 9.999999747e-05f;
                p.gravity = (math_randomFloat() * 449.0f + -744.0f) * 0.001000000047f;
#if VERSION >= VERSION_US
                p.flags = 0x39E8;
#else
                p.flags = 0x3BE8;
#endif
                p.updateFn = 8;
                particle_newModelParticle(&p, 3, 255, 0, owner, list);
            }
        } else {
            BobMotion wobble;
            WobbleParticle *obj;

            wobble.timer = (math_random() & 0xF) + 20;
            wobble.phase = 0.0f;
            wobble.phaseSpeed = (math_randomFloat() * 10000.0f + 10000.0f) * 9.999999747e-05f;
            wobble.amplitude = (math_randomFloat() * 21000.0f + 4000.0f) * 9.999999747e-05f;
            p.lifetime = 300;
            // matching: integer 0 (not 0.0f) makes IDO store with sw zero instead of an FPU move
            p.vel.x = 0;
            p.vel.y = 0;
            p.vel.z = 0;
            p.rotVel = p.rot;
#if VERSION >= VERSION_US
            p.flags = 0x3980;
#else
            p.flags = 0x3B80;
#endif
            p.updateFn = 12;
            p.gravity = 0;
            obj = particle_newModelParticle(&p, 3, 255, sizeof(BobMotion), owner, list);
            if (obj != NULL) {
                memcpy(&obj->wobble, &wobble, sizeof(BobMotion));
            }
        }
    }
    if (hit && solid) {
        effect_spawnSurfaceSprite(math_randomFloat() * 20.0f + 15.0f, 255, &hitSurface, &hitPos, 300, 1, 1, 0, owner, list);
    }
}

/* Particle update: bob rot.y around restRot.y while the wobble timer runs, then settle on restRot. */
s32 particle_settleWobble(WobbleParticle *particle) {
    BobMotion *wobble = &particle->wobble;

    if (wobble->timer > 0) {
        wobble->phase += wobble->phaseSpeed * gFrameDelta;
        wobble->phase = math_wrapRadians(wobble->phase);
        particle->rot.y = particle->restRot.y + sinf(wobble->phase) * wobble->amplitude;
        wobble->timer -= gFrameTicks;
    } else {
        particle->rot = particle->restRot;
    }
    return 1;
}

/* Writes the world position of a point attached to bone `bone` of obj to out; objects without bone
   matrices use their origin raised by yOffset. */
void particle_getBonePoint(Actor *obj, Vec3f *out, const Vec3f *localPos, u8 bone, f32 yOffset) {
    if (obj->ob_matrix_ptr != NULL) {
        math_transformOffset(localPos, out, &obj->ob_matrix_ptr[bone]);
    } else {
        out->x = obj->xpos;
        out->y = obj->ypos + yOffset;
        out->z = obj->zpos;
    }
}

/* Calls actor_runAttackAt at the midpoint of a and b, with obj's movement angle relative to its mv. */
#if VERSION >= VERSION_US
void particle_runAttackAtMidpoint(Actor *obj, Vec3f *a, Vec3f *b, s32 attackId) {
    f32 x = (a->x + b->x) * 0.5f;
    f32 y = (a->y + b->y) * 0.5f;
    f32 z = (a->z + b->z) * 0.5f;
#else
/* Debug takes the point itself. */
void particle_runAttackAtMidpoint(Actor *obj, Vec3f *pos, s32 attackId) {
#endif

    {
        u16 angle;

        if (obj->mv != NULL) {
            angle = obj->angle - obj->mv->pssd_waist_tilt;
        } else {
            angle = obj->angle;
        }
#if VERSION >= VERSION_US
        actor_runAttackAt(x, y, z, attackId, obj - movement_obj, angle, 0, 0);
#else
        actor_runAttackAt(pos->x, pos->y, pos->z, attackId, obj - movement_obj, angle, 0, 0);
#endif
    }
}

void particle_spawnShortLightFlash(Vec3f *pos, u8 owner, s32 list) {
    LightEffectHeader header;
    Vec3i position;

    header.flags = 3;
    header.update = -1;
    header.lifetime = (math_random() % 3U) + 4;
    header.lightType = 0;

    position.x = pos->x;
    position.y = pos->y;
    position.z = pos->z;

    light_createWithEffect(&header, &position, (math_random() % 13U) + 20, 255, 232, 171, 255, 0, 0, owner, list);
}

void particle_spawnLightFlash(const Vec3f *pos, u8 owner, s32 list) {
    LightEffectHeader header;
    Vec3i position;

    header.flags = 3;
    header.update = -1;
    header.lifetime = (math_random() % 11U) + 20;
    header.lightType = 0;

    position.x = pos->x;
    position.y = pos->y;
    position.z = pos->z;

    light_createWithEffect(&header, &position, (math_random() % 24U) + 34, 255, 161, 162, 255, 0, 0, owner, list);
}

/* Calls actor_runAttackAt twice (with firstAttackId and secondAttackId) at pos; the second point is 90 units back along dir,
   or pos raised by half of target's height when there is no dir. */
#if VERSION >= VERSION_US
void particle_runAttackPairAt(Vec3f *pos, Vec3f *dir, Actor *obj, Actor *target, CollisionTri *surface, s32 firstAttackId, s32 secondAttackId,
                   s32 losSkipSlot) {
#else
void particle_runAttackPairAt(Vec3f *pos, Vec3f *dir, Actor *obj, Actor *target, CollisionTri *surface, s32 firstAttackId,
                   s32 secondAttackId) {
#endif
    u16 angle;
    Vec3f point;
    s16 height;

    if (dir != NULL) {
        angle = math_atan2(dir->x, dir->z) * 10430.37793f;
        angle = (angle - 0x4000) | 1;
        point.x = pos->x + (dir->x * -90.0f);
        point.y = pos->y + (dir->y * -90.0f);
        point.z = pos->z + (dir->z * -90.0f);
    } else {
        point = *pos;
        if (target != NULL) {
            actor_computeSize(target, &height, NULL, NULL);
            point.y += height >> 1;
        }
        angle = 0;
    }
#if VERSION >= VERSION_US
    actor_runAttackAt(pos->x, pos->y, pos->z, firstAttackId, obj - movement_obj, angle, losSkipSlot, (s32)&point);
    actor_runAttackAt(pos->x, pos->y, pos->z, secondAttackId, obj - movement_obj, angle, losSkipSlot, (s32)&point);
#else
    actor_runAttackAt(pos->x, pos->y, pos->z, firstAttackId, obj - movement_obj, angle, 0, (s32)&point);
    actor_runAttackAt(pos->x, pos->y, pos->z, secondAttackId, obj - movement_obj, angle, 0, (s32)&point);
#endif
}

#if VERSION >= VERSION_US
void particle_runAttackAlongDir(Vec3f *pos, Vec3f *dir, Actor *obj, CollisionTri *surface, s32 attackId) {
#else
void particle_runAttackAlongDir(Vec3f *pos, Vec3f *dir, Actor *obj, CollisionTri *surface) {
#endif
    f32 yaw;
    u16 angle;

    if (dir != NULL) {
        yaw = math_atan2(dir->x, dir->z);
        angle = ((u16)(yaw * 10430.37793f) - 0x4000) | 1;
    } else {
        angle = 0;
    }
#if VERSION >= VERSION_US
    actor_runAttackAt(pos->x, pos->y, pos->z, attackId, obj - movement_obj, angle, 0, 0);
#else
    actor_runAttackAt(pos->x, pos->y, pos->z, HIT_24, obj - movement_obj, angle, 0, 0);
#endif
}

/* Unused outputs of model_decomposeBoneMatrix's matrix decomposition. */
struct BoneMatrixTemps {
    f32 scaleX;
    f32 scaleY;
    f32 scaleZ;
    f32 x;
    f32 y;
    f32 z;
    s32 pad18; // matching: keeps the stack layout of the original temporaries
};

/* Spawns one particle at pos flying along dir, oriented by matrix mtx and attached to owner. */
void particle_spawnBoneDirParticle(Vec3f *pos, Vec3f *dir, void *mtx, Actor *owner, f32 scale, u8 fxOwner, s32 fxList) {
    ParticleSpawn p;
    struct BoneMatrixTemps unused;

    model_decomposeBoneMatrix(mtx, &unused.x, &unused.y, &unused.z, &p.rot.x, &p.rot.y, &p.rot.z,
                  &unused.scaleX, &unused.scaleY, &unused.scaleZ);
    p.rot.x += 180.0f;
    {
        f32 speed = math_randomFloat();

        p.radius = 1.0f;
        p.elasticity = 1.0f;
        p.sizeY = 0.04200000316f * scale;
        p.sizeXZ = p.sizeY;
        p.scale.x = 1.0f;
        p.scale.y = 1.0f;
        p.scale.z = 1.0f;
        p.pos = *pos;

        speed = (speed * 105.0f + 199.0f) * 0.001000000047f;
        p.vel.x = dir->x * speed;
        p.vel.y = dir->y * speed;
        p.vel.z = dir->z * speed;

        p.rotVel.x = (math_randomFloat() * 6378.0f + -3189.0f) * 0.001000000047f;
        p.rotVel.y = 0.0f;
        p.rotVel.z = (math_randomFloat() * 6378.0f + -3189.0f) * 0.001000000047f;
        p.gravity = (math_randomFloat() * 320.0f + -707.0f) * 0.001000000047f;
#if VERSION >= VERSION_US
        p.flags = 0x29E8;
#else
        p.flags = 0x2BE8;
#endif
        p.lifetime = (math_random() & 7) + 28;
        p.model = 37;
        p.variant = 0;
        p.zone = 0;
        p.alpha = 255;
        p.updateFn = 8;
        p.update2Fn = 0;
        p.floorHitFn = 0;
        p.floorType3Fn = 0;
        p.wallHitFn = 0;
        p.destroyFn = 0;
        p.squashFn = 0;
        p.matrixFn = 2;
        p.lightMode = 1;
        p.owner = owner;
        p.ownerId = owner->unique_id;
        p.fadeStart = 6;
        p.fadeRate = 42;
        particle_newModelParticle(&p, 3, 255, 0, fxOwner, fxList);
    }
}

/* Sends message 0x3C (handled by particle_onPointEmitterMsg) for obj's attached effects. */
void particle_detachObjEmitters(Actor *obj) {
    ActorRef handle;

    handle.actor = obj;
    handle.uniqueId = obj->unique_id;
    effect_sendEventToTimedEffects((s32)&handle, MSG_3C);
}

/* Creates an effect that follows the point gEmitterPointFuncs[posFunc] computes on obj. */
void particle_attachPointEmitter(obj, posFunc, lifetime, owner, list)
    Actor *obj;
    u8 posFunc;
    s16 lifetime;
    u8 owner;
    s32 list;
{
    ObjEmitter emitter;
    TimedEffect *effect;

    emitter.obj = obj;
    emitter.uniqueId = obj->unique_id;
    emitter.posFunc = posFunc;
    emitter.spawnTimer = 0.0f;
#if VERSION >= VERSION_US
    emitter.posFuncArg = -1;
#else
    emitter.posFuncArg = NULL;
#endif
    emitter.flags = 0;

    if (emitter.posFunc == 6) {
#if VERSION >= VERSION_US
        emitter.posFuncArg = 0x82;
#else
        emitter.posFuncArg = attach_find(obj, 0x82, 0);
#endif
    }

    if (obj->ob_matrix_ptr != NULL) {
#if VERSION >= VERSION_US
        if ((obj->cullMask & 0xF) != 0xF) {
            gEmitterPointFuncs[posFunc](obj, emitter.posFuncArg, &emitter.pos);
            emitter.flags |= 1;
        }
#else
        gEmitterPointFuncs[posFunc](obj, emitter.posFuncArg, &emitter.pos);
        emitter.flags |= 1;
#endif
    }

    effect = effect_newTimedEffect(lifetime, -1, 0x41, -1, 1, 0x35, sizeof(ObjEmitter), owner, list);
    if (effect != NULL) {
        memcpy(effect + 1, &emitter, sizeof(ObjEmitter));
    }
}

/* Effect update: tracks the emitter's point on its object and spawns smoke puffs along the path it moved. */
void particle_updatePointSmoke(ObjEmitterEffect *effect) {
    ObjEmitter *emitter;
    u8 wasValid;
    Vec3f prev;
    Actor *obj;
    Vec3f diff;

    obj = effect->emitter.obj;
    prev = effect->emitter.pos;
    emitter = &effect->emitter;
    wasValid = effect->emitter.flags & 1;
    if (obj->type == ACTOR_TYPE_NONE || obj->unique_id != emitter->uniqueId) {
        effect->base.header.state = -1;
        return;
    }
#if VERSION >= VERSION_US
    if (obj->ob_matrix_ptr != NULL && (obj->cullMask & 0xF) != 0xF) {
#else
    if (obj->ob_matrix_ptr != NULL) {
#endif
        gEmitterPointFuncs[emitter->posFunc](obj, emitter->posFuncArg, &emitter->pos);
        emitter->flags |= 1;
    }
    if (wasValid) {
        diff.x = emitter->pos.x - prev.x;
        diff.y = emitter->pos.y - prev.y;
        diff.z = emitter->pos.z - prev.z;
        if (math_vec3Length(&diff) > 5.0f) {
            return;
        }
        emitter->spawnTimer += (0.200000003f + math_randomFloat() * 0.2090000063f) * gFrameDelta;
        if (emitter->spawnTimer > 1.0f) {
            ParticleDesc spawn;
            WobbleData extra;
            SpriteParticle *ret;

            extra.drag = 0.9156860113f;
            spawn.texture = 108;
            spawn.renderMode = 0x5103;
            spawn.setGeometryMode = 0x200005;
            spawn.fadeStart = 70;
            spawn.fadeRate = 3;
            spawn.flags = 0x90DE07;
            spawn.primColorMode = 8;
            spawn.envColorMode = 6;
            spawn.updateFunc = 32;
            spawn.deathFunc = -1;
            spawn.clearGeometryMode = 0;
            spawn.frame = 0;
            spawn.frameRate = 0;
            spawn.drawFunc = -1;
            spawn.handlerSet = 0;
            spawn.scaleStart = 70;
            spawn.r = 221;
            spawn.g = 211;
            spawn.b = 205;
            spawn.a = 255;
            spawn.r2 = 87;
            spawn.g2 = 85;
            spawn.b2 = 90;
            spawn.brightness = 255;
            spawn.offset.x = 0.0f;
            spawn.offset.y = 0.0f;
            spawn.offset.z = 0.0f;
            spawn.scaleRate = 1.025550008f;
            do {
                {
                    f32 t = math_randomFloat();

                    spawn.pos.x = diff.x * t + prev.x;
                    spawn.pos.y = diff.y * t + prev.y;
                    spawn.pos.z = diff.z * t + prev.z;
                }
                spawn.vel.x = diff.x * gFrameDeltaInv * 0.2980000079f;
                spawn.vel.y = diff.y * gFrameDeltaInv * 0.2980000079f;
                spawn.vel.z = diff.z * gFrameDeltaInv * 0.2980000079f;
                extra.phase[0] = math_random() & 0xFF;
                extra.phase[1] = math_random() & 0xFF;
                extra.phaseStep[0] = math_random() % 5U + 4;
                extra.phaseStep[1] = math_random() % 5U + 4;
                extra.amplitude[0] = math_randomFloat() * 6.0f;
                extra.amplitude[1] = math_randomFloat() * 6.0f;
                spawn.gravity = math_randomFloat() * 0.1800000072f + 0.1300000101f;
                spawn.flags &= ~0xC0;
                spawn.flags |= ((math_random() & 1) ? 0x40 : 0) | ((math_random() & 1) ? 0x80 : 0);
                spawn.alpha = math_random() % 61U + 60;
                spawn.timer = math_random() % 11U + 70;
                spawn.size.width = spawn.size.height = math_randomFloat() * 40.0f + 40.0f;
                ret = particle_newSpriteParticleWithFloor(&spawn, 1, 0, sizeof(extra), effect->base.header.owner, effect->base.header.kind);
                if (ret != NULL) {
                    memcpy(&ret->data.wobble, &extra, sizeof(extra));
                }
                emitter->spawnTimer -= 1.0f;
            } while (emitter->spawnTimer > 1.0f);
        }
    }
}

/* Effect message handler: 0x3C (see particle_detachObjEmitters) destroys the effect when it belongs to the given
   object; 4 marks its tracked point as invalid. */
void particle_onPointEmitterMsg(ObjEmitterEffect *effect, ActorRef *handle, u8 msg) {
    ObjEmitter *emitter;

    emitter = &effect->emitter;
    if (msg == MSG_3C) {
        if ((handle->actor == emitter->obj) || (handle->uniqueId == emitter->uniqueId)) {
            effect_destroyObject(&effect->base.header);
        }
    } else if (msg == MSG_04) {
        if ((handle->actor == emitter->obj) || (handle->uniqueId == emitter->uniqueId)) {
            emitter->flags &= ~1;
        }
    block_151D4C38: // matching: an empty labelled statement keeps the flag store out of the branch delay slot
        ;
    } else {
        effect_handleTimedEffectOwnerEvent((s32)handle, msg, &emitter->obj, &emitter->uniqueId, effect);
    }
}

/* Puff update callback. */
s32 particle_updatePointPuff(SpriteParticle *puff, Vec3f *prevPos) {
    WobbleData *extra;

    extra = &puff->data.wobble;
    particle_wobbleSpriteOffset(&puff->head, extra->amplitude, extra->phase, extra->phaseStep);
    particle_applyDrag(&puff->head.desc.vel, extra->drag);
    return 1;
}

/* Attaches two emitters (point functions 0 and 1) to obj. */
void particle_attachTwinEmitters(Actor *obj) {
    particle_attachPointEmitter(obj, 0, 80, 255, 1);
    particle_attachPointEmitter(obj, 1, 80, 255, 1);
}



/* Applies a hit from attacker to victim travelling along dir. */
s32 particle_applyShotHit(Actor *victim, Actor *attacker, Vec3f *from, Vec3f *to, RayHit *hit, s32 flags, Vec3f *dir, u8 owner,
                  s32 list) {
    s32 alreadyDead;
    s32 health;
    s32 hp;
    u16 angle;

    if ((victim->character_type == MODEL_VAULT_DOOR) || (victim->character_type == MODEL_RED_LADY_COG) || (victim->character_type == MODEL_ROCKMAN) || (victim->character_type == MODEL_TURRET_SEARCHLIGHT) ||
        (victim->character_type == MODEL_MR_BIG_COG) || (victim->character_type == 0x1B) || (victim->character_type == MODEL_GIANT_FEMALE_BOX) || (victim->character_type == MODEL_TANK) ||
        (victim->character_type == MODEL_CLANG_GOBLIN) || (victim->character_type == 0x2A) || (victim->character_type == MODEL_THE_BOILER) || (victim->character_type == MODEL_RON_THE_PAINTPOT) ||
        (victim->character_type == MODEL_ROLLED_UP_ROCKMAN) || (victim->character_type == MODEL_ROCKMAN_BOW_TIE) || (victim->character_type == MODEL_ANVIL) || (victim->character_type == MODEL_FLAMETHROWER_IMP) ||
        (victim->character_type == MODEL_HAYBOT_COMBAT_ARMOR) || (victim->character_type == MODEL_BLUE_LADY_COG) || (victim->character_type == MODEL_ROBO_SPIDER) || (victim->character_type == MODEL_HIGGINS_BOAT) ||
        (victim->character_type == MODEL_SUBMARINE) || (victim->character_type == MODEL_GREEN_LADY_COG) || (victim->character_type == MODEL_AERIAL_BOMB) || (victim->character_type == MODEL_TURRET_BARRELS) ||
        (victim->character_type == MODEL_TEDIFUNKIN_U47_ICBM) || (victim->character_type == MODEL_CARL_AND_QUENTIN) || (victim->character_type == MODEL_MILITARY_PLANE_TAIL_SECTION) || (victim->character_type == MODEL_HANGING_METAL_BOX) ||
        (victim->character_type == MODEL_SMALL_METAL_BOX) || (victim->character_type == MODEL_AMMO_BOX) || (victim->character_type == MODEL_MILITARY_PLANE) || (victim->character_type == MODEL_GREGG_THE_GRIM_REAPER_SCYTHE) ||
        (victim->character_type == MODEL_CANNON_BARREL) || (victim->character_type == MODEL_TANK_LARGE) || (victim->character_type == MODEL_REAGAN) || (victim->character_type == MODEL_BOMB) ||
        (victim->character_type == MODEL_KEY) || (victim->character_type == MODEL_THE_GROTESQUE) || (victim->character_type == MODEL_BRONTOSAURUS) || (victim->character_type == MODEL_ROCKWOMAN) ||
        (victim->character_type == MODEL_MECHANICAL_FISH_BOMB) || (victim->character_type == MODEL_BONE_WORM) || (victim->character_type == MODEL_RAPTOR_EGG) || (victim->character_type == MODEL_BRASS_BALL) ||
        (victim->character_type == MODEL_GREGG_THE_GRIM_REAPER_HOODED) || (victim->character_type == MODEL_GREGG_THE_GRIM_REAPER_WITHOUT_ROBE) || (victim->character_type == MODEL_PRIVATE_RODENT)) {
        weapon_queueShotSound(attacker, from, dir, 9, (hit != NULL) ? hit->dist : 0.0f);
    }

    health = victim->energy;
    if (health == 0) {
        alreadyDead = 1;
    } else {
        alreadyDead = 0;
    }

    flags |= 0x60000;
    hp = victim->energy;
    if ((hit != NULL) && (hit->hitType == 3) && (hit->part == 10)) {
        if (health >= 3) {
            victim->energy = hp - 1;
        } else {
            victim->energy = 0;
            actor_applyHeadShot(victim);
            blood_spawnFatalHit(victim, 0xFF, 1);
            flags = 0x100000 | HIT_20;
        }
    }

    blood_spawnActorImpact(victim, from, to, dir, owner, list);

    if (!alreadyDead) {
        angle = math_atan2(dir->x, dir->z) * 10430.37793f;
        actor_hitScripted(victim, flags | 0x80000, (angle - 0x4000) | 1,
                      (attacker != NULL) ? (attacker - movement_obj) : -1);
    }
    // no return statement here: the original falls off the end (game/Weapon/Projectile/projectile.c returns what is left in v0)
}

/* Counts down mv->gun_before_reload and counts up mv->shotsfired. */
void particle_countShot(Actor *obj) {
    if (obj->mv->gun_before_reload > 0) {
        obj->mv->gun_before_reload--;
    }
    obj->mv->shotsfired++;
}

#if VERSION == VERSION_DEBUG
/* Debug only: the aim eye of obj's controller, the origin of particle_intersectAimPlane's ray. */
Vec3f *func_debug_151D7C30(Actor *obj) {
    return &obj->mv->aimEye;
}
#endif

/* If obj's mv is in state 2 (or bot is set): intersects the line through mv->aimEye along
   unk31C->unk130 with the plane through endpoint (or position without it) whose normal math_vec3Cross derives
   from direction, axis0 and axis1. The point and the line direction go to pointBuf/dirBuf and *outPoint/*outDir point at
   them; otherwise both are NULL. */
void particle_intersectAimPlane(Actor *obj, Vec3f *position, Vec3f *direction, Vec3f *axis0, Vec3f *axis1, Vec3f *pointBuf, Vec3f *dirBuf, Vec3f **outPoint, Vec3f **outDir, Vec3f *endpoint) {
    Vec3f *origin;
    Vec3f temp;
    Vec3f normal;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 t;

#if VERSION < VERSION_US
    if (obj->mv != NULL && obj->mv->bot != 0) {
        *pointBuf = (endpoint != NULL) ? *endpoint : *position;
        dirBuf->x = obj->mv->aimDir.x;
        dirBuf->y = obj->mv->aimDir.y;
        dirBuf->z = obj->mv->aimDir.z;
        *outPoint = pointBuf;
        *outDir = dirBuf;
        return;
    }
#endif
    if (obj->ob_matrix_ptr != NULL) {
#if VERSION >= VERSION_US
        if (obj->mv != NULL && (obj->mv->AimState == 2 || obj->mv->bot != 0)) {
            origin = &obj->mv->aimEye;
#else
        if (obj->mv != NULL && obj->mv->AimState == 2 && obj->CameraPtr != NULL) {
            origin = func_debug_151D7C30(obj);
#endif
            math_vec3Cross(direction, axis0, &temp);
            math_vec3Cross(&temp, axis1, &normal);
#if VERSION >= VERSION_US
            if (endpoint != NULL) {
                dx = endpoint->x - origin->x;
                dy = endpoint->y - origin->y;
                dz = endpoint->z - origin->z;
            } else {
                dx = position->x - origin->x;
                dy = position->y - origin->y;
                dz = position->z - origin->z;
            }
#else
            dx = position->x - origin->x;
            dy = position->y - origin->y;
            dz = position->z - origin->z;
#endif
            t = normal.x * dx + normal.y * dy + normal.z * dz;
            t /= normal.x * obj->mv->aimDir.x + normal.y * obj->mv->aimDir.y +
                 normal.z * obj->mv->aimDir.z;
            pointBuf->x = origin->x + t * obj->mv->aimDir.x;
            pointBuf->y = origin->y + t * obj->mv->aimDir.y;
            pointBuf->z = origin->z + t * obj->mv->aimDir.z;
            dirBuf->x = obj->mv->aimDir.x;
            dirBuf->y = obj->mv->aimDir.y;
            dirBuf->z = obj->mv->aimDir.z;
            *outPoint = pointBuf;
            *outDir = dirBuf;
        end: // matching: the unused label keeps the *outDir store out of the delay slot of the branch to the epilogue
            return;
        }
    }
    *outPoint = NULL;
    *outDir = NULL;
}

/* Calls camera_startWobblePreset once for each i in 0..gScreenLayout with the same parameters. */
void particle_startPlayerCameraWobbles(Vec3f *pos, f32 radius, f32 fadeRange, f32 invFadeRange, u8 presetIndex, u8 owner, s32 list) {
    s32 i;
    CamWobbleFalloff params;

    params.origin = *pos;
    params.radius = radius;
    params.fadeRange = fadeRange;
    params.invFadeRange = invFadeRange;

    for (i = 0; i < gScreenLayout + 1; i++) {
        // matching: &params goes through an int (a plain pointer changes the register allocation)
        camera_startWobblePreset(presetIndex, i, (void *)(s32)&params, owner, list);
    }
}

/* Creates one cont_spawnRumble falloff rumble (update kind 0) for each player i in 0..gScreenLayout, with a duration random in
 * [base, base + range]. */
void particle_startPlayerRumbles(Vec3f *pos, f32 radius, f32 fadeRange, f32 invFadeRange, s32 base, s32 range, s32 owner, s32 list) {
    struct {
        RumbleFalloff falloff;
        u8 pad1C[4];
    } params; // matching: the original stack slot is 0x20 bytes; only the falloff (0x1C) is copied
    RumbleParams header;
    RumbleObj *effect;
    s32 i;

    params.falloff.pos = *pos;
    params.falloff.innerRadius = radius;
    params.falloff.falloffRange = fadeRange;
    params.falloff.falloffScale = invFadeRange;
    header.flags = 1;
    header.duration = (math_random() % ((s16)range + 1)) + (s16)base;
    header.strength = 0;
    header.updateKind = 0;

    for (i = 0; i < gScreenLayout + 1; i++) {
        header.playerMask = 1 << i;
        params.falloff.view = i;
        effect = cont_spawnRumble(&header, 0x1C, 255, 0);
        if (effect != NULL) {
            memcpy(effect + 1, &params.falloff, sizeof(params.falloff)); /* the falloff follows the object */
        }
    }
}

void particle_spawnBlastSpray(const Vec3f *pos, u8 owner, s32 list) {
    JetSpraySpec spawn;

    spawn.angles.yawBase = 0;
    spawn.angles.yawRange = 255;
    spawn.angles.pitchBase = -64;
    spawn.angles.pitchRange = 74;
    spawn.spray.countBase = 9;
    spawn.spray.countRange = 3;
    spawn.spray.pos = *pos;
    spawn.spray.speedBase = 323.0f;
    spawn.spray.speedRange = 214.0f;
    spawn.spray.sizeBase = 203.0f;
    spawn.spray.sizeRange = 263.0f;
    spawn.spray.sizeSlopeBase = 677.0f;
    spawn.spray.sizeSlopeRange = 895.0f;
    spawn.spray.particleCountBase = 7;
    spawn.spray.particleCountRange = 3;
    spawn.spray.spread = 45.0f;
    spawn.spray.drag = 0.6020000577f;
    spawn.spray.gravityBase = -1.732000113f;
    spawn.spray.gravityRange = 1.512000084f;
    spawn.spray.delayBase = 15;
    spawn.spray.delayRange = 15;
    spawn.spray.alphaBase = 100;
    spawn.spray.alphaRange = 100;
    spawn.spray.fadeStart = 12;
    spawn.spray.fadeOutStart = 20;
    spawn.spray.eventFunc = 0;
    particle_spawnJetSprayBursts(&spawn, owner, list);
}

/* Combined effect at pos: particle_spawnBlastSpray, particle_spawnLightFlash and particle_spawnGrowFade. */
void particle_spawnBlast(Vec3f *pos, u8 owner, s32 list) {
    u32 randU;
    f32 randF;

    particle_spawnBlastSpray(pos, owner, list);
    particle_spawnLightFlash(pos, owner, list);
    randF = math_randomFloat();
    randU = math_random();
    particle_spawnGrowFade(pos, randF * 4.0f + 12.0f, 1.640999913f,
                  (randU % 56U) + 200, 0.0f, owner, list);
}

/* Spawns a particle_spawnBoneDirParticle particle on bone `bone` of obj, from local point from towards local point to. */
void particle_spawnBoneSegmentParticle(Actor *obj, const Vec3f *from, const Vec3f *to, u8 bone, f32 scale, u8 owner, s32 list) {
    Vec3f start;
    Vec3f dir;
    MtxF *mtx;
    const Vec3f *srcs[2];
    Vec3f *dsts[2];

#if VERSION >= VERSION_US
    if (obj->ob_matrix_ptr != NULL && (obj->cullMask & 0xF) != 0xF) {
#else
    if (obj->ob_matrix_ptr != NULL) {
#endif
        mtx = obj->ob_matrix_ptr + bone;
        srcs[0] = from;
        srcs[1] = to;
        dsts[0] = &start;
        dsts[1] = &dir;
        math_transformOffsets(srcs, dsts, mtx, 2);
        dir.x -= start.x;
        dir.y -= start.y;
        dir.z -= start.z;
        { // matching: a block holding a declaration changes how as1 schedules the call setup
void particle_spawnBoneDirParticle(Vec3f *pos, Vec3f *dir, void *mtx, Actor *owner, f32 scale, u8 fxOwner, s32 fxList);
            particle_spawnBoneDirParticle(&start, &dir, mtx, obj, scale, owner, list);
        }
    }
}

/* Computes obj's emission point and direction for slot `slot`, stores a far target point along it in
   unk31C->unkB8..unkC0, and calls collision_castRay from the point towards that target. */
void particle_castGunRay(Actor *obj, u8 slot) {
    Vec3f pos;
    Vec3f forward;
    Vec3f axis1;
    Vec3f axis2;
    Vec3f pointBuf;
    Vec3f dirBuf;
    Vec3f *origin;
    Vec3f *dir;

    particle_getGunAxes(obj, &pos, &forward, &axis1, &axis2, gGunMuzzlePoints[slot], *gGunMuzzleBones[slot]);
    particle_intersectAimPlane(obj, &pos, &forward, &axis1, &axis2, &pointBuf, &dirBuf, &origin, &dir, NULL);
    obj->mv->rayHit.hitType = 1;
    if (origin == NULL) {
        origin = &pos;
    }
    if (dir == NULL) {
        dir = &forward;
    }
    obj->mv->rayHit.pos.x = origin->x + dir->x * 9999.0f;
    obj->mv->rayHit.pos.y = origin->y + dir->y * 9999.0f;
    obj->mv->rayHit.pos.z = origin->z + dir->z * 9999.0f;
    if (obj->mv->rayHit.hitType) {
        Vec3f delta;
        f32 len;

        delta.x = obj->mv->rayHit.pos.x - pos.x;
        delta.y = obj->mv->rayHit.pos.y - pos.y;
        delta.z = obj->mv->rayHit.pos.z - pos.z;
        if (math_vec3Normalize(&delta, &delta, &len, NULL) != 0) {
#if VERSION >= VERSION_US
            collision_castRay(obj, pos.x, pos.y, pos.z, delta.x, delta.y, delta.z,
                          &obj->mv->rayHit, len * 1.00999999f, 0, 0, 0, -1, 0, 0);
#else
            collision_castRay(obj, pos.x, pos.y, pos.z, delta.x, delta.y, delta.z,
                          &obj->mv->rayHit, len * 1.00999999f, 0, 0, 0, -1, 0);
#endif
        }
    }
    actor_markRayTargetSniped(obj);
}

/* Computes obj's axes (forward, axis1, axis2) and the world position of localPos on bone `bone`;
   objects without bone matrices use a point 34 units out and 49 up from their origin. */
void particle_getGunAxes(Actor *obj, Vec3f *out, Vec3f *forward, Vec3f *axis1, Vec3f *axis2, const Vec3f *localPos, u8 bone) {
    const Vec3f *src;
    Vec3f *dst;

    math_getActorAim(obj, forward, axis1, axis2, 0.8110000491f);
    if (obj->ob_matrix_ptr != NULL) {
        dst = out;
        src = localPos;
        math_transformOffsets(&src, &dst, obj->ob_matrix_ptr + bone, 1);
    } else {
        f32 dz;
        f32 dx;

        if ((9.999999747e-05f < fabsf(forward->x)) || (9.999999747e-05f < fabsf(forward->z))) {
            f32 inv;
            f32 z;

            z = forward->z;
            inv = 1.0f / sqrtf((forward->x * forward->x) + (z * z));
            dz = z * inv;
            dx = -forward->x * inv;
        } else {
            dz = 1.0f;
            dx = 0.0f;
        }
        out->x = obj->xpos + (34.0f * dx);
        out->y = obj->ypos + 49.0f;
        out->z = obj->zpos + (34.0f * dz);
    }
}


#if VERSION >= VERSION_US
/* Runs math_raySphere(p0, p1, center, 2 * radius) for every active object except `self` (and, when filter
   is not -1, only for those gObjectFilters[filter] accepts). Returns a mask with bit i cleared for each
   object i it reports. */
s32 particle_raySphereObjectMask(Vec3f *p0, Vec3f *p1, Actor *self, s8 filter, void *filterArg) {
    f32 radius;
    Actor *obj;
    s32 mask;
    Vec3f center;
    Vec3f out0;
    Vec3f out1;
    f32 outF0;
    f32 outF1;
    u8 i;

    mask = -1;
    for (i = 0; i < 25; i++) {
        obj = &movement_obj[i];
        if (obj->type == ACTOR_TYPE_NONE) continue;
        if (obj->drawtype == 3) continue;
        if (level != LEVEL_W2_WARBOSS && obj->character_type == 0xFF) continue;
        if (obj == self) continue;
        if (!(obj->noshove & 0x40)) continue;
        if (filter != -1 && gObjectFilters[filter](obj, self, filterArg) == 0) continue;
        if (obj->hitRadius < obj->hitHeight) {
            radius = obj->hitHeight;
        } else {
            radius = obj->hitRadius;
        }
        center.x = obj->xpos;
        center.y = obj->ypos + obj->hitOffsetY;
        center.z = obj->zpos;
        if (math_raySphere(p0, p1, &center, radius + radius, &out0, &out1, &outF0, &outF1)) {
            mask &= ~(1 << i);
        }
    }
    return mask;
}
#endif

/* Returns in *out the half of the double buffer slots[index] selected by gDrawBufferIndex, allocating the buffer
   (2 * size bytes) on first use; *allocated (optional) is set when it was allocated now. The buffers hold
   vertices of several types, so slots points to an array of buffer pointers of any type and out to a
   pointer of any type. */
void particle_getViewBuffer(void *slots, s16 index, s32 size, void *out, u8 *allocated) {
    u8 dummy;

    if (allocated == NULL) {
        allocated = &dummy;
    }
    *allocated = 0;
    if (((void **)slots)[index] == NULL) {
#if VERSION >= VERSION_US
        ((void **)slots)[index] = allocate_memory(size * 2, 1, 2, 1);
#else
        ((void **)slots)[index] = allocate_memory(size * 2, 1, 1, 1);
#endif
        if (((void **)slots)[index] == NULL) {
            *(void **)out = NULL;
            return;
        }
        *allocated = 1;
    }
    *(void **)out = (u8 *)((void **)slots)[index] + ((gDrawBufferIndex != 0) ? 0 : size);
}

/* Releases the four buffers of a particle_getViewBuffer slot array. */
void particle_freeViewBuffers(void *slots) {
    u8 i;

    for (i = 0; i < 4; i++) {
        // matching: the buffer addresses are read as integers and converted to pointers
        if (((s32 *)slots)[i] != 0) {
            heap_setTag((void *)((s32 *)slots)[i], 3);
        }
    }
}
