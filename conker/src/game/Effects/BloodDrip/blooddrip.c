#include <ultra64.h>
#include "effects.h"
#include "conker/blood.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/particle.h"
#include "version.h"

/* matching: no header declares particle_spawnSteamParticle (steam.c): modelbeam.c and blood.c were compiled with other views */
SteamParticle *particle_spawnSteamParticle(Vec3f *pos, const Vec3f *vel, u8 kind, f32 gravity, s16 lifetime, u8 alpha, f32 size, s32 hitsFloor,
                             f32 burstScale, f32 altBurstScale, u8 lit, CollisionHit *ground, s32 wobbles, s32 bounces,
                             u8 owner, s32 list);

/* Attaches emitter 6 to bone 1 of `actor`; a nonzero `lifetime` ends it after that many frames. */
void *blood_attachSprayDrip(Actor *actor, f32 rate, s16 lifetime, u8 owner, s32 list) {
    void *effect; // matching: the named result keeps IDO's 80-byte frame (direct return: 72)
    BloodDripDesc desc;

    if (actor == NULL) {
        return NULL;
    }

    effect_sendActorEventToType(OBJ_TYPE_28, actor, MSG_11);
    desc.target[0] = 0;
    desc.target[1] = 0;
    desc.ownerId = actor->unique_id;
    desc.owner = actor;
    desc.bone = 1;
    desc.offset.x = 0.0f;
    desc.offset.y = 0.0f;
    desc.offset.z = 0.0f;
    desc.radius = 15.40000057f;
    desc.rate = rate;
    desc.flags = BLOOD_DRIP_ON_BONE;
    if (lifetime != 0) {
        desc.lifetime = lifetime;
        desc.flags = BLOOD_DRIP_ON_BONE | BLOOD_DRIP_LIFETIME;
    } else {
        desc.lifetime = 300;
    }
    desc.emitter = 6;
    desc.callback = -1; /* none */
    desc.handlerSet = 5;
    effect = blood_spawnDrip(&desc, 0, owner, list);
    return effect;
}

/* Randomly spawns a particle at (x, y, z): 15% nothing, 10% a random-direction one (blood_spawnSprayDripSplash),
 * 75% one moving against (dirX, dirY, dirZ) (blood_spawnSprayDripDrop). emitter[0xC] (EffectHeader.owner) is passed through. */
void blood_emitSprayDripParticle(f32 x, f32 y, f32 z, f32 dirX, f32 dirY, f32 dirZ, u8 *emitter) {
    Vec3f pos;
    f32 roll;

    pos.x = x;
    pos.y = y;
    pos.z = z;
    roll = math_randomFloat();
    if (roll < 0.15000000596f) {
        return;
    }
    if (roll < 0.25f) {
        u8 hitsFloor;

        roll = math_randomFloat();
        hitsFloor = (roll > 0.0f) ? 1 : 0; // matching: a plain `roll > 0.0f` compiles differently
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 49): byte 0xC is EffectHeader.owner at 32 bits (by reading) */
        blood_spawnSprayDripSplash(&pos, hitsFloor, emitter[(int)(size_t)&((EffectHeader *)0)->owner]);
#else
        blood_spawnSprayDripSplash(&pos, hitsFloor, emitter[0xC]);
#endif
    } else {
        s32 hitsFloor;

        roll = math_randomFloat();
        hitsFloor = (roll > 0.8050000668f) ? 1 : 0;
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 49): byte 0xC is EffectHeader.owner at 32 bits (by reading) */
        blood_spawnSprayDripDrop(&pos, dirX, dirY, dirZ, hitsFloor, emitter[(int)(size_t)&((EffectHeader *)0)->owner]);
#else
        blood_spawnSprayDripDrop(&pos, dirX, dirY, dirZ, hitsFloor, emitter[0xC]);
#endif
    }
}

/* Spawns a particle at pos moving against (dirX, dirY, dirZ), with randomized parameters. */
void blood_spawnSprayDripDrop(Vec3f *pos, f32 dirX, f32 dirY, f32 dirZ, s32 hitsFloor, u8 owner) {
    f32 factor;
    Vec3f velocity;
    f32 size;
    u32 rand2;
    u32 rand1;
    f32 rand0;

    factor = 0.1030000076f;
    velocity.x = -dirX * factor;
    velocity.y = -dirY * factor;
    velocity.z = -dirZ * factor;
    rand0 = math_randomFloat();
    rand1 = math_random();
    rand2 = math_random();
    size = math_randomFloat() * 219.0f + 77.0f;
    // matching: the rodata holds -1.045f, so this is an add of a negative literal, not a sub
    particle_spawnSteamParticle(pos, &velocity, 0, rand0 * 0.6020000577f + -1.045000076f, rand1 % 31 + 60, rand2 % 101 + 155,
                  size, (u8)hitsFloor, 1.0f, 1.0f, 0, 0, 1, 0, owner, 1);
}

