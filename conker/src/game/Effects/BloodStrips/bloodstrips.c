#include <ultra64.h>
#include "effects.h"
#include "conker/blood.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/particle.h"

/* matching: no header declares particle_spawnKindSprite (steam.c): blood.c was compiled with another view */
SteamParticle *particle_spawnKindSprite(s32 kind, f32 *pos, f32 *vel, f32 size, f32 scaleRate, f32 drag, f32 gravity, s16 lifetime,
                             u8 alpha, s16 fadeFrames, s16 fadeStep, u8 spin, u8 owner, s32 list);

/*
 * Attaches two mirrored blood_spawnStrip effects (unk8 13 and 12) to `owner`, lasting `duration`,
 * or 300 when `duration` is 0.
 */
void blood_attachMirroredStrips(Actor *owner, s16 duration, u8 arg2, s32 arg3) {
    BloodStripDesc desc;

    if (owner == NULL) {
        return;
    }

    effect_sendActorEventToType(OBJ_TYPE_29, owner, MSG_12);

    desc.ownerId = owner->unique_id;
    desc.owner = owner;
    desc.bone = 13;
    desc.offsetA.x = 2.0f;
    desc.offsetA.y = 0.0f;
    desc.offsetA.z = 34.0f;
    desc.offsetB.x = -15.0f;
    desc.offsetB.y = 0.0f;
    desc.offsetB.z = 34.0f;
    desc.flags = 0;
    desc.sampleCallback = -1;
    desc.emitCallback = 1;
    desc.rateCallback = -1;
    desc.rate = 0.4720000327f;
    desc.mode = 2;
    desc.updateCallback = -1;

    if (duration != 0) {
        desc.lifetime = duration;
        desc.flags = 2;
    } else {
        desc.lifetime = 300;
    }

    desc.duration = math_random() % 66U + 35;
    desc.pause = math_random() % 26U + 25;
    /* port: this routine never writes desc.sound, and blood_spawnStrip copies it into both strips.
       blood_destroyStrip and blood_freeStrip call sound_stop when it is not 0. The N64's two bytes are
       stale stack bytes, a STALE read (question 69, site 10). No code writes them between the two calls,
       so one read serves both */
#ifdef NATIVE_PORT
    {
        extern void port_staleBytes(unsigned site, unsigned char *bytes, unsigned size);
        unsigned char stale[2]; /* the N64 bytes of desc.sound */

        port_staleBytes(10, stale, sizeof(stale));
        desc.sound = (u16)(stale[0] << 8 | stale[1]);
    }
#endif
    blood_spawnStrip(&desc, 0);

    desc.bone = 12;
    desc.offsetA.x = -2.0f;
    desc.offsetA.y = 0.0f;
    desc.offsetA.z = 34.0f;
    desc.offsetB.x = 15.0f;
    desc.offsetB.y = 0.0f;
    desc.offsetB.z = 34.0f;

    desc.duration = math_random() % 66U + 35;
    desc.pause = math_random() % 26U + 25;
    blood_spawnStrip(&desc, 0);
}

/* Spawns one particle_spawnKindSprite particle at `from`, moving towards `to` with randomized size and lifetime. */
#ifdef NATIVE_PORT /* port: phase 6, callback parameter class (question 49): gBloodStripEmitCallbacks passes an f32 fifth argument (unused here); on x86-64 an s32 there makes task the sixth integer register (by reading) */
void blood_emitMirroredStripParticle(f32 *from, f32 *to, s32 arg2, s32 arg3, f32 arg4, EffectHeader *task) {
#else
void blood_emitMirroredStripParticle(f32 *from, f32 *to, s32 arg2, s32 arg3, s32 arg4, EffectHeader *task) {
#endif
    f32 vel[3];
    s16 fadeTime;
    s32 lifetime;
    f32 rand2;
    f32 rand1;
    f32 rand0;

    vel[0] = (to[0] - from[0]) * 0.407f;
    vel[1] = (to[1] - from[1]) * 0.407f;
    vel[2] = (to[2] - from[2]) * 0.407f;
    fadeTime = math_random() % 31U + 42;
    rand0 = math_randomFloat();
    rand1 = math_randomFloat();
    rand2 = math_randomFloat();
    lifetime = math_random() % 101U + 155;
    particle_spawnKindSprite(0, from, vel, rand0 * 70.0f + 30.0f, rand1 * 0.020000001f + 1.0400001f, 1.0f,
                  rand2 * 0.194f + -0.35000002f, fadeTime, lifetime, fadeTime, 255 / fadeTime, 1, task->owner,
                  task->kind);
}
