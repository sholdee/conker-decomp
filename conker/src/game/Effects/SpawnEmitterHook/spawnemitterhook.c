#include <ultra64.h>
#include "conker/blood.h"
#include "conker/effect.h"

/* When actor 0x53 spawns a 0x16 actor, attaches an emitter (func_151B4FE0) to it. */
void func_151B5BA0(spawner, spawned)
    Actor *spawner;
    Actor *spawned;
{
    if (spawner->character_type == MODEL_RAPTOR) {
        if (spawned->character_type == MODEL_UGA_BUGA_BLUE_HEADGEAR) {
            func_151B4FE0(spawned, 0xFF, 1);
        }
    }
}
