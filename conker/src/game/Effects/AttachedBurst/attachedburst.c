#include <ultra64.h>

#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/trail.h"
#include "version.h"

/* Link from an effect to the actor it is attached to. */
typedef struct {
    /* 0x00 */ Actor *owner;
    /* 0x04 */ u8 ownerId; /* owner->unique_id when the link was made */
    /* 0x05 */ u8 bone;
} OwnerLink;

/* Effect object attached to an actor (created by effect_spawnAttachedBursts). */
struct AttachedEffect {
    /* 0x00 */ TimedEffect base;
    /* 0x28 */ OwnerLink link;
};


/* Bursts 12-20 particles plus one emission from the owner's bone, when the owner is still the same actor. */
void effect_updateAttachedBurst(AttachedEffect *effect) {
    OwnerLink *link;
    Actor *owner;
    EffectTemplate18 spawn;
    TrailMotion motion;
    s32 pad; // matching: unused stack slot
    TrailRender style;
    f32 sinYaw;
    f32 cosYaw;
    f32 speed;
    f32 horizontal;
    f32 sinPitch;
    f32 cosPitch;
    BillboardTemplate emission;
    s32 count;
    u8 yaw;
    u8 pitch;
    MtxF *bones;
    f32 duration;
    f32 distance;

    link = &effect->link;
    if (effect->link.owner == NULL) {
        return;
    }
    owner = link->owner;
    if (link->owner->type == ACTOR_TYPE_NONE) {
        return;
    }
    bones = owner->ob_matrix_ptr;
    if (bones != NULL && link->owner->unique_id == link->ownerId) {
        math_getBoneTranslation(link->owner->ob_matrix_ptr, link->bone, &spawn.pos);
        spawn.kind = 1;
        spawn.flags = 1;
        motion.texture = 0;
        motion.shade = 0xFF - ((link->owner->floorMaterial >> 5) & 3) * 64;
        motion.unk14 = link->owner->floorY;
        motion.flags = 8;
        motion.alpha = 0xFF;
        count = math_random() % 9U + 12;
        style.otherModeH = 0;
        style.setGeometryMode = 1;
        style.clearGeometryMode = 0x160600;
        style.renderMode = 3;
        style.combiner = 0x10;
        style.colorDither = 0x80;
        style.alphaDither = 0x20;
        style.primMode = 0;
        style.envMode = 9;
        for (; count != 0; count--) {
            yaw = math_random() & 0xFF;
            pitch = math_random() % 51U;
            sinYaw = math_cosBinAngleMasked(yaw);
            cosYaw = math_cosBinAngleMasked(yaw - 0x40);
            sinPitch = math_cosBinAngleMasked(pitch);
            cosPitch = math_cosBinAngleMasked(pitch - 0x40);
            speed = math_randomFloat() * 0.5f + 18.79999924f;
            spawn.itemCount = 4;
            spawn.life = (math_random() & 0xF) + 35;
            motion.halfWidth = math_randomFloat() * 2.299999952f + 2.900000095f;
            motion.gravity = math_randomFloat() * 0.1000000015f + 0.6999999881f;
            horizontal = speed * sinPitch;
            motion.velocity.x = horizontal * cosYaw;
            motion.velocity.y = -speed * cosPitch;
            motion.velocity.z = horizontal * sinYaw;
#if VERSION >= VERSION_US
            /* port: the trail copies a whole EffectTemplate (0x1C bytes), 4 past spawn. The N64 copies stale stack bytes
               into material, which the draw reads only with template flag 0x20, and these trails never have it; give 0
               (question 77) */
#ifdef NATIVE_PORT
            {
                EffectTemplate full;

                bcopy(&spawn, &full, sizeof(spawn));
                full.material = 0;
                trail_createMotionTrail(&full, &motion, 0, 1, 2, 0, 0, 0, 0, 0, 0, &style, 0, effect->base.header.owner, effect->base.header.kind);
            }
#else
            trail_createMotionTrail(&spawn, &motion, 0, 1, 2, 0, 0, 0, 0, 0, 0, &style, 0, effect->base.header.owner, effect->base.header.kind);
#endif
#else
            trail_createMotionTrail(&spawn, &motion, 1, 2, 0, 0, 0, 0, 0, 0, &style, 0, 0, effect->base.header.owner, effect->base.header.kind);
#endif
        }

        duration = math_randomFloat() + 2.5f;
        distance = math_randomFloat() * 200.0f + 600.0f;
        emission.unk1A = distance;
        emission.unk4 = distance / duration;
        emission.height = 0;
        emission.width = 0;
        emission.primR = 0xFF;
        emission.envR = 0;
        emission.envG = 0;
        emission.envB = 0;
        emission.primG = 0xFF;
        emission.primB = 0xFF;
        emission.life = 100;
        emission.primA = 0xFF;
        emission.fadeStep = 0;
        emission.frame = 0;
        emission.frameStep = 0;
        emission.subX = 0;
        emission.subY = 0;
        emission.subZ = 0;
        emission.velX = 0;
        emission.velZ = 0;
        emission.accelY = 0;
        emission.velY = 0;
        emission.anim = gEffectAnimTextures[50];
        emission.x = spawn.pos.x;
        emission.y = spawn.pos.y;
        emission.z = spawn.pos.z;
        emission.callback = 0xB;
        emission.flags = 0;
        emission.unk2B = 0;
        emission.unk8 = 0;
        effect_spawnBillboard(&emission, 0, 0, -1, effect->base.header.owner, effect->base.header.kind);
    }
}
/* One effect to attach: the object to spawn and the bone it follows. */
typedef struct {
    /* 0x00 */ u8 bone;
    /* 0x01 */ u8 pad1;
    /* 0x02 */ s16 objectId;
} EffectDef;