/* Spawns a particle at pos moving in a random direction at a random speed, with randomized parameters.
 * math_cosBinAngleMasked is cos() over a 256-step circle, so cos(a - 0x40) is sin(a). */
void blood_spawnSprayDripSplash(Vec3f *pos, u8 hitsFloor, u8 owner) {
    u32 phase; // matching: passing yaw - 0x40 through a u32 temp is needed for identical bytes
    Vec3f velocity;
    u8 yaw;
    u8 pitch;
    f32 horizontal;
    f32 yawCos;
    f32 yawSin;
    f32 pitchCos;
    f32 pitchSin;
    f32 speed;

    yaw = math_random() & 0xFF; // matching: the redundant mask is needed for identical bytes
    pitch = (math_random() & 0x7F) - 0x3F;
    yawCos = math_cosBinAngleMasked(yaw);
    phase = yaw - 0x40;
    yawSin = math_cosBinAngleMasked(phase);
    pitchCos = math_cosBinAngleMasked(pitch);
    pitchSin = math_cosBinAngleMasked(pitch - 0x40);
    speed = (math_randomFloat() * 80.0f + 20.0f) * 0.1000000015f;
    horizontal = speed * pitchCos;
    velocity.x = horizontal * yawSin;
    velocity.y = -speed * pitchSin;
    velocity.z = horizontal * yawCos;
    {
        f32 rand3;
        u32 rand2;
        u32 rand1;
        f32 rand0;

        rand0 = math_randomFloat();
        rand1 = math_random();
        rand2 = math_random();
        rand3 = math_randomFloat();
        particle_spawnSplash(pos, &velocity, rand0 * 0.4060000181f + 0.2100000083f, rand1 % 41 + 60, rand2 % 101 + 155,
                      rand3 * 4.0f + 3.100000143f, math_random() % 5 + 3, hitsFloor, 1.0f, 1.0f, 0, 0, 0, 16, 15, 0,
                      owner, 1);
    }
}

/* Spawns a ground burst effect around obj: one particle_spawnSplashSprayAtAngles burst, 7-12 scattered
 * particle_spawnKindEmitter / particle_spawnSquash particles on the ground, and a blood_spawnGrowingParticle effect under obj. */
