#include <ultra64.h>
#include "version.h"
#include "structs.h"

/* This unit's .bss, defined before the headers declare it (see init/Sched/SchedInit/schedinit.c). */
u8 gDaylight;

#include <math.h>
#include "conker/attach.h"
#include "conker/beam.h"
#include "conker/collision.h"
#include "conker/cutscene.h"
#include "conker/effect.h"
#include "conker/env.h"
#include "conker/flamethrower.h"
#include "conker/game.h"
#include "conker/gfx.h"
#include "conker/level.h"
#include "conker/light.h"
#include "conker/math.h"
#include "conker/music.h"
#include "conker/particle.h"
#include "conker/sight.h"
#include "conker/sound.h"
#include "libc/string.h"

/* Update callbacks per LightEffect.update; 0 ends the effect. The callbacks take the effect
 * under their own types. */
static s32 (*gLightEffectUpdates[])() = {
    light_updateDebugScale, light_updatePulse, light_updateJitter, light_updateMounted,
    light_updateFlicker, light_followActor, light_updateBeam, light_updateLampParticleLight,
    light_updateLampLight, light_updateSeqTrack, light_updateAtActor, light_updateColourCycleEffect,
    light_updateCycle, light_updateLightning, light_updateTracking, light_updateOneShotPulse,
    light_updateColourAnimFollow, light_updateObjectPulse, light_updateActorFlicker, effect_updateGroundFlash,
    light_updateFlash, light_updateTransformed, effect_placeSwayLight, light_updateSwing,
};

/* Event handlers per LightEffect.lightType (light_handleEffectEvent). Declared without a prototype: the caller
 * passes the effect only, the handlers take the event too. */
static void (*gLightEffectEventHandlers[])() = {
    NULL, NULL, NULL, NULL,
    NULL, NULL, NULL, NULL,
    NULL, NULL, NULL, NULL,
    NULL, NULL, NULL, NULL,
    light_handleAttachEvent, light_handleBeamEvent, NULL, NULL,
    NULL, light_handleActorEvent, NULL, NULL,
    NULL, NULL, NULL, NULL,
    NULL, NULL, NULL, light_handleTrackingEvent,
    NULL, NULL, NULL, light_handleSwitchEvent,
    light_handleInvertedSwitchEvent, effect_handleAnchorLightEvent, NULL, light_handleFlashEvent,
    NULL, NULL,
};

/* Callbacks of bone-attached lights (LightAttach.callback). Declared without a prototype: the
 * callbacks take the effect under their own types. */
static s32 (*gLightAttachCallbacks[])() = { light_updateAttachedPulse, effect_setLightBySwapTexture, attach_disableLightWithoutExpression, sight_updateStatusLight };

/* Destroy and free handlers per LightEffect.lightType (light_destroyEffect, light_freeEffect) */
static void (*gLightEffectDestroyHandlers[])(LightEffect *) = {
    light_defaultDestroy, light_defaultDestroy, light_defaultDestroy, light_defaultDestroy,
    light_defaultDestroy, light_defaultDestroy, light_defaultDestroy, particle_destroyBeamEndPoint,
    light_defaultDestroy, light_defaultDestroy, light_defaultDestroy, light_defaultDestroy,
    light_defaultDestroy, light_defaultDestroy, light_defaultDestroy, light_defaultDestroy,
    light_destroyAttached, light_destroyBeam, light_defaultDestroy, light_defaultDestroy,
    light_defaultDestroy, light_defaultDestroy, light_defaultDestroy, light_defaultDestroy,
    light_defaultDestroy, light_defaultDestroy, light_defaultDestroy, light_defaultDestroy,
    light_defaultDestroy, light_defaultDestroy, light_defaultDestroy, light_defaultDestroy,
    light_defaultDestroy, beam_destroyFlash, flamethrower_destroyFlameLight, light_defaultDestroy,
    light_defaultDestroy, effect_destroyAnchorLight, light_defaultDestroy, light_defaultDestroy,
    light_defaultDestroy, light_defaultDestroy,
};
static void (*gLightEffectFreeHandlers[])(LightEffect *) = {
    light_defaultFree, light_defaultFree, light_defaultFree, light_defaultFree,
    light_defaultFree, light_defaultFree, light_defaultFree, particle_freeBeamEndPoint,
    light_defaultFree, light_defaultFree, light_defaultFree, light_defaultFree,
    light_defaultFree, light_defaultFree, light_defaultFree, light_defaultFree,
    light_freeAttached, light_freeBeam, light_defaultFree, light_defaultFree,
    light_defaultFree, light_defaultFree, light_defaultFree, light_defaultFree,
    light_defaultFree, light_defaultFree, light_defaultFree, light_defaultFree,
    light_defaultFree, light_defaultFree, light_defaultFree, light_defaultFree,
    light_defaultFree, beam_freeFlash, flamethrower_freeFlameLight, light_defaultFree,
    light_defaultFree, particle_freeAnchorEmitterSprite, light_defaultFree, light_defaultFree,
    light_defaultFree, light_defaultFree,
};

/* Payload event handlers of actor-following lights (LightActorRef.eventHandler); beam_actorBoundMessage takes
 * the effect and the event as its own types. */
static void (*gLightActorEventHandlers[])(LightEffect *, ActorEvent *, u8) = { NULL, beam_actorBoundMessage, NULL };

/* State change callbacks of cycling lights (LightCycle). Declared without a prototype: the caller
 * passes the state too. */
static void (*gLightCycleCallbacks[])() = { light_cycleSetObjectFlag, light_cycleClearObjectFlag };

/* Update callbacks of tracking lights (LightTrack.callback). Declared without a prototype: the caller
 * passes no argument. */
static s32 (*gLightTrackCallbacks[])() = { effect_isLightTrackOwnerValid };

/* Event handlers of tracking lights (LightTrack.handler) */
static void (*gLightTrackEventHandlers[])(LightEffect *effect, s32 arg1, u8 eventId) = { NULL };

/* Event handlers of bone-attached and beam lights (LightAttach.eventHandler, LightBeam.eventHandler).
 * Declared without a prototype: the callers pass the effect only. */
static void (*gLightAttachEventHandlers[])() = { NULL, light_handleActorRefEvent };
static void (*gLightBeamEventHandlers[])() = { NULL, light_handleBeamToggleEvent };

/* Creates a light at `position` and an effect instance (with `size` bytes of payload) that owns it. */
LightEffect *light_createWithEffect(LightEffectHeader *header, Vec3i *position, s32 radius, s32 r, s32 g, s32 b, u8 lightMask, u8 disabled, s32 size, u8 owner, s32 list) {
    LightEffect *effect;
    PointLight *light;

    effect = NULL;
    light = light_createPointLight(position->x, position->y, position->z, radius, r, g, b, lightMask, disabled, 0);
    if (light != NULL) {
        effect = light_createEffect(header, light, size, owner, list);
        if (effect != NULL) {
            effect->flags |= 2;
#if VERSION >= VERSION_US
        } else {
            light_freePointLight(light);
#endif
        }
    }
    return effect;
}

/* Allocates an effect instance (0x18-byte header plus `size` bytes of payload) for a light. */
LightEffect *light_createEffect(LightEffectHeader *header, PointLight *light, s32 size, u8 owner, s32 list) {
#if VERSION >= VERSION_US
#ifdef NATIVE_PORT /* port: phase 6, literal size: the size of a LightEffect, which holds pointers: it grows with the struct at 64 bits (0x18 bytes at 32 bits) */
    LightEffect *effect = effect_newObject(OBJ_TYPE_35, list, size + 0x18 + (sizeof(LightEffect) - 0x58), 1, owner, 1);
#else
    LightEffect *effect = effect_newObject(OBJ_TYPE_35, list, size + 0x18, 1, owner, 1);
#endif
#else
    LightEffect *effect = effect_newObject(OBJ_TYPE_35, list, size + 0x18, 1, owner);
#endif

    if (effect == NULL) {
        return NULL;
    }
    memcpy(&effect->flags, header, sizeof(LightEffectHeader));
    effect->light = light;
    return effect;
}

/* Per-frame update: counts down the lifetime and runs the update callback; removes the effect when either ends. */
void light_updateEffect(LightEffect *effect) {
    s32 pad; // matching: unused stack slot keeps the original frame size
    u8 done = FALSE;

    if (effect->flags & 1) {
        effect->lifetime -= gFrameTicks;
        if (effect->lifetime < 0) {
            done = TRUE;
        }
    }
    if (!done && effect->update != -1 && ((s32 (*)(LightEffect *))gLightEffectUpdates[effect->update])(effect) == 0) {
        done = TRUE;
    }
    if (done) {
        effect_destroyObject(effect);
    }
}

