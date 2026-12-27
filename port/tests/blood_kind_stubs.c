/* Callees of the blood routines of test_blood_kind that it does not record (tests/test_blood_kind.c). The game's
 * headers give the declarations, so the compiler checks each signature. Only the results and the values that they
 * write matter. */
#include <ultra64.h>
#include "structs.h"
#include "conker/attach.h"
#include "conker/beam.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/model.h"
#include "conker/particle.h"
#include "conker/sound.h"
#include "conker/sprite.h"
#include "conker/weapon.h"
#include <string.h>

u8 gIsMultiplayer;
s32 level;

/* The measured values do not depend on the random numbers: the same number each time. */
u32 math_random(void) {
    return 0;
}

f32 math_randomFloat(void) {
    return 0.5f;
}

s32 math_isInWorldBounds(Vec3f *pos) {
    (void)pos;
    return 1;
}

void math_dirFromBinAngles(s16 yaw, s16 pitch, f32 length, Vec3f *out) {
    (void)yaw, (void)pitch, (void)length;
    memset(out, 0, sizeof(*out));
}

void sprite_getActorBodyBounds(Actor *actor, Vec3f *center, f32 *radius, f32 *height) {
    (void)actor;
    memset(center, 0, sizeof(*center));
    *radius = *height = 1.0f;
}

void model_decomposeBoneMatrix(void *mtx, f32 *x, f32 *y, f32 *z, f32 *rotX, f32 *rotY, f32 *rotZ, f32 *scaleX,
                               f32 *scaleY, f32 *scaleZ) {
    (void)mtx;
    *x = *y = *z = *rotX = *rotY = *rotZ = *scaleX = *scaleY = *scaleZ = 0.0f;
}

ModelAttachment *attach_find(Actor *owner, s32 setId, s32 index) {
    (void)owner, (void)setId, (void)index;
    return NULL;
}

void beam_spawnAtGroundPoints(Vec3f *center, f32 minY, f32 radius, CollisionHit *hit, s32 count, u8 spawnFunc,
                              void *data, u8 fxOwner, s32 fxList) {
    (void)center, (void)minY, (void)radius, (void)hit, (void)count, (void)spawnFunc, (void)data, (void)fxOwner;
    (void)fxList;
}

void weapon_spawnTedizSplash(Vec3f *pos, CollisionHit *ground, u8 fxOwner, s32 fxList) {
    (void)pos, (void)ground, (void)fxOwner, (void)fxList;
}

void collision_initHitFromObject(CollisionHit *hit, Actor *obj) {
    (void)obj;
    memset(hit, 0, sizeof(*hit));
}

s32 collision_probeFloorSurfABSet0Cached(Vec3f *pos, u16 mask, f32 bottom, CollisionHit *hit) {
    (void)pos, (void)mask, (void)bottom, (void)hit;
    return 0;
}

void func_15145A50(Actor *actor) {
    (void)actor;
}

void particle_broadcastToModelParticles(s32 event, u8 eventType) {
    (void)event, (void)eventType;
}

void *particle_newModelParticle(ParticleSpawn *spawn, s32 maxLights, s32 lightMask, s32 extraSize, u8 owner, s32 list) {
    (void)spawn, (void)maxLights, (void)lightMask, (void)extraSize, (void)owner, (void)list;
    return NULL;
}

void *particle_spawnAxisQuadParticle(void *def, const void *colors, u8 updateFn1, u8 updateFn2, u8 expireFn, u8 flip,
                                     s16 angle, f32 width, f32 height, Vec3s **triPtrs, CollisionTri *surface,
                                     s32 maxLights, s32 lightMask, u8 onSlope, s32 motionSize, u8 owner, s32 list) {
    (void)def, (void)colors, (void)updateFn1, (void)updateFn2, (void)expireFn, (void)flip, (void)angle, (void)width;
    (void)height, (void)triPtrs, (void)surface, (void)maxLights, (void)lightMask, (void)onSlope, (void)motionSize;
    (void)owner, (void)list;
    return NULL;
}

void particle_spawnDebrisSpray(DebrisSpray *config, const s32 *variantIds, const f32 *variantScales, s32 variantCount,
                               void *extraData, s32 extraSize, u8 variant, u8 hasLifetime, s8 drawFn,
                               CollisionHit *floor, f32 radius, u8 argB, u8 argC, u8 owner, s32 list) {
    (void)config, (void)variantIds, (void)variantScales, (void)variantCount, (void)extraData, (void)extraSize;
    (void)variant, (void)hasLifetime, (void)drawFn, (void)floor, (void)radius, (void)argB, (void)argC, (void)owner;
    (void)list;
}

PulseParticle *particle_spawnPulse(Vec3f *pos, Vec3f *vel, f32 size, Vec3f *rot, Vec3f *rotVel, f32 gravity,
                                   s16 lifetime, u8 alpha, s32 unused, f32 elasticity, u8 fadeShift, u8 bounces,
                                   u8 owner, s32 list) {
    (void)pos, (void)vel, (void)size, (void)rot, (void)rotVel, (void)gravity, (void)lifetime, (void)alpha;
    (void)unused, (void)elasticity, (void)fadeShift, (void)bounces, (void)owner, (void)list;
    return NULL;
}

PulseParticle *particle_spawnSoundPulse(Vec3f *pos, Vec3f *vel, f32 size, Vec3f *rot, Vec3f *rotVel, f32 gravity,
                                        s16 lifetime, u8 alpha, s32 unused, f32 elasticity, u8 fadeShift, u8 bounces,
                                        u8 owner, s32 list) {
    return particle_spawnPulse(pos, vel, size, rot, rotVel, gravity, lifetime, alpha, unused, elasticity, fadeShift,
                               bounces, owner, list);
}

u16 sound_addDynamicSound(u16 sound, s16 x, s16 y, s16 z, s32 volume, u16 farDistance, s16 nearDistance,
                          SoundRecordCallback callback, void *owner, s32 key, s32 flags, s32 cents) {
    (void)sound, (void)x, (void)y, (void)z, (void)volume, (void)farDistance, (void)nearDistance, (void)callback;
    (void)owner, (void)key, (void)flags, (void)cents;
    return 0;
}

s32 sound_fadeOutCallback(SoundRecord *record, s32 *active, u32 *volume, s32 *pan) {
    (void)record, (void)active, (void)volume, (void)pan;
    return 0;
}
