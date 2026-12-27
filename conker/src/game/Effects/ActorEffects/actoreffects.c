#include <ultra64.h>

#include "effects.h"
#include "conker/actor.h"
#include "conker/attach.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/particle.h"
#include "conker/zone.h"
#include "libc/string.h"

/* Payload copied into an attached effect (see effect_attachActorEffect). */
typedef struct {
    /* 0x00 */ s32 handler;    /* index into gActorEffects */
    /* 0x04 */ Actor *owner;
    /* 0x08 */ u8 ownerId;     /* owner->unique_id */
} EffectInfo;

/* Timed effect (callback set 50) that runs handler gActorEffects[info.handler] on its owner while it lasts
 * (effect_attachActorEffect); listed on the owner as ATTACH_TIMED_EFFECT. */
typedef struct TimedHandlerEffect {
    /* 0x00 */ TimedEffect base;
    /* 0x28 */ EffectInfo info;
} TimedHandlerEffect;

/* Calls effect_detachHandle with the object and its owner (info.owner). */
void effect_detachTimedHandler(TimedHandlerEffect *obj) {
    effect_detachHandle(obj, obj->info.owner);
}

void effect_destroyTimedHandler(void *arg0) {
    effect_detachTimedHandler(arg0);
}

void effect_freeTimedHandler(void *arg0) {
    effect_detachTimedHandler(arg0);
}

/* Message handler: message 0 destroys the object if it refers to its owner; 0x2D follows an owner swap. */
void effect_timedHandlerMessage(TimedHandlerEffect *obj, ActorMsg *msg, u8 msgType) {
    EffectInfo *link = &obj->info;
    Actor *first;

    if (msgType == MSG_00) {
        first = msg->ref.actor;
        if ((first == link->owner) || (msg->ref.uniqueId == link->ownerId)) {
            effect_destroyObject(&obj->base.header);
        }
    } else if (msgType == MSG_2D) {
        if (link->owner == msg->swap.actorA) {
            link->owner = msg->swap.actorB;
            link->ownerId = msg->swap.idB;
        } else if (link->owner == msg->swap.actorB) {
            link->owner = msg->swap.actorA;
            link->ownerId = msg->swap.idA;
        }
    }
}

/* List tag of the attached timed effects. */
#define ATTACH_TIMED_EFFECT 0x1A

/* This file's .data. */

/* The probe visible callbacks of game/Flare/VisProbe/visprobe.c (probe, r, g, b); the only entry is empty. */
void (*gProbeVisibleCallbacks[1])(void *probe, s32 r, s32 g, s32 b) = { NULL };

/*
 * Per effect selector (effect_getActorEffectSelector): maps the floor material's effect kind and the actor to an index into
 * gActorEffects, or -1. Declared without a prototype: some selectors take the actor as an s32. 11: none.
 */
static s32 (*gActorEffectSelectors[12])() = {
    effect_selectPlayerFootEffect, effect_selectStompEffect, attach_selectBonePointEffects, particle_selectObjEffects, particle_selectObjGroundBurst, particle_selectSideDust, particle_selectSideSpray,
    effect_selectAltFootEffect, effect_selectLegImpactEffect, effect_selectQuadrupedFootEffect, effect_selectQuadrupedFootEffectAlt, NULL,
};

/*
 * The actor effects: the handler and the duration of its timed effect (-1: runs once). Only this file uses it,
 * but it stays global: one declaration fewer in the headers changes the .bss order of game/View/Views/views.c.
 */
ActorEffectDef gActorEffects[20] = {
    { func_15146BB8, 130 }, { func_15146BD8, 130 }, { effect_spawnFootPieceSpray, 85 },  { effect_spawnFootprintAtFoot, 85 },
    { effect_spawnFootSplash, 80 },  { effect_spawnFootCircleBurst, -1 },  { effect_spawnKind0FootprintAndSplash, 130 }, { effect_spawnStompRing, -1 },
    { attach_spawnBonePointEffects, -1 },  { particle_spawnObjEffects, -1 },  { particle_spawnObjGroundBurst, -1 },  { particle_spawnSideDust, -1 },
    { particle_spawnSideSpray, -1 },  { effect_spawnFootprintAtAltFoot, 85 },  { effect_spawnLegImpactBurst, -1 },  { effect_spawnKind6FootprintAndSplash, 130 },
    { effect_spawnKind11FootprintAndSplash, 130 }, { effect_spawnQuadrupedFootprint, 85 },  { effect_spawnQuadrupedFootprintAlt, 85 },  { NULL, -1 },
};