/* Event handler: events 0x17-0x22 addressed to this effect's type toggle or remove it; others go to the type's handler. */
void light_handleEffectEvent(void *obj, u8 *message, u8 event) {
    LightEffect *effect = obj;
    void (*handler)();
    Vec3f position;

    switch (event) {
    case STREAM_EVENT_START:
    case STREAM_EVENT_STOP:
    case MSG_1C:
    case MSG_1F:
    case MSG_22:
        // matching: a byte-array read of unk12 makes IDO load *message first
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 49): byte 0x12 is LightEffect.lightType at 32 bits (by reading) */
        if (*message != ((u8 *)effect)[(int)(size_t)&((LightEffect *)0)->lightType]) {
#else
        if (*message != ((u8 *)effect)[0x12]) {
#endif
            return;
        }
        switch (event) {
        case MSG_00:
            break;
        case STREAM_EVENT_START:
            effect->light->disabled = 0;
            break;
        case STREAM_EVENT_STOP:
            effect->light->disabled = 1;
            break;
        case MSG_1C:
            position.x = effect->light->x;
            position.y = effect->light->y;
            position.z = effect->light->z;
            light_playRandomSound(16000, 0, 0, 0, &position, 500, 1000);
            return;
        case MSG_1F:
            effect->update = 11;
            effect->light->disabled = 0;
            break;
        case MSG_22:
            effect_destroyObject(effect);
            return;
        }
        break;
    default:
        handler = gLightEffectEventHandlers[effect->lightType];
        if (handler != NULL) {
            /* port: the handlers also take the message and the event, which the N64 leaves in a1 and a2 (question 66) */
#ifdef NATIVE_PORT
            ((void (*)(LightEffect *, u8 *, u8))handler)(effect, message, event);
#else
            handler(effect);
#endif
        }
        break;
    }
}

/* Sets the light's intensity from the "scale" debug value. */
s32 light_updateDebugScale(LightEffect *effect) {
#if VERSION >= VERSION_US
    effect->light->radius = math_debugTunable(0, "scale", 0, 0xFF, 0xFF, "../Effects/Light/light.c", 575);
#else
    effect->light->radius = math_debugTunable(0, "scale", 0, 0xFF, 0xFF, "../Effects/Light/light.c", 569);
#endif
    return 1;
}

/* Light effect parameter tables, indexed by effect kind; the rest follow light_playRandomSound. */
static const f32 gLightMountOffset[3] = { 0.0f, -415.0f, 0.0f };
static const f32 gLightFlickerPeaks[9] = { 70.0f, 38.0f, 70.0f, 55.0f, 50.0f, 80.0f, 140.0f, 70.0f, 34.0f };

s32 light_updatePulse(LightEffect *effect) {
    light_applyPulse(&effect->data.pulse, effect);
    return 1;
}

s32 light_updateJitter(LightEffect *effect) {
    light_applyJitter(effect, &effect->data.jitter);
    return 1;
}

/* Places the light at the point (0, -415, 0) in the mount's rotated and translated frame. */
s32 light_updateMounted(LightEffect *effect) {
    WorldObject **mount;
    union {
        MtxF mf;
        s64 align;
    } mtx;
    f32 z;
    f32 y;
    f32 x;

    mount = &effect->data.mount;
    math_mtxRotateRPYF(mtx.mf, (*mount)->t, (*mount)->u, (*mount)->v);
    mtx.mf[3][0] = (*mount)->x;
    mtx.mf[3][1] = (*mount)->y;
    mtx.mf[3][2] = (*mount)->z;
    math_transformPoint(mtx.mf, gLightMountOffset[0], gLightMountOffset[1], gLightMountOffset[2], &x, &y, &z);
    effect->light->x = x;
    effect->light->y = y;
    effect->light->z = z;
    return 1;
}

s32 light_updateFlicker(LightEffect *effect) {
    LightFlicker *flicker = &effect->data.flicker;

    if (flicker->count != 0) {
        if (flicker->delay < 0.0f) {
            flicker->level += flicker->rate * gFrameDelta;
            if (flicker->peak < flicker->level) {
                flicker->level = flicker->peak;
                flicker->count--;
                if (flicker->count != 0) {
                    light_startFlicker(&flicker->level, &flicker->peak, &flicker->rate, &flicker->delay, effect);
                }
            }
        } else {
            flicker->delay -= gFrameDelta;
        }
    } else if (math_randomFloat() < 0.005000000354f) {
        flicker->count = (math_random() % 5U) + 1;
        light_startFlicker(&flicker->level, &flicker->peak, &flicker->rate, &flicker->delay, effect);
    }
    effect->light->radius = flicker->level;
    return 1;
}

/* Starts one flicker: drops to dark, picks a ramp rate and delay, and optionally plays a sound at the light. */
void light_startFlicker(f32 *intensity, f32 *peak, f32 *rate, f32 *delay, LightEffect *effect) {
    s32 pad0; // matching: unused stack slot
    Vec3f position;
    s32 pad1; // matching: unused stack slot

    *intensity = 0.0f;
    *rate = *peak / ((math_randomFloat() * 12.0f) + 8.0f);
    *delay = (math_randomFloat() * 28.0f) + 1.0f;

    position.x = effect->light->x;
    position.y = effect->light->y;
    position.z = effect->light->z;

    if (effect->data.flicker.sound) {
        light_playRandomSound(25000, 0, 0, 0, &position, 500, 1500);
    }
}

/* Creates a light that follows `actor` (see light_followActor). */
LightEffect *light_createAttached(Actor *actor, u8 bone, const Vec3f *offset, u8 flags, s16 lifetime, s32 radius, s32 r, s32 g, s32 b, s32 arg9, s32 argA, s8 callback, s32 extraSize, u8 eventHandler, u8 owner, s32 list) {
    LightEffect *effect;
    LightEffectHeader header;
    LightAttach attach;
    Vec3i position;

    if (actor == NULL) {
        return NULL;
    }

    header.flags = flags;
    header.update = 5;
    header.lifetime = lifetime;
    header.lightType = 16;

    attach.actor = actor;
    attach.actorId = actor->unique_id;
    attach.bone = bone;
    attach.offset = *offset;

    position.x = 0;
    position.y = 0;
    position.z = 0;

    attach.callback = callback;
    attach.eventHandler = eventHandler;

    effect = light_createWithEffect(&header, &position, radius, r, g, b, 0xFF, 0, extraSize + sizeof(LightAttach), owner, list);
    if (effect != NULL) {
        memcpy(&effect->data, &attach, sizeof(LightAttach));
    }
    return effect;
}