void blood_spawnGroundBurst(Actor *obj, u8 owner, s32 list) {
    CollisionHit ground;
    SplashSpraySpec burst;
    s32 count;
    Vec3f probe;
    f32 pos[3];    // matching: pos and center stay f32[3] (a Vec3f changes IDO's schedule); passed as Vec3f below
    f32 center[3];
    Vec3f centerProbe;
#if VERSION >= VERSION_US
    f32 unused[15]; // matching: unused, pads the frame to the original 0x160 bytes
    u32 randA;
    u32 randB;
    f32 randF1;
    f32 randF2;
    volatile u32 angle; // matching: volatile forces the spill to sp+0x6C between the two calls
#endif

    if (obj == NULL) {
        return;
    }
    collision_initHitFromObject(&ground, obj);
// matching: the unused labels lbD/lbA/lbC/lbB/lbl split basic blocks; without them uopt
// register-allocates far more (callee-saved $f22-$f30, s5/s6) and the frame grows
lbD:
    burst.spray.pos.x = obj->xpos;
    burst.spray.pos.y = obj->ypos;
    burst.spray.pos.z = obj->zpos;
    burst.spray.scaleBase = 5.079999924f;
    burst.spray.countBase = 10;
    burst.spray.countRange = 0;
    burst.angles.yawRange = 255;
    burst.angles.pitchBase = -63;
    burst.angles.yawBase = 0;
    burst.angles.pitchRange = 45;
    burst.spray.itemCountBase = 3;
    burst.spray.itemCountRange = 2;
    burst.spray.lifeBase = 40;
    burst.spray.lifeRange = 20;
    burst.spray.alphaBase = 155;
    burst.spray.alphaRange = 100;
    burst.spray.fadeStart = 16;
    burst.spray.fadeRate = 15;
    burst.spray.material = 0;
    burst.spray.kind = 0;
    burst.spray.scaleRange = 3.019999981f;
    burst.spray.sizeBase = 0.807000041f;
    burst.spray.sizeRange = 0.7010000348f;
    burst.spray.speedBase = 18.0f;
    burst.spray.speedRange = 11.80000019f;
    burst.spray.burstChance = 0.5f;
    particle_spawnSplashSprayAtAngles(&burst.angles, &burst.spray, &ground, 255, 1);
lbA:
    count = (math_random() % 6) + 7;
    probe.y = obj->ypos + 100.0f;
    while (count != 0) {
#if VERSION >= VERSION_US
        angle = math_random();
        math_dirFromBinAngleXZ((u8)angle, (math_randomFloat() * 59.0f) + 90.0f, &pos[0], &pos[2]);
#else
        math_dirFromBinAngleXZ((u8)math_random(), (math_randomFloat() * 59.0f) + 90.0f, &pos[0], &pos[2]);
#endif
lbC:
        pos[0] += obj->xpos;
        pos[2] += obj->zpos;
        probe.x = pos[0];
        probe.z = pos[2];
        if (collision_probeFloorSurfABSet0Cached(&probe, 0, obj->ypos - 500.0f, &ground) == 0 || ground.source == 3) {
            return;
        }
        pos[1] = ground.height;
        pos[1] += 10.0f;
        if (math_random() & 1) {
            particle_spawnKindEmitter(0, (math_randomFloat() * 4.5f) + 15.0f, (math_randomFloat() * 100.0f) + 155.0f,
                          &ground.tri, (Vec3f *)pos, 100, 0, 1, 0, owner, list);
        } else {
            particle_spawnSquash(0, (math_randomFloat() * 5.900000095f) + 6.099999905f, (math_randomFloat() * 100) + 155, // matching: int 100/155 here, float literals change allocation
                          (Vec3f *)pos, 1, owner, list);
        }
        count--;
    }
lbB:
#if VERSION < VERSION_US
    /* Debug: the growing pool only on an energetic object or in multiplayer; otherwise a decal and two pulses. */
    if (obj->energy != 0 || gIsMultiplayer) {
#endif
    center[0] = obj->xpos;
    center[1] = obj->ypos;
    center[2] = obj->zpos;
    centerProbe.x = center[0];
    centerProbe.y = center[1] + 100.0f;
    centerProbe.z = center[2];
    if (collision_probeFloorSurfABSet0Cached(&centerProbe, 0, center[1] - 500.0f, &ground) == 0 || ground.source == 3) {
        return;
    }
    center[1] = ground.height;
    center[1] += 10.0f;
#if VERSION >= VERSION_US
    randF1 = math_randomFloat();
    randF2 = math_randomFloat();
    randA = math_random();
    randB = math_random();
    blood_spawnGrowingParticle(((randF1 * 30.0f) + 90.0f) * 0.001000000047f,
                  ((randF2 * 103.0f) + 103.0f) * 9.999999747e-06f,
                  (randA % 101) + 155, (randB % 101) + 100,
                  (math_random() % 56) + 70, &ground.tri, (Vec3f *)center, 0, 1, owner, list);
#else
    blood_spawnGrowingParticle(((math_randomFloat() * 30.0f) + 90.0f) * 0.001000000047f,
                  ((math_randomFloat() * 103.0f) + 103.0f) * 9.999999747e-06f,
                  (math_random() % 101) + 155, (math_random() % 101) + 100,
                  (math_random() % 56) + 70, &ground.tri, (Vec3f *)center, 0, 1, owner, list);
#endif
#if VERSION < VERSION_US
    } else {
        f32 decalPos[3];
        Vec3f decalProbe;
        Vec3f pulsePos;
        Vec3f pulseVel;
        Vec3f pulseRot;
        Vec3f pulseRotVel;

        math_dirFromBinAngleXZ(obj->langle >> 8, -60.0f, &decalPos[0], &decalPos[2]);
        decalPos[0] += obj->xpos;
        decalPos[1] = obj->ypos;
        decalPos[2] += obj->zpos;
        decalProbe.x = decalPos[0];
        decalProbe.y = decalPos[1] + 100.0f;
        decalProbe.z = decalPos[2];
        if (collision_probeFloorSurfABSet0Cached(&decalProbe, 0, decalPos[1] - 500.0f, &ground) == 0 || ground.source == 3) {
            return;
        }
        decalPos[1] = ground.height;
        decalPos[1] += 10.0f;
        blood_spawnSurfaceDecal(((math_randomFloat() * 100.0f) + 500.0f) * 0.1f, (math_random() % 101) + 155,
                      (math_random() % 101) + 100, -1, 0x40 - (obj->langle >> 8), &ground.tri, decalPos, owner, list);
        pulsePos.x = obj->xpos;
        pulsePos.y = obj->floorY + 50.0f;
        pulsePos.z = obj->zpos;
        math_dirFromBinAngles((u8)math_random(), (math_random() % 54) - 63, ((math_randomFloat() * 1519.0f) + 512.0f) * 0.01f,
                      &pulseVel);
        pulseRot.x = math_randomFloat() * 360.0f;
        pulseRot.y = math_randomFloat() * 360.0f;
        pulseRot.z = math_randomFloat() * 360.0f;
        pulseRotVel.x = ((math_randomFloat() * 200.0f) + -100.0f) * 0.1f;
        pulseRotVel.y = 0.0f;
        pulseRotVel.z = ((math_randomFloat() * 200.0f) + -100.0f) * 0.1f;
        particle_spawnPulse(&pulsePos, &pulseVel, ((math_randomFloat() * 295.0f) + 404.0f) * 0.001f, &pulseRot, &pulseRotVel,
                      ((math_randomFloat() * 742.0f) + -1449.0f) * 0.001f, 300, 0xFF, 0xFF,
                      ((math_randomFloat() * 301.0f) + 324.0f) * 0.001f, 3, 1, owner, list);
        math_dirFromBinAngles((u8)math_random(), (math_random() % 54) - 63, ((math_randomFloat() * 1519.0f) + 512.0f) * 0.01f,
                      &pulseVel);
        pulseRot.x = math_randomFloat() * 360.0f;
        pulseRot.y = math_randomFloat() * 360.0f;
        pulseRot.z = math_randomFloat() * 360.0f;
        pulseRotVel.x = ((math_randomFloat() * 200.0f) + -100.0f) * 0.1f;
        pulseRotVel.y = 0.0f;
        pulseRotVel.z = ((math_randomFloat() * 200.0f) + -100.0f) * 0.1f;
        particle_spawnSoundPulse(&pulsePos, &pulseVel, ((math_randomFloat() * 295.0f) + 404.0f) * 0.001f, &pulseRot,
                      &pulseRotVel, ((math_randomFloat() * 742.0f) + -1449.0f) * 0.001f, 300, 0xFF, 0xFF,
                      ((math_randomFloat() * 301.0f) + 324.0f) * 0.001f, 3, 1, owner, list);
        obj->noshove |= 0x1000000;
    }
#endif
lbl:;
}

