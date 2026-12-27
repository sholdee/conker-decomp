#include <ultra64.h>
#include "version.h"
#include <math.h>
#include "conker/beam.h"
#include "conker/camera.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/gfx.h"
#include "conker/level.h"
#include "conker/light.h"
#include "conker/music.h"
#include "conker/particle.h"
#include "conker/sound.h"
#include "conker/view.h"
#include "conker/weapon.h"
#include "libc/string.h"

/* This file's .data. */
/* Expiry handlers, chosen by WeaponProjectileState.expireHandler. Declared without a prototype: each handler
   takes its own kind of object. */
static void (*gProjectileExpireHandlers[])() = {
    weapon_onProjectileExpire, effect_runAttackOnExpire, effect_spawnHitEffectsOnExpire, weapon_spawnHitEffectsNoFlash, particle_spawnHitEffectsHideOwnerSparks, beam_spawnImpactEffects,
};
/* A fly-by sound of a projectile and the distance at which it plays. */
typedef struct {
    u16 sound;
    u16 range;
} FlybySound;
static FlybySound gProjectileFlybySounds[] = {
    { 0x327, 40 }, { 0x328, 30 }, { 0x329, 60 }, { 0x32A, 20 }, { 0x32B, 15 }, { 0x320, 5 }, { 0x321, 5 }, { 0x322, 5 },
};

/* Queues a positional sound event (music_postEvent kind 8) for soundId, only in a few specific levels. */
void weapon_queueShotSound(Actor *obj, Vec3f *pos, Vec3f *dir, s32 soundId, f32 distance) {
    s32 pan;
    s32 volume;
    Camera *camera;
    s32 direction;
    f32 intensity;

    if (obj != NULL) {
        if (gIsMultiplayer || (camera = obj->CameraPtr) == NULL) {
            if (gLevelHeader->music.song == 0x24 || gLevelHeader->music.song == 0x13 ||
                gLevelHeader->music.song == 0x4D || gLevelHeader->music.song == 0x85
#if VERSION >= VERSION_US
                || gLevelHeader->music.song == 0x93
#endif
                ) {
                sound_getPanVolumeAt(pos->x, pos->y, pos->z, 0x7FFF, 1000, 100, &pan, &volume, NULL);
                if ((u32)volume > 0x1000) {
                    volume = (u32)volume >> 7;
                    music_postEvent(8, (collision_getSurfaceType(soundId) + 1) | (volume << 8) | (pan << 16));
                }
            }
        } else {
            if (gLevelHeader->music.song == 0x24 || gLevelHeader->music.song == 0x13) {
                intensity = 255.0f - distance * 0.1000000015f;
                if (intensity > 16.0f) {
                    /* 40.74 = 256 / 2pi: radians to a 256-step angle */
                    direction = sound_computePan(dir->x, dir->z, (u32)(camera->TrueCameraAngleRad * 40.74366379f));
                    music_postEvent(8, (collision_getSurfaceType(soundId) + 1) | ((s32)intensity << 8) | (direction << 16));
                }
            }
        }
    }
}

/* TrailExt flags */
#define TRAIL_HIT_CALLBACK 1    /* call gProjectileHitCallback on expiry */
#define TRAIL_EXPIRE_HANDLER 2  /* call gProjectileExpireHandlers[expireHandler] on expiry */
#define TRAIL_COLLIDE 4
#define TRAIL_FLAG_8 8

/* Level hook (installed by game/Level/LevelSetupOutsideMolehole/levelsetupoutsidemolehole.c): called when a projectile with TRAIL_HIT_CALLBACK expires. */
TrailHitCallback gProjectileHitCallback;

/*
 * Spawns a projectile at origin heading along direction (or from altOrigin along altDirection),
 * sets up its path and runs its first update of dt. Returns NULL if it could not be placed or
 * if that first update already ended it.
 */
