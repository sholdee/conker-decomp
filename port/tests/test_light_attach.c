/*
 * The event of a bone-attached light. light_handleAttachEvent passes only the effect to the
 * payload's handler, which reads the event and its id too. On the N64 both are still in a1 and a2 at the call. On the
 * host the handler gets what the compiler left there, and the port edit passes them by name.
 *
 * The case is the light of light_createActorPulse (attachment model 0x49, the item that glows in a player's hand in
 * multiplayer). Taking the item away sends event 0x29 with the player to every light, and light_handleActorRefEvent
 * then removes the player's light. The test calls light_handleAttachEvent with the message of light_sendEvent: 0x29
 * for the light's player removes the light, and 0x29 for another player and other events do not.
 */
#include <ultra64.h>
#include "structs.h"
#include "effects.h"
#include "conker/light.h"
#include <stdio.h>
#include <string.h>

static void *volatile sDestroyed;

void effect_destroyObject(void *obj) {
    sDestroyed = obj;
}

/* Puts zeros on the stack below the caller, so that a missing stack argument (32-bit build) is no event id by luck. */
__attribute__((noinline)) static void clear_stack(void) {
    volatile unsigned char bytes[0x1000];
    size_t i;

    for (i = 0; i < sizeof(bytes); i++) {
        bytes[i] = 0;
    }
}

/* Sends `id` about `actor` to the light of `owner`. Returns whether the light was removed. */
static int removed(Actor *owner, Actor *actor, u8 id) {
    static LightEffect effect;
    void (*volatile handle)(LightEffect *, ActorEvent *, u8) = light_handleAttachEvent;
    ActorRef ref;
    LightEventMsg message;

    memset(&effect, 0, sizeof(effect));
    effect.lightType = 16;
    effect.data.attach.actor = owner;
    effect.data.attach.actorId = owner->unique_id;
    effect.data.attach.eventHandler = 1;
    ref.actor = actor;
    ref.uniqueId = actor->unique_id;
    memset(&message, 0, sizeof(message));
    message.lightType = 0x10;
    message.arg = &ref;
    sDestroyed = NULL;
    clear_stack();
    handle(&effect, (ActorEvent *)&message, id);
    return sDestroyed == &effect;
}

int main(void) {
    static Actor owner, other;
    int failed = 0;

    owner.unique_id = 1;
    other.unique_id = 2;
    if (!removed(&owner, &owner, MSG_29)) {
        fprintf(stderr, "test_light_attach: event 0x29 for the light's player did not remove the light\n");
        failed = 1;
    }
    if (removed(&owner, &other, MSG_29)) {
        fprintf(stderr, "test_light_attach: event 0x29 for another player removed the light\n");
        failed = 1;
    }
    if (removed(&owner, &owner, MSG_2E) || removed(&owner, &owner, MSG_40)) {
        fprintf(stderr, "test_light_attach: another event for the light's player removed the light\n");
        failed = 1;
    }
    if (!failed) {
        puts("test_light_attach: only event 0x29 for the light's player removes the light");
    }
    return failed;
}
