#include <ultra64.h>
#include "effects.h"
#include "conker/cont.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "version.h"

/* Sends message 0x48 (effect_sendEventToTimedEffects) for `owner`; effects it owns destroy themselves on it. */
void effect_sendOwnerGone(Actor *owner) {
    ActorRef msg;

    msg.actor = owner;
    msg.uniqueId = owner->unique_id;
    effect_sendEventToTimedEffects((s32)&msg, MSG_48);
}

/* Spawns the owner effect (effect_newTimedEffect) on `owner`. */
void effect_spawnOwnerEffect(Actor *owner) {
    OwnerEffectData data;
    TimedEffect *effect;

    data.owner = owner;
    data.ownerId = owner->unique_id;
    data.timer = 0;

    effect = effect_newTimedEffect(300, -1, 0x4E, -1, 0, 0x3B, sizeof(data), 0xFF, 1);
    if (effect != NULL) {
        memcpy(&((OwnerEffect *)effect)->data, &data, sizeof(data));
    }
}

/* Message handler: destroys the effect when its owner is reported gone (0x48); other messages
 * go to the default handler. */
void effect_ownerEffectMessage(OwnerEffect *effect, ActorRef *msg, u8 msgId) {
    OwnerEffectData *data = &effect->data;

    if (msgId == MSG_48) {
        // matching: the punned read of msg makes IDO load it a second time for the id compare
        if (msg->actor == data->owner || data->ownerId == ((ActorRef *)*(s32 *)&msg)->uniqueId) {
            effect_destroyObject(&effect->base.header);
        }
    } else {
        effect_handleTimedEffectOwnerEvent((s32)msg, msgId, &data->owner, &data->ownerId, effect);
    }
}

/* Per-frame update: frees the effect once its owner is gone, otherwise counts its timer down
 * while the owner has a camera (debug: and rumbles that player's controller each time it runs out). */
void effect_updateOwnerEffect(OwnerEffect *effect) {
    OwnerEffectData *data = &effect->data;
    Actor *owner = data->owner;
#if VERSION < VERSION_US
    RumbleParams params;
#endif

    if (owner->type == ACTOR_TYPE_NONE || owner->character_type == 0xFF || owner->unique_id != data->ownerId) {
        effect->base.header.state = -1;
        return;
    }
    if (owner->CameraPtr != NULL) {
        data->timer -= gFrameTicks;
#if VERSION < VERSION_US
        if (data->timer < 0) {
            params.flags = 1;
            params.duration = (math_random() % 21U) + 50;
            params.playerMask = 1 << owner->CameraPtr->CNumber;
            params.strength = (math_random() % 7U) + 2;
            params.updateKind = -1;
            cont_spawnRumble(&params, 0, effect->base.header.owner, effect->base.header.kind);
            data->timer = (math_random() % 21U) + 100;
        }
#endif
    }
}