/* Attaches emitter 10 (blood_emitImpactDrop) to bone 1 of `actor` for 320 frames. */
void *blood_attachImpactDrip(Actor *actor, u8 owner, s32 list) {
    void *result;
    BloodDripDesc desc;

    if (actor == NULL) {
        return NULL;
    }
    effect_sendActorEventToType(OBJ_TYPE_28, actor, MSG_16);
    desc.target[0] = 0;
    desc.target[1] = 0;
    desc.ownerId = actor->unique_id;
    desc.owner = actor;
    desc.bone = 1;
    desc.offset.x = 0.0f;
    desc.offset.y = 0.0f;
    desc.offset.z = 0.0f;
    desc.radius = 9.800000191f;
    desc.rate = 0.1430000067f;
    desc.flags = 6; /* ON_BONE | LIFETIME (see game/Effects/Blood/blood.c) */
    desc.lifetime = 320;
    desc.emitter = 10;
    desc.callback = -1;
    desc.handlerSet = 9;
    result = blood_spawnDrip(&desc, 0, owner, list);
    return result;
}

/* Emitter callback 10 (gBloodDripEmitters): spawns one particle at (x, y, z) pushed against the
 * emitter's movement (dx, dy, dz). */
void blood_emitImpactDrop(f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz, EffectHeader *emitter) {
    Vec3f position;

    position.x = x;
    position.y = y;
    position.z = z;
    blood_spawnImpactDrop(&position, dx, dy, dz, emitter->owner);
}

/* Spawns one randomised particle_spawnSteamParticle particle at `position`, moving at -0.13 * (dx, dy, dz). */
void blood_spawnImpactDrop(Vec3f *position, f32 dx, f32 dy, f32 dz, u8 owner) {
    f32 factor = 0.13000001f;
    Vec3f velocity;
    u8 hitsFloor;

    velocity.x = -dx * factor;
    velocity.y = -dy * factor;
    velocity.z = -dz * factor;
    hitsFloor = (math_random() & 1) ? 1 : 0;
    particle_spawnSteamParticle(position, &velocity, 0,
                  math_randomFloat() * 0.126f + -0.702f,
                  (math_random() & 0xF) + 10,
                  math_random() % 45 + 137,
                  math_randomFloat() * 202.0f + 142.0f,
                  hitsFloor, 1.7f, 1.7f, 0, 0, 1, 0,
                  owner, 1);
}