/* Runs the actor's model-specific effect selector, then every attached timed effect's handler. */
void effect_runActorEffects(Actor *actor, s32 arg1) {
    s32 selector;
    s32 handler;

    if (gIsMultiplayer == 0) {
        selector = effect_getActorEffectSelector(actor);
        if (gActorEffectSelectors[selector] != 0) {
            handler = gActorEffectSelectors[selector](effect_getSurfaceEffectVariant(collision_getSurfaceType(actor->floorMaterial)), actor);
            if (handler != -1) {
                if (gActorEffects[handler].handler != NULL) {
                    if (gActorEffects[handler].duration > 0) {
                        effect_attachActorEffect(actor, handler);
                    } else {
                        gActorEffects[handler].handler(actor, arg1, 0);
                    }
                }
            }
        }
        {
        Attachment *node;
        node = actor->attachments;
        if (effect_findAttachmentByType(node, ATTACH_TIMED_EFFECT, &node) != 0) {
            do {
                TimedHandlerEffect *effect;
                effect = node->handle;
                if (gActorEffects[effect->info.handler].handler != NULL) {
                    // matching: the u32 view makes IDO reload the index instead of reusing it
                    gActorEffects[*(u32 *)&effect->info.handler].handler(actor, arg1, effect->base.header.state);
                }
                node = node->next;
            } while (effect_findAttachmentByType(node, ATTACH_TIMED_EFFECT, &node) != 0);
        }
        }
    }
}

/* Maps an actor's model id to its effect selector index (11: none). */
s32 effect_getActorEffectSelector(Actor *actor) {
    switch (actor->character_type) {
    case MODEL_COW:
        return 10;
    case MODEL_BULL:
        return 9;
    case MODEL_REAGAN:
        return 8;
    case MODEL_CONKER:
    case MODEL_CONKER_LOD1:
    case MODEL_CONKER_LOD2:
    case MODEL_CONKER_LOD3:
    case MODEL_CONKER_LOD4:
    case MODEL_CONKER_MATRIX_OUTFIT:
        return 0;
    case MODEL_ROCKMAN:
    case MODEL_ROCKWOMAN:
        return 1;
    case MODEL_THE_BOILER:
        return 2;
    case MODEL_BUGA_THE_KNUT:
        return 5;
    case MODEL_DINO_BABY:
    case MODEL_RAPTOR:
    case MODEL_RAPTOR_RED:
        return 6;
    case MODEL_SHC_SOLDIER:
        return 7;
    case MODEL_HAYBOT_COMBAT_EYE:
        return 3;
    case MODEL_HAYBOT_COMBAT_ARMOR:
        return 4;
    default:
        return 11;
    }
}
/* Picks an effect variant from the current world (level) and the given type. */
s32 effect_getSurfaceEffectVariant(u32 type) {
    if (level == LEVEL_W2_LAB) {
        return 6;
    }
    if (level == LEVEL_W1_BRONTO_THROAT) {
        return 7;
    }
    if (level == LEVEL_W1_BEE_CAVERN) {
        return 8;
    }
    if (level == LEVEL_W1_VOLCANO_INSIDE) {
        return 5;
    }
    switch (type) {
    case 10:
        return 0;
    case 7:
        return 2;
    case 11:
        return 1;
    case 15:
        return 3;
    case 2:
    case 8:
    case 12:
        if (level == LEVEL_W1_BRONTO_CAVERN) {
            return 7;
        }
        return 4;
    case 5:
        if (level == LEVEL_W1_DINO_ARENA) {
            return 5;
        }
        return 9;
    case 0:
        return 9;
    default:
        return 9;
    }
}

/* Attaches timed effect `handler` to the actor when both indices are valid and it has a duration. */
void effect_tryAttachActorEffect(void *actor, s32 selector, s32 handler) {
    if ((selector < 12) && (selector >= 0) &&
        (handler < 20) && (handler >= 0) &&
        (gIsMultiplayer == 0) &&
        (gActorEffectSelectors[selector] != 0) && (handler != -1)) {
        if ((gActorEffects[handler].handler != NULL) && (gActorEffects[handler].duration > 0)) {
            effect_attachActorEffect(actor, handler);
        }
    }
}

