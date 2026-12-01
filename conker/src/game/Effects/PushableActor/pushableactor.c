#include <ultra64.h>
#include "conker/actor.h"
#include "conker/cutscene.h"
#include "conker/effect.h"
#include "conker/event.h"
#include "conker/game.h"

/* Per-frame update for obj: steps its unk83 counter while unk87 is set, moves it, then stores its x/z displacement since last frame. */
void effect_updatePushableActor(Actor *obj) {
    s32 counter;

    obj->floatDepth = 15;
    obj->count2 = 10;

    if (obj->unk87 != 0) {
        counter = obj->count5;
        if (counter < 100) {
            counter = obj->count5 = counter + (u32)gFrameSteps;
            counter &= 0xFF; // matching: u32 add + explicit wrap orders the sb before the andi
        }
        if (counter >= 5) {
            counter = obj->scriptVar; // matching: reusing counter keeps both in v0
            if (counter != 3) {
                obj->fangle = movement_obj[0].angle;
                obj->scriptCmd = NULL;
                obj->intelwalk = 4;
                if (counter == 2) {
                    obj->intelwalk = 2;
                }
            }
        }
    } else {
        if (obj->count5 > 60) {
            gEventParam = 0xFF020133;
            gCurrentActor = movement_obj;
            event_playSound1Range1800();
            gCurrentActor = obj;
        }
        obj->count5 = 0;
    }

    if (obj->intelwalk == 4) {
        if (obj->count5 == 0) {
            obj->fangle = obj->angle;
        }
        actor_turnFacing(obj, 3, obj->fangle);
    }

    obj->unk87 = 0;
    if (!obj->stunned) {
        actor_updateChaseAi(obj);
    } else {
        actor_updateStunned(obj, 0.05f);
    }

    /* facing angle (0x10000 units per turn) rotated a quarter turn, in degrees */
    obj->theta = (s16)(obj->langle + 0x4000) * (360.0f / 0x10000);
    actor_updatePhysics(obj);
    obj->unkBC = obj->xpos - obj->old_xpos; // 0xBC is an f32 that structs.h still calls padBC
    obj->unk148 = obj->zpos - obj->old_zpos;
    if (actor_checkDeath(obj) == 0) {
        cutscene_applyObjectTrack(obj, 0, -1);
    }
}