#if VERSION >= VERSION_US
WeaponProjectile *weapon_spawnProjectile(Vec3f *origin, Vec3f *direction, Vec3f *altOrigin, Vec3f *altDirection,
                               u8 altNormalized, RayHit *knownHit, f32 speed, f32 distScale, f32 width,
                               f32 driftSpeed, f32 defaultRemaining, u8 alpha, Actor *owner, u8 castRay, u8 collide, u8 hitModels,
                               u8 soundChance, u8 hitCallback, u8 expireHandler, s8 handlerIndex, s32 hitFlags,
                               f32 dt, u8 viewportMask, s8 filter, s32 extraSize, u8 fxOwner, s32 fxList) {
#else
WeaponProjectile *weapon_spawnProjectile(Vec3f *origin, Vec3f *direction, Vec3f *altOrigin, Vec3f *altDirection,
                               RayHit *knownHit, f32 speed, f32 distScale, f32 width,
                               f32 driftSpeed, f32 defaultRemaining, u8 alpha, Actor *owner, u8 castRay, u8 collide, u8 hitModels,
                               u8 soundChance, u8 hitCallback, u8 expireHandler, s8 handlerIndex, s32 hitFlags,
                               f32 dt, u8 viewportMask, s8 filter, s32 extraSize, u8 fxOwner, s32 fxList) {
#endif
    WeaponProjectile *result;
    ParticleDef spawn;
    WeaponProjectileState ext;
#if VERSION >= VERSION_US
    Vec3f sourceDir;
    u8 useSource;
    Vec3f targetDir;
    u8 useTarget;
#endif
    s32 unused; // matching: unused stack slot in the original frame
#if VERSION >= VERSION_US
    Vec3f *from;
    Vec3f *dir;

    useSource = FALSE;
    useTarget = altNormalized && altDirection != NULL;
    if (useTarget) {
        targetDir = *altDirection;
    }
#endif
    ext.flags = (hitCallback ? TRAIL_HIT_CALLBACK : 0) | (expireHandler ? TRAIL_EXPIRE_HANDLER : 0) |
                (collide ? TRAIL_COLLIDE : 0) | (hitModels ? TRAIL_FLAG_8 : 0);
#if VERSION >= VERSION_US
    ext.handle = 0;
#endif
    ext.filter = filter;
    ext.expireHandler = handlerIndex;
    ext.hitFlags = hitFlags;
    ext.soundEnabled = (math_random() & 0xFFU) < soundChance ? TRUE : FALSE;
    ext.sound = 0;
    ext.listener = 0;
#if VERSION >= VERSION_US
    if (altOrigin != NULL && altDirection != NULL) {
        if (!useTarget) {
            if (math_vec3Normalize(altDirection, &targetDir, NULL, NULL) != 0) {
                useTarget = TRUE;
            } else {
                return NULL;
            }
        }
        from = altOrigin;
        dir = &targetDir;
    } else {
        if (direction != NULL) {
            if (math_vec3Normalize(direction, &sourceDir, NULL, NULL) != 0) {
                useSource = TRUE;
            } else {
                return NULL;
            }
        }
        from = origin;
        dir = &sourceDir;
    }
    ext.handle = collide ? particle_raySphereObjectMask(from, dir, owner, filter, NULL) : -1;
    if (weapon_setupProjectileRay(knownHit, &ext.path, origin, useSource ? &sourceDir : NULL, &ext.remaining, distScale, castRay,
                      altOrigin, useTarget ? &targetDir : NULL, &ext.flags, 3, defaultRemaining, owner, filter, collide, hitModels,
                      ext.handle, 0) == 0) {
        return NULL;
    }
#else
    if (weapon_setupProjectileRay(knownHit, &ext.path, origin, direction, &ext.remaining, distScale, castRay, altOrigin,
                      altDirection, &ext.flags, 3, defaultRemaining, owner) == 0) {
        return NULL;
    }
#endif
    ext.velocity.x = ext.path.dir.x * speed;
    ext.velocity.y = ext.path.dir.y * speed;
    ext.velocity.z = ext.path.dir.z * speed;
    ext.accel.x = 0.0f;
    ext.accel.y = 0.0f;
    ext.accel.z = 0.0f;
    ext.drift.x = ext.path.dir.x * driftSpeed;
    ext.drift.y = ext.path.dir.y * driftSpeed;
    ext.drift.z = ext.path.dir.z * driftSpeed;
    ext.owner = owner;
    ext.ownerId = (owner != NULL) ? owner->unique_id : 99;
    ext.scale = speed;
    spawn.texture = 0x41;
    spawn.type = 4;
    spawn.renderModes = 0x4503;
    spawn.lifetime = 300;
    spawn.frame = 0;
    spawn.frameSpeed = 0;
    spawn.rgba[0] = 0;
    spawn.rgba[1] = 0;
    spawn.rgba[2] = 0;
    spawn.rgba[3] = 0xFF;
    spawn.alpha = alpha;
    spawn.colorLevel = 0xFF;
    spawn.size.height = driftSpeed;
    spawn.size.width = width;
    spawn.pos = *origin;
    spawn.rot.x = 0.0f;
    spawn.rot.y = 0.0f;
    spawn.rot.z = 0.0f;
    spawn.scale.x = 0.0f;
    spawn.scale.y = 0.0f;
    spawn.scale.z = 0.0f;
#if VERSION >= VERSION_US
    spawn.flags = 0xC04C0008;
#else
    spawn.flags = 0x40CC0008;
#endif
    spawn.primMode = 0;
    spawn.envMode = 0;
    spawn.viewportMask = viewportMask;
    /* 0xB0 bytes for the state in every version (debug's WeaponProjectileState is 0xAC) */
#ifdef NATIVE_PORT /* port: phase 6, literal size (question 49): the projectile copies the full state, including its pointers */
    result = particle_newQuadParticle(&spawn, &gWhiteVtxColors, 0x16, 0, 0, 0x14, 0, 0, 0, extraSize + (s32)sizeof(ext), fxOwner, fxList);
#else
    result = particle_newQuadParticle(&spawn, &gWhiteVtxColors, 0x16, 0, 0, 0x14, 0, 0, 0, extraSize + 0xB0, fxOwner, fxList);
#endif
    if (result != NULL) {
        u8 failed;

        failed = FALSE;
        memcpy(&result->trail, &ext, sizeof(ext));
        weapon_easeProjectileAccel(result, &result->trail, dt);
        if (weapon_traceProjectile(result, &result->trail, dt) == 0) {
            failed = TRUE;
        }
        weapon_moveProjectile(result, &result->trail, dt);
        if (weapon_countdownProjectileRange(result, &result->trail, dt) == 0) {
            failed = TRUE;
        }
        if (failed) {
            effect_destroyObject(&result->head.header);
            return NULL;
        }
    }
    return result;
}

/*
 * Per-frame update of a projectile: moves it, checks collisions and expiry, and plays a fly-by
 * sound once it passes close in front of a player. Returns 0 once the projectile is finished.
 */
s32 weapon_updateProjectile(WeaponProjectile *trail) {
    s8 alive;
    WeaponProjectileState *ext;
    Camera *player;
    s32 sound;
    s32 sfxIndex;
    s32 i;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 dot;
    f32 dist;
    s32 volume;
    s32 pan;

    ext = &trail->trail;
    alive = TRUE;
    weapon_easeProjectileAccel(trail, ext, gFrameTicks);
    if (weapon_traceProjectile(trail, ext, gFrameDelta) == 0) {
        alive = FALSE;
    }
    weapon_moveProjectile(trail, ext, gFrameDelta);
    if (weapon_countdownProjectileRange(trail, ext, gFrameDelta) == 0) {
        alive = FALSE;
    }
    if (ext->soundEnabled && alive == TRUE) {
        sound = 0;
        player = NULL;
        if (ext->sound == 0) {
            sfxIndex = math_random() & 7;
            for (i = 0; i <= gScreenLayout; i++) {
                player = &camera_global_Cameras[i];
                dx = player->eye.x - trail->head.def.pos.x;
                dy = player->eye.y - trail->head.def.pos.y;
                dz = player->eye.z - trail->head.def.pos.z;
                /* distance of the player ahead along the flight direction */
                dot = ext->path.dir.x * dx + dy * ext->path.dir.y + dz * ext->path.dir.z;
                if (dot < (u32)gProjectileFlybySounds[sfxIndex].range * ext->scale &&
                    (gProjectileFlybySounds[sfxIndex].range - 10) * ext->scale < dot) {
                    dist = sqrtf(dx * dx + dy * dy + dz * dz);
                    if (dist != 0.0f && dist < ext->remaining * ext->scale) {
                        dot /= dist;
                        if (0.8999999762f < dot) {
                            sound = gProjectileFlybySounds[sfxIndex].sound;
                            ext->listener = i;
                            break;
                        }
                    }
                }
                player = NULL;
            }
        } else if (sound_isPlaying(ext->sound)) {
            player = &camera_global_Cameras[ext->listener];
        } else {
            ext->soundEnabled = FALSE;
        }
        if (player != NULL) {
            volume = 0x40;
            sound_computePanVolume(trail->head.def.pos.x - player->eye.x, trail->head.def.pos.y - player->eye.y,
                          trail->head.def.pos.z - player->eye.z, player->TrueCameraAngle,
                          trail->head.def.pos.x - player->eye.x, trail->head.def.pos.y - player->eye.y,
                          trail->head.def.pos.z - player->eye.z, 10000, 9999, &volume, &pan, 0);
            if (sound != 0) {
                ext->sound = sound_play(sound, 0x6590, volume & 0x7F, 0, volume & 0x80);
            } else {
                sound_setVoiceParam(ext->sound, 4, volume & 0x7F);
                sound_setVoiceParam(ext->sound, 0x100, volume & 0x80);
            }
        }
    }
    return alive;
}

/*
 * Builds the projectile's tail for view index: a quad from its position back along accel, widened
 * by width perpendicular to the view and faded to zero alpha at the far end. Returns the 4
 * vertices, or NULL if no vertex buffer was available.
 */
Vtx *weapon_buildProjectileTail(WeaponProjectile *trail, s16 index) {
    Vec3f start;
    Vec3f end;
    f32 dx, dy, dz;
    f32 nx, ny, nz;
    Vec3f mid;
    f32 unusedX, unusedY; // matching: unused locals that still take stack slots
    WeaponProjectileState *ext;
    f32 lengthSq;
    f32 scale;
    Vtx *vertices;
    Vtx *result;
    Vec3f *eye;
    u8 fresh;
    Vtx *unusedVtx; // matching: as above

    particle_getViewBuffer(trail->head.vtxBuffers, index, 0x40, &vertices, &fresh);
    result = vertices;
    if (vertices != NULL) {
        if (fresh) {
            memcpy(trail->head.vtxBuffers[index], trail->head.vtxTemplate, sizeof(trail->head.vtxTemplate));
            memcpy(trail->head.vtxBuffers[index] + 4, trail->head.vtxTemplate, sizeof(trail->head.vtxTemplate));
        }
    } else {
        return NULL;
    }
    // matching: the loop wrapper gives IDO an extra block boundary that sets register and schedule order
    do { ext = &trail->trail; } while (0);
    eye = math_getCameraPos(index);
    start = trail->head.def.pos;
    end.x = trail->head.def.pos.x - ext->accel.x;
    end.y = trail->head.def.pos.y - ext->accel.y;
    end.z = trail->head.def.pos.z - ext->accel.z;
    dx = end.x - start.x;
    dy = end.y - start.y;
    dz = end.z - start.z;
    mid.x = (dx * 0.5f + start.x) - eye->x;
    mid.y = (dy * 0.5f + start.y) - eye->y;
    mid.z = (dz * 0.5f + start.z) - eye->z;
    /* side vector: tail direction x view direction */
    nx = dy * mid.z - mid.y * dz;
    ny = dz * mid.x - mid.z * dx;
    nz = dx * mid.y - mid.x * dy;
    lengthSq = nx * nx + ny * ny + nz * nz;
    if (lengthSq == 0.0f) {
        nz = ny = nx = 0.0f;
    } else {
        scale = trail->head.def.size.width / sqrtf(lengthSq);
        nx = nx * scale;
        ny = ny * scale;
        nz = nz * scale;
    }
    vertices->v.ob[0] = start.x - nx;
    vertices->v.ob[1] = start.y - ny;
    vertices->v.ob[2] = start.z - nz;
    vertices->v.cn[3] = trail->head.def.alpha;
    vertices->v.flag = 0;
    vertices++;
    vertices->v.ob[0] = end.x - nx;
    vertices->v.ob[1] = end.y - ny;
    vertices->v.ob[2] = end.z - nz;
    vertices->v.cn[3] = 0;
    vertices->v.flag = 0;
    vertices++;
    vertices->v.cn[3] = 0;
    vertices->v.flag = 0;
    vertices->v.ob[0] = end.x + nx;
    vertices->v.ob[1] = end.y + ny;
    vertices->v.ob[2] = end.z + nz;
    vertices++;
    vertices->v.ob[0] = start.x + nx;
    vertices->v.ob[1] = start.y + ny;
    vertices->v.ob[2] = start.z + nz;
    vertices->v.cn[3] = trail->head.def.alpha;
    vertices->v.flag = 0;
    return result;
}

/* Whether obj is a live object other than self (a ray-cast filter). */
s32 weapon_isOtherLiveObject(Actor *obj, Actor *self) {
    if (obj == self) {
        return FALSE;
    }
    if (obj->type == ACTOR_TYPE_NONE) {
        return FALSE;
    }
    if (obj->character_type == 0xFF) {
        return FALSE;
    }
    return TRUE;
}

/* As weapon_isOtherLiveObject, and obj's playernumber must also be set (not 0xFF). */
s32 weapon_isOtherLivePlayer(Actor *obj, Actor *self) {
    if (obj == self) {
        return FALSE;
    }
    if (obj->type == ACTOR_TYPE_NONE) {
        return FALSE;
    }
    if (obj->character_type == 0xFF) {
        return FALSE;
    }
    if (obj->playernumber == 0xFF) {
        return FALSE;
    }
    return TRUE;
}

/* Impact handler: the projectile hit actor (at hitPos) during its ray cast. */
s32 weapon_onProjectileImpact(void *actor, Actor *owner, WeaponProjectile *trail, Vec3f *hitPos, Vec3f *hitPoint,
                  RayHit *hit) {
    return particle_applyShotHit(actor, owner, hitPos, hitPoint, hit, trail->trail.hitFlags, &trail->trail.path.dir,
                         trail->head.header.owner, trail->head.header.kind);
}

/* Expiry handler 0 (gProjectileExpireHandlers[0]): debris, a flash and sometimes a burst where the projectile ended. */
void weapon_onProjectileExpire(WeaponProjectile *trail) {
    WeaponProjectileState *ext;
    LightEffectHeader header;
    Vec3i header2;

    ext = &trail->trail;
    effect_spawnSurfaceSprite((math_randomFloat() * 30.0f) + 8.0f, 0xFF, &ext->path.tri, &ext->path.pos,
                  (math_random() % 46U) + 25, 1, 1, ext->path.material, trail->head.header.owner, trail->head.header.kind);
    if (math_randomFloat() < 0.253000021f * gLayoutDetailScale) {
        header.flags = 3;
        header.update = -1;
        header.lifetime = (math_random() % 7U) + 4;
        header.lightType = 0;
        header2.x = ext->path.pos.x;
        header2.y = ext->path.pos.y;
        header2.z = ext->path.pos.z;
        light_createWithEffect(&header, &header2, (math_random() % 9U) + 12, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, trail->head.header.owner,
                      trail->head.header.kind);

        {
            TrailBurst burst;

            burst.countBase = 5 >> gLayoutDetailShift;
            burst.countRange = 4 >> gLayoutDetailShift;
            burst.pos = ext->path.pos;
            burst.sizeBase = 8.25f;
            burst.sizeRange = 5.859999657f;
            burst.gravityBase = 0.0f;
            burst.gravityRange = 0.0f;
            burst.speedBase = 7.0f;
            burst.speedRange = 16.0f;
            burst.angles.yawBase = 0;
            burst.angles.yawRange = 0xFF;
            burst.angles.pitchBase = -61;
            burst.angles.pitchRange = 80;
            burst.capacityBase = 3;
            burst.capacityRange = 1;
            burst.lifeBase = 12;
            burst.lifeRange = 10;
            burst.headerFlags = 1;
            burst.flags = 4;
            burst.primMode = 2;
            burst.envMode = 3;
            burst.colorBase.red = 0xFF;
            burst.colorBase.green = 0xFF;
            burst.colorBase.blue = 0xFF;
            burst.colorBase.alpha = 0xFF;
            burst.colorRange.red = 0;
            burst.colorRange.green = 0;
            burst.colorRange.blue = 0;
            burst.colorRange.alpha = 0;
            burst.color2Base.red = 0xFF;
            burst.color2Base.green = 0xFF;
            burst.color2Base.blue = 0xFF;
            burst.color2Base.alpha = 0xFF;
            burst.color2Range.red = 0;
            burst.color2Range.green = 0;
            burst.color2Range.blue = 0;
            burst.color2Range.alpha = 0;
            burst.colorLevelBase = 0xFF;
            burst.colorLevelRange = 0;
            burst.renderMode = 3;
            burst.combiner = 0x24;
            burst.setGeometryMode = 0x200005;
            burst.clearGeometryMode = 0x60600;
            burst.fadeStart = 10;
            burst.fadeRate = 25;
            burst.shrinkStart = 1;
            burst.shrinkPaused = 0;
            burst.shrinkFactor = 1.0f;
            burst.moveFn = -1;
            burst.shapeFn = 0;
            burst.unk72 = -1;
            burst.unk73 = -1;
            particle_spawnTrailBurst(&burst, trail->head.header.owner, trail->head.header.kind);
        }
    }
}

/* Impact effect at pos: a burst, a randomly flipped particle and a flash. */
void weapon_spawnImpactBurst(Vec3f *pos, u8 fxOwner, s32 fxList) {
    TrailBurst burst;
    ParticleDesc particle;
    LightEffectHeader header;
    Vec3i header2;

    burst.countBase = 5;
    burst.countRange = 7;
    burst.pos = *pos;
    burst.sizeBase = 3.069999933f;
    burst.sizeRange = 6.199999809f;
    burst.gravityBase = -0.9690000415f;
    burst.gravityRange = 0.7180000544f;
    burst.speedBase = 15.0f;
    burst.speedRange = 30.0f;
    burst.angles.yawBase = 0;
    burst.angles.yawRange = 0xFF;
    burst.angles.pitchBase = -64;
    burst.angles.pitchRange = 80;
    burst.capacityBase = 3;
    burst.capacityRange = 1;
    burst.lifeBase = 20;
    burst.lifeRange = 15;
    burst.headerFlags = 1;
    burst.flags = 4;
    burst.primMode = 2;
    burst.envMode = 3;
    burst.colorBase.red = 0xFF;
    burst.colorBase.green = 0xFF;
    burst.colorBase.blue = 0xFF;
    burst.colorBase.alpha = 0xFF;
    burst.colorRange.red = 0;
    burst.colorRange.green = 0;
    burst.colorRange.blue = 0;
    burst.colorRange.alpha = 0;
    burst.color2Base.red = 0xFF;
    burst.color2Base.green = 0xFF;
    burst.color2Base.blue = 0xFF;
    burst.color2Base.alpha = 0xFF;
    burst.color2Range.red = 0;
    burst.color2Range.green = 0;
    burst.color2Range.blue = 0;
    burst.color2Range.alpha = 0;
    burst.colorLevelBase = 0xFF;
    burst.colorLevelRange = 0;
    burst.renderMode = 3;
    burst.combiner = 0x24;
    burst.setGeometryMode = 0x200005;
    burst.clearGeometryMode = 0x60600;
    burst.fadeStart = 8;
    burst.fadeRate = 31;
    burst.shrinkStart = 1;
    burst.shrinkPaused = 0;
    burst.shrinkFactor = 1.0f;
    burst.moveFn = -1;
    burst.shapeFn = 0;
    burst.unk72 = -1;
    burst.unk73 = -1;
    particle_spawnTrailBurst(&burst, fxOwner, fxList);
    particle.texture = 0x2B;
    particle.renderMode = 0x4403;
    particle.setGeometryMode = 0x200005;
    particle.clearGeometryMode = 0x20000;
    particle.timer = (math_random() % 7U) + 6;
    particle.frame = 0;
    particle.frameRate = 0;
    particle.r = 0xFF;
    particle.g = 0xFF;
    particle.b = 0xFF;
    particle.a = 0xFF;
    particle.r2 = 0xFF;
    particle.g2 = 0xFF;
    particle.b2 = 0xFF;
    particle.alpha = 0xFF;
    particle.brightness = 0xFF;
    particle.size.width = particle.size.height = math_randomFloat() * 196.0f + 106.0f;
    particle.pos = *pos;
    particle.fadeStart = 3;
    particle.fadeRate = 0x55;
    particle.scaleStart = 1;
    particle.offset.x = 0.0f;
    particle.offset.y = 0.0f;
    particle.offset.z = 0.0f;
    particle.vel.x = 0.0f;
    particle.vel.y = 0.0f;
    particle.vel.z = 0.0f;
    particle.gravity = 0.0f;
    particle.scaleRate = 1.0f;
    particle.flags = 1 | ((math_random() & 1) ? 0x40 : 0) | ((math_random() & 1) ? 0x80 : 0) | 0x8000 | 0x4000 |
                     0x200;
    particle.primColorMode = 6;
    particle.envColorMode = 6;
    particle.updateFunc = -1;
    particle.deathFunc = -1;
    particle.drawFunc = -1;
    particle.handlerSet = 4;
    particle_newSpriteParticleWithFloor(&particle, 1, 0, 0, fxOwner, fxList);
    header.flags = 3;
    header.update = -1;
    header.lifetime = (math_random() % 7U) + 6;
    header.lightType = 0;
    header2.x = pos->x;
    header2.y = pos->y;
    header2.z = pos->z;
    light_createWithEffect(&header, &header2, (math_random() & 1) + 5, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, fxOwner, fxList);
}

/* Smaller variant of weapon_spawnImpactBurst. */
void weapon_spawnSmallImpactBurst(Vec3f *pos, u8 fxOwner, s32 fxList) {
    TrailBurst burst;
    ParticleDesc particle;
    LightEffectHeader header;
    Vec3i header2;

    burst.countBase = 8;
    burst.countRange = 6;
    burst.pos = *pos;
    burst.sizeBase = 2.599999905f;
    burst.sizeRange = 2.169999838f;
    burst.gravityBase = -0.9690000415f;
    burst.gravityRange = 0.7180000544f;
    burst.speedBase = 10.0f;
    burst.speedRange = 8.0f;
    burst.angles.yawBase = 0;
    burst.angles.yawRange = 0xFF;
    burst.angles.pitchBase = -64;
    burst.angles.pitchRange = 80;
    burst.capacityBase = 3;
    burst.capacityRange = 0;
    burst.lifeBase = 15;
    burst.lifeRange = 10;
    burst.headerFlags = 1;
    burst.flags = 4;
    burst.primMode = 2;
    burst.envMode = 3;
    burst.colorBase.red = 0xFF;
    burst.colorBase.green = 0xFF;
    burst.colorBase.blue = 0xFF;
    burst.colorBase.alpha = 0xFF;
    burst.colorRange.red = 0;
    burst.colorRange.green = 0;
    burst.colorRange.blue = 0;
    burst.colorRange.alpha = 0;
    burst.color2Base.red = 0xFF;
    burst.color2Base.green = 0xFF;
    burst.color2Base.blue = 0xFF;
    burst.color2Base.alpha = 0xFF;
    burst.color2Range.red = 0;
    burst.color2Range.green = 0;
    burst.color2Range.blue = 0;
    burst.color2Range.alpha = 0;
    burst.colorLevelBase = 0xFF;
    burst.colorLevelRange = 0;
    burst.renderMode = 3;
    burst.combiner = 0x24;
    burst.setGeometryMode = 0x200005;
    burst.clearGeometryMode = 0x60600;
    burst.fadeStart = 8;
    burst.fadeRate = 31;
    burst.shrinkStart = 1;
    burst.shrinkPaused = 0;
    burst.shrinkFactor = 1.0f;
    burst.moveFn = -1;
    burst.shapeFn = 0;
    burst.unk72 = -1;
    burst.unk73 = -1;
    particle_spawnTrailBurst(&burst, fxOwner, fxList);

    particle.texture = 0x2B;
    particle.renderMode = 0x4403;
    particle.setGeometryMode = 0x200005;
    particle.clearGeometryMode = 0x20000;
    particle.timer = (math_random() % 5U) + 4;
    particle.frame = 0;
    particle.frameRate = 0;
    particle.r = 0xFF;
    particle.g = 0xFF;
    particle.b = 0xFF;
    particle.a = 0xFF;
    particle.r2 = 0xFF;
    particle.g2 = 0xFF;
    particle.b2 = 0xFF;
    particle.alpha = 0xFF;
    particle.brightness = 0xFF;
    particle.size.width = particle.size.height = (math_randomFloat() * 60.0f) + 80.0f;
    particle.pos = *pos;
    particle.fadeStart = 2;
    particle.fadeRate = 0x7F;
    particle.scaleStart = 1;
    particle.offset.x = 0.0f;
    particle.offset.y = 0.0f;
    particle.offset.z = 0.0f;
    particle.vel.x = 0.0f;
    particle.vel.y = 0.0f;
    particle.vel.z = 0.0f;
    particle.gravity = 0.0f;
    particle.scaleRate = 1.0f;
    particle.flags = ((math_random() & 1) ? 0x40 : 0) | (((math_random() & 1) ? 0x80 : 0) | 1) | 0x8000 | 0x4000 |
                     0x200;
    particle.primColorMode = 6;
    particle.envColorMode = 6;
    particle.updateFunc = -1;
    particle.deathFunc = -1;
    particle.drawFunc = -1;
    particle.handlerSet = 4;
    particle_newSpriteParticleWithFloor(&particle, 1, 0, 0, fxOwner, fxList);

    header.flags = 3;
    header.update = -1;
    header.lifetime = (math_random() % 7U) + 6;
    header.lightType = 0;
    header2.x = pos->x;
    header2.y = pos->y;
    header2.z = pos->z;
    light_createWithEffect(&header, &header2, (math_random() & 1) + 5, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, fxOwner, fxList);
}

/*
 * Impact effects where the projectile hit: with the given chances, debris, a spark, a smoke burst
 * and a flash. Their look depends on the hit surface's material and on the level (level).
 */
void weapon_spawnHitEffects(WeaponProjectile *trail, f32 debrisChance, f32 sparkChance, f32 smokeChance, f32 flashChance,
                   u8 debrisArg, u8 smokeArg, u8 sparkArg) {
    s32 material;
    WeaponProjectileState *ext;
    s32 type;

    material = trail->trail.path.material & 0x1F;
    if ((level == LEVEL_WMP_BEACH) || (level == LEVEL_WMP_BEACH_WAR)) {
        switch (material) {
        case 1:
            type = 3;
            break;
        case 0:
        case 5:
        default:
            type = 4;
            break;
        }
    } else if ((material == 0xB) && (level == LEVEL_W2_OUTSIDE_MOLEHOLE)) {
        type = 1;
    } else if ((material == 1 || material == 0xA) && (level == LEVEL_W2_TANK_FACTORY)) {
        type = 2;
    } else if (level == LEVEL_WMP_TUNNELS) {
        type = 3;
    } else if (level == LEVEL_W1_BEE_CAVERN) {
        type = 5;
    } else {
        type = 0;
        smokeChance = sparkChance = debrisChance = 0.0f;
    }
    if (math_randomFloat() < debrisChance) {
        SpriteDef debris;
        f32 scale;
        const s32 shade[6] = { 0x6F, 0x6F, 0x70, 0x70, 0x4F, 0x76 };
        u8 big;

        scale = (math_randomFloat() * 15.0f) + 15.0f;
        debris.texture = shade[type];
        debris.handlerSet = 0;
#if VERSION >= VERSION_US
        debris.flags = (gIsMultiplayer ? 0x20000 : 0) | 0xBF01;
#else
        debris.flags = 0xBF01;
#endif
        debris.lifetime = (math_random() % 61U) + 0x3C;
        debris.frame = 0;
        debris.frameSpeed = 0;
        debris.alpha = (math_random() % 56U) + 0xC8;
        debris.colorLevel = 0xFF;
        debris.rgba[0] = 0;
        debris.rgba[1] = 0;
        debris.rgba[2] = 0;
        debris.rgba[3] = 0xFF;
        big = (type == 4);
        debris.renderModes = ((big ? 0x48 : 0x3B) << 16) + 2;
        debris.primMode = 0;
        debris.envMode = big ? 6 : 7;
        debris.viewportMask = debrisArg;
        debris.fadeStart = 0x20;
        debris.fadeRate = 7;
        ext = &trail->trail;
        particle_spawnSurfaceQuadSprite(&debris, 0, 0, &ext->path.tri, ext->path.pos.x, ext->path.pos.y, ext->path.pos.z,
                      scale, scale, math_random() & 0xFF, 0, 0, 0, 0, trail->head.header.owner, trail->head.header.kind);
    }
    if (math_randomFloat() < sparkChance) {
        ParticleDef spark;
        const s32 shade[6] = { 0x6D, 0x6D, 0x6E, 0x6E, 0x6D, 0x6D };

        ext = &trail->trail;
        spark.texture = shade[type];
        spark.type = 0;
        spark.renderModes = 0x3B03;
        spark.lifetime = (math_random() % 6U) + 0xD;
        spark.frame = 0;
        spark.frameSpeed = 0;
        spark.rgba[0] = 0xFF;
        spark.rgba[1] = 0xFF;
        spark.rgba[2] = 0xFF;
        spark.rgba[3] = 0xFF;
        spark.size.width = (math_randomFloat() * 5.0f) + 7.0f;
        spark.size.height = (math_randomFloat() * 40.0f) + 10.0f;
        spark.pos = ext->path.pos;
        spark.rot.x = ext->path.pos.x - ext->path.dir.x;
        spark.rot.y = ext->path.pos.y - ext->path.dir.y;
        spark.rot.z = ext->path.pos.z - ext->path.dir.z;
        spark.scale.x = 1.269999981f;
        spark.scale.y = 1.0f;
        spark.scale.z = 56.81999969f;
#if VERSION >= VERSION_US
        spark.flags = (gIsMultiplayer ? 0x40000000 : 0) | 0x08DC0009;
#else
        spark.flags = 0x08DC0009;
#endif
        spark.alpha = (math_random() % 76U) + 0xB4;
        spark.colorLevel = 0xFF;
        spark.primMode = 0;
        spark.envMode = 7;
        spark.zone = 0;
        spark.viewportMask = sparkArg;
        spark.fadeStart = 8;
        spark.fadeRate = 0x1F;
        particle_newQuadParticle(&spark, &gWhiteVtxColors, 0x22, 0, 0, 0x1C, 2, 0, 0, 0, trail->head.header.owner, trail->head.header.kind);
    }
    if (math_randomFloat() < smokeChance) {
        SpriteBurst smoke;
        const u8 colorA[6][3] = { { 0xB7, 0x77, 0x34 }, { 0xB7, 0x77, 0x34 }, { 0xAA, 0x52, 0x1E },
                            { 0xAA, 0x52, 0x1E }, { 0x98, 0x92, 0x79 }, { 0xFF, 0xC0, 0x00 } };
        const u8 colorB[6][3] = { { 0x5C, 0x30, 0x00 }, { 0x5C, 0x30, 0x00 }, { 0x00, 0x00, 0x00 },
                            { 0x00, 0x00, 0x00 }, { 0x00, 0x00, 0x00 }, { 0x8D, 0x8D, 0x00 } };

        smoke.countBase = 5;
        smoke.countRange = 15;
        smoke.texture = 0x6C;
        smoke.renderMode = 0x5103;
        smoke.setGeometryMode = 0x200005;
        smoke.clearGeometryMode = 0;
        smoke.timerBase = 0x14;
        smoke.timerRange = 0xF;
        smoke.frameRateBase = 0;
        smoke.frameRateRange = 0;
        smoke.a = 0xFF;
        smoke.r = colorA[type][0];
        smoke.g = colorA[type][1];
        smoke.b = colorA[type][2];
        smoke.r2 = colorB[type][0];
        smoke.g2 = colorB[type][1];
        smoke.b2 = colorB[type][2];
        smoke.alphaBase = 0xE6;
        smoke.alphaRange = 0x14;
        smoke.brightness = 0xFF;
        smoke.fadeStart = 0x19;
        smoke.fadeRate = 0xA;
        smoke.scaleStart = 0x1E;
        smoke.scaleRate = 1.049999952f;
        smoke.sizeBase = 60.0f;
        smoke.sizeRange = 65.0f;
        smoke.pos = trail->trail.path.pos;
        smoke.yawBase = 0;
        smoke.pitchBase = -40;
        smoke.yawRange = 0xFF;
        smoke.pitchRange = 40;
        smoke.speedBase = 9.0f;
        smoke.speedRange = 17.0f;
        smoke.gravityBase = 0.00800000038f;
        smoke.gravityRange = 0.2610000074f;
#if VERSION >= VERSION_US
        smoke.flags = (gIsMultiplayer ? 0x800000 : 0) | 0x40E07;
#else
        smoke.flags = 0x800000 | 0x40E07;
#endif
        smoke.updateFunc = 0x10;
        smoke.deathFunc = -1;
        smoke.primColorMode = 8;
        smoke.envColorMode = 6;
        smoke.kind = 1;
        smoke.extra = 0.8702070117f;
        particle_spawnSpriteBurst(&smoke, smokeArg, trail->head.header.owner, trail->head.header.kind);
    }
    if (math_randomFloat() < flashChance) {
        LightEffectHeader header;
        Vec3i header2;
        const u8 color[2][3] = { { 0xFF, 0xFF, 0xFF }, { 0xFF, 0xA7, 0xA7 } };
        u8 sel;

        header.flags = 3;
        header.update = -1;
        ext = &trail->trail;
        header.lifetime = (math_random() % 6U) + 3;
        header.lightType = 0;
        header2.x = ext->path.pos.x;
        header2.y = ext->path.pos.y;
        header2.z = ext->path.pos.z;
        sel = math_random() & 1;
        light_createWithEffect(&header, &header2, (math_random() % 6U) + 0xA, color[sel][0], color[sel][1], color[sel][2], 0xFF, 0, 0, trail->head.header.owner, trail->head.header.kind);
    }
}

/* Eases the projectile's accel toward its drift, once per elapsed step. */
void weapon_easeProjectileAccel(WeaponProjectile *trail, WeaponProjectileState *ext, s32 steps) {
    while (steps > 0) {
        steps--;
        ext->accel.x += (ext->drift.x - ext->accel.x) * 0.228659004f;
        ext->accel.y += (ext->drift.y - ext->accel.y) * 0.228659004f;
        ext->accel.z += (ext->drift.z - ext->accel.z) * 0.228659004f;
    }
}


/*
 * Casts a ray along the projectile's flight over the distance it moves this frame; on a hit,
 * runs the impact handler and returns 0.
 */
u8 weapon_traceProjectile(WeaponProjectile *trail, WeaponProjectileState *ext, f32 dt) {
    u8 result;
    Actor *owner;
    f32 length;
    s32 pad[3]; // matching: unused stack space in the original frame
    RayHit ray;
    s32 solid;

    owner = ext->owner;
    result = TRUE;
    if (ext->flags & TRAIL_COLLIDE) {
        if (ext->remaining < dt) {
            length = ext->scale * ext->remaining;
        } else {
            length = ext->scale * dt;
        }
        if (length != 0.0f) {
            Vec3f *from = &trail->head.def.pos;

            solid = !(ext->flags & TRAIL_FLAG_8);
#if VERSION >= VERSION_US
            collision_castRay(owner, from->x, from->y, from->z, ext->path.dir.x, ext->path.dir.y, ext->path.dir.z,
                          &ray, length, 1, 0, solid, ext->filter, 0, ext->handle);
#else
            collision_castRay(owner, from->x, from->y, from->z, ext->path.dir.x, ext->path.dir.y, ext->path.dir.z,
                          &ray, length, 1, 0, solid, ext->filter, 0);
#endif
            if (ray.hitType >= 2) {
                weapon_onProjectileImpact(ray.obj, owner, trail, &ray.pos, &ray.far, &ray);
                result = FALSE;
            }
        }
    }
    return result;
}

/* Moves the projectile by velocity * dt. */
void weapon_moveProjectile(WeaponProjectile *trail, WeaponProjectileState *ext, f32 dt) {
    trail->head.def.pos.x += ext->velocity.x * dt;
    trail->head.def.pos.y += ext->velocity.y * dt;
    trail->head.def.pos.z += ext->velocity.z * dt;
}

/* Counts down the projectile's remaining distance; when it runs out, fires its expiry callbacks and returns 0. */
s32 weapon_countdownProjectileRange(WeaponProjectile *trail, WeaponProjectileState *ext, f32 dt) {
    s32 alive;
    TrailHitCallback callback;
    WorldObject *target;
    s8 handler;
#if VERSION < VERSION_US
    s32 index;
#endif

    ext->remaining -= dt;
    alive = TRUE;
    if (ext->remaining <= 0.0f) {
        callback = gProjectileHitCallback;
        if (callback != NULL && (ext->flags & TRAIL_HIT_CALLBACK)) {
            target = ext->path.surface;
#if VERSION >= VERSION_US
            if (target != NULL) {
                callback(&ext->path.pos, target - db_Object_array);
            }
#else
            if (target != NULL) {
                index = target - db_Object_array;
            } else {
                index = -1;
            }
            callback(&ext->path.pos, index);
#endif
        }
        if (ext->flags & TRAIL_EXPIRE_HANDLER) {
            handler = ext->expireHandler;
            if (handler != -1) {
                gProjectileExpireHandlers[handler](trail);
            }
        }
        alive = FALSE;
    }
    return alive;
}

/* StreamEmitter update: when its timer runs out, starts one ProjectileStream and picks a new random delay. */
void weapon_updateStreamEmitter(StreamEmitterEffect *owner) {
    StreamEmitter *emitter;
    ProjectileStream data;
    ProjectileStreamEffect *effect;

    emitter = &owner->emitter;
    emitter->timer -= gFrameTicks;
    if (emitter->timer < 0) {
        data.stream.angleX = emitter->angleX;
        data.stream.angleY = emitter->angleY;
        data.stream.amplitudeX = math_randomFloat() * emitter->spread;
        data.stream.amplitudeY = math_randomFloat() * emitter->spread;
        data.stream.phaseX = math_randomFloat() * 6.283185482f; /* 2pi */
        data.stream.phaseY = math_randomFloat() * 6.283185482f;
        data.stream.speedX = emitter->wobbleSpeed;
        data.stream.speedY = emitter->wobbleSpeed;
        data.stream.time = 0.0f;
        data.stream.rate = (math_randomFloat() * emitter->rateRange) + emitter->rateBase;
        data.stream.remaining = 0.0f;
        data.stream.position.x = emitter->position[0];
        data.stream.position.y = emitter->position[1];
        data.stream.position.z = emitter->position[2];
        data.speed = emitter->speed;
        data.distScale = emitter->distScale;
        data.defaultRemaining = emitter->defaultRemaining;

        effect = effect_newTimedEffect((math_random() % (emitter->lifeRange + 1)) + emitter->minLife,
                               -1, 0x2B, -1, 1, 0, sizeof(data), owner->base.header.owner, owner->base.header.kind);
        if (effect != NULL) {
            memcpy(&effect->emission, &data, sizeof(data));
        }

        emitter->timer = (math_random() % (emitter->delayRange + 1)) + emitter->minDelay;
    }
}

/* Emits this frame's particles along a sine-wobbled direction and advances the wobble phases. */
void particle_updateWobbleStream(ProjectileStreamEffect *actor) {
    ProjectileStream *emission;
    f32 inverse;
    f32 time;
    f32 timeStep;
    f32 speedX;
    f32 speedY;
    f32 phaseX;
    f32 phaseY;
    f32 phaseStepX;
    f32 phaseStepY;
    Vec3f direction;

    emission = &actor->emission;
    emission->stream.remaining += emission->stream.rate * gFrameDelta;
    if (emission->stream.remaining > 1.0f) {
        inverse = 1.0f / emission->stream.remaining;
        time = emission->stream.time + gFrameDelta;
        timeStep = time * inverse;
        speedX = emission->stream.speedX * gFrameDelta;
        speedY = emission->stream.speedY * gFrameDelta;
        phaseX = emission->stream.phaseX;
        phaseY = emission->stream.phaseY;
        phaseStepX = speedX * inverse;
        phaseStepY = speedY * inverse;
        do {
            f32 sineX;
            f32 sineY;
            f32 x;
            f32 y;
            f32 randomX;
            f32 randomY;

            sineX = sinf(phaseX);
            sineY = sinf(phaseY);
            x = emission->stream.angleX + sineX * emission->stream.amplitudeX;
            y = emission->stream.angleY + sineY * emission->stream.amplitudeY;
            math_dirFromAngles(x, y, 5.0f, &direction);
            randomX = math_randomFloat();
            randomY = math_randomFloat();
#if VERSION >= VERSION_US
            weapon_spawnProjectile(&emission->stream.position, &direction, 0, NULL, 0, 0, emission->speed, emission->distScale,
                          randomX * 40.0f + 55.0f, randomY * 300.0f + 250.0f, emission->defaultRemaining,
                          math_random() % 56U + 200, NULL, 0, 0, 0, 0, 0, 0, -1, 0, time, 255, -1, 0,
                          actor->base.header.owner, actor->base.header.kind);
#else
            weapon_spawnProjectile(&emission->stream.position, &direction, 0, NULL, 0, emission->speed, emission->distScale,
                          randomX * 40.0f + 55.0f, randomY * 300.0f + 250.0f, emission->defaultRemaining,
                          math_random() % 56U + 200, NULL, 0, 0, 0, 0, 0, 0, -1, 0, time, 255, -1, 0,
                          actor->base.header.owner, actor->base.header.kind);
#endif
            phaseX += phaseStepX;
            phaseY += phaseStepY;
            time -= timeStep;
            emission->stream.remaining -= 1.0f;
        } while (emission->stream.remaining > 1.0f);
        emission->stream.phaseX = math_wrapRadians(phaseX);
        emission->stream.phaseY = math_wrapRadians(phaseY);
        emission->stream.time = time;
    }
}

/* Projectile message handler (gQuadParticleEventFuncs[8]): on message 0x2D (two actors swap identities), a
 * projectile owned by one of them takes the other as its owner. */
void weapon_projectileMessage(WeaponProjectile *obj, ActorSwapMsg *swap, u8 event) {
    WeaponProjectileState *state = &obj->trail;

    if (event == MSG_2D) {
        if (state->owner == swap->actorA) {
            state->owner = swap->actorB;
            state->ownerId = swap->idB;
        } else if (state->owner == swap->actorB) {
            state->owner = swap->actorA;
            state->ownerId = swap->idA;
        }
    }
}

/*
 * Sets up the ray `hit` for a projectile starting at `origin`: reuses `knownHit` when given (re-aimed from
 * `origin`), otherwise casts along `dir` (or from `altOrigin` along `altDir`) when `castRay` is set.
 * Stores the travel distance times `distScale` in *remaining; on a miss it clears `clearMask` from *flags
 * and stores `defaultRemaining` instead. Returns 0 if the ray could not be set up.
 */
#if VERSION >= VERSION_US
s32 weapon_setupProjectileRay(RayHit *knownHit, RayHit *hit, Vec3f *origin, Vec3f *dir, f32 *remaining,
                  f32 distScale, u8 castRay, Vec3f *altOrigin, Vec3f *altDir, u8 *flags, u8 clearMask,
                  f32 defaultRemaining, void *owner, s8 filter, u8 collide, u8 hitModels, s32 ignoreMask, u8 recast) {
    RayHit recastHit;
#else
s32 weapon_setupProjectileRay(RayHit *knownHit, RayHit *hit, Vec3f *origin, Vec3f *dir, f32 *remaining,
                  f32 distScale, u8 castRay, Vec3f *altOrigin, Vec3f *altDir, u8 *flags, u8 clearMask,
                  f32 defaultRemaining, void *owner) {
#endif

    if (knownHit != NULL) {
        *hit = *knownHit;
        if (origin->x != hit->origin.x || origin->y != hit->origin.y || origin->z != hit->origin.z) {
            hit->dir.x = hit->pos.x - origin->x;
            hit->dir.y = hit->pos.y - origin->y;
            hit->dir.z = hit->pos.z - origin->z;
            hit->origin = *origin;
            if (math_vec3Normalize(&hit->dir, &hit->dir, &hit->dist, NULL) == 0) {
                return 0;
            }
        }
#if VERSION >= VERSION_US
        if (recast && (hit->hitType == 2 || hit->hitType == 3)) {
            collision_castRay(owner, hit->origin.x, hit->origin.y, hit->origin.z, hit->dir.x, hit->dir.y, hit->dir.z,
                          &recastHit, 0.0f, 0, 1, 1, -1, 0, ignoreMask);
            if (recastHit.hitType != 0) {
                *hit = recastHit;
            }
        }
#endif
        *remaining = hit->dist * distScale;
    } else if (castRay) {
        u8 found;
        s32 index;

#if VERSION >= VERSION_US
        index = -1; // matching: IDO emits this store although every path below overwrites it
#endif
        if (altOrigin != NULL && altDir != NULL) {
            hit->origin = *altOrigin;
            hit->dir = *altDir;
        } else {
            hit->origin = *origin;
            hit->dir = *dir;
        }
#if VERSION >= VERSION_US
        collision_castRay(owner, hit->origin.x, hit->origin.y, hit->origin.z, hit->dir.x, hit->dir.y, hit->dir.z, hit,
                      0.0f, 0, collide ? 0 : 1, (hitModels && collide) ? 0 : 1, filter, 0, ignoreMask);
        if (hit->surface == NULL) {
            index = -1;
        } else {
            index = hit->surface - db_Object_array;
        }
        if (hit->hitType == 0) {
            found = FALSE;
        } else if (hit->hitType == 1) {
            found = TRUE;
        } else if (altOrigin != NULL && altDir != NULL) {
            f32 dist;
            RayHit saved;

            saved = *hit; // matching: unused copy, but the 0x64-byte stack slot and copy are in the target
            hit->origin = *origin;
            hit->dir.x = hit->pos.x - origin->x;
            hit->dir.y = hit->pos.y - origin->y;
            hit->dir.z = hit->pos.z - origin->z;
            if (math_vec3Normalize(&hit->dir, &hit->dir, &hit->dist, NULL) == 0) {
                return 0;
            }
            dist = hit->dist;
            found = collision_castRayWorld(hit->pos.x, hit->pos.y, hit->pos.z, hit->dir.x, hit->dir.y, hit->dir.z, NULL,
                                  &hit->tri, &hit->pos.x, &hit->pos.y, &hit->pos.z, &hit->dist, &index,
                                  &hit->material, 0.0f);
            if (found) {
                hit->dist += dist;
                hit->origin = *origin;
            }
        } else {
            found = collision_castRayWorld(origin->x, origin->y, origin->z, hit->dir.x, hit->dir.y, hit->dir.z, NULL,
                                  &hit->tri, &hit->pos.x, &hit->pos.y, &hit->pos.z, &hit->dist, &index,
                                  &hit->material, 0.0f);
        }
#else
        if (math_vec3Normalize(&hit->dir, &hit->dir, &hit->dist, NULL) == 0) {
            return 0;
        }
        collision_castRay(owner, hit->origin.x, hit->origin.y, hit->origin.z, hit->dir.x, hit->dir.y, hit->dir.z, hit,
                      0.0f, 0, 0, 1, -1, 0);
        if (hit->hitType == 0) {
            found = FALSE;
        } else {
            hit->origin = *origin;
            hit->dir.x = hit->pos.x - origin->x;
            hit->dir.y = hit->pos.y - origin->y;
            hit->dir.z = hit->pos.z - origin->z;
            if (math_vec3Normalize(&hit->dir, &hit->dir, &hit->dist, NULL) == 0) {
                return 0;
            }
            found = collision_castRayWorld(origin->x, origin->y, origin->z, hit->dir.x, hit->dir.y, hit->dir.z, NULL,
                                  &hit->tri, &hit->pos.x, &hit->pos.y, &hit->pos.z, &hit->dist, &index,
                                  &hit->material, 0.0f);
        }
#endif
        if (found) {
            *remaining = hit->dist * distScale;
            if (origin->x != hit->origin.x || origin->y != hit->origin.y || origin->z != hit->origin.z) {
                hit->dir.x = hit->pos.x - origin->x;
                hit->dir.y = hit->pos.y - origin->y;
                hit->dir.z = hit->pos.z - origin->z;
                hit->origin = *origin;
                if (math_vec3Normalize(&hit->dir, &hit->dir, &hit->dist, NULL) == 0) {
                    return 0;
                }
            }
            weapon_queueShotSound(owner, &hit->pos, &hit->dir, hit->material, hit->dist);
            if (index == -1) {
                hit->surface = NULL;
            } else {
                hit->surface = db_Object_array + index;
            }
        } else {
            *flags &= ~clearMask;
            *remaining = defaultRemaining;
            if (dir == NULL && altDir == NULL) {
                return 0;
            }
        }
    } else {
        *flags &= ~clearMask;
        *remaining = defaultRemaining;
        hit->origin = *origin;
        if (dir != NULL) {
            hit->dir = *dir;
        } else if (altDir != NULL) {
            hit->dir = *altDir;
        } else {
            return 0;
        }
#if VERSION == VERSION_DEBUG
        if (math_vec3Normalize(&hit->dir, &hit->dir, &hit->dist, NULL) == 0) {
            return 0;
        }
#endif
    }
    return 1;
}