typedef struct {
    s32 count;
    const EffectDef *defs;
} EffectDefList;

static const EffectDef gAttachedBurstDefs[] = {
    { 0x00, 0, 0x00 },
    { 0x10, 0, 0x12 },
    { 0x17, 0, 0x18 },
    { 0x19, 0, 0x28 },
    { 0x1A, 0, 0x32 },
};

static EffectDefList gAttachedBurstLists[] = {
    { 5, gAttachedBurstDefs },
};

/* Spawns the effects in gAttachedBurstLists[0] and attaches each to `actor`. Called by actor_runDeathEffect.
   It also runs an anti-tamper check (below). */
void effect_spawnAttachedBursts(Actor *actor) {
#if VERSION >= VERSION_US
    u32 *p;
    u32 sum;
#endif
    s32 i;
    s32 idx; // matching: the list index must be a variable, not a constant 0
#if VERSION >= VERSION_US
    u32 end;
#endif

#if VERSION >= VERSION_US
    idx = 0;
#endif
    if (actor != NULL) {
#if VERSION >= VERSION_US
        /* Anti-tamper check: sums (XOR, then shift) the code of collision_allocQuadTree, up to the empty
           marker collision_allocQuadTreeChecksumEnd, expects 0xB4E42D60 (EU 0x1B61AF60: the code there
           calls and reads other addresses); on a mismatch it empties object list 35 (gObjectLists[0][35]
           and gObjectLists[1][35]).
           If what it calls or reads moves, the sum changes (tools/dyntrace switches it off). */
        sum = 0;
        end = (u32)collision_allocQuadTreeChecksumEnd;
        for (p = (u32 *)collision_allocQuadTree; (u32)p < end; p++) {
            /* port: a code-sum check (ADR 0008): the host's code is not the N64's */
#ifndef NATIVE_PORT
            sum ^= *p;
            sum <<= 1;
#endif
        }
#if VERSION == VERSION_EU
        if (sum != 0x1B61AF60) {
#else
        if (sum != 0xB4E42D60) {
#endif
            /* port: a code-sum check (ADR 0008): the host's code is not the N64's */
#ifndef NATIVE_PORT
            gObjectLists[0][35] = NULL;
            gObjectLists[1][35] = NULL;
#endif
        }
#else
        idx = 0;
#endif
        for (i = 0; i < gAttachedBurstLists[idx].count; i++) {
            AttachedEffect *effect;
#ifdef NATIVE_PORT /* port: phase 6, literal size (question 49): the owner link follows the timed effect and holds an actor pointer */
            effect = effect_newTimedEffectNoDraw(gAttachedBurstLists[idx].defs[i].objectId, 0, -1, 1, 0x27, sizeof(AttachedEffect) - sizeof(TimedEffect), 0xFF, 0);
#else
            effect = effect_newTimedEffectNoDraw(gAttachedBurstLists[idx].defs[i].objectId, 0, -1, 1, 0x27, 8, 0xFF, 0);
#endif
            if (effect == NULL) {
                break;
            } else { // matching: the else-block and its `list` local steer as1's delay-slot fill
                EffectDefList *list;
                list = &gAttachedBurstLists[idx];
                effect->link.owner = actor;
                effect->link.ownerId = actor->unique_id;
                effect->link.bone = list->defs[i].bone;
            }
        }
    }
}

/* Accelerates unk96 by unk94 per elapsed frame (capped at 0x1400), moves unk9E down by unk96 / 256,
   and counts unkA4 up to 25. */
void func_150AECCC(struct42 *particle) {
    particle->unk96 += particle->unk94 * gFrameTicks;
    if (particle->unk96 > 0x1400) {
        particle->unk96 = 0x1400;
    }
    particle->unk9E -= particle->unk96 >> 8;
    particle->unkA4 += gFrameTicks;
    if (particle->unkA4 > 25) {
        particle->unkA4 = 25;
    }
}

/* Particle callback 11 (gParticleCallbacks[11]): grows the billboard square by tmpl.unk4 per elapsed frame up to the
   size tmpl.unk1A, then starts its fade (fadeStep 70). */
void effect_growBillboard(BillboardParticle *p) {
    p->tmpl.width += p->tmpl.unk4 * gFrameTicks;
    if (p->tmpl.unk1A < p->tmpl.width) {
        p->tmpl.fadeStep = 70;
        p->tmpl.width = p->tmpl.unk1A;
    }
    p->tmpl.height = p->tmpl.width;
}

/* Motion trail update (gMotionTrailUpdateProcs[2]): sets the alpha to 8 per unit of the trail's life, capped at 255.
 * Always returns 1. */
s32 effect_fadeAttachedBurstTrailByLife(MotionTrail *trail) {
    TrailParams *params = trail->head.userData;
    s32 value = trail->head.tmpl.life * 8;

    if (value > 255) {
        value = 255;
    }
    params->motion.alpha = value;
    if (params->motion.alpha < 0) { // always false for a u8, but the original tests it
        return 0;
    }
    return 1;
}

/* Sprite update gQuadSpriteUpdateFuncs[4]: over the last 32 frames of its lifetime, def.alpha falls with it (lifetime * 8). */
s32 effect_fadeQuadSpriteByLife(QuadSprite *sprite) {
    if (sprite->def.lifetime < 32) {
        sprite->def.alpha = sprite->def.lifetime * 8;
    }
    return 1;
}

/* Message handler for an AttachedEffect: on 0x2D, re-links the effect from one actor of a pair to the
   other; on 0, destroys the effect if the given actor (or id) is its owner. */
void effect_attachedEffectMessage(AttachedEffect *effect, ActorMsg *msg, u8 type) {
    OwnerLink *link = &effect->link;

    if (type == MSG_2D) {
        if (link->owner == msg->swap.actorA) {
            link->owner = msg->swap.actorB;
            link->ownerId = msg->swap.idB;
        } else if (link->owner == msg->swap.actorB) {
            OwnerLink *dst = link; // matching: a block-local alias keeps the ownerId store out of the branch delay slot

            dst->owner = msg->swap.actorA;
            dst->ownerId = msg->swap.idA;
        }
    } else if (type == MSG_00) {
        Actor *obj = msg->ref.actor;

        if (obj == link->owner || msg->ref.uniqueId == link->ownerId) {
            effect_destroyObject(&effect->base.header);
        }
    }
}
