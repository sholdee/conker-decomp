#include <ultra64.h>
#include "conker/blood.h"
#include "conker/effect.h"

/* Called when an actor's target is attached to the actor's bone (event_attachTargetToBoneAndSetState): when a raptor
 * (MODEL_RAPTOR) holds a MODEL_UGA_BUGA_BLUE_HEADGEAR actor, attaches the drip emitter blood_attachPreyDrip to it. */
void effect_attachRaptorPreyDrip(grabber, prey)
    Actor *grabber;
    Actor *prey;
{
    if (grabber->character_type == MODEL_RAPTOR) {
        if (prey->character_type == MODEL_UGA_BUGA_BLUE_HEADGEAR) {
            blood_attachPreyDrip(prey, 0xFF, 1);
        }
    }
}
