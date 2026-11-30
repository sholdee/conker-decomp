#include <ultra64.h>
#include "conker/actor.h"
#include "conker/anim.h"
#include "conker/cutscene.h"
#include "conker/event.h"
#include "conker/game.h"
#include "version.h"

/* Advances an animation playback by rate, handling looping, hold and end callbacks. */
void anim_advance(AnimInstance *anim, f32 rate, Actor *obj, s32 mode) {
    f32 time;
    s32 hold;
    u8 jumped;
    f32 result;
    s32 oldAnimId;

    if (anim->frameRom[0] == 0) {
        return;
    }

    if (obj != NULL) {
        if (gCutsceneStates[0] == 0) {
            if (gFrameDelta < 2.0f) {
                rate = gFrameDelta * rate;
            } else {
                rate += rate;
            }
#if VERSION == VERSION_EU
            rate *= 1.2f; /* 60/50: presumably the same speed per second at PAL's 50 Hz */
#endif
        } else {
            rate = gFrameDelta;
        }
    }
    if (gFrameRateDivider != 0) {
        rate = 0.0f;
    }

    if (anim->numFrames[0] < (anim->speed[0] * rate)) {
        time = anim->frame[0] + anim->numFrames[0];
    } else {
        time = anim->frame[0] + (anim->speed[0] * rate);
    }

    hold = anim->anim[0] & 0x8000;
    if (obj != NULL) {
        hold |= obj->mvmt_control & 0xE;
        obj->unk1FC &= ~4;
        dc_glbl_CharNum = obj - movement_obj;
        gCurrentActor = obj;
    }

    jumped = 0;
    if (obj != NULL) {
        if ((gCutsceneStates[mode] != 1) || (gCutsceneRunTimedEvents[mode] != 0)) {
            result = event_runTimedEvents(gCurrentActor, time, 0);
            if (result != 0.0f) {
                time = result;
            }
        }
    }

    if (anim->speed[0] >= 0.0f) {
        if (((anim->numFrames[0] - 1.0f) <= time) && (anim->frame[0] < (anim->numFrames[0] - 1.0f)) && (anim->callback != NULL)) {
            oldAnimId = anim->frameRom[0];
            if ((obj != NULL) && (obj->mvmt_control & 8)) {
                obj->reactionTimer = 0;
                obj->events = NULL;
                anim->speed[0] = 0.0f;
            }
            if (gCutsceneStates[0] == 0) {
                anim->callback();
#if VERSION == VERSION_EU
                /* EU only: presumably the callback freed the actor */
                if ((obj != NULL) && (obj->type == ACTOR_TYPE_NONE)) {
                    return;
                }
#endif
            }
            if (oldAnimId != anim->frameRom[0]) {
                time = anim->frame[0];
                jumped = 1;
            }
        }

        if ((obj != NULL) && (obj->animEndTurn != 0) && ((anim->numFrames[0] - 1.0f) <= time)) {
            obj->angle += obj->animEndTurn << 8;
            obj->langle = obj->angle;
            obj->fangle = obj->angle;
            anim->frame[0] = anim->start[0];
            if (obj->mvmt_control & 4) {
                obj->scriptTimer = 0;
            }
        } else if ((hold == 0) && (anim->numFrames[0] <= time)) {
            anim->frame[0] = anim->start[0] + (time - anim->numFrames[0]);
            jumped = 1;
            if (obj != NULL) {
                obj->unk1FC |= 4;
            }
        } else if ((hold != 0) && ((anim->numFrames[0] - 1.0f) <= time)) {
            if (((obj != NULL) && (obj->mvmt_control & 0xA)) || (anim->anim[0] & 0x8000)) {
                anim->frame[0] = anim->numFrames[0] - 1.0f;
            } else if (anim->frame[0] < (anim->numFrames[0] - 1.0f)) {
                anim->frame[0] = anim->numFrames[0] - 1.0f;
                if ((obj != NULL) && (obj->mvmt_control & 4)) {
                    obj->scriptTimer = 0;
                }
            } else {
                anim->frame[0] = anim->start[0];
                if (obj != NULL) {
                    obj->speccnt = 0;
                    obj->unk1FC |= 2;
                }
            }
            if ((obj != NULL) && (obj->mvmt_control & 8)) {
                obj->reactionTimer = 0;
                obj->events = NULL;
                anim->speed[0] = 0.0f;
            }
            if (anim->frame[0] < 0.0f) {
                anim->frame[0] = 0.0f;
            }
        } else {
            anim->frame[0] = time;
        }
    } else if (time < anim->start[0]) {
        anim->frame[0] = anim->numFrames[0] + (time - anim->start[0]);
    } else {
        anim->frame[0] = time;
    }

    if (anim->blendTimer > 0) {
        anim->blendTimer -= anim->blendStep * gFrameTicks;
    }
    if (obj != NULL) {
        if (jumped) {
            event_runTimedEvents(gCurrentActor, anim->frame[0], 0);
        }
        // structs.h declares 0xB4 as s32 padB4; it holds the object's f32 animation time
        obj->lastEventTime = anim->frame[0];
    }
}

/* Steps the animation of every active object; with onlyType4 set, only objects whose unk5 is 4. */
void anim_advanceObjects(s32 onlyType4) {
    s32 i;
    Actor *obj;
    AnimInstance *anim;

    for (i = 0; i < 25; i++) {
        obj = &movement_obj[i];
        if (obj->type == ACTOR_TYPE_NONE) continue;
        if (obj->task_attrib & 0x200) continue;
        if (onlyType4 && (obj->drawtype != 4)) continue;
        if (gCutsceneActorLock && (gCutsceneUpdateUnboundActors[0] == 0) && (cutscene_isActorBound(obj) == 0)) continue;
        anim = obj->anim;
        if ((anim != NULL) && obj->activeFlags) {
            anim_advance(anim, obj->speedup, obj, onlyType4);
        }
    }
}

/* Copies src's animation time onto dst, clamped to dst's last frame. */
void anim_copyTime(Actor *dst, Actor *src) {
    AnimInstance *dstAnim = dst->anim;
    AnimInstance *srcAnim = src->anim;
    f32 lastFrame;

    if (dstAnim != NULL && srcAnim != NULL) {
        dstAnim->frame[0] = srcAnim->frame[0];
        lastFrame = dstAnim->numFrames[0] - 1.0f;
        if (lastFrame <= dstAnim->frame[0]) {
            dstAnim->frame[0] = lastFrame;
        }
    }
}
