#pragma once
#include <ultra64.h>
#include "structs.h"
#include "effects.h"
#include "../../rt64/sprite_rule.h"

/* ADR 0023, world sprites. The two emitters report each draw, also one without commands. */
void port_spriteWorld(const Gfx *first, const Gfx *end, const SpriteParams *sprite);
void port_spriteParticle(const Gfx *first, const Gfx *end, const SpriteParticle *particle, int view);
void port_spritesSubmit(const ConkerSubmission *s);
void port_spritesResolve(ConkerSideList *side, const u32 *commands);
/* play_ranges.c: the serial number of a heap object at the start of its block, and of an actor slot. */
uint64_t port_sideLifetime(const void *object);
uint64_t port_sideActor(int slot, uint64_t *moved);
