/* effect_ownedParticleMessage finds the owner of a SpriteParticle (data.dragOwner.owner) through a view. With the 32-bit
   offset, the view takes other fields for the owner at 64 bits. Then the particle does not follow its owner through
   a swap and stays when the owner goes away. The 32-bit builds pass either way. */
#include <stdio.h>
#include <string.h>
#include "conker/actor.h"
#include "conker/effect.h"
#include "conker/event.h"
#include "effects.h"

static void *destroyed;

void effect_destroyObject(void *obj) { destroyed = obj; }

int main(void) {
    static Actor a, b, other;
    static SpriteParticle particle;
    ActorRef *owner = &particle.data.dragOwner.owner;
    ActorMsg swap, gone;
    int failed = 0;

    owner->actor = &a;
    owner->uniqueId = 5;
    memset(&swap, 0, sizeof(swap));
    swap.swap.actorA = &a;
    swap.swap.actorB = &b;
    swap.swap.idA = 5;
    swap.swap.idB = 9;
    effect_ownedParticleMessage((OwnedParticle *)&particle, &swap, MSG_2D);
    if (owner->actor != &b || owner->uniqueId != 9) {
        fprintf(stderr, "swap: the particle keeps its old owner (id %d, expected 9)\n", owner->uniqueId);
        failed = 1;
    }

    owner->actor = &b;
    owner->uniqueId = 9;
    memset(&gone, 0, sizeof(gone));
    gone.ref.actor = &other;
    gone.ref.uniqueId = 7;
    destroyed = NULL;
    effect_ownedParticleMessage((OwnedParticle *)&particle, &gone, MSG_00);
    if (destroyed != NULL) {
        fprintf(stderr, "another actor goes away: the particle is destroyed\n");
        failed = 1;
    }
    gone.ref.actor = &b;
    gone.ref.uniqueId = 9;
    effect_ownedParticleMessage((OwnedParticle *)&particle, &gone, MSG_00);
    if (destroyed != &particle.head.header) {
        fprintf(stderr, "the owner goes away: the particle stays\n");
        failed = 1;
    }
    return failed;
}
