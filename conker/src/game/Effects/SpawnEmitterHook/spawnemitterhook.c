#include <ultra64.h>
#include "conker/blood.h"
#include "conker/effect.h"

/* When actor 0x53 spawns a 0x16 actor, attaches an emitter (blood_attachPreyDrip) to it. */
void effect_attachRaptorPreyDrip(spawner, spawned)
    Actor *spawner;
    Actor *spawned;
{
    if (spawner->character_type == MODEL_RAPTOR) {
        if (spawned->character_type == MODEL_UGA_BUGA_BLUE_HEADGEAR) {
            blood_attachPreyDrip(spawned, 0xFF, 1);
        }
    }
}
