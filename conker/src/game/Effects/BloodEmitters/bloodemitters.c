#include <ultra64.h>
#include "effects.h"
#include "conker/blood.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/particle.h"
#include "libc/string.h"
#include "version.h"

/* matching: no header declares particle_spawnSteamParticle (steam.c): modelbeam.c and blood.c were compiled with other views */
SteamParticle *particle_spawnSteamParticle(Vec3f *pos, const Vec3f *vel, u8 kind, f32 gravity, s16 lifetime, u8 alpha, f32 size, s32 hitsFloor,
                             f32 burstScale, f32 altBurstScale, u8 lit, CollisionHit *ground, s32 wobbles, s32 bounces,
                             u8 owner, s32 list);

#define BLOOD_PROFILE_NONE 99

/* Attaches emitter 8 (blood_emitBleedDrop) to bone 2 of `actor` for 40-60 frames, unless its blood profile
 * rules it out (unkE == 2). The emitter's 1-byte payload records whether unkE == 1. */
BloodDrip *blood_attachBleedDrip(Actor *actor, u8 owner, s32 list) {
    BloodDrip *emitter;
    BloodDripDesc desc;
#if VERSION >= VERSION_US
    u8 payload[1];
    s32 profile;
#endif

    if (actor == NULL) {
        return NULL;
    }

#if VERSION >= VERSION_US
    profile = blood_getProfile(actor);
    if (profile == BLOOD_PROFILE_NONE) {
        return NULL;
    }

    if (gBloodProfiles[profile].bloodKind == 2) {
        return NULL;
    }
#endif

    effect_sendActorEventToType(OBJ_TYPE_28, actor, MSG_16);

    desc.target[0] = 0;
    desc.target[1] = 0;
    desc.ownerId = actor->unique_id;
    desc.owner = actor;
    desc.bone = 2;
    desc.offset.x = 0.0f;
    desc.offset.y = -27.0f;
    desc.offset.z = 16.0f;
    desc.radius = 15.0f;
    desc.rate = 0.448f;
    desc.flags = 0x06; /* ON_BONE | LIFETIME (BLOOD_DRIP_* in game/Effects/Blood/blood.c) */
    desc.lifetime = math_random() % 21U + 40;
    desc.emitter = 8;
    desc.callback = -1;
    desc.handlerSet = 7;

#if VERSION >= VERSION_US
    if (gBloodProfiles[profile].bloodKind == 1) {
        payload[0] = 1;
    } else {
        payload[0] = 0;
    }

    emitter = blood_spawnDrip(&desc, 1, owner, list);
    if (emitter != NULL) {
        memcpy(emitter->payload, payload, 1);
    }
    return emitter;
#else
    emitter = blood_spawnDrip(&desc, 0, owner, list); /* debug: no payload */
    return emitter;
#endif
}

/* Emitter 8 callback (gBloodDripEmitters): spawns one particle at (x, y, z). */
void blood_emitBleedDrop(f32 x, f32 y, f32 z, f32 dirX, f32 dirY, f32 dirZ, BloodDrip *emitter) {
    Vec3f position;

    position.x = x;
    position.y = y;
    position.z = z;
#if VERSION >= VERSION_US
    blood_spawnBleedDrop(&position, dirX, dirY, dirZ, emitter->payload[0], emitter->header.owner);
#else
    blood_spawnBleedDrop(&position, dirX, dirY, dirZ, emitter->header.owner);
#endif
}

/* Spawns a randomized particle_spawnSteamParticle particle at `position`, moving against (dirX, dirY, dirZ). */
#if VERSION >= VERSION_US
void blood_spawnBleedDrop(Vec3f *position, f32 dirX, f32 dirY, f32 dirZ, u8 kind, u8 owner) {
#else
void blood_spawnBleedDrop(Vec3f *position, f32 dirX, f32 dirY, f32 dirZ, u8 owner) {
#endif
    f32 speed;
    Vec3f velocity;
    s32 coin;
    f32 fracB;
    u32 randB;
    u32 randA;
    f32 fracA;

    // matching: named temporaries; passing the calls inline changes the stack frame
    speed = 0.20500001f;
    velocity.x = -dirX * speed;
    velocity.y = -dirY * speed;
    velocity.z = -dirZ * speed;
    fracA = math_randomFloat();
    randA = math_random();
    randB = math_random();
    fracB = math_randomFloat();
    coin = math_random() & 1;
#if VERSION >= VERSION_US
    particle_spawnSteamParticle(position, &velocity, kind, fracA * 0.497f + -1.0f, randA % 31 + 20, randB % 101 + 155,
                  fracB * 152.0f + 109.0f, coin, 1.7f, 1.7f, 0, 0, 1, 0, owner, 1);
#else
    particle_spawnSteamParticle(position, &velocity, 0, fracA * 0.497f + -1.0f, randA % 31 + 20, randB % 101 + 155,
                  fracB * 152.0f + 109.0f, coin, 1.7f, 1.7f, 0, 0, 1, 0, owner, 1);
#endif
}

/* Attaches emitter 9 (blood_emitPreyDrop) to bone 2 of `actor`. */
BloodDrip *blood_attachPreyDrip(Actor *actor, u8 owner, s32 list) {
    BloodDrip *emitter;
    BloodDripDesc desc;

    if (actor == NULL) {
        return NULL;
    }
    desc.target[0] = 0;
    desc.target[1] = 0;
    desc.ownerId = actor->unique_id;
    desc.owner = actor;
    desc.bone = 2;
    desc.offset.x = 0.0f;
    desc.offset.y = -27.0f;
    desc.offset.z = 16.0f;
    desc.radius = 9.8f;
    desc.rate = 0.143f;
    desc.flags = 0x02; /* ON_BONE */
    desc.lifetime = 300;
    desc.emitter = 9;
    desc.callback = -1;
    desc.handlerSet = 8;
    emitter = blood_spawnDrip(&desc, 0, owner, list); // matching: returning the call directly changes the stack frame
    return emitter;
}

/* Emitter 9 callback (gBloodDripEmitters): spawns one particle at (x, y, z). */
void blood_emitPreyDrop(f32 x, f32 y, f32 z, f32 dirX, f32 dirY, f32 dirZ, BloodDrip *emitter) {
    Vec3f position;

    position.x = x;
    position.y = y;
    position.z = z;
    blood_spawnPreyDrop(&position, dirX, dirY, dirZ, emitter->header.owner);
}

/* Spawns a randomized particle_spawnSteamParticle particle at `position`, moving against (dirX, dirY, dirZ). */
void blood_spawnPreyDrop(Vec3f *position, f32 dirX, f32 dirY, f32 dirZ, u8 owner) {
    f32 speed;
    Vec3f velocity;
    u8 coin;
    f32 scaledB;
    u32 randB;
    u32 randA;
    f32 fracA;

    // matching: named temporaries; passing the calls inline changes the stack frame
    speed = 0.13000001f;
    velocity.x = -dirX * speed;
    velocity.y = -dirY * speed;
    velocity.z = -dirZ * speed;
    if (math_random() & 1) {
        coin = 1;
    } else {
        coin = 0;
    }
    fracA = math_randomFloat();
    randA = math_random();
    randB = math_random();
    scaledB = math_randomFloat() * 202.0f + 142.0f;
    particle_spawnSteamParticle(position, &velocity, 0, fracA * 0.126f + -0.702f, (randA & 0xF) + 10, randB % 45 + 137, scaledB,
                  coin, 1.7f, 1.7f, 0, 0, 1, 0, owner, 1);
}