/* Restarts the actor's timed effect `handler`, or creates and attaches it if it has none. */
void effect_attachActorEffect(Actor *actor, s32 handler) {
    Attachment *found;
    Attachment *node;
    s32 pad; // matching: unused stack slot (keeps `info` at sp+0x40)

    found = NULL;
    node = actor->attachments;
    if (effect_findAttachmentByType(node, ATTACH_TIMED_EFFECT, &node) != 0) {
        do {
            TimedHandlerEffect *effect;
            effect = node->handle;
            if (handler == effect->info.handler) {
                found = node;
                effect->base.header.state = gActorEffects[handler].duration;
            }
            node = node->next;
        } while (effect_findAttachmentByType(node, ATTACH_TIMED_EFFECT, &node) != 0);
    }
    if (found == NULL) {
        TimedHandlerEffect *effect;
        EffectInfo info;
        info.handler = handler;
        info.owner = actor;
        info.ownerId = actor->unique_id;
#ifdef NATIVE_PORT /* port: phase 6, literal size: the effect info holds a pointer */
        effect = effect_newTimedEffect(gActorEffects[handler].duration, -1, -1, -1, 1, 50, sizeof(EffectInfo), 0xFF, 1);
#else
        effect = effect_newTimedEffect(gActorEffects[handler].duration, -1, -1, -1, 1, 50, 0xC, 0xFF, 1);
#endif
        if (effect != NULL) {
            memcpy(&effect->info, &info, sizeof(info));
            effect_attach(effect, actor, ATTACH_TIMED_EFFECT);
        }
    }
}

/* Spawns a burst of particles of the given kind, sized by `scale`. */
void effect_spawnFootprint(u8 kind, CollisionHit *src, f32 scale, u8 arg3, Vec3f *pos, u8 arg5) {
    SpriteDef packet;
    f32 size;
    s32 flag;

    packet.texture = kind;
    packet.handlerSet = 0;
    packet.flags = 0x6F701;
    packet.lifetime = (math_random() % 61U) + 100;
    packet.frame = 0;
    packet.frameSpeed = 0;
    packet.alpha = (math_random() & 0x7F) + 128;
    packet.colorLevel = 0xFF;
    packet.rgba[0] = 0xFF;
    packet.rgba[1] = 0xFF;
    packet.rgba[2] = 0xFF;
    packet.rgba[3] = 0xFF;
    packet.renderModes = 0x3B0002;
    packet.primMode = 0;
    packet.envMode = 7;
    packet.viewportMask = 0xFF;
    packet.material = src->material;
    packet.fadeStart = 40;
    packet.fadeRate = 6;

    size = ((math_randomFloat() * 5.0f) + 10.0f) * scale;
    if (arg5 == 2) {
        flag = 1;
    } else {
        flag = 0;
    }

    particle_spawnSurfaceQuadSprite(&packet, 0, 0, &src->tri, pos->x, src->height, pos->z, size, size, arg3, flag, 3, 1, 0, 0xFF, 1);
}

/* Zone ids copied onto the stack for zone_findActorZone. */
const IdList6 D_800A5200 = { { 0x402E, 0x402F, 0x4030, 0x4031, 0x4032, 0x4033 } };

/* 1 when the actor is in one of the zones 0x402E-0x4033 (D_800A5200), else 0. Its callers ask it only in
   LEVEL_W2_OUTSIDE_MOLEHOLE, for floor effect kind 1: in those zones effect_selectPlayerFootEffect switches the
   player's foot effect from gActorEffects[3] (effect_spawnFootprintAtFoot) to gActorEffects[6]
   (effect_spawnKind0FootprintAndSplash), and effect_selectAltFootEffect picks 6 in place of 3 the same way. What
   the zones are is not in the code. */
s32 func_151420F8(Actor *actor) {
    IdList6 args;

    args = D_800A5200;
    if (zone_findActorZone(actor - movement_obj, 6, &args, actor) == -1) {
        return 0;
    }
    return 1;
}

/* Spawns the particle_spawnSplashSprayAtAngles effect of the given kind at `pos`. */
void effect_spawnSplashSpray(u8 kind, Vec3f *pos, s32 arg2, f32 scaleA, f32 scaleB) {
    SplashSpraySpec params;

    params.spray.pos = *pos;
    params.spray.countBase = 3;
    params.spray.countRange = 3;
    params.angles.yawRange = 255;
    params.angles.pitchBase = -25;
    params.angles.pitchRange = 10;
    params.spray.scaleBase = 2.5f * scaleA;
    params.spray.scaleRange = (1.0f + 1.0f) * scaleA; // matching: folds to 2.0f but avoids IDO turning 2.0f * x into x + x
    params.spray.sizeBase = 0.1080000028f;
    params.spray.sizeRange = 0.2050000131f;
    params.spray.speedBase = 3.0f * scaleB;
    params.spray.speedRange = 3.5f * scaleB;
    params.angles.yawBase = 0;
    params.spray.itemCountBase = 3;
    params.spray.itemCountRange = 1;
    params.spray.lifeBase = 9;
    params.spray.lifeRange = 15;
    params.spray.alphaBase = 180;
    params.spray.alphaRange = 75;
    params.spray.burstChance = 0.0f;
    params.spray.fadeStart = 12;
    params.spray.fadeRate = 21;
    params.spray.material = arg2;
    params.spray.kind = kind;
    particle_spawnSplashSprayAtAngles(&params.angles, &params.spray, 0, 0xFF, 1);
}