/* Moves the light to its actor (or the bone point); returns 0 once the actor is gone. */
s32 light_followActor(LightEffect *effect) {
    u8 result;
    s8 callback;
    LightAttach *attach;
    Actor *actor;

    actor = effect->data.attach.actor;
    result = 1;
    attach = &effect->data.attach;
    if (actor->type == ACTOR_TYPE_NONE) {
        return 0;
    }
    if (actor->unique_id != attach->actorId) {
        return 0;
    }
#if VERSION >= VERSION_US
    if (actor->ob_matrix_ptr != NULL && (actor->cullMask & 0xF) != 0xF) {
#else
    if (actor->ob_matrix_ptr != NULL) {
#endif
        Vec3f position;

        math_transformOffset(&attach->offset, &position, actor->ob_matrix_ptr[attach->bone]);
        effect->light->x = position.x;
        effect->light->y = position.y;
        effect->light->z = position.z;
    } else {
        effect->light->x = actor->xpos;
        effect->light->y = actor->ypos;
        effect->light->z = actor->zpos;
    }
    callback = attach->callback;
    if (callback != -1) {
        result = gLightAttachCallbacks[callback](effect);
    }
    return result;
}

/* Creates a beam light on `actor` (see light_updateBeam). */
LightEffect *light_createBeam(Actor *actor, u8 bone, const Vec3f *start, const Vec3f *end, f32 scale, u8 flags, s16 lifetime, s32 radius, s32 r, s32 g, s32 b, u8 fromBone, u8 eventHandler, u8 flagHit, u8 owner, s32 list) {
    LightEffect *effect;
    LightEffectHeader header;
    LightBeam beam;
    Vec3i position;
    s32 flag1;
    s32 flag2;

    if (actor == NULL) {
        return NULL;
    }

    header.flags = flags;
    header.update = 6;
    header.lifetime = lifetime;
    header.lightType = 17;

    beam.actor = actor;
    beam.actorId = actor->unique_id;
    beam.bone = bone;
    beam.start = *start;
    beam.end = *end;
    beam.scale = scale;

    flag1 = fromBone ? 1 : 0;
    flag2 = flagHit ? 2 : 0;
    beam.flags = flag2 | flag1;
    beam.eventHandler = eventHandler;

    position.x = 0;
    position.y = 0;
    position.z = 0;

    effect = light_createWithEffect(&header, &position, radius, r, g, b, 0xFF, 0, sizeof(LightBeam), owner, list);
    if (effect != NULL) {
        memcpy(&effect->data, &beam, sizeof(LightBeam));
    }
    return effect;
}

/* Casts the beam and puts the light where it hits; the light is off and at the actor when nothing is hit. */
s32 light_updateBeam(LightEffect *effect) {
    Actor *actor;
    LightBeam *beam;
    s32 hitType;

    actor = effect->data.beam.actor;
    beam = &effect->data.beam;
    if (actor->type == ACTOR_TYPE_NONE) {
        return 0;
    }
    if (actor->unique_id != beam->actorId) {
        return 0;
    }
#if VERSION >= VERSION_US
    if (actor->ob_matrix_ptr != NULL && (beam->flags & 1) && (actor->cullMask & 0xF) != 0xF) {
#else
    if (actor->ob_matrix_ptr != NULL && (beam->flags & 1)) {
#endif
        Vec3f start;
        Vec3f dir;
        RayHit ray;
        const Vec3f *in[2];
        Vec3f *out[2];

        in[0] = &beam->start;
        in[1] = &beam->end;
        out[0] = &start;
        out[1] = &dir;
        math_transformOffsets(in, out, actor->ob_matrix_ptr[beam->bone], 2);
        {
            f32 length;

            dir.x -= start.x;
            dir.y -= start.y;
            dir.z -= start.z;
            {
                f32 invLength;

                if (math_vec3Normalize(&dir, &dir, &length, &invLength) == 0) {
                    effect->light->x = actor->xpos;
                    effect->light->y = actor->ypos;
                    effect->light->z = actor->zpos;
                    effect->light->radius = 0;
                    effect->light->disabled = 1;
                    return 1;
                }
            }
        }
#if VERSION >= VERSION_US
        collision_castRay(actor, start.x, start.y, start.z, dir.x, dir.y, dir.z, &ray, 0.0f, 0, 0, 1, -1, 0, 0);
#else
        collision_castRay(actor, start.x, start.y, start.z, dir.x, dir.y, dir.z, &ray, 0.0f, 0, 0, 1, -1, 0);
#endif
        hitType = ray.hitType;
        if (hitType == 0) {
            effect->light->x = actor->xpos;
            effect->light->y = actor->ypos;
            effect->light->z = actor->zpos;
            effect->light->radius = 0;
            effect->light->disabled = 1;
            return 1;
        }
        if ((beam->flags & 2) && hitType >= 2) {
            Actor *hit;

            hit = ray.obj;
            if (hit->character_type == MODEL_MECHANICAL_FISH_BOMB) {
                hit->taskint[0] = 1;
            }
        }
        effect->light->x = ray.pos.x;
        effect->light->y = ray.pos.y;
        effect->light->z = ray.pos.z;
        {
            f32 intensity;

            intensity = ray.dist * beam->scale;
            if (intensity > 255.0f) {
                intensity = 255.0f;
            }
            if (intensity < 0.0f) {
                intensity = 0.0f;
            }
            effect->light->radius = intensity;
        }
        effect->light->disabled = 0;
    } else {
        effect->light->x = actor->xpos;
        effect->light->y = actor->ypos;
        effect->light->z = actor->zpos;
        effect->light->radius = 0;
        effect->light->disabled = 1;
    }
    return 1;
}

/* Returns whether `actor` is live and is not `exclude`. */
s32 light_isActorLive(Actor *actor, Actor *exclude) {
    if (actor->type == ACTOR_TYPE_NONE) {
        return 0;
    }
    if (actor->character_type == 0xFF) {
        return 0;
    }
    if (actor == exclude) {
        return 0;
    }
    return 1;
}

LightEffect *light_createPulseBase50(PointLight *light, u8 owner, s32 list) {
    LightEffect *effect;
    LightEffectHeader header;
    LightPulse pulse;

    pulse.base = 50.0f;
    pulse.amplitude = 40.0f;
    pulse.phase = math_randomFloat() * 6.283185482f;

    header.flags = 0;
    header.update = 1;
    header.lifetime = 300;
    header.lightType = 5;

    pulse.speed = 0.1020999998f;

    effect = light_createEffect(&header, light, sizeof(pulse), owner, list);
    if (effect != NULL) {
        memcpy(&effect->data, &pulse, sizeof(pulse));
    }
    return effect;
}

LightEffect *light_createJitterMid20(PointLight *light, u8 owner, s32 list) {
    LightEffect *effect;
    LightEffectHeader header;
    LightJitter jitter;

    jitter.low = 1.0f;
    jitter.target = 1.0f;

    header.flags = 0;
    header.update = 2;
    header.lifetime = 300;
    header.lightType = 6;

    jitter.mid = 20.0f;
    jitter.high = 50.0f;
    jitter.timer = 0.0f;
    jitter.interval = 10.0f;
    jitter.smoothing = 0.2488999963f;
    jitter.level = 127.0f;

    effect = light_createEffect(&header, light, sizeof(jitter), owner, list);
    if (effect != NULL) {
        memcpy(&effect->data, &jitter, sizeof(jitter));
    }
    return effect;
}

LightEffect *light_createMounted(PointLight *light, u8 owner, s32 list) {
    LightEffect *effect;
    LightEffectHeader header;
    WorldObject *mount;

    mount = gfx_findObjectById(249);

    header.flags = 0;
    header.update = 3;
    header.lifetime = 300;
    header.lightType = 8;

    effect = light_createEffect(&header, light, sizeof(mount), owner, list);
    if (effect != NULL) {
        memcpy(&effect->data, &mount, sizeof(mount));
    }
    return effect;
}

LightEffect *light_createPulseBase127(PointLight *light, u8 owner, s32 list) {
    LightEffect *effect;
    LightEffectHeader header;
    LightPulse pulse;

    header.flags = 0;
    header.update = 1;
    header.lifetime = 300;
    header.lightType = 5;

    pulse.base = 127.0f;
    pulse.amplitude = 100.0f;
    pulse.phase = 0.0f;
    pulse.speed = 0.07999999821f;

    effect = light_createEffect(&header, light, sizeof(pulse), owner, list);
    if (effect != NULL) {
        memcpy(&effect->data, &pulse, sizeof(pulse));
    }
    return effect;
}

LightEffect *light_createPulseBase28(PointLight *light, u8 owner, s32 list) {
    LightEffect *effect;
    LightEffectHeader header;
    LightPulse pulse;

    pulse.base = 28.0f;
    pulse.amplitude = 27.0f;
    pulse.phase = math_randomFloat() * 6.283185482f;
    pulse.speed = 0.07660000026f;

    header.flags = 0;
    header.update = 1;
    header.lifetime = 300;
    header.lightType = 5;

    effect = light_createEffect(&header, light, sizeof(pulse), owner, list);
    if (effect != NULL) {
        memcpy(&effect->data, &pulse, sizeof(pulse));
    }
    return effect;
}

/* Creates a flicker effect; `kind` picks the peak intensity from gLightFlickerPeaks. */
LightEffect *light_createFlicker(PointLight *light, u8 sound, u8 kind, u8 type, u8 owner, s32 list) {
    LightEffect *effect;
    LightEffectHeader header;
    LightFlicker flicker;
    f32 peak;

    if (kind < 0) { // matching: always false for a u8, but removing it changes the object
        return NULL;
    }
    if (kind >= 9) {
        return NULL;
    }

    peak = gLightFlickerPeaks[kind];
    flicker.level = peak;
    flicker.rate = 0.0f;
    flicker.delay = 0.0f;
    flicker.peak = peak;
    flicker.count = 0;
    flicker.sound = sound;

    header.flags = 0;
    header.update = 4;
    header.lifetime = 300;
    header.lightType = type;

    effect = light_createEffect(&header, light, sizeof(flicker), owner, list);
    if (effect != NULL) {
        memcpy(&effect->data, &flicker, sizeof(flicker));
    }
    return effect;
}

/* Sends event `event` to every light effect (of type lightType, for the addressed events). */
void light_sendEvent(u8 lightType, u8 event, void *payload) {
    LightEventMsg message;

    message.lightType = lightType;
    message.arg = payload;

    effect_sendEventToType(OBJ_TYPE_35, (s32)&message, event);
}

void light_destroyAttached(LightEffect *effect) {
    effect_detachHandle(effect, effect->data.actorRef.actor);
    light_defaultDestroy(effect);
}

void light_freeAttached(LightEffect *effect) {
    effect_detachHandle(effect, effect->data.actorRef.actor);
    light_defaultFree(effect);
}

void light_destroyBeam(LightEffect *effect) {
    effect_detachHandle(effect, effect->data.actorRef.actor);
    light_defaultDestroy(effect);
}

void light_freeBeam(LightEffect *effect) {
    effect_detachHandle(effect, effect->data.actorRef.actor);
    light_defaultFree(effect);
}

void light_defaultDestroy(LightEffect *effect) {
    effect_defaultDestroy(effect);
}

void light_defaultFree(LightEffect *effect) {
    effect_defaultFree(effect);
}

/* Frees the effect's light if it owns one, then runs the type's handler from gLightEffectDestroyHandlers. */
void light_destroyEffect(LightEffect *effect) {
    if (effect->flags & 2) {
        light_freePointLight(effect->light, effect);
    }
    gLightEffectDestroyHandlers[effect->lightType](effect);
}

/* Frees the effect's light if it owns one, then runs the type's handler from gLightEffectFreeHandlers. */
void light_freeEffect(LightEffect *effect) {
    if (effect->flags & 2) {
        light_freePointLight(effect->light, effect);
    }
    gLightEffectFreeHandlers[effect->lightType](effect);
}

/* Plays one of ten random sounds at `position`. */
void light_playRandomSound(u16 volume, s16 cents, u8 mix, s32 arg3, Vec3f *position, s16 nearDistance, s16 farDistance) {
    const s32 sounds[10] = { 1099, 1100, 1101, 1102, 1103, 1104, 1105, 1106, 1107, 1108 };

    sound_playAt(sounds[math_random() % 10U], volume, cents, mix, arg3, position->x, position->y, position->z, nearDistance, farDistance);
}

/*
 * More light effect tables. They follow light_playRandomSound because its sound list goes before them in the
 * .rodata (game/Particle/AnchorEmitter/anchoremitter.c reads the jitter colour tables gLightJitterLows/67C0/6820 too).
 */
static const Vec3f gLightColourCycleBases[3] = { { 128.0f, 59.5f, 59.5f }, { 187.0f, 59.5f, 59.5f }, { 128.0f, 17.5f, 0.0f } };
static const Vec3f gLightColourCycleAmplitudes[3] = { { 128.0f, 128.0f, 128.0f }, { 68.0f, 59.5f, 59.5f }, { 127.0f, 17.5f, 0.0f } };
static const f32 gLightColourCycleSpeeds[3] = { 0.0f, 0.1273f, 0.1273f };
const f32 gLightJitterLows[24] = {
    0.0f, 1.0f, 3.0f, 20.0f, 10.0f, 10.0f, 35.0f, 2.0f,
    0.0f, 1.0f, 5.0f, 10.0f, 0.0f, 0.0f, 0.0f, 0.0f,
    0.0f, 30.0f, 30.0f, 10.0f, 3.0f, 0.0f, 0.0f, 0.0f,
};
const f32 gLightJitterMids[24] = {
    0.0f, 12.0f, 10.0f, 30.0f, 25.0f, 18.0f, 55.0f, 25.0f,
    14.0f, 8.0f, 30.0f, 70.0f, 10.0f, 15.0f, 80.0f, 18.0f,
    8.0f, 110.0f, 90.0f, 30.0f, 10.0f, 25.0f, 30.0f, 35.0f,
};
const f32 gLightJitterHighs[24] = {
    0.0f, 20.0f, 18.0f, 65.0f, 48.0f, 30.0f, 100.0f, 62.0f,
    60.0f, 19.0f, 60.0f, 255.0f, 50.0f, 40.0f, 255.0f, 44.0f,
    15.0f, 210.0f, 170.0f, 100.0f, 18.0f, 45.0f, 60.0f, 70.0f,
};
static const f32 gLightCycleHighs[5] = { 0.0f, 50.0f, 50.0f, 50.0f, 50.0f };
static const f32 gLightCycleLows[5] = { 0.0f, 15.0f, 15.0f, 15.0f, 15.0f };
static const f32 gLightCycleStartTimes[5] = { 0.0f, 0.0f, 15.5f, 31.0f, 46.5f };
static const f32 gLightCycleLowTimes[5] = { 10.0f, 12.0f, 12.0f, 12.0f, 12.0f };
static const f32 gLightCycleRampTimes[5] = { 10.0f, 25.0f, 25.0f, 25.0f, 25.0f };
static const f32 gLightCycleHighTimes[5] = { 10.0f, 0.0f, 0.0f, 0.0f, 0.0f };
static const f32 gLightningDecays[3] = { 1.0f, 0.165333f, 0.165333f };
static const f32 gLightningWaitMins[3] = { 1.0f, 102.0f, 102.0f };
static const f32 gLightningWaitRanges[3] = { 0.0f, 105.0f, 105.0f };
static const s32 gLightningFlashesMins[3] = { 5, 1, 1 };
static const s32 gLightningFlashesRanges[3] = { 0, 4, 4 };
static const f32 gLightningFlashGapMins[3] = { 1.0f, 6.0f, 6.0f };
static const f32 gLightningFlashGapRanges[3] = { 0.0f, 9.0f, 9.0f };
static const f32 gLightningFlashMins[3] = { 255.0f, 155.0f, 255.0f };
static const f32 gLightningFlashRanges[3] = { 0.0f, 100.0f, 0.0f };
static const f32 gLightPulseBases[14] = {
    127.0f, 25.0f, 40.0f, 80.0f, 85.0f, 90.0f, 60.0f, 87.0f,
    21.0f, 35.0f, 40.0f, 120.0f, 25.0f, 17.5f,
};
static const f32 gLightPulseAmplitudes[14] = {
    126.0f, 24.0f, 40.0f, 40.0f, 55.0f, 60.0f, 30.0f, 43.0f,
    20.0f, 35.0f, 30.0f, 50.0f, 15.0f, 12.5f,
};
static const f32 gLightPulseSpeeds[14] = {
    0.1021f, 0.1021f, 0.1021f, 0.1021f, 0.1021f, 0.1021f, 0.2021f, 0.1021f,
    0.1021f, 0.39999998f, 0.1021f, 0.1021f, 0.1021f, 0.19999999f,
};
static const Vec3f gLightActorPulseOffset = { 0.0f, 35.0f, 73.0f };

/* Creates a light driven by entry `index` of gSeqTrackStates (see light_updateSeqTrack). */
LightEffect *light_createSeqTrack(s32 index, s16 lifetime, u8 owner, s32 list) {
    LightEffect *effect;
    LightEffectHeader header;
    s32 payload;
    Vec3i position;

    payload = index;

    header.flags = 3;
    header.update = 9;
    header.lifetime = lifetime;
    header.lightType = 20;

    position.x = 0;
    position.y = 0;
    position.z = 0;

    effect = light_createWithEffect(&header, &position, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0, sizeof(payload), owner, list);
    if (effect != NULL) {
        memcpy(&effect->data, &payload, sizeof(payload));
    }
    return effect;
}

/* Copies position, colour and intensity (each clamped to 0-255) from the effect's gSeqTrackStates entry to the light. */
s32 light_updateSeqTrack(LightEffect *effect) {
    // matching: the table-address local is needed for IDO's register order
    SeqTrackState **table = gSeqTrackStates;

    if (gCutsceneStates[0] == 1) {
        f32 value;
        SeqTrackState *source = *table + effect->data.index;

        effect->light->x = source->x;
        effect->light->y = source->y;
        effect->light->z = source->z;

        value = (source->unk24 < 0.0f) ? 0.0f : (source->unk24 > 255.0f) ? 255.0f : source->unk24;
        source->unk24 = value;
        effect->light->color[0] = value;

        value = (source->unk28 < 0.0f) ? 0.0f : (source->unk28 > 255.0f) ? 255.0f : source->unk28;
        source->unk28 = value;
        effect->light->color[1] = value;

        value = (source->unk2C < 0.0f) ? 0.0f : (source->unk2C > 255.0f) ? 255.0f : source->unk2C;
        source->unk2C = value;
        effect->light->color[2] = value;

        value = (source->unk18 < 0.0f) ? 0.0f : (source->unk18 > 255.0f) ? 255.0f : source->unk18;
        source->unk18 = value;
        effect->light->radius = value;
    }
    return 1;
}

/* Creates a light at `actor` that stays tied to it (see light_trackActorRef). */
LightEffect *light_createAtActor(Actor *actor, u8 eventHandler, u8 flags, s16 lifetime, s32 radius, s32 r, s32 g, s32 b, u8 owner, s32 list) {
    LightEffect *effect;
    LightEffectHeader header;
    LightActorRef ref;
    Vec3i position;

    if (actor == NULL) {
        return NULL;
    }

    header.flags = flags;
    header.update = 10;
    header.lifetime = lifetime;
    header.lightType = 21;

    ref.actor = actor;
    ref.actorId = actor->unique_id;
    ref.eventHandler = eventHandler;

    position.x = actor->xpos;
    position.y = actor->ypos;
    position.z = actor->zpos;

    effect = light_createWithEffect(&header, &position, radius, r, g, b, 0xFF, 0, sizeof(ref), owner, list);
    if (effect != NULL) {
        memcpy(&effect->data, &ref, sizeof(ref));
    }
    return effect;
}

s32 light_updateAtActor(LightEffect *effect) {
    return light_trackActorRef(effect, &effect->data.actorRef);
}

/* Event handler: drops the effect when its actor is removed and follows actor swaps, then runs the payload's event handler (gLightActorEventHandlers). */
void light_handleActorEvent(LightEffect *effect, ActorEvent *event, u8 eventId) {
    LightActorRef *ref = &effect->data.actorRef;
    void (*handler)(LightEffect *, ActorEvent *, u8);

    if (eventId == MSG_00) {
        if (event->actor == ref->actor || event->u4.actorId == ref->actorId) {
            effect_destroyObject(effect);
        // matching: this label ends a basic block, letting IDO copy the handler load into the branch delay slot
        trailing_label:
            ;
        }
    } else if (eventId == MSG_2D) {
        if (ref->actor == event->actor) {
            ref->actor = event->u4.other;
            ref->actorId = event->otherId;
        } else if (ref->actor == event->u4.other) {
            ref->actor = event->actor;
            ref->actorId = event->actorId;
        }
    }

    handler = gLightActorEventHandlers[effect->data.actorRef.eventHandler];
    if (handler != NULL) {
        handler(effect, event, eventId);
    }
}

LightEffect *light_createJitterMid22(PointLight *light, u8 owner, s32 list) {
    LightEffect *effect;
    LightEffectHeader header;
    LightJitter jitter;

    header.flags = 0;
    header.update = 2;
    header.lifetime = 300;
    header.lightType = 6;

    jitter.low = 15.0f;
    jitter.mid = 22.0f;

    jitter.high = 45.0f;
    jitter.target = 1.0f;
    jitter.timer = 0.0f;
    jitter.interval = 10.0f;
    jitter.smoothing = 0.2488999963f;
    jitter.level = 127.0f;

    effect = light_createEffect(&header, light, sizeof(jitter), owner, list);
    if (effect != NULL) {
        memcpy(&effect->data, &jitter, sizeof(jitter));
    }
    return effect;
}

/* Starts a global colour cycle object (see light_updateColourCycle). */
void light_startColourCycle(s32 unused) {
    ColourPulseEffect *object;
    LightColourPulse pulse;

    pulse.base.y = 15.0f;
    pulse.base.z = 0.0f;
    pulse.amplitude.y = 15.0f;
    pulse.amplitude.z = 0.0f;
    pulse.phase = 0.0f;
    pulse.base.x = 42.5f;
    pulse.amplitude.x = 37.5f;
    pulse.speed = 0.07609999925f;

    object = effect_newTimedEffect(300, -1, 30, -1, 0, 0, sizeof(pulse), 0xFF, 1);
    if (object != NULL) {
        memcpy(&object->pulse, &pulse, sizeof(pulse));
    }
}

/* Sets the colour passed to light_setAmbient from the object's colour cycle and advances it. */
void light_updateColourCycle(ColourPulseEffect *object) {
    LightColourPulse *pulse;
    f32 sine;

    pulse = &object->pulse;
    sine = sinf(pulse->phase);

    light_setAmbient(
        (u8)(pulse->base.x + (sine * pulse->amplitude.x)),
        (u8)(pulse->base.y + (sine * pulse->amplitude.y)),
        (u8)(pulse->base.z + (sine * pulse->amplitude.z)),
        0);
    pulse->phase += pulse->speed * gFrameDelta;
    pulse->phase = math_wrapRadians(pulse->phase);
}

/* Creates a colour-cycling effect; `kind` (0-2) picks the base, amplitude and speed tables. */
LightEffect *light_createColourCycle(PointLight *light, u8 kind, u8 type, u8 flags, s8 update, s16 lifetime, u8 owner, s32 list) {
    LightColourPulse pulse;
    LightEffectHeader header;
    LightEffect *effect;

    if (kind >= 3) {
        return NULL;
    }

    pulse.base = gLightColourCycleBases[kind];
    pulse.amplitude = gLightColourCycleAmplitudes[kind];

    pulse.phase = 0.0f;
    pulse.speed = gLightColourCycleSpeeds[kind];
    header.flags = flags;
    header.update = update;
    header.lifetime = lifetime;
    header.lightType = type;

    effect = light_createEffect(&header, light, sizeof(pulse), owner, list);
    if (effect != NULL) {
        memcpy(&effect->data, &pulse, sizeof(pulse));
    }
    return effect;
}

/* Sets the light's colour from the effect's colour cycle and advances it. */
s32 light_updateColourCycleEffect(LightEffect *effect) {
    LightColourPulse *pulse;
    f32 sine;

    pulse = &effect->data.colourPulse;
    sine = sinf(pulse->phase);

    effect->light->color[0] = pulse->base.x + (sine * pulse->amplitude.x);
    effect->light->color[1] = pulse->base.y + (sine * pulse->amplitude.y);
    effect->light->color[2] = pulse->base.z + (sine * pulse->amplitude.z);

    pulse->phase += pulse->speed * gFrameDelta;
    pulse->phase = math_wrapRadians(pulse->phase);
    return 1;
}

/* Creates a jitter effect; `kind` (0-23) picks mid, low and high from tables. */
LightEffect *light_createJitter(PointLight *light, u8 kind, u8 type, u8 flags, s16 lifetime, s8 update, u8 owner, s32 list) {
    LightEffect *effect;
    LightEffectHeader header;
    LightJitter jitter;

    if (kind >= 24) {
        return NULL;
    }

    jitter.mid = gLightJitterMids[kind];
    jitter.low = gLightJitterLows[kind];
    jitter.high = gLightJitterHighs[kind];
    jitter.target = 1.0f;
    jitter.timer = 0.0f;
    jitter.interval = 10.0f;
    jitter.smoothing = 0.2488999963f;
    jitter.level = 127.0f;

    header.flags = flags;
    header.update = update;
    header.lifetime = lifetime;
    header.lightType = type;

    effect = light_createEffect(&header, light, sizeof(jitter), owner, list);
    if (effect != NULL) {
        memcpy(&effect->data, &jitter, sizeof(jitter));
    }
    return effect;
}

/* Like light_createJitter, but also creates the light at `position`; `extraSize` bytes follow the jitter payload. */
LightEffect *light_createJitterAt(LightEffectHeader *header, Vec3i *position, s32 r, s32 g, s32 b, u8 lightMask, u8 disabled, s32 extraSize, u8 kind, u8 owner, s32 list) {
    LightEffect *effect;
    LightJitter jitter;

    if (kind >= 24) {
        return NULL;
    }

    jitter.mid = gLightJitterMids[kind];
    jitter.low = gLightJitterLows[kind];
    jitter.high = gLightJitterHighs[kind];
    jitter.target = 1.0f;
    jitter.timer = 0.0f;
    jitter.interval = 10.0f;
    jitter.smoothing = 0.2488999963f;
    jitter.level = 127.0f;
    effect = light_createWithEffect(header, position, 0, r, g, b, lightMask, disabled, extraSize + sizeof(jitter), owner, list);
    if (effect != NULL) {
        memcpy(&effect->data, &jitter, sizeof(jitter));
    }
    return effect;
}

/* Creates a cycle effect; `kind` (0-4) picks the levels and phase lengths from tables. */
LightEffect *light_createCycle(PointLight *light, u8 kind, u8 type, u8 flags, s16 lifetime, s8 update, s8 onLow, s8 onRise, s8 onHigh, s8 onFall, s32 extraSize, u8 owner, s32 list) {
    LightEffect *effect;
    LightEffectHeader header;
    LightCycle cycle;

    if (kind >= 5) {
        return NULL;
    }

    cycle.onLow = onLow;
    cycle.onRise = onRise;
    cycle.onHigh = onHigh;
    cycle.onFall = onFall;
    cycle.high = gLightCycleHighs[kind];
    cycle.low = gLightCycleLows[kind];
    cycle.range = gLightCycleHighs[kind] - gLightCycleLows[kind];
    cycle.time = gLightCycleStartTimes[kind];
    cycle.riseStart = gLightCycleLowTimes[kind];
    cycle.riseEnd = gLightCycleLowTimes[kind] + gLightCycleRampTimes[kind];
    cycle.fallStart = (gLightCycleLowTimes[kind] + gLightCycleRampTimes[kind]) + gLightCycleHighTimes[kind];
    cycle.period = ((gLightCycleLowTimes[kind] + gLightCycleRampTimes[kind]) + gLightCycleHighTimes[kind]) + gLightCycleRampTimes[kind];

    if (cycle.time < gLightCycleLowTimes[kind]) {
        cycle.state = 0;
    } else if (cycle.time < cycle.riseEnd) {
        cycle.state = 1;
    } else if (cycle.time < cycle.fallStart) {
        cycle.state = 2;
    } else if (cycle.time < cycle.period) {
        cycle.state = 3;
    } else {
        cycle.state = 4;
    }

    header.flags = flags;
    header.update = update;
    header.lifetime = lifetime;
    header.lightType = type;

    cycle.invRamp = 1.0f / gLightCycleRampTimes[kind];

    // matching: the original copies 0x30 bytes, 4 more than sizeof(cycle)
    effect = light_createEffect(&header, light, extraSize + 0x30, owner, list);
    if (effect != NULL) {
        /* port: cycle is 0x2C bytes at both widths, and the copy takes 0x30. On the N64 (US frame: cycle at
           48(sp), header at 92(sp)) the 4 bytes past cycle are header.flags, header.update and header.lifetime,
           and they land in objectCycle.pad2C, which no code reads. The port's frames put other bytes there, so
           the port copies cycle and then those 4 bytes of header by name (question 77) */
#ifdef NATIVE_PORT
        memcpy(&effect->data, &cycle, sizeof(cycle));
        memcpy(effect->data.objectCycle.pad2C, &header, sizeof(effect->data.objectCycle.pad2C));
#else
        memcpy(&effect->data, &cycle, 0x30);
#endif
    }
    return effect;
}

/* Sets the intensity for the current point of the cycle, runs the state's callback on a state change, and advances time. */
s32 light_updateCycle(LightEffect *effect) {
    LightCycle *cycle;
    s8 callback;
    u8 prevState;
    s32 state;

    cycle = &effect->data.cycle;
    prevState = cycle->state;
    if (cycle->time < cycle->riseStart) {
        effect->light->radius = cycle->low;
        cycle->state = 0;
    } else if (cycle->time < cycle->riseEnd) {
        f32 t;

        t = (cycle->time - cycle->riseStart) * cycle->invRamp;
        effect->light->radius = cycle->low + cycle->range * t;
        cycle->state = 1;
    } else if (cycle->time < cycle->fallStart) {
        effect->light->radius = cycle->high;
        cycle->state = 2;
    } else {
        f32 t;

        t = 1.0f - (cycle->time - cycle->fallStart) * cycle->invRamp;
        effect->light->radius = cycle->low + cycle->range * t;
        cycle->state = 3;
    }
    state = cycle->state;
    if (state != prevState) {
        switch (state) {
        case 0:
            callback = cycle->onLow;
            break;
        case 1:
            callback = cycle->onRise;
            break;
        case 2:
            callback = cycle->onHigh;
            break;
        case 3:
            callback = cycle->onFall;
            break;
        default:
            callback = -1;
            break;
        }
        if (callback != -1) {
            gLightCycleCallbacks[callback](effect, state);
        }
    }
    cycle->time += gFrameDelta;
    while (cycle->period < cycle->time) {
        cycle->time -= cycle->period;
    }
    return 1;
}

/* Cycle callback: sets bit 0 of touch.i.a on the payload's object and sends event 36. */
void light_cycleSetObjectFlag(LightEffect *effect) {
    s8 message[9];
    WorldObject *object;

    object = gfx_findObjectById(effect->data.objectCycle.objectId);
    if (object != NULL) {
        object->touch.i.a |= 1;
    }
    message[0] = effect->lightType - 21;
    particle_broadcastToQuadParticles((s32)&message, MSG_24);
}

/* Cycle callback: clears bit 0 of touch.i.a on the payload's object and sends event 37. */
void light_cycleClearObjectFlag(LightEffect *effect) {
    s8 message[9];
    WorldObject *object;

    object = gfx_findObjectById(effect->data.objectCycle.objectId);
    if (object != NULL) {
        object->touch.i.a &= ~1;
    }
    message[0] = effect->lightType - 21;
    particle_broadcastToQuadParticles((s32)&message, MSG_25);
}

/* Creates a lightning effect; `kind` (0-2) picks its timings from tables. */
LightEffect *light_createLightning(PointLight *light, u8 kind, u8 type, u8 flags, s16 lifetime, s8 update, u8 owner, s32 list) {
    LightEffect *effect;
    LightEffectHeader header;
    LightStorm storm;

    if (kind >= 3) {
        return NULL;
    }

    storm.level = 0.0f;
    storm.decay = gLightningDecays[kind];
    storm.waitTimer = 0.0f;
    storm.flashes = 0;
    storm.flashTimer = 0.0f;
    storm.waitMin = gLightningWaitMins[kind];
    storm.waitRange = gLightningWaitRanges[kind];
    storm.flashGapMin = gLightningFlashGapMins[kind];
    storm.flashGapRange = gLightningFlashGapRanges[kind];
    storm.flashMin = gLightningFlashMins[kind];
    storm.flashesMin = gLightningFlashesMins[kind];
    storm.flashesRange = gLightningFlashesRanges[kind];
    storm.flashRange = gLightningFlashRanges[kind];

    header.flags = flags;
    header.update = update;
    header.lifetime = lifetime;
    header.lightType = type;

    effect = light_createEffect(&header, light, sizeof(storm), owner, list);
    if (effect != NULL) {
        memcpy(&effect->data, &storm, sizeof(storm));
    }
    return effect;
}

/* Lightning update: decays the flash, fires the next flash and thunder sound of a burst, or waits for the next burst. */
s32 light_updateLightning(LightEffect *effect) {
    LightStorm *storm;

    storm = &effect->data.storm;
    if (effect->light->disabled == 1) {
        return 1;
    }
    effect->light->radius = storm->level;
    {
        s32 i;
        for (i = gFrameTicks; i != 0; i--) {
            storm->level -= storm->level * storm->decay;
        }
    }
    if (storm->flashes > 0) {
        storm->flashTimer -= gFrameDelta;
        if (storm->flashTimer < 0.0f) {
            storm->level = math_randomFloat() * storm->flashRange + storm->flashMin;
            storm->flashTimer = math_randomFloat() * storm->flashGapRange + storm->flashGapMin;
            {
                s32 sound[2];
                s32 pan;
                s32 volume;

                pan = math_rand() % 1200 + storm->flashes * 800 - 2400;
                volume = 60 - storm->flashes * 10;
                sound[0] = volume; // matching: dead stores; the original schedule needs them
                sound[1] = pan;
                music_getEventState(NULL, NULL, volume, pan);
            }
            storm->flashes--;
        }
    } else {
        storm->waitTimer -= gFrameDelta;
        if (storm->waitTimer < 0.0f) {
            storm->flashes = math_random() % (storm->flashesRange + 1) + storm->flashesMin;
            storm->flashTimer = 0.0f;
            storm->waitTimer = math_randomFloat() * storm->waitRange + storm->waitMin;
        }
    }
    return 1;
}

/* Creates a light at (*x, *y, *z) that follows those coordinates. */
LightEffect *light_createTracking(LightEffectHeader *header, f32 *x, f32 *y, f32 *z, s8 callback, u8 handler, u8 radius, u8 r, u8 g, u8 b, u8 lightMask, u8 disabled, s32 extraSize, u8 owner, s32 list) {
    LightEffect *effect;
    LightTrack track;
    Vec3i position;

    track.x = x;
    track.y = y;
    track.z = z;
    track.callback = callback;
    track.handler = handler;

    position.x = *x;
    position.y = *y;
    position.z = *z;

    effect = light_createWithEffect(header, &position, radius, r, g, b, lightMask, disabled, extraSize + sizeof(track), owner, list);
    if (effect != NULL) {
        memcpy(&effect->data, &track, sizeof(track));
    }
    return effect;
}

/* Keeps the light at the tracked coordinates and runs the optional update callback. */
s32 light_updateTracking(LightEffect *effect) {
    s32 result;
    LightTrack *track;

    result = 1;
    track = &effect->data.track;
    effect->light->x = *track->x;
    effect->light->y = *track->y;
    effect->light->z = *track->z;
    if (track->callback != -1) {
        return gLightTrackCallbacks[track->callback]();
    }
    return result;
}

/* Event handler: forwards every event to the tracked light's gLightTrackEventHandlers handler. */
void light_handleTrackingEvent(LightEffect *effect, s32 event, u8 eventId) {
    LightTrack *track = &effect->data.track;

    if (gLightTrackEventHandlers[track->handler] != NULL) {
        gLightTrackEventHandlers[track->handler](effect, event, eventId);
    }
}

/* Creates a pulse effect; `kind` (0-13) picks base, amplitude and speed from tables, with a random phase. */
LightEffect *light_createPulse(PointLight *light, u8 kind, u8 type, s16 lifetime, u8 flags, s32 arg5, u8 owner, s32 list) {
    LightEffect *effect;
    LightEffectHeader header;
    LightPulse pulse;

    if (kind < 0) { // matching: always false for a u8, kept like light_createFlicker's
        return NULL;
    }
    if (kind >= 14) {
        return NULL;
    }

    pulse.base = gLightPulseBases[kind];
    pulse.amplitude = gLightPulseAmplitudes[kind];
    pulse.phase = math_randomFloat() * 6.283185482f;
    pulse.speed = gLightPulseSpeeds[kind];

    header.flags = flags;
    header.update = 1;
    header.lifetime = lifetime;
    header.lightType = type;

    effect = light_createEffect(&header, light, sizeof(pulse), owner, list);
    if (effect != NULL) {
        memcpy(&effect->data, &pulse, sizeof(pulse));
    }
    return effect;
}

/* One-shot pulse: like light_applyPulse, but returns 0 once the phase passes pi. */
s32 light_updateOneShotPulse(LightEffect *effect) {
    LightPulse *pulse;
    f32 sine;
    s32 pad; // matching: unused stack slot

    pulse = &effect->data.pulse;
    sine = sinf(pulse->phase);
    effect->light->radius = pulse->base + (pulse->amplitude * sine);

    pulse->phase += pulse->speed * gFrameDelta;
    pulse->phase = math_wrapRadians(pulse->phase);

    if (pulse->phase > 3.141592741f) {
        return 0;
    }
    return 1;
}

/* Creates an effect with no payload and no update. */
void light_createEmptyEffect(PointLight *light, u8 type, u8 owner, s32 list) {
    LightEffectHeader header;

    header.flags = 0;
    header.update = -1;
    header.lifetime = 300;
    header.lightType = type;
    light_createEffect(&header, light, 0, owner, list);
}

/* Creates an effect with an uninitialised payload of `size` bytes. */
LightEffect *light_createSizedEffect(PointLight *light, u8 flags, s8 update, s16 lifetime, u8 type, s32 size, u8 owner, s32 list) {
    LightEffectHeader header;

    header.flags = flags;
    header.update = update;
    header.lifetime = lifetime;
    header.lightType = type;

    return light_createEffect(&header, light, size, owner, list);
}

s32 light_updateColourAnimFollow(LightEffect *effect) {
    LightFollow *follow;
    s32 unused[3];
    f32 value;

    follow = &effect->data.follow;
    effect_getColorAnimColor(follow->source, unused);
    effect_getColorAnimBlend(follow->source, &value);
    effect->light->radius = follow->base + (follow->scale * value);
    return 1;
}

/* Event handler: event 0x27 turns the light off (unk9 = 1), event 0x28 back on. */
void light_handleSwitchEvent(LightEffect *effect, s32 event, u8 eventId) {
    if (eventId == MSG_27) {
        effect->light->disabled = 1;
    } else if (eventId == MSG_28) {
        effect->light->disabled = 0;
    }
}

/* Event handler: the inverse of light_handleSwitchEvent. */
void light_handleInvertedSwitchEvent(LightEffect *effect, s32 event, u8 eventId) {
    if (eventId == MSG_27) {
        effect->light->disabled = 0;
    } else if (eventId == MSG_28) {
        effect->light->disabled = 1;
    }
}

/* Creates a pulsing light at object `objectId` that lasts until the object is inactive (see light_updateObjectPulse). */
LightEffect *light_createObjectPulse(u8 objectId, u8 owner, s32 list) {
    LightEffect *effect;
    LightEffectHeader header;
    LightPulse pulse;
    WorldObject *object;
    Vec3i position;

    object = gfx_findObjectById(objectId);
    if (object == NULL) {
        return NULL;
    }
    pulse.base = gLightPulseBases[6];
    pulse.amplitude = gLightPulseAmplitudes[6];
    pulse.phase = math_randomFloat() * 6.283185482f;
    pulse.speed = gLightPulseSpeeds[6];

    position.x = object->x;
    position.y = object->y;
    position.z = object->z;

    header.flags = 2;
    header.update = 17;
    header.lifetime = 300;
    header.lightType = 5;

    effect = light_createWithEffect(&header, &position, gLightPulseBases[6], 0, 0xFF, 0, 0xFF, 0, sizeof(pulse) + sizeof(object), owner, list);
    if (effect != NULL) {
        memcpy(&effect->data.objectPulse.pulse, &pulse, sizeof(pulse));
        memcpy(&effect->data.objectPulse.object, &object, sizeof(object));
    }
    return effect;
}

/* Pulse update that also ends the effect once its object is inactive. */
s32 light_updateObjectPulse(LightEffect *effect) {
    WorldObject *object;

    if (light_updatePulse(effect) == 0) {
        return 0;
    } else {
        object = effect->data.objectPulse.object;
        if (object->inactive == 1) {
            return 0;
        } else {
            return 1;
        }
    }
}

/* Creates a pulsing light attached to `actor`. */
LightEffect *light_createActorPulse(Actor *actor, u8 owner, s32 list) {
    LightEffect *effect;
    LightPulse pulse;

    pulse.base = gLightPulseBases[6];
    pulse.amplitude = gLightPulseAmplitudes[6];
    pulse.phase = math_randomFloat() * 6.283185482f;
    pulse.speed = gLightPulseSpeeds[6];

    effect = light_createAttached(actor, 1, &gLightActorPulseOffset, 2, 300, 100, 0, 0xFF, 0, 0xFF, 0, 0, sizeof(pulse), 1, owner, list);
    if (effect != NULL) {
        memcpy(&effect->data.attachPulse.pulse, &pulse, sizeof(pulse));
    }
    return effect;
}

s32 light_updateAttachedPulse(LightEffect *effect) {
    light_applyPulse(&effect->data.attachPulse.pulse, effect);
    return 1;
}

/* Sets the intensity from the pulse and advances its phase. */
void light_applyPulse(LightPulse *pulse, LightEffect *effect) {
    f32 sine = sinf(pulse->phase);

    effect->light->radius = pulse->base + (pulse->amplitude * sine);
    pulse->phase = pulse->phase + (pulse->speed * gFrameDelta);
    pulse->phase = math_wrapRadians(pulse->phase);
}

/* Sets the intensity from the jitter state, picking a new random target when its timer runs out. */
void light_applyJitter(LightEffect *effect, LightJitter *jitter) {
    jitter->timer = jitter->timer - gFrameDelta;
    if (jitter->timer < 0.0f) {
        jitter->timer = math_randomFloat() * jitter->interval;
        if ((math_random() & 3) != 0) {
            jitter->target = (math_randomFloat() * (jitter->mid - jitter->low)) + jitter->low;
        } else {
            jitter->target = (math_randomFloat() * (jitter->high - jitter->mid)) + jitter->mid;
        }
    }
    jitter->level += (jitter->target - jitter->level) * jitter->smoothing;
    effect->light->radius = jitter->level;
}

s32 light_trackActorRef(LightEffect *effect, LightActorRef *ref) {
    Actor *actor;

    actor = ref->actor;
    if (actor->type == ACTOR_TYPE_NONE) {
        return 0;
    }
    if (actor->character_type == 0xFF) {
        return 0;
    }
    if (actor->unique_id != ref->actorId) {
        return 0;
    }
    effect->light->x = actor->xpos;
    effect->light->y = actor->ypos;
    effect->light->z = actor->zpos;
    return 1;
}

/* Event handler for bone-attached lights: like light_handleActorEvent, other events go to the payload's gLightAttachEventHandlers handler. */
void light_handleAttachEvent(LightEffect *effect, ActorEvent *event, u8 eventId) {
    LightAttach *attach = &effect->data.attach;

    if (eventId == MSG_00) {
        Actor *actor = event->actor;

        if (actor == attach->actor || event->u4.actorId == attach->actorId) {
            effect_destroyObject(effect);
        }
    } else if (eventId == MSG_2D) {
        if (attach->actor == event->actor) {
            attach->actor = event->u4.other;
            attach->actorId = event->otherId;
        } else if (attach->actor == event->u4.other) {
            LightAttach *dst = attach;

            dst->actor = event->actor;
            dst->actorId = event->actorId;
        }
    } else if (gLightAttachEventHandlers[attach->eventHandler] != NULL) {
        /* port: the handler also takes the event and its id, which the N64 leaves in a1 and a2 (question 66) */
#ifdef NATIVE_PORT
        ((void (*)(LightEffect *, ActorEvent *, u8))gLightAttachEventHandlers[attach->eventHandler])(effect, event, eventId);
#else
        gLightAttachEventHandlers[attach->eventHandler](effect);
#endif
    }
}

/* Event 0x29 (the message points at another actor reference): drops the effect if it refers to the same actor. */
void light_handleActorRefEvent(LightEffect *effect, ActorEvent *event, u8 eventId) {
    LightActorRef *other;
    LightActorRef *ref = &effect->data.actorRef;
    Actor *otherActor;
    Actor *actor;
    u8 otherId;
    u8 actorId;

    if (eventId == MSG_29) {
        other = (LightActorRef *)event->u4.other;
        otherActor = other->actor;
        actor = ref->actor;
        actorId = ref->actorId;
        otherId = other->actorId;
        if (actor == otherActor || actorId == otherId || actor->unique_id == otherId) {
            effect_destroyObject(effect);
        }
    }
}

/* Event handler for beam lights: like light_handleActorEvent, other events go to the payload's gLightBeamEventHandlers handler. */
void light_handleBeamEvent(LightEffect *effect, ActorEvent *event, u8 eventId) {
    LightBeam *beam = &effect->data.beam;

    if (eventId == MSG_00) {
        Actor *actor = event->actor;

        if (actor == beam->actor || event->u4.actorId == beam->actorId) {
            effect_destroyObject(effect);
        }
    } else if (eventId == MSG_2D) {
        if (beam->actor == event->actor) {
            beam->actor = event->u4.other;
            beam->actorId = event->otherId;
        } else if (beam->actor == event->u4.other) {
            LightBeam *dst = beam;

            dst->actor = event->actor;
            dst->actorId = event->actorId;
        }
    } else if (gLightBeamEventHandlers[beam->eventHandler] != NULL) {
        /* port: the handler also takes the event and its id, which the N64 leaves in a1 and a2 (question 66) */
#ifdef NATIVE_PORT
        ((void (*)(LightEffect *, ActorEvent *, u8))gLightBeamEventHandlers[beam->eventHandler])(effect, event, eventId);
#else
        gLightBeamEventHandlers[beam->eventHandler](effect);
#endif
    }
}

LightEffect *light_createFlash(PointLight *light, u8 id, u8 owner, s32 list) {
    LightEffect *effect;
    LightEffectHeader header;
    LightFlash flash;

    flash.level = 0.0f;
    flash.id = id;

    header.flags = 0;
    header.update = 20;
    header.lifetime = 300;
    header.lightType = 39;

    effect = light_createEffect(&header, light, sizeof(flash), owner, list);
    if (effect != NULL) {
        memcpy(&effect->data, &flash, sizeof(flash));
    }
    return effect;
}

s32 light_updateFlash(LightEffect *effect) {
    LightFlash *flash = &effect->data.flash;

    effect->light->radius = flash->level;
    flash->level = flash->level - (flash->level * 0.7000000477f);
    return 1;
}

/* Event 0x33 with a matching id relights the flash and sets the light's colour. */
void light_handleFlashEvent(LightEffect *effect, LightFlashEvent *event, u8 eventId) {
    LightFlash *flash = &effect->data.flash;

    if (eventId == MSG_33) {
        if (flash->id == event->id) {
            flash->level = event->level;
            effect->light->color[0] = event->r;
            effect->light->color[1] = event->g;
            effect->light->color[2] = event->b;
        }
    }
}

/* Beam event handler: event 64 turns on casting from the bone, event 65 turns it off. */
void light_handleBeamToggleEvent(LightEffect *effect, s32 event, u8 eventId) {
    LightBeam *beam;

    beam = &effect->data.beam;
    if (eventId == MSG_40) {
        beam->flags |= 1;
    } else if (eventId == MSG_41) {
        beam->flags &= ~1;
    }
}

s32 light_updateTransformed(LightEffect *effect) {
    light_placeTransformed(effect, &effect->data.transformed);
    return 1;
}

/* Moves the light to the point transformed by its matrix. */
void light_placeTransformed(LightEffect *effect, LightTransformed *point) {
    const f32 *in;
    f32 *out;
    f32 position[3];

    in = &point->position.x;
    out = &position[0];
    math_transformObjectPointRefs(point->placement, &in, &out, 1);
    effect->light->x = position[0];
    effect->light->y = position[1];
    effect->light->z = position[2];
}

/* Swings the light about the pivot with its object's rotation. */
s32 light_updateSwing(LightEffect *effect) {
    LightSwing *swing = &effect->data.swing;
    f32 scale;
    WorldObject *object;

    object = swing->object;
    scale = swing->scale;
    light_placeSwing(effect, &swing->pivot, swing->offset, object->t * scale, object->v * scale);
    return 1;
}

/* Moves the light to `offset` in the frame rotated by (angleX, 0, angleZ) about `pivot`. */
void light_placeSwing(LightEffect *effect, Vec3f *pivot, f32 offset, f32 angleX, f32 angleZ) {
    f32 z;
    f32 y;
    f32 x;
    MtxF mtx;

    math_mtxRotateRPYF(mtx, angleX, 0.0f, angleZ);
    mtx[3][0] = pivot->x;
    mtx[3][1] = pivot->y;
    mtx[3][2] = pivot->z;
    math_transformPoint(mtx, 0.0f, offset, 0.0f, &x, &y, &z);
    effect->light->x = x;
    effect->light->y = y;
    effect->light->z = z;
}

/* Turns the special lighting for the current level setting on or off, setting the colours in gAmbientColour and gLevelHeader. */
void light_setDaylight(u8 enable) {
    gDaylight = enable;
    if (enable) {
        switch (level) {
#if VERSION >= VERSION_US
        case LEVEL_W1_COG_LAND:
            env_setSky(4);
            break;
#endif
        case LEVEL_THE_WINDMILL:
            light_setGroupDisabled(10, 1);
            env_setSky(4);
            // fallthrough
        case LEVEL_W5_BANK_ENTRANCE:
            gAmbientColour[0] = gDaylightOnAmbient[0];
            gAmbientColour[1] = gDaylightOnAmbient[1];
            gAmbientColour[2] = gDaylightOnAmbient[2];
            gLevelHeader->backgroundRed = gDaylightOnBackground[0];
            gLevelHeader->backgroundGreen = gDaylightOnBackground[1];
            gLevelHeader->backgroundBlue = gDaylightOnBackground[2];
            break;
        case LEVEL_W1_DOG_FISH:
        case LEVEL_W1_BARN_OUTSIDE:
            break;
        }
    } else {
        switch (level) {
        case LEVEL_THE_WINDMILL:
            light_setGroupDisabled(10, 0);
            // fallthrough
        case LEVEL_W1_DOG_FISH:
        case LEVEL_W1_BARN_OUTSIDE:
        case LEVEL_W5_BANK_ENTRANCE:
            env_setSky(6);
            gAmbientColour[0] = gDaylightOffAmbient[0];
            gAmbientColour[1] = gDaylightOffAmbient[1];
            gAmbientColour[2] = gDaylightOffAmbient[2];
            gLevelHeader->backgroundRed = 0xFF;
            gLevelHeader->backgroundGreen = 0xFF;
            gLevelHeader->backgroundBlue = 0xFF;
            break;
#if VERSION >= VERSION_US
        case LEVEL_W1_COG_LAND:
            env_setSky(6);
            break;
#endif
        case LEVEL_W1_TRAINING:
            env_setSky(1);
            break;
        }
    }
}
