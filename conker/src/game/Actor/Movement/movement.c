#include <ultra64.h>
#include "structs.h"
#include "version.h"

/* This file's .bss (0x800CC250-0x800D155F), defined in address order before the subsystem headers
   declare the globals: IDO lays out .bss in the order it first sees each name, and that order also
   depends on how many types and variables are declared before it (see init/Sched/SchedInit/schedinit.c). */
s32 gActorClock;
f32 gPreCollisionX; // object position saved at the hit test (x, y, z)
f32 gPreCollisionY;
f32 gPreCollisionZ;
s32 gAttackHitMask;
s16 gActorStepPercent; // frame speed in percent (100 = one step)
s32 gCollidedActors;
u8 gPushedActorIndex;
u8 gLiftableActorId;
u8 D_800CC26E;
#if VERSION == VERSION_DEBUG
/* debug has these in another order, and no gActorNewButtons and gActorHeldButtons */
f32 gHitAttackerX; // attacker position saved at the hit (x, z, y)
u8 D_800CC2B1;
f32 gHitAttackerZ;
s16 gWaistTiltTarget;
f32 gHitAttackerY;
f32 gWaistTiltDamping;
u8 gFloorMaterialClass; // floor material class of the object being updated
u8 gActorUpdateParity;
u16 gPlayerMoveAngle;
u16 gSavedFrameStep; // frame step of the actor being updated
s32 gCameraYawAngle;
s32 debug_conker;
OSContPad *gCurrentPad; // the current player's controller input
s32 gActorPressedButtons;
f32 gHitPointX;
f32 gHitPointY;
f32 gHitPointZ;
s32 D_800CC294; // not referenced by any code
TexAnimState D_800CC298;
u8 gActionsPending;
#else
f32 gHitAttackerX; // attacker position saved at the hit (x, z, y)
f32 gHitAttackerZ;
f32 gHitAttackerY;
u8 gFloorMaterialClass; // floor material class of the object being updated
u16 gPlayerMoveAngle;
s32 gCameraYawAngle;
OSContPad *gCurrentPad; // the current player's controller input
s32 gActorPressedButtons;
s32 gActorNewButtons;
s32 gActorHeldButtons;
s32 D_800CC294; // not referenced by any code
TexAnimState D_800CC298;
u8 gActionsPending;
u8 D_800CC2B1;
s16 gWaistTiltTarget;
f32 gWaistTiltDamping;
u8 gActorUpdateParity;
u16 gSavedFrameStep; // frame step of the actor being updated
s32 debug_conker;
f32 gHitPointX;
f32 gHitPointY;
f32 gHitPointZ;
#endif
Actor movement_obj[26]; // the actors (original: movement_obj, an array of movement_move)
s32 gActorFrameCount;
Actor *gCurrentActor; // the actor being updated
f32 gActorTimeStep; // frame time step

#include <math.h>
#include "conker/boot.h"
#include "conker/actor.h"
#include "conker/anim.h"
#include "conker/attach.h"
#include "conker/camera.h"
#include "conker/collision.h"
#include "conker/cont.h"
#include "conker/cutscene.h"
#include "conker/effect.h"
#include "conker/event.h"
#include "conker/face.h"
#include "conker/game.h"
#include "conker/gfx.h"
#include "conker/level.h"
#include "conker/math.h"
#include "conker/mp.h"
#include "conker/particle.h"
#include "conker/player.h"
#include "conker/rope.h"
#include "conker/save.h"
#include "conker/screen.h"
#include "conker/sound.h"
#include "conker/text.h"
#include "conker/trail.h"
#include "conker/view.h"
#include "conker/weapon.h"
#include "conker/zone.h"

/* Per-mode tables indexed by gFloorMaterialClass (D_800990C0 and D_800990E0 are read by actor_updateSlopeTilt). */
static const f32 D_800990C0[8] = { 0.0f, 0.6000000238f, 0.1800000072f, 0.3000000119f, 0.0f, 2.0f, 2.0f, 4.0f };
static const f32 D_800990E0[8] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
static const f32 D_80099100[8] = { 0.75f, 0.75f, 0.75f, 0.75f, 0.75f, 0.75f, 0.75f, 0.75f };
static const f32 D_80099120[8] = { 0.0f, 0.75f, 0.75f, 1.0f, 1.25f, 0.5f, 0.5f, 0.5f };

/* Indexed by floor material (func_1504BA38). */
static const Struct80099140 D_80099140[20] = {
    { 0, 0, 0 },     { 0, 0, 0 },     { 0, 0, 0 },     { 0, 0, 0 },     { 0, 0, 0 },
    { 0, 0, 0 },     { 0, 0, 0 },     { 45, -5, 50 },  { 0, 0, 0 },     { 0, 0, 0 },
    { -6, 0, 90 },   { -6, 0, 90 },   { 44, -6, 40 },  { 0, 0, 0 },     { -100, 0, 0 },
    { 44, -4, 80 },  { 0, 0, 0 },     { 0, 0, 0 },     { 44, -4, 80 },  { -100, 0, 30 },
};

s32 D_80086000 = 0; /* cleared by game_43760.c */

/* Level callbacks run for each object, before and after its update (indexed by the level header's unk49, unk4A). */
static void (*gLevelPreUpdateFuncs[])(Actor *) = { NULL, effect_preUpdateActivateObjectForNonPlayer };
static void (*gLevelPostUpdateFuncs[])(Actor *) = { NULL, effect_postUpdateDeactivateObject };

/* Per-type update handlers, indexed by the object's type (enum ActorType; also run by game/Cutscene/Sequence/sequence.c). */
void (*gActorUpdateHandlers[])(Actor *) = {
    NULL, actor_updatePlayer, actor_updateCommon, func_15053894,
    actor_updateProjectile, actor_updateInert, func_15052458, func_150B12FC,
    actor_updateFadingOut, actor_updateFlyer, func_150B19E0, func_150B17DC,
    actor_updatePathFollower, actor_updateDeathEffect, NULL, func_15052EF0,
    actor_updateWhirlpool, actor_updateCommon, actor_triggerOwnerWhenStoodOn, func_150C3994,
    func_150C3994, player_updateFlying, NULL, NULL,
    particle_updateRolling, actor_removeIfDead, effect_updatePushableActor, actor_removeAtAnimEnd,
    actor_updateWeaponProp, NULL, weapon_updateTank, actor_updateMount,
    effect_updateRideableActor, actor_updateAnimProjectile, NULL, weapon_updateHidden,
    actor_updateFollower, weapon_releaseTankCamera, particle_updateBomb, actor_updateFrozenRemoval,
    actor_updateSpinDown, actor_updateOverEdge, actor_updateSinkAway,
};


void actor_updateAll(void) {
    Actor *obj;
    s32 i;
    s32 tickResult;
    OSContPad noPad;
    s32 j;

    D_800BE9EC = 0;
    gActorFrameCount += 1;
    gActorClock += gFrameSteps;
    dc_glbl_CharNum = 0;
    debug_conker = 0;
    collision_trySpawnRecords(level, 0, 0);
    gActorUpdateParity ^= 1;

    for (i = 0; i != 25; i++) {
        obj = &movement_obj[i];
        if (obj->type == ACTOR_TYPE_NONE) {
            continue;
        }
        obj->stand_on_char = 0;
        obj->moved = 0;
        obj->mvmt_control &= 0xFFEE5FFF;
        dc_glbl_CharNum = i;
        if (obj->ypos <= obj->killHeight) {
            if (obj->playernumber == 0xFF) {
                actor_remove(obj, 0);
                continue;
            }
            if (gIsMultiplayer == 0) {
                actor_finishDeath(i);
                continue;
            }
        }
        if (obj->activeFlags == 0) {
            continue;
        }
        gCurrentActor = obj;
        obj->updateCount++;
        gCurrentActorSlot = i + 1;
        gSavedFrameStep = 0;
        tickResult = 0;
        if (gIsMultiplayer == 0 || (tickResult = actor_interleaveUpdate(obj)) != 0) {
            if (i < gPlayerCount) {
                obj->mv->being_sniped -= gFrameTicks;
                if (obj->mv->being_sniped < 0) {
                    obj->mv->being_sniped = 0;
                }
                obj->mv->unk57 = 0;
                if (i < 4) {
                    gCurrentPad = gPadTable[i];
                } else {
                    bzero(&noPad, sizeof(noPad));
                    gCurrentPad = &noPad;
                }
            }
            if (obj->CameraPtr != NULL) {
                if (obj->CameraPtr->LockedCameraAngle == 999.0f) {
                    gCameraYawAngle = obj->CameraPtr->CameraAngle * (65536.0f / 360.0f);
                } else {
                    gCameraYawAngle = obj->CameraPtr->LockedCameraAngle * (65536.0f / 360.0f);
                }
            } else {
                gCameraYawAngle = 0;
            }
            if (obj->playernumber != 0xFF) {
                zone_updateActor(obj);
#if VERSION >= VERSION_US
            } else if (obj->noshove & 0x400000) {
                zone_applyWarps(obj);
#endif
            }
            obj->old_xpos = obj->xpos;
            obj->old_ypos = obj->ypos;
            obj->old_zpos = obj->zpos;
            gFloorMaterialClass = (obj->floorMaterial >> 28) & 7;
            {
                f32 step;
                f32 maxStep = 2.0f;

                step = gFrameDelta;
                if (gIsMultiplayer != 0 && (gMatchFlags & 0x100)) {
                    maxStep = 5.0f;
                }
                if (maxStep < step) {
                    step = maxStep;
                }
#if VERSION == VERSION_EU
                gActorTimeStep = obj->speedup * step * 1.2f; /* 60/50: steps of PAL's 50 Hz frames, presumably */
#else
                gActorTimeStep = obj->speedup * step;
#endif
                gActorStepPercent = gActorTimeStep * 100.0f;
            }
            if (gFloorMaterialClass >= 6) {
                gFloorMaterialClass = 0;
            }
            if (gLevelHeader->preUpdateCallback != 0) {
                gLevelPreUpdateFuncs[gLevelHeader->preUpdateCallback](obj);
            }
            if (!(obj->task_attrib & 0x200)) {
                if (gActorUpdateHandlers[obj->type] != NULL) {
                    gActorUpdateHandlers[obj->type](obj);
                }
            }
            if (obj->type != ACTOR_TYPE_NONE) {
                face_update(obj);
                actor_updateAttachedObject(obj, 0, 0);
                if (i < gPlayerCount && gRespawnPending == 0) {
                    player_setStat(obj->playernumber, 5, obj->energy);
                }
            }
            obj->updatedOnce = 1;
            if (tickResult == 2) {
                gFrameTicks = gSavedFrameStep;
                gFrameDelta = gFrameTicks * 0.5f;
                if (gFrameDelta != 0.0f) {
                    gFrameDeltaInv = 1.0f / gFrameDelta;
                } else {
                    gFrameDeltaInv = 0.0f;
                }
            }
            if (obj->old_xpos != obj->xpos || obj->old_ypos != obj->ypos ||
                obj->old_zpos != obj->zpos) {
                obj->moved = 1;
            }
            if (gLevelHeader->postUpdateCallback != 0) {
                gLevelPostUpdateFuncs[gLevelHeader->postUpdateCallback](obj);
            }
        }
    }

    for (j = 0; j < gPlayerCount; j++) {
        if ((movement_obj)[j].type != ACTOR_TYPE_NONE && (movement_obj)[j].mv != NULL) {
            if ((movement_obj)[j].ledgeState != 0) {
                if (gActorTouchedObject[j] != 0) {
                    db_Object_array[gActorTouchedObject[j] - 1].object_status |= 0x84;
                    gWorldObjectContacts[gActorTouchedObject[j] - 1] |= 1 << j;
                }
                (movement_obj)[j].mv->unk56 = 5;
            } else if ((movement_obj)[j].mv->unk56 != 0) {
                (movement_obj)[j].mv->unk56--;
            }
        }
    }
    actor_updateTypeAnims();
    text_updateContextText();
    gCurrentActor = movement_obj;
    dc_glbl_CharNum = 0;
    gCurrentActorSlot = 0;
}

void actor_hideTanksInSniperView(void) {
    s32 i;
    Actor *obj;
    OSContPad noPad;

    if (gCutsceneStates[0] != 1) {
        for (i = 0; i < 25; i++) {
            obj = &movement_obj[i];
            if (obj->type == ACTOR_TYPE_NONE) {
                continue;
            }
            dc_glbl_CharNum = i;
            gCurrentActor = obj;
            if (i < gPlayerCount) {
                if (i < 4) {
                    gCurrentPad = gPadTable[i];
                } else {
                    bzero(&noPad, sizeof(noPad));
                    gCurrentPad = &noPad;
                }
            }
            switch (obj->character_type) {
            case MODEL_TANK:
            case MODEL_TANK_LARGE:
                weapon_hideTankInSniperView(obj);
                break;
            }
        }
    }
}

s32 actor_resolveAttachId(s32 id, s32 *index) {
    if (id == 0) {
        return 0;
    }
    return 0;
}

void actor_updateAttachedObject(Actor *obj, s32 force, s32 release) {
    s32 id;
    s32 index;
    s32 type;

    if (obj->attachedObject && (force || !(obj->attachedObject >> 15))) {
        id = obj->attachedObject & 0x7FFF;
        if ((type = (obj->attachedObject >> 12) & 7) == 0) {
            type = actor_resolveAttachId(id, &index);
            if (type != 0) {
                obj->attachedObject = (type << 12) | index;
            }
        }
        index = obj->attachedObject & 0xFFF;
        switch (type) {
#if VERSION == VERSION_DEBUG
        case 1:
            func_debug_1508DDEC(index, obj->xpos, obj->ypos + obj->unk90 + 30.0f, obj->zpos);
            break;
#endif
        case 3:
            if (release) {
                db_Object_array[index].attach = 0;
                obj->attachedObject = 0;
                return;
            }
            db_Object_array[index].attach = (obj - movement_obj) + 100;
            if (force) {
                db_Object_array[index].attach = 0;
                return;
            }
            db_Object_array[index].object_status &= ~0x60;
            db_Object_array[index].object_status |= 0x20;
            db_Object_array[index].x = obj->xpos;
            db_Object_array[index].y = obj->ypos + obj->unk90;
            db_Object_array[index].z = obj->zpos;
            break;
        }
    }
}


f32 actor_updateSwim(Actor *obj, f32 surfaceDelta) {
    s32 belowLevel;
    f32 targetPitch;
    f32 delta;
    f32 result;
    s8 stickX;
    s32 stickY;
    f32 step;
    f32 normalX;
    f32 normalZ;
    f32 unused;
    f32 roll;
    f32 pitch;
    f32 excess;

    result = 0.0f;
    obj->mv->unk68 = 0;
    obj->slideState = 0;
    if (obj->stunned == 0 && obj->energy != 0 && obj->mv->AimState == 0) {
        stickX = gCurrentPad->stick_x;
        stickY = gCurrentPad->stick_y;
    } else {
        stickX = 0;
        stickY = 0;
    }
    if (obj->mv->unk22 > 100) {
        stickY = 80;
    }
    delta = (obj->ypos - ((obj->waterHeight - 60.0f) - 170.0f)) * 2.0f;
    if ((obj->mv->water_attribs & 1) || obj->mv->unk21 != 0) {
        obj->underwaterTime = 0;
        if (delta < 400.0f) {
            // matching: loading 8.0f into step first gives the target's mul.s operand order
            step = 8.0f;
            step *= gActorTimeStep;
            if (stickY > 10) {
                stickY = 10;
            }
            if (delta + step > 400.0f) {
                step = 400.0f - delta;
            }
            obj->ypos += step;
        }
    }
    if (obj->inwater == 1) {
        obj->fallStartY = obj->ypos;
        if (obj->waterHeight == -10000.0f) {
            actor_leaveWater(obj);
            return 0.0f;
        }
        if (stickY != 0 || ((obj->waterHeight - 60.0f) - 175.0f) < obj->ypos) {
            targetPitch = stickY * 2.25f;
        } else {
            targetPitch = obj->vtilt;
        }
        if (obj->mv->unk21 != 0) {
            targetPitch = 0.0f;
        }
        actor_applyWaterCurrent(obj);
#if VERSION >= VERSION_US
        if ((obj->stunned != 0 && (obj->energy != 0 || obj->yspd >= 60.0f)) || obj->animseq.uh == 0x262) {
#else
        if (obj->stunned != 0 && (obj->energy != 0 || obj->yspd >= 60.0f)) {
#endif
            return 0.0f;
        }
        if (delta > 0.0f && obj->animseq.uh != 0x22) {
            if (delta > 300.0f) {
                delta = 300.0f;
            }
            obj->ypos += delta * surfaceDelta * 0.002997f;
        }
    } else if ((obj->ygrav < 0.0f && obj->yspd > 0.0f) || (obj->ygrav > 0.0f && obj->yspd < 0.0f)) {
        obj->ygrav = 0.0f;
        obj->yspd = 0.0f;
    }
    if (obj->inwater != 1 || obj->shad >= 10.0f || obj->ypos < (obj->waterHeight - 60.0f) + 20.0f) {
        if (obj->inwater == 1) {
            if ((obj->waterHeight - 50.0f < obj->aim.y || (obj->mv->water_attribs & 1)) && obj->energy != 0) {
                if (obj->underwaterTime > 30) {
#if VERSION == VERSION_EU
                    if (obj->underwaterTime > 1490) {
#else
                    if (obj->underwaterTime > 1500) {
#endif
                        actor_playSound(0x1A7, obj);
                    } else if (obj->underwaterTime > 720) {
                        actor_playSound(0x168, obj);
                    }
                }
                obj->underwaterTime = 0;
            } else {
                obj->underwaterTime += gFrameTicks;
#if VERSION == VERSION_EU
                if (obj->underwaterTime > 1540 || (obj->energy == 0 && obj->mv->death_State == 0)) {
                    obj->underwaterTime -= 50;
#else
                if (obj->underwaterTime > 1560 || (obj->energy == 0 && obj->mv->death_State == 0)) {
                    obj->underwaterTime -= 60;
#endif
                    if (obj->energy >= 2) {
                        if (obj->energy == 4) {
                            actor_playSound(0x499, obj);
                        }
                        obj->energy--;
                    } else {
                        obj->energy = 0;
                        if (obj->stunned != 0) {
                            obj->ygrav = 0.0f;
                            actor_kill(obj, 4);
                        } else {
                            actor_kill(obj, 3);
                        }
                    }
#if VERSION == VERSION_EU
                } else if (obj->underwaterTime > 1440 && obj->underwaterTime < 1490) {
                    obj->underwaterTime += 100;
#else
                } else if (obj->underwaterTime > 1440 && obj->underwaterTime < 1500) {
                    obj->underwaterTime += 120;
#endif
                    if (obj->energy < 4) {
                        actor_playSound(0x499, obj);
                    }
                }
            }
            if ((obj->yspd != 0.0f || obj->ygrav != 0.0f) && obj->ygrav < 0.0f && obj->yspd > 0.0f) {
                obj->ygrav = 0.0f;
                obj->yspd = 0.0f;
            }
            if (((obj->waterHeight - 60.0f) - 175.0f) < obj->ypos && obj->animseq.uh != 0x28) {
                if (obj->mv->water_up < 2.5f) {
                    obj->mv->water_up += 0.05f;
                }
            } else {
                obj->mv->water_up = 0.0f;
            }
            obj->ypos += obj->mv->water_up * gActorTimeStep;
            excess = obj->ypos - ((obj->waterHeight - 60.0f) + 14.0f);
            if (excess > 0.0f) {
                excess *= 0.65f;
                obj->ypos -= excess;
                obj->mv->water_up = 0.0f;
            }
            if (((obj->waterHeight - 60.0f) - 75.0f) < obj->ypos) {
                targetPitch -= 30.0f;
            }
        }
        if (obj->animseq.uh == 0x22 && targetPitch < -20.0f) {
            targetPitch = -20.0f;
        }
        if (obj->shad < 40.0f) {
            collision_getTriSlope(obj->floorTriVerts, obj->floorTri.v, &normalX, &normalZ, &unused, &roll, &pitch);
            roll = actor_slopeToAngles(obj, roll, pitch, &pitch, 180.0f);
            if (pitch < obj->vtilt) {
                obj->vtilt += (pitch - obj->vtilt) * 0.2f;
            }
        }
        obj->unkBC = targetPitch - obj->vtilt;
#if VERSION >= VERSION_US
        if (2.7f * gActorTimeStep > fabsf(obj->unkBC)) {
            obj->vtilt = targetPitch;
        } else {
#endif
            if (obj->unkBC > 2.7f) {
                obj->unkBC = 2.7f;
            }
            if (obj->unkBC < -2.7f) {
                obj->unkBC = -2.7f;
            }
            obj->vtilt += obj->unkBC * gActorTimeStep;
#if VERSION >= VERSION_US
        }
#endif
        if (obj->vtilt < -90.0f) {
            obj->vtilt = -90.0f;
        }
        if (obj->vtilt > 90.0f) {
            obj->vtilt = 90.0f;
        }
        if (obj->mv->unk21 == 0) {
            if ((stickX + 8) / 18 != 0) {
                obj->angle -= ((((stickX + 8) / 18) * gActorStepPercent) << 8) / 100;
                obj->unk7E = 0x17;
            }
            result = obj->wantspeed;
        }
        obj->count2 = 1;
    } else {
        actor_leaveWater(obj);
        if (obj->speed > 16.0f) {
            obj->speed = 16.0f;
        }
        result = obj->speed;
    }
    if (obj->mv->ladder != 0) {
        obj->ypos = obj->old_ypos;
        belowLevel = obj->waterHeight != -10000.0f && obj->ypos < obj->waterHeight - 60.0f;
        if (!belowLevel) {
            obj->inwater = 0;
        }
    }
    return result;
}

void func_1504BA38(Actor *obj) {
    const Struct80099140 *entry;
    s8 unk2;
    s32 unk1;

    if (obj->shad > 10.0f) {
        obj->targetHeightOffset = 0;
        unk1 = entry->unk1; // matching: dead use of entry here sets the register allocation
        return;
    }
    entry = &D_80099140[obj->floorMaterial & 0x1F];
    unk2 = entry->unk2;
    if (unk2 != 0 && obj->speedPercent == 0) {
        obj->speedPercent = unk2;
    }
    unk1 = entry->unk1;
    if (unk1 == 0) {
        obj->targetHeightOffset = entry->unk0;
        return;
    }
    obj->targetHeightOffset = unk1 * 0.1000000015f * (entry->unk0 - obj->speed);
    if (unk2) { // matching: keeps unk2 live to the end (in a1 rather than v0)
    }
}

#if VERSION >= VERSION_US
void actor_dropLiftedObject(Actor *obj) {
    s16 index;
    Actor *other;

    index = obj->lifting - 100;
    if (index >= 0) {
        other = &movement_obj[index];
        if (other->carried >= 100 && (other->character_type == MODEL_FLAG_GREEN || other->character_type == MODEL_FLAG_RED)) {
            gEventParam = 3;
            event_setHeldObjectState();
        }
    }
    event_dropHeldObject();
}
#endif

void actor_applyTaskAttrib(Actor *obj) {
#if VERSION < VERSION_US
    Actor *other;
    u8 index;

#endif
    if (obj->task_attrib & 0x10) {
        obj->count5 = 0xFF;
        obj->norun = 0xFF;
        if (obj->type == ACTOR_TYPE_PLAYER) {
            actor_playAnim(obj, 0xD6, 1.15f, 3.0f, 0.0f, 0.0f, 0);
        }
        obj->task_attrib &= ~0x10;
    }

    if (obj->task_attrib & 2) {
        if (obj->lifting != 0) {
#if VERSION >= VERSION_US
            actor_dropLiftedObject(obj);
#else
            index = obj->lifting - 100;
            other = &movement_obj[index];
            if (other->carried >= 100 && (other->character_type == MODEL_FLAG_GREEN || other->character_type == MODEL_FLAG_RED)) {
                gEventParam = 3;
                event_setHeldObjectState();
            }
            event_dropHeldObject();
            obj->task_attrib &= ~2;
#endif
        }
#if VERSION >= VERSION_US
        obj->task_attrib &= ~2;
#endif
    }
}

void actor_tickTimers(Actor *obj) {
    if (obj->norun != 0 && obj->norun < 250) {
        if (obj->norun <= gFrameSteps) {
            obj->norun = 0;
        } else {
            obj->norun -= gFrameSteps;
        }
    }
    if (obj->inputLockTimer) { // matching: "!= 0" here changes the register allocation (a2 -> a1)
        if (obj->inputLockTimer <= gFrameSteps) {
            obj->inputLockTimer = 0;
        } else {
            obj->inputLockTimer -= gFrameSteps;
        }
    }
    if (obj->waterJumpTimer != 0) {
        obj->waterJumpTimer--;
    }
    if (obj->nojump != 0xFF) {
        if (obj->nojump <= gFrameSteps) {
            obj->nojump = 0;
        } else {
            obj->nojump -= gFrameSteps;
        }
    }
    if (obj->imune != 0xFF) {
        if (obj->imune <= gFrameSteps) {
            obj->imune = 0;
        } else {
            obj->imune -= gFrameSteps;
        }
    }
    if (obj->mv->chased > 0) {
        obj->mv->chased -= gFrameSteps;
    }
    if (obj->mv->chasing > 0) {
        obj->mv->chasing -= gFrameSteps;
    }
    if (obj->mv->camjolt > 0) {
        obj->mv->camjolt -= gFrameSteps;
    }
    if (obj->ivehitit != 0) {
        obj->ivehitit--;
    }
    if (obj->unk1D0 > 0) {
        obj->unk1D0 -= gFrameSteps;
    }
    if (obj->mv->side > 0) {
        obj->mv->side -= gFrameSteps;
    }
    if (obj->mv->save_done != 0) {
        obj->mv->save_done--;
    }

    obj->mv->use_cam_butt >>= 1;

    if (obj->mv->ReloadTimer != 0) {
        if (obj->mv->ReloadTimer > gFrameTicks) {
            obj->mv->ReloadTimer -= gFrameTicks;
        } else {
            obj->mv->ReloadTimer = 0;
        }
    }
    if (obj->mv->unk1A0 != 0) {
        if (obj->mv->unk1A0 > gFrameTicks) {
            obj->mv->unk1A0 -= gFrameTicks;
        } else {
            obj->mv->unk1A0 = 0;
        }
    }
}

void actor_updatePissed(Actor *obj, u16 *moveAngle, f32 *moveSpeed, s8 *arg3) {
    s32 pad[2]; // matching: the frame has two unused words
    f32 angle;

    angle = obj->mv->pissed_cycle * 0.024543693f; // pi / 128: pissed_cycle counts 256ths of a turn
    gWaistTiltDamping = 16.0f;
    if (obj->mv->pissed_hangover != 0 && obj->mv->pissed_hangover == 0) { // never true, but compiled in
        face_resetDefaultExpression(obj);
        obj->mv->pissed_up = 0;
    }
    if (obj->mv->pissed_walk == 0) {
        obj->mv->pissed_walk = 0xA6;
    }
    obj->mv->turn = 5;
    if (moveAngle) { // matching: this and the empty if below keep moveAngle live in a1 across the calls
    }
    if (*moveSpeed > 4.0f && obj->animseq.uh == 0xAA) {
        obj->mv->turn = 1;
        obj->mv->pissed_angle = *moveAngle;
    }
    math_sin(angle);
    if (moveAngle) {
    }
    obj->mv->pissed_cycle += 2;
    if (obj->mv->pissed_hangover != 0) {
        obj->speedPercent = 25;
    } else if (obj->animseq.uh == 0xA7) {
        obj->speedPercent = 50;
    } else {
        obj->speedPercent = 32;
    }
    obj->bodyLean *= 0.5f;
    if (obj->animseq.uh == 0x2C || obj->animseq.uh == 0xE0) {
        *arg3 = gCurrentPad->stick_y >> 1;
    } else {
        if (!(math_random() & 0x3F)) {
            obj->mv->pssd_waist_wobble = (math_random() % 25000U) - 12500;
        }
        gWaistTiltTarget = obj->mv->pssd_waist_wobble;
        if (obj->mv->pissed_hangover != 0) {
            gWaistTiltTarget /= 3;
        }
    }
    if (gCutsceneStates[0] == 0 && obj->mv->pissed_hangover == 0) {
        obj->headEffectTimer = 30;
        obj->headEffect = 0;
    }
}

s32 actor_updateIdleAnim(void) {
    if (gCurrentActor->mv->idle.active != 1) {
        gCurrentActor->mv->idle.holdFrames = 0;
        anim_updateIdle();
    }
    return 999;
}

s32 actor_getDuckWalkAnim(void) {
    if (level == LEVEL_W2_LIFTTUNNEL || level == LEVEL_W2_FLAMETUNNEL) {
        return 395;
    }
    return 27;
}

void actor_updateWalkAnim(Actor *obj, s32 pushAnim, f32 moveSpeed) {
    f32 blend;
    f32 start;
    f32 vel;
    s32 pressed;
    f32 speed;
    s32 anim;
    ActorCtl *ext;
    f32 diff;

    if (gWaistTiltTarget == 0 && (ext = obj->mv)->pssd_waist_tilt >= -29 && ext->pssd_waist_tilt < 30) {
        ext->pssd_waist_tilt = 0;
    } else {
        ext = obj->mv;
        // matching: computed in two statements to keep the target's float register order
        diff = gWaistTiltTarget - ext->pssd_waist_tilt;
        diff = (gActorTimeStep / gWaistTiltDamping) * diff;
        ext->pssd_waist_tilt += (s16)diff;
    }
#if VERSION >= VERSION_US
    ext = obj->mv;
    if (ext->grabState != 0) {
        return;
    }
#else
    if (obj->mv->grabState != 0) {
        return;
    }
#endif
    anim = 999;
    if (obj->attach_char != 0 && obj->stunned == 0) {
        actor_syncAnimToLinked(obj);
        return;
    }
    if (obj->count3 == 0 && obj->stunned == 0 && obj->inwater == 0) {
#if VERSION >= VERSION_US
        if (obj->count5 == 0 && ext->weapon_status != WEAPON_STATUS_PUTTING_AWAY) {
#else
        if (obj->count5 == 0) {
#endif
            obj->count2 = 1;
            obj->unk100 &= 0xF3;
            debug_conker |= 0x80;
            speed = 1.0f;
            start = 0.0f;
            blend = 4.0f;
            vel = obj->speed * 0.4000000060f + moveSpeed * 0.6000000238f;
            ext = obj->mv;
            if (ext->bitten > 0 || ext->transport != 0 || obj->lifting >= 100 || pushAnim != 0 ||
                (ext->walk_attrib & 3) || ext->rt_context_b != CONTEXT_B_NONE || ext->injured != 0 ||
                ext->pissed_up > 0 || ext->env_suit != 0) {
                if (actor_updateMoveAnim(obj, vel, vel, pushAnim, moveSpeed) != 0) {
                    return;
                }
                ext = obj->mv;
            }
            pressed = gCurrentPad->button & Z_TRIG;
            if (pressed == 0 || D_800CC2B1 != 0 || ext->rt_context_b != CONTEXT_B_NONE || (ext->transport & 0xF) == 1) {
                if (obj->speed > 4.0f) {
                    ext->dwalk = 0;
                    ext = obj->mv;
                }
                pressed = ext->transport; // matching: reusing pressed for this value sets the register allocation
                if ((ext->transport == 1 || pressed == 0x81) && vel > 1.0f) {
                    moveSpeed = 10.0f;
                    anim = 0x302;
                    speed = obj->speed / 7.0f + 0.2000000030f;
                    if (obj->speed > 23.0f) {
                        anim = 0x303;
                        speed = obj->speed / 23.0f + 0.3000000119f;
                    }
                } else if (ext->chased > 0 && vel >= 5.0f) {
                    anim = 0x2B;
                    speed = vel / 12.0f;
                } else if (ext->chasing > 0 && vel >= 5.0f) {
                    anim = 0xDF;
                    speed = vel / 12.0f;
                } else if (obj->waterHeight != -10000.0f && obj->ypos < obj->waterHeight &&
                           obj->speed >= 1.0f && ext->transport == 0) {
                    speed = vel / 18.0f + 0.2000000030f;
                    anim = 0x8B;
                    obj->speedPercent = 0x4B;
                } else if (vel > 14.0f) {
                    anim = (level != LEVEL_W2_OUTSIDE_MOLEHOLE) ? 2 : 0x1B2;
                    speed = vel / 23.0f + 0.8000000119f;
                } else if (vel > 6.0f || (moveSpeed < 1.0f && obj->speed > 1.0f)) {
                    anim = 1;
                    speed = vel * 0.125f + 0.3000000119f;
                } else if (vel > 1.0f) {
                    blend = 15.0f;
                    anim = (obj->character_type == MODEL_SHC_SOLDIER_VARIANT) ? 1 : 0;
                    speed = vel * 0.125f + 0.1000000015f;
                } else {
                    anim = actor_updateIdleAnim();
                }
                if (obj->shad > 60.0f && obj->mv->transport == 0) {
                    speed = 0.5f;
                    anim = 0x38;
                    obj->unk100 |= 0x10;
                }
#if VERSION >= VERSION_US
                if (obj->speed > 18.0f && obj->mv->weapon_status != WEAPON_STATUS_DRAWING && obj->mv->weapon_status != WEAPON_STATUS_PUTTING_AWAY && moveSpeed == 0.0f &&
                    obj->shad == 0.0f && gFloorMaterialClass == 0) {
#else
                if (obj->speed > 18.0f && moveSpeed == 0.0f && obj->shad == 0.0f && gFloorMaterialClass == 0) {
#endif
                    speed = 0.5f;
                    anim = 0x21;
                    blend = 3.0f;
                    obj->norun = 8;
                    obj->count5 = 0x11;
                }
            } else if (pressed != 0) {
                if (obj->speed < 3.0f) {
                    ext->dwalk = 1;
                }
                if (obj->stickspeed > 2.599999905f && (ext = obj->mv)->dwalk != 0) {
                    ext->duck_tilt = 1;
                    obj->speedPercent = 0x28;
                    blend = 5.0f;
                    speed = obj->stickspeed / 15.0f + 0.5f;
                    anim = actor_getDuckWalkAnim();
                } else {
                    blend = 6.0f;
                    speed = 1.5f;
                    anim = 0x16;
                }
            }
        }
        if (anim != 999) {
            actor_playAnim(obj, anim, speed, blend, start, 0.0f, 0);
        }
    } else if (obj->animseq.uh == 0x21 && D_800CC2B1 == 0 && obj->stickspeed == 0.0f &&
               (gCurrentPad->button & Z_TRIG)) {
        actor_playAnim(obj, 0x16, 1.5f, 6.0f, 0.0f, 0.0f, 0);
    }
}

void actor_updateButtonTimers(Actor *obj) {
    gActorPressedButtons = obj->mv->pressedButtons;
    if (obj->mv->buttonsTimer > 0) {
        obj->mv->buttonsTimer -= gFrameSteps;
    } else {
        obj->mv->buttons = 0;
    }
    if (obj->mv->pressedButtonsTimer > 0) {
        obj->mv->pressedButtonsTimer -= gFrameSteps;
    } else {
        obj->mv->pressedButtons = 0;
    }
}

s32 actor_interleaveUpdate(Actor *obj) {
    ActorCtl *ext;

    ext = obj->mv;
    if (ext == NULL) {
        return 1;
    }
    if (obj->ob_matrix_ptr != NULL || level == LEVEL_WMP_VOLCANO_RACE || obj->type == 0x25) {
        ext->skippedTime = 0;
        return 1;
    }
    if ((obj->playernumber & 1) == gActorUpdateParity) {
        if (ext->skippedTime != 0) {
            gSavedFrameStep = gFrameTicks;
            gFrameTicks += obj->mv->skippedTime;
            gFrameDelta = gFrameTicks * 0.5f;
            if (gFrameDelta != 0.0f) {
                gFrameDeltaInv = 1.0f / gFrameDelta;
            } else {
                gFrameDeltaInv = 0.0f;
            }
            obj->mv->skippedTime = 0;
            return 2;
        }
        return 1;
    }
    ext->skippedTime += gFrameTicks;
    return 0;
}

void actor_stepAimPitch(Actor *obj, s8 target, u8 mode) {
    u8 step;
    s32 delta;
    s32 saved;

    delta = (u8)(obj->aimPitch - target);
    if (delta != 0) {
        step = 3;
        if (mode == 16) {
            step = 6;
        }
        saved = delta;
        if (delta >= 128) {
            obj->aimPitch += step;
        } else {
            obj->aimPitch -= step;
        }
        // stop at the target once the difference changes sign
        delta = saved; // matching: the round trip through saved keeps a separate copy of delta in a3
        delta ^= obj->aimPitch - target;
        if ((u8)delta & 0x80) {
            obj->aimPitch = target;
        }
    }
}


void func_1504CA60(Actor *actor) {
    f32 range;
    f32 height;

    height = actor->floorY + 20.0f;
    actor->fallStartY = actor->ypos;
    range = 18.0f;
    if (actor->shad > 30.0f) {
        range = 80.0f;
    }
    if (actor->count3 != 0) {
        range = 80.0f;
        height -= 30.0f;
        if ((actor->shad < 5.0f) && (actor->yspd < 0.0f)) {
            actor->count3 = 0;
            actor->yspd = 45.0f;
        }
    } else if (actor->shad < 20.0f) {
        if ((math_randomU8() & 0x3F) == 0) {
            actor->yspd = 25.0f;
        }
    }
    actor_setHoverGravity(actor, height, 3.8f, height, -3.5f, 80.0f, -range);
    actor->count2 = 1;
}

/*
 * Per-frame update of a player-controlled actor: reads (or overrides) the controller, turns stick input
 * into a move angle/speed, then runs turning, swimming, climbing, pushing, floor collision and water entry.
 */
void actor_updatePlayer(Actor *actor) {
    /* Angle for each 4-bit direction mask. */
    static const u16 gDirMaskAngles[16] = {
        0x0000, 0xC000, 0x4000, 0xFFFF, 0x8000, 0xA000, 0x6000, 0x8000,
        0x0000, 0xE000, 0x2000, 0x0000, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF,
    };
    u16 prevFacing;
    u16 moveAngle;
    s8 turnStep;
    u8 turn;
    u8 turnRate;
    f32 moveSpeed;
#if VERSION >= VERSION_US
    s16 angleDelta;
#endif
    u16 heading;
    s32 diff;
    f32 surfaceDelta;
    s32 lockDiff;
    s32 wantAngle;
    f32 turnLean;
    s32 pushAnim;
    s8 lean;
    f32 startX;
    f32 startZ;
    s32 buttons;
    OSContPad savedPad;
#if VERSION >= VERSION_US
    s32 padOverridden;
#endif
    f32 probeTop;
    s32 mode;
#if VERSION < VERSION_US
    s16 angleDelta;
#endif
    TriggerZone *climb;
    TriggerZone *climbSpot;
    f32 climbTop;
#if VERSION >= VERSION_US
    f32 climbSpeed;
#endif
    f32 animSpeed;
    f32 stickY;
    u32 chance;
    f32 steer;
    f32 climbRate;
    f32 prevSteer;
    s32 turnSize;
    u16 lockAngle;
    u16 minOffset;
    f32 height;
    s32 anim;
    u8 turnLeft;
    f32 phase;
    u16 deflect;
    u16 dirAngle;
    f32 climbInput;
    f32 friction;
    Actor *target;
    f32 tilt;
    f32 steerDiv;
    f32 offsetX;
    f32 offsetZ;
    f32 offsetY;
    f32 pushX;
    f32 pushZ;
    f32 pushY;
    s32 climbAnim;
    f32 climbAnimSpeed;
    u16 moveDelta;
    u16 pad7; // matching: unused; keeps the original stack layout
    s16 stickX;
    u16 pad8; // matching: unused; keeps the original stack layout
    u16 pad9; // matching: unused; keeps the original stack layout
    u16 offset;
    Rope *path;
    s16 stickTurn; // debug only: the stick turn of the 0x81 transport (US uses angleDelta)
    s32 climbIndex;
    s32 physics;
    f32 scratch;
    f32 nudgeX;
    f32 nudgeZ;
    f32 nudgeY;
    f32 follow;
    u8 carry;
    f32 pushScale;
    f32 pushAccel;
    f32 floorY;
    f32 snapRange;
#if VERSION == VERSION_EU
    f32 prevYspd;
#endif

    moveSpeed = 0.0f;
    pushAnim = 0;
    lean = 0;
#if VERSION >= VERSION_US
    gActorNewButtons = gButtonsPressed[dc_glbl_CharNum];
    gActorHeldButtons = gCurrentPad->button;
#endif
    D_800CC2B1 = 0;
    gWaistTiltTarget = 0;
    gWaistTiltDamping = 4.0f;
    prevFacing = actor->angle;
#if VERSION >= VERSION_US
    padOverridden = 0;
    savedPad = *gCurrentPad;
#endif
    debug_conker = 1;
    actor->mv->unk1B3 = 0;
    if (actor->mv->bot != 0) {
        if (actor->stunned == 0) {
            actor_updateChaseAi(actor);
        }
        savedPad = *gCurrentPad;
        gCurrentPad->stick_x = actor->mv->stick_x;
        gCurrentPad->stick_y = actor->mv->stick_y;
        gCurrentPad->button = actor->mv->buttons;
        gActorPressedButtons = actor->mv->pressedButtons;
        buttons = actor->mv->buttons;
        if (actor->CameraPtr == NULL) {
            camera_updateObjectAim(actor, gCurrentPad);
            camera_publishAimRay(actor, gCurrentPad);
        }
        actor_updateButtonTimers(actor);
    } else {
        actor->mv->buttons = gCurrentPad->button;
        gActorPressedButtons = gButtonsPressed[dc_glbl_CharNum];
        buttons = actor->mv->buttons;
    }
    if ((gScreenLayout >= dc_glbl_CharNum) && (gIrisTracking[dc_glbl_CharNum] != 0) && (gIrisClosures[dc_glbl_CharNum] > 0.75f) && (gFrontEndState != 2)) {
        gCurrentPad->stick_x = 0;
        gCurrentPad->stick_y = 0;
        gCurrentPad->button = 0;
        gActorPressedButtons = 0;
#if VERSION >= VERSION_US
        padOverridden = 1;
#endif
        debug_conker |= 2;
    }
    if ((actor->stunned != 0) && (actor->energy != 0) && ((((actor->mv->break_stun & 1) != 0) && (gActorPressedButtons & 0x8000)) || ((actor->mv->break_stun & 2) && (actor_getStickDeflection(gCurrentPad) > 15.0f)))) {
        actor->reactionTimer = 0;
        actor->stunnednum = 3;
        actor_updateStunned(actor, 0.05f);
    }
    if (gIsMultiplayer != 0) {
        if (gFrameSteps < actor->mv->unk1B1) {
            actor->mv->unk1B1 -= gFrameSteps;
            if (actor->fogMode != 4) {
                actor_startFogPulse(actor, 0xFF, 0xFF, 0xFF, 0xBF, 4);
            }
        } else if (actor->fogMode == 4) {
            actor->mv->unk1B1 = 0;
            actor_fadeFogPulse(actor);
        }
        if (((level == LEVEL_WMP_MAIN_WAR) || (level == LEVEL_WMP_BEACH_WAR) || (level == LEVEL_WMP_TUNNELS) || (level == LEVEL_WMP_HEIST) || (level == LEVEL_WMP_RAPTOR)) &&
#if VERSION >= VERSION_US
            (gActorPressedButtons & 4) && !(gActorPressedButtons & 0xC000) && ((s32) actor->shad == 0) && (actor->yspd < 0.0f) &&
            (actor->norun == 0) && (actor->lifting == 0) && (actor->mv->GrenadeThrowState == 0) && (actor->mv->rt_context_b == CONTEXT_B_NONE) &&
#else
            (gCurrentPad->button & 4) && ((s32) actor->shad == 0) && (actor->lifting == 0) &&
            (actor->mv->GrenadeThrowState == 0) && (actor->mv->rt_context_b == CONTEXT_B_NONE) &&
#endif
            ((actor->mv->context_b & ~0x80) != CONTEXT_B_PISS) && (actor->mv->numGrenades != 0)) {
            if ((actor->character_type == MODEL_WEASEL_PATTERNED_SHIRT) || (level == LEVEL_WMP_HEIST) || (level == LEVEL_WMP_RAPTOR)) {
                actor->mv->GrenadeThrowState = 5;
            } else {
                actor->mv->GrenadeThrowState = 1;
            }
        }
    }
    actor->mv->old_keys = gCurrentPad->button;
    if (gCutsceneActorLock != 0) {
        gCurrentPad->stick_x = 0;
        gCurrentPad->stick_y = 0;
        gCurrentPad->button = 0;
        gActorPressedButtons = 0;
        debug_conker |= 4;
    }
    anim_updateIdleTimer(actor);
    actor_applyTaskAttrib(actor);
    func_1504BA38(actor);
    if ((actor->inputLockTimer != 0) || (actor->unk2F8 & 0x10)) {
        gCurrentPad->stick_x = 0;
        gCurrentPad->stick_y = 0;
        gCurrentPad->button = 0;
        gActorPressedButtons = 0;
#if VERSION >= VERSION_US
        padOverridden = 1;
#endif
        D_800cc2bc |= 8;
    }

    if (actor->energy == 0) {
        actor->norun = 0x14;
        if ((actor->stunned == 0) && (actor->mv->death_State == 0)) {
            if ((actor->floorMaterial & 0x1F) == 0xE) {
                actor_kill(actor, 0xD);
            } else if ((actor->floorMaterial & 0x1F) == 0x13) {
                actor_kill(actor, 0xD);
            } else {
                actor_kill(actor, 0);
            }

        }
    }
    if (actor->mv->rt_context_b != CONTEXT_B_TURRET) {
#if VERSION >= VERSION_US
        if (((actor->mv->AimState == 0) || (actor->mv->rt_context_b == CONTEXT_B_PISS)) && (actor->mv->rt_context_b != 0x12) && (actor->mv->rt_context_b != 2) && (actor->mv->rt_context_b != 0x13) && (actor->mv->rt_context_b != 0xA) && (actor->mv->rt_context_b != 0x34)) {
#else
        if (((actor->mv->AimState == 0) || (actor->mv->rt_context_b == CONTEXT_B_PISS)) && (actor->mv->rt_context_b != 2) && (actor->mv->rt_context_b != 0x13) && (actor->mv->rt_context_b != 0xA) && (actor->mv->rt_context_b != 0x34)) {
#endif
            f32 pitchInput;

            mode = actor->mv->rt_context_b;
            debug_conker |= 0x10;
            moveAngle = actor_getDirectionAngle(gCurrentPad->stick_x, gCurrentPad->stick_y, 0);
            moveSpeed = actor_getStickDeflection(gCurrentPad);
            physics = actor->mv->transport;
            if (physics == 2) {
                angleDelta = gCurrentPad->stick_x * gActorStepPercent;
                pitchInput = gCurrentPad->stick_y;
                pitchInput *= 0.6f;
                if (pitchInput > 45.0f) {
                    pitchInput = 45.0f;
                }
                if (pitchInput < -35.0f) {
                    pitchInput = -35.0f;
                }
                if (actor->mv->unk50 > 0) {
                    actor->mv->unk50 -= gFrameSteps;
                    angleDelta = (angleDelta / 3);
                    actor->nojump = 6;
                    pitchInput -= 60.0f;
                } else if ((actor->shad > 100.0f) || (actor->count5 != 0)) {
                    angleDelta = (angleDelta / 2);
                }
                moveSpeed = 135.0f + pitchInput;
                actor->intelhitroute = 0x29;
#if VERSION < VERSION_US
                if (actor->mv->unk6A != 0) {
                    moveSpeed = 0.0f;
                    actor->speed = 0.0f;
                    moveSpeed = actor_getStickDeflection(gCurrentPad);
                }
#endif
                if (actor->mv->bot == 0) {
                    if (actor->norun == 0) {
                        actor->angle -= angleDelta / 9;
                    } else {
                        moveSpeed = 0.0f;
                    }
                    mp_clampRacerAngle(dc_glbl_CharNum, actor);
                    moveAngle = actor->angle - gCameraYawAngle;
                }
                physics = actor->mv->transport;
            }
            if (physics == 0x81) {
                u16 centerAngle;
                u16 maxOffset;

                centerAngle = 0x6000;
#if VERSION >= VERSION_US
                angleDelta = gCurrentPad->stick_x * gActorStepPercent;
                actor->angle -= angleDelta / 8;
#else
                stickTurn = gCurrentPad->stick_x * gActorStepPercent;
                actor->angle -= stickTurn / 8;
#endif
                if (level == LEVEL_THE_WINDMILL) {
                    moveSpeed = 42.0f;
                    centerAngle = actor_getDirectionAngle(2540.0f - actor->xpos, actor->zpos - -160.0f, 0);
                    maxOffset = 0xF000;
                    minOffset = 0x8000;
                } else {
                    maxOffset = 0xB000;
                    minOffset = 0x2000;
                    moveSpeed = 65.0f;
                }
                offset = (actor->angle - centerAngle);
                if (maxOffset < offset) {
                    actor->angle = centerAngle + maxOffset;
                }
                if (offset < minOffset) {
                    actor->angle = centerAngle + minOffset;
                }
                moveAngle = actor->angle - gCameraYawAngle;
                actor->fangle = actor->angle;
                actor->langle = actor->angle;
            }
            if (actor->mv->SniperState != 0) {
                s32 variant;

                moveSpeed = 0.1f;
                actor->langle = (s32) (actor->mv->aimYaw * 182.04445f);
                moveAngle = actor->langle - gCameraYawAngle;
                if (actor->mv->bot != 0) {
                    actor->angle = actor->langle;
                }
                scratch = actor->mv->aimPitch;
                if (scratch > 180.0f) {
                    scratch -= 360.0f;
                }
                scratch *= 0.91022223f;
                lean = scratch;
                if ((gIsMultiplayer != 0) && ((actor->character_type == MODEL_WEASEL_PATTERNED_SHIRT) || (actor->character_type == MODEL_SHC_SOLDIER_VARIANT)) && ((mode == 0x18) || (mode == 0x41) || (mode == 0x23) || (mode == 0x24)) && (gCurrentPad->button & 0x2000) && ((actor->mv->rayHit.hitType == 3) || (actor->mv->rayHit.hitType == 2))) {
                    chance = 0;
#if VERSION == VERSION_EU
                    if (actor->mv->aimTargetTimer < 0x32) {
#else
                    if (actor->mv->aimTargetTimer < 0x3C) {
#endif
                        chance = 0x30;
                    }
                    if (sound_isActorSound1Playing(actor) == 0) {
                            if (chance >= (math_randomU8() & 0x5F)) {
                            if (actor->character_type == MODEL_SHC_SOLDIER_VARIANT) {
                                if ((mode == 0x23) && !(math_randomU8() & 7)) {
                                    actor_playSound(0x586, actor);
                                } else {
                                    variant = (mode == 0x23) ? 4 : 5;
                                    actor_playSound(sound_pickVariant(0x574, variant), actor);
                                }
                            } else if ((gCurrentPad->button & 8) && !(math_randomU8() & 1)) {
                                actor_playSound(0x532, actor);
                            } else {
                                if ((actor->mv->rayHit.hitType == 3) && (actor->mv->rayHit.part == 0xA) && !(math_randomU8() & 3)) {
                                    actor_playSound(0x533, actor);
                                } else {
                                    actor_playSound((math_randomU8() & 3) + 0x534, actor);
                                }
                            }
                        }
                    }
#if VERSION == VERSION_EU
                    actor->mv->aimTargetTimer = 0x64;
#else
                    actor->mv->aimTargetTimer = 0x78;
#endif
                }
                if (actor->mv->aimTargetTimer != 0) {
                    if (gFrameTicks < actor->mv->aimTargetTimer) {
                        actor->mv->aimTargetTimer -= gFrameTicks;
                    } else {
                        actor->mv->aimTargetTimer = 0;
                    }
                }
            } else {
                actor->mv->aimTargetTimer = 0;
            }
#if VERSION < VERSION_US
            if (actor->mv->unk6A == 0) {
                if ((gActorPressedButtons & 0x400) && !(camera_global_Cameras->Mode & 0x20) && (D_800E9D00 & 0x80000)) {
                    actor->mv->unk6A = 1;
                }
            } else if (actor->mv->unk6A != 0) {
                actor->inwater = 0;
                actor->speed = moveSpeed * 2.5f;
                if (moveSpeed > 1.0f) {
                    actor->angle = moveAngle + gCameraYawAngle;
                    actor->speed = moveSpeed * 2.5f;
                    actor->langle = actor->fangle = actor->angle;
                }
                actor->yspd = 0.0f;
                actor->ygrav = 0.0f;
                actor->fallStartY = actor->ypos;
                if (gCurrentPad->button & 0x4000) {
                    actor->yspd = 65.0f;
                }
                if (gCurrentPad->button & 0x8000) {
                    actor->yspd = -65.0f;
                }
                if (gActorPressedButtons & 0x400) {
                    actor->mv->unk6A = 2;
                    if (actor->ypos < actor->waterHeight) {
                        actor->ygrav = 4.0f;
                    }
                }
            }
#endif
            if (actor->mv->lockout > 0) {
                actor->mv->lockout -= gActorStepPercent;
                moveAngle = actor->angle - gCameraYawAngle;
            }
            if (actor->mv->bitten > 0) {
                actor->mv->bitten -= gActorStepPercent;
#if VERSION >= VERSION_US
                if (gActorPressedButtons & 0xC000) {
                    if (actor->shad == 0.0f) {
                        gEventParam = 0xFF030170;
                        actor->speed *= 0.4f;
                        actor->yspd = 10.0f;
                        actor->ygrav = 5.0f;
                    }
                    actor->mv->bitten -= 0x190;
                }
#endif
                if (actor->norun == 0) {
                    phase = ((gActorClock * 0xC) & 0xFF) * 0.024543693f;
                    if (moveSpeed < 5.0f) {
                        moveAngle = actor->angle - gCameraYawAngle;
                    }
#if VERSION >= VERSION_US
                    moveSpeed = 28.0f;
#else
                    moveSpeed = 34.0f;
#endif
                    actor->mv->turn = 4;
                    scratch = math_sin(phase) * 10240.0f;
                    actor->mv->pissed_cycle += 0x10;
                    actor->mv->pissed_angle = (s32)scratch;
                }
            } else {} // matching: the empty else changes block layout
            if ((actor->animseq.uh == 0xBF) || (actor->animseq.uh == 0xC1)) {
                lean = (gCurrentPad->stick_y / 2);
            }
            if (actor->mv->rt_context_b == 0x38) {
                lean -= actor->mv->gunRecoil >> 8;
            }
        } else {
            moveAngle = 0;
            moveSpeed = 0.0f;
            D_800cc2bc |= 0x20;
#if VERSION >= VERSION_US
            if ((actor->mv->rt_context_b == 2) || (actor->mv->rt_context_b == 0x12) || (actor->mv->rt_context_b == 0x13) || (actor->mv->rt_context_b == 0x10) || (actor->mv->rt_context_b == 0xA) || (actor->mv->rt_context_b == 0x34) || ((gCurrentPad->button & 0x10) && (actor->mv->rt_context_b == 0x16)) || (actor->mv->rt_context_b == 9) || (actor->mv->rt_context_b == 0x38) || (actor->mv->rt_context_b == 0x39) || (actor->mv->rt_context_b == 0x37) || (actor->mv->rt_context_b == 0x3B) || (actor->mv->rt_context_b == 0x15) || (actor->mv->rt_context_b == CONTEXT_B_GRENADE) || (actor->mv->rt_context_b == CONTEXT_B_BOMB)) {
#else
            if ((actor->mv->rt_context_b == 2) || (actor->mv->rt_context_b == 0x13) || (actor->mv->rt_context_b == 0x10) || (actor->mv->rt_context_b == 0xA) || (actor->mv->rt_context_b == 0x34) || ((gCurrentPad->button & 0x10) && (actor->mv->rt_context_b == 0x16)) || (actor->mv->rt_context_b == 9) || (actor->mv->rt_context_b == 0x38) || (actor->mv->rt_context_b == 0x39) || (actor->mv->rt_context_b == 0x37) || (actor->mv->rt_context_b == 0x3B) || (actor->mv->rt_context_b == 0x12) || (actor->mv->rt_context_b == 0x15) || (actor->mv->rt_context_b == CONTEXT_B_GRENADE) || (actor->mv->rt_context_b == CONTEXT_B_BOMB)) {
#endif
                if ((actor->mv->rt_context_b == 0x10) || (actor->mv->rt_context_b == 0x14) || (actor->mv->rt_context_b == 0x3F)) {
                    lean = (gCurrentPad->stick_y / 2);
                }
                if ((actor->mv->rt_context_b == 0xC) || (actor->mv->rt_context_b == 0x16) || (actor->mv->rt_context_b == 0x15) || (actor->mv->rt_context_b == 0x38) || (actor->mv->rt_context_b == 0x39) || (actor->mv->rt_context_b == 0x37) || (actor->mv->rt_context_b == 0x3B) || (actor->mv->rt_context_b == 0x12) || (actor->mv->rt_context_b == 9)) {
                    tilt = actor->mv->aimPitch;
                    if (tilt > 180.0f) {
                        tilt -= 360.0f;
                    }
                    tilt *= 0.91022223f;
                    lean = tilt;
                    if (actor->mv->rt_context_b == 0x38) {
                        lean -= actor->mv->gunRecoil >> 8;
                    }
                }
#if VERSION >= VERSION_US
                if ((actor->mv->rt_context_b != 9) && (actor->mv->rt_context_b != 0x38) && (actor->mv->rt_context_b != 0x39) && (actor->mv->rt_context_b != 0x37) && (actor->mv->rt_context_b != 0x3B) && (actor->mv->rt_context_b != 0x15) && (actor->mv->rt_context_b != CONTEXT_B_GRENADE) && (actor->mv->rt_context_b != CONTEXT_B_BOMB)) {
#else
                if ((actor->mv->rt_context_b != 9) && (actor->mv->rt_context_b != 0x38) && (actor->mv->rt_context_b != 0x39) && (actor->mv->rt_context_b != 0x37) && (actor->mv->rt_context_b != 0x3B) && (actor->mv->rt_context_b != 0x12) && (actor->mv->rt_context_b != 0x15) && (actor->mv->rt_context_b != CONTEXT_B_GRENADE) && (actor->mv->rt_context_b != CONTEXT_B_BOMB)) {
#endif
                    actor->langle = (s32) ((actor->mv->aimYaw + 90.0f) * 182.04445f);
                    actor->angle = actor->langle;
                }
            } else if ((actor->mv->rt_context_b != 0x14) && (actor->mv->rt_context_b != 0x3F)) {
                debug_conker |= 0x100;
                gCurrentPad->button &= ~0x2000;
                gActorPressedButtons &= ~0x2000;
            }
            if (actor->mv->rt_context_b != 9) {
                debug_conker |= 0x200;
                gCurrentPad->button &= ~0x8000;
                gActorPressedButtons &= ~0x8000;
            }
        }
    }
#if VERSION >= VERSION_US
    if (!(actor->mv->transport & 0xF) && (actor->energy != 0) && (actor->stunned == 0) && (actor->shad == 0.0f) && ((gIsMultiplayer != 0) || ((actor->mv->rt_context_b == 9) && (actor->mv->matrix_physics == 0)) || (actor->mv->rt_context_b == 0x16) || (actor->mv->rt_context_b == 0x3B)) && ((actor->mv->weapon_status == WEAPON_STATUS_READY) || (actor->mv->weapon_status == WEAPON_STATUS_NONE))) {
#else
    if (!(actor->mv->transport & 0xF) && ((gIsMultiplayer != 0) || ((actor->mv->rt_context_b == 9) && (actor->mv->matrix_physics == 0)) || (actor->mv->rt_context_b == 0x16) || (actor->mv->rt_context_b == 0x3B))) {
#endif
        s32 dirMask;

#if VERSION >= VERSION_US
        dirMask = ((actor->mv->rt_context_b) && ((actor->mv->SniperState == 0) || (actor->mv->rt_context_b == 0x16)) && (actor->mv->GrenadeThrowState == 0)) ? 0xF : 3;
        if ((gCurrentPad->button & dirMask) != 0) {
            dirMask = (gCurrentPad->button & dirMask);
#else
        // debug keeps the button mask in the function-level `lockDiff`, not in dirMask
        lockDiff = ((actor->mv->rt_context_b) && ((actor->mv->SniperState == 0) || (actor->mv->rt_context_b == 0x16)) && (actor->mv->GrenadeThrowState == 0)) ? 0xF : 3;
        if ((gCurrentPad->button & lockDiff) != 0) {
            dirMask = (gCurrentPad->button & lockDiff);
#endif
#if VERSION >= VERSION_US
            if ((actor->mv->SniperState == 0) && (actor->mv->AimState == 0)) {
#else
            if (actor->mv->SniperState == 0) {
#endif
                if (gCurrentPad->stick_y >= 6) {
                    dirMask |= 8;
                } else if (gCurrentPad->stick_y < -5) {
                    dirMask |= 4;
                }
            }
#if VERSION >= VERSION_US
            dirAngle = gDirMaskAngles[dirMask];
            actor->mv->use_cam_butt = 2;
            if (dirAngle != 0xFFFF) {
#else
            deflect = gDirMaskAngles[dirMask]; // debug keeps the D-pad angle in `deflect`
            actor->mv->use_cam_butt = 2;
            if (deflect != 0xFFFF) {
#endif
                if ((actor->speedPercent == 0) || (actor->speedPercent >= 0x42)) {
                    actor->speedPercent = 0x41;
                }
                if (actor->speed > 12.0f) {
                    actor->mv->turn = 4;
                }
                if (actor->angle != actor->langle) {
                    actor->mv->turn = 0;
                }
                actor->langle -= ((gCurrentPad->stick_x * gActorStepPercent) >> 4);
#if VERSION >= VERSION_US
                moveAngle = ((actor->langle + dirAngle) - actor->mv->pssd_waist_tilt) - gCameraYawAngle;
#else
                moveAngle = ((actor->langle + deflect) - actor->mv->pssd_waist_tilt) - gCameraYawAngle;
#endif
                moveSpeed = 34.0f;
                if (actor->mv->SniperState != 0) {
                    actor->angle = moveAngle + gCameraYawAngle;
                }
                actor->mv->unk1B3 = 1;
            } else {
                actor->speed = 0.0f;
            }
        } else if (actor->mv->use_cam_butt != 0) {
            actor->angle = actor->langle;
            if (actor->mv->SniperState != 0) {
                actor->speed = 0.0f;
            }
        }
        
    }
    if (actor->mv->door_walkf_time > 0) {
        actor->norun = 0;
        actor->count5 = 0;
        moveSpeed = 18.0f;
        moveAngle = actor->angle - gCameraYawAngle;
        gCurrentPad->stick_x = 0;
        gCurrentPad->stick_y = 0;
        gCurrentPad->button = 0;
        gActorPressedButtons = 0;
#if VERSION >= VERSION_US
        padOverridden = 1;
#endif
        actor->mv->door_walkf_time -= gFrameSteps;
        D_800cc2bc |= 0x40;
    }
    if (actor->mv->grabState != 0) {
        func_15052260(actor);
    }
    surfaceDelta = actor->waterHeight - actor->prevWaterHeight;
    if (fabsf(surfaceDelta) > 30.0f) {
        surfaceDelta = 0.0f;
    }
    actor->prevWaterHeight = actor->waterHeight;
    if (actor->mv->bot == 0) {
        actor->mv->buttons = gCurrentPad->button;
        actor->mv->pressedButtons = gActorPressedButtons;
    }
    if ((actor->animseq.uh == 0) && (actor->animsp == 0.0f)) {
        actor_playAnim(actor, 0x24, 1.0f, 1.0f, 0.0f, 0.0f, 0);
    }
    if (gCurrentPad->stick_y == 0) {
        actor->mv->hang_ledge = 0;
    }
    if (actor->ledgeState == 0xFF) {
        actor->ledgeState = 0;
    }
    turnRate = 0xC;
    if ((actor->mv->pissed_up > 0) || (actor->mv->rt_context_b == CONTEXT_B_PISS)) {
        actor_updatePissed(actor, &moveAngle, &moveSpeed, &lean);
    }
    actor_stepAimPitch(actor, lean, actor->mv->rt_context_b);
    if (actor->stunned == 0) {
        if (actor->mv->bot != 0) {
            moveAngle = actor->fangle;
            moveSpeed = actor->stickspeed;
        }
        if (moveSpeed > 0.0f) {
            lockAngle = 0;
            lockDiff = 0;
            diff = 0;
            actor->mv->press_angle = moveAngle + D_800cc280;
            if (actor->mv->walk_attrib & 2) {
                lockAngle = actor->mv->lockAngle;
                wantAngle = actor->mv->press_angle;
                lockDiff = actor->mv->lockAngle - wantAngle;
                if (!((lockDiff + 0x2000) & 0xC000)) {
                    actor->mv->press_angle = actor->mv->lockAngle;
                    lockAngle = actor->mv->lockAngle;
                    wantAngle = actor->mv->press_angle;
                    lockDiff = lockAngle - wantAngle;
                }
                if (!((lockDiff + 0xA000) & 0xC000)) {
                    actor->mv->press_angle = lockAngle + 0x8000;
                    wantAngle = actor->mv->press_angle;
                }
                moveAngle = wantAngle - D_800cc280;
            }
        } else {
            actor->mv->press_angle = actor->langle;
        }
        if (actor->inwater != 0) {
            f32 swimSpeed;

            swimSpeed = actor_updateSwim(actor, surfaceDelta);
            moveAngle = actor->mv->press_angle;
            if (actor->mv->unk22 >= 0) {
                actor->mv->unk22 -= gFrameSteps;
                if ((actor->mv->unk22 >= 0x5B) && (actor->mv->unk22 < 0x64)) {
                    actor->mv->unk22 = 0;
                }
            }
            if (actor->mv->unk21 == 0) {
                moveSpeed = swimSpeed;
                moveAngle = actor->angle;
                if (!(gCurrentPad->button & 0x4000)) {
                    if ((actor->mv->unk22 <= 0) && (((actor->waterHeight - 60.0f) - 30.0f) < actor->ypos)) {
                        actor->mv->unk21 = 1;
                        actor->norun = 0xC;
                    }
                }
            } else {
#if VERSION >= VERSION_US
                if ((gActorPressedButtons & 0x4000) && (gIsMultiplayer == 0) && (level != LEVEL_W1_TRAINING)) {
#else
                if (gActorPressedButtons & 0x4000) {
#endif
                    if ((actor->CameraPtr != NULL) && (actor->CameraPtr->Mode != 0x100) && !(actor->mv->water_attribs & 1)) {
                        actor->mv->unk21 = 0;
                        actor->mv->unk22 = 0x76;
                        if (((actor->waterHeight - 60.0f) - 30.0f) < actor->ypos) {
                            actor->vtilt = 20.0f;
                        }
                        actor_playSound(0x66F, actor);
                    }
                }
                actor->mv->turn = 4;
                actor->speedPercent = 0x28;
            }
        } else {
            moveAngle += D_800cc280;
        }
        gPlayerMoveAngle = moveAngle;
        actor->stickspeed = moveSpeed;
        if (actor->speedPercent != 0) {
            moveSpeed *= actor->speedPercent * 0.01f;
        }
        if (actor->lifting >= 0x64) {
            moveSpeed *= 0.8f;
        }
        if ((actor->norun != 0) || (actor->count3 >= 0x79)) {
            moveSpeed = 0.0f;
        }
        actor_tickTimers(actor);
        steerDiv = 4.0f;
        steer = 0.0f;
        if ((actor->inwater != 0) && (actor->mv->unk21 == 0)) {
#if VERSION >= VERSION_US
            if ((actor->stunned == 0) && (actor->animseq.uh != 0x262)) {
#else
            if (actor->stunned == 0) {
#endif
                steer = (gCurrentPad->stick_x / 2);
            }
        } else {
            if ((actor->mv->rt_context_b == 2) || (actor->mv->rt_context_b == 0x13) || (actor->mv->rt_context_b == 0xA) || (actor->mv->rt_context_b == 0x34)) {
                if (actor->mv->AimState != 0) {
                    f32 tiltDeg;

                    tiltDeg = -actor->mv->aimPitch;
                    if ((actor->mv->rt_context_b == 2) || (actor->mv->rt_context_b == 0x13)) {
                        tiltDeg += 30.0f;
                    } else {
                        tiltDeg = -tiltDeg;
                    }
                    steer = (s8) tiltDeg;
                } else {
                    steer = (gCurrentPad->stick_y / 2);
                }
            } else {
                if (actor->norun != 0xFF) {
                    angleDelta = moveAngle - prevFacing;
                    if ((actor->shad < 20.0f) && (actor->speed < 1.5f)) {
                        steer = actor->stickspeed * 0.3f;
                    } else {
                        steer = actor->stickspeed * 1.75f;
                        turnLean = fabsf(angleDelta * 0.00390625f * 5.0f);
                        if (turnLean > 50.0f) {
                            turnLean = 50.0f;
                        }
                        if (turnLean < steer) {
                            steer = turnLean;
                        }
                        if (actor->shad > 30.0f) {
                            steer *= 0.6f;
                        }
                        if (angleDelta >= 0) {
                            steer = 0.0f - steer;
                        }
                    }
                }
                if (((actor->lifting != 0) && (movement_obj[gCurrentActor->lifting - 100].character_type != MODEL_MONEY_BAG)) || (actor->mv->AimState != 0) || (gCurrentPad->button & 0x2000)) {
                    steer = 0.0f;
                }
            }
        }
        if (actor->mv->env_suit != 0) {
            if (actor->animseq.uh == 0x279) {
                if (actor->norun == 0) {
                    if (gCurrentPad->button & 0x8000) {
                        actor->ygrav = 1.1f;
                    } else {
                        if (actor->yspd > 0.0f) {
                            actor->yspd *= 0.85f;
                        }
                        actor->ygrav = 2.5f;
                    }
                }
                if (actor->shad > 0.0f) {
                    actor->lean_angle += (((actor->bodyLean * 4.0f) - actor->lean_angle) * 0.15f);
                    actor->vtilt = actor->speed * 1.5f;
                }
                actor->speedPercent = 0x3C;
                actor->count2 = 1;
                actor->count5 = 0xFF;
            }
            steer *= 0.6f;
            steerDiv = 12.0f;
        }
        if ((actor->slideState == 2) || (actor->animseq.uh == 0xCD)) {
            steer = -steer;
        }
        steer = (steer - actor->bodyLean) / (steerDiv / gActorTimeStep);
        if ((actor->shad < 30.0f) || (actor->mv->env_suit != 0)) {
            if (((steer > 0.0f) && (actor->mv->lean_last < 0.0f)) || ((prevSteer = actor->mv->lean_last, steer < 0.0f) && (prevSteer > 0.0f))) {
                steer = 0.0f;
            } else if (fabsf(steer - prevSteer) > 2.0f) {
                if (prevSteer < steer) {
                    steer = prevSteer + 2.0f;
                } else {
                    steer = prevSteer - 2.0f;
                }
            }
        }
        actor->mv->lean_last = steer;
        if ((gPaused == 0) && (gFrameRateDivider == 0)) {
            actor->bodyLean += steer;
        }
        if (moveSpeed != 0.0f) {
            if (moveAngle != actor->angle) {
                if (actor->speed < 5.0f) {
                    turnStep = 0x19;
                } else {
                    turnStep = (((64.0f - actor->speed) * 0.25f));
                    if (actor->mv->prop >= 3) {
                        turnStep += 1;
                    } else if (actor->count3 > 0) {
                        turnStep = ((51.0f - actor->speed) / 13.0f);
                        if (actor->yspd < -10.0f) {
                            turnStep = 0;
                        }
                    }
                }
                turn = (moveAngle - actor->angle) >> 8;
                turnLeft = turn & 0x80;
                turnSize = turn;
                if (turn >= 0x80) {
                    turn = -turn;
                    turnSize = turn;
                }
                if (actor->unk102 != 0) {
                    turnStep = 5;
                } else if ((turnSize >= 0x51) && (actor->inwater == 0)) {
                    if ((actor->mv->bitten <= 0) && (actor->mv->pissed_up <= 0)) {
                        if ((actor->mv->transport & 0xF) == 1) {
                            if (actor->speed > 7.0f) {
                                turnStep = 0;
                                actor->speed -= 3.5f;
                            } else {
                                turnStep = 6;
                            }
                        } else if (actor->speed < 7.0f) {
                            if (actor->speed > 3.0f) {
                                turnStep = 0xC;
                                actor->speed = 0.0f;
                                if (actor->count5 >= 5) {
#if VERSION >= VERSION_US
                                    if ((actor->mv->weapon_status != WEAPON_STATUS_DRAWING) && (actor->mv->weapon_status != WEAPON_STATUS_PUTTING_AWAY)) {
                                        actor->count5 = 4;
                                    }
#else
                                    actor->count5 = 4;
#endif
                                }
                            }
                        } else {
                            moveSpeed = 0.0f;
                            turnStep = 0;
                            if (actor->waterJumpTimer == 0) {
                                actor->speed -= 2.0f;
                            }
                        }
                    }
                }
                turnStep = ((turnStep * gActorStepPercent) / 100);
                if (actor->lifting >= 0x64) {
#if VERSION < VERSION_US
                    switch (actor->character_type) {
                    case MODEL_BEEHIVE:
                        turnStep = (turnStep / 3);
                        break;
                    default:
                        turnStep = ((turnStep * 2) / 3);
                        break;
                    }
#else
                    turnStep = ((turnStep * 2) / 3);
#endif
                } else if (actor->slideState != 0) {
                    turnStep = 2;
                }
                if (actor->inwater != 0) {
                    turnStep = (turnStep / 4);
                }
                if (actor->mv->turn != 0) {
                    turnStep = ((actor->mv->turn * gActorStepPercent) / 100);
                }
                if (turnSize < turnStep) {
                    turnStep = turnSize;
                }
                if (turnLeft) {
                    actor->angle -= (turnStep << 8);
                } else {
                    actor->angle += (turnStep << 8);
                }
            }
        }
        actor->mv->turn = 0;
        if (actor->slideState != 0) {
            turnRate = 0x10;
            if (actor->slideState & 1) {
                moveAngle = actor->mv->xslopeangle;
            } else {
                moveAngle = actor->mv->xslopeangle ^ 0x8000;
            }
        } else if ((moveSpeed == 0.0f) || (actor->inwater != 0) || (actor->mv->env_suit != 0) || (actor->shad < 50.0f)) {
            moveAngle = actor->angle;
        }
        turn = 0;
        if (actor->mv->matrix_physics != 0) {
            moveAngle = 0x4000;
            turnRate = 0x14;
        } else if ((actor->mv->env_suit != 0) && (actor->lifting == 0)) {
            target = collision_findObjectById(6);
            if (target != NULL) {
                if (actor_distanceXZ(target, actor) < 600.0f) {
                    moveAngle = actor_getDirectionAngle(target->xpos - actor->xpos, actor->zpos - target->zpos, 0);
                } else {
                    actor->mv->turn = 5;
                }
            }
        } else { } // matching: the empty else changes block layout
        if (actor->mv->use_cam_butt == 0) {
            turn = actor_turnFacing(actor, turnRate, moveAngle);
        }
        if ((turn >= 0x5B) && (actor->speed > 12.0f) && (actor->inwater == 0) && (actor->count3 == 0)) {
            moveSpeed = 0.0f;
        }
        if (actor->angle == actor->langle) {
            actor->count2 = 0;
        }
        friction = 0.0f;
        physics = actor->mv->transport;
        if ((physics & 0xF) == 1) {
            if (actor->mv->transport_surface != 0) {
                friction = 0.27f;
            } else {
                friction = 0.8f;
                if (physics == 0x81) {
                    friction = 0.2f;
                }
            }
            steer = 0.65f;
        } else {
            steer = 2.5f;
            if (actor->animseq.uh == 0x16) {
                steer = 3.2f;
                if (gCurrentPad->button & 0x2000) {
                    moveSpeed = 0.0f;
                }
            } else if (actor->lifting != 0) {
                if (actor->character_type == MODEL_BEEHIVE) {
                    steer = 0.75f;
                }
                friction = 0.75f;
            } else if (actor->slideState != 0) {
                moveSpeed = 0.0f;
                steer = 2.0f;
            } else {
                if (actor->mv->bitten > 0) {
                    friction = 4.0f;
                } else {
                    friction = 1.0f;
                }
            }
            if (actor->mv->pissed_up > 0) {
                friction = 1.0f;
                steer = 2.0f;
            }
        }
        if (actor->mv->matrix_physics != 0) {
            steer = 0.0f;
        }
        actor_accelerate(moveSpeed, actor, friction, steer, turn);
        actor_updatePlayerControls(actor, gCurrentPad);
    } else {
        if (actor->inwater != 0) {
            actor_updateSwim(actor, surfaceDelta);
        }
        if (actor->stunned != 0xFF) {
            actor_runPlayerAction(actor, gCurrentPad->button, gActorPressedButtons, actor->shad, 0);
            actor->bodyLean = 0.0f;
            actor->norun = 0;
            actor->count5 = 0;
            if (((actor->animseq.uh == 0xF1) || (actor->animseq.uh == 0xF6)) && (actor->shad == 0.0f)) {
                actor->yspd = 0.0f;
                actor->ygrav = 0.0f;
                actor->noshove |= 0x01008000;
            }
            if (!(actor->reactionFlags & 1) && (actor->speed < 2.0f) && (actor->stunned < 0xD2) && (actor->shad < 10.0f) && (actor->yspd < 0.5f)) {
                actor->stunned = 1;
                actor->reactionTimer = 1;
                actor->stunnednum = 3;
            }
            actor_updateStunned(actor, 0.1f);
            if (actor->reactionFlags & 0x40) {
                height = actor->ypos - gHitAttackerY;
                if (height < 400.0f) {
                    if (height < 10.0f) {
                        height = 10.0f;
                    }
                    actor->angle += (gActorStepPercent * 0x1400) / 100;
                    actor->yspd = (height * 0.06f) + 6.0f;
                    actor->speed = 3.0f;
                    actor_splitVelocity(actor->angle, height, 0.0f, &offsetX, &offsetZ, &offsetY);
                    actor->mv->swing_xvel = offsetX + gHitAttackerX;
                    actor->mv->swing_zvel = offsetZ + gHitAttackerZ;
                    actor->mv->gpoint = 2;
                } else {
                    s32 pad; // matching: an unused local makes this block an IDO -g3 scope (register choice)

                    actor->reactionFlags &= ~0x40;
                    actor->speed = 30.0f;
                    actor->yspd = 90.0f;
                    actor->ygrav = 4.0f;
                }
            }
            if (actor->reactionFlags & 0x80) {
                actor->inputLockTimer = 0;
                actor->imune = 0x5A;
                if ((actor->shad == 0.0f) && (actor->yspd < 24.0f)) {
                    actor->reactionTimer = 0;
                    if (actor->reactionFlags & 0x20) {
#if VERSION >= VERSION_US
                        actor->mv->bitten = 0xFA0;
#else
                        actor->mv->bitten = 0x1388;
#endif
                    }
                }
                if (moveSpeed > 5.0f) {
                    moveAngle += gCameraYawAngle;
                    actor->count2 = 1;
                    actor_turnFacing(actor, 6, moveAngle);
                    actor_splitVelocity(moveAngle, moveSpeed, 0.0f, &pushX, &pushZ, &pushY);
                    actor->ob_overslopex += ((pushX - actor->ob_overslopex) * 0.1000000015f);
                    actor->ob_overslopey += ((pushZ - actor->ob_overslopey) * 0.1000000015f);
                    actor->angle = actor->langle;
                }
            }
        }
    }
    if ((actor->mv->rope != 0) && (actor->stunned == 0)) {
        stickX = gCurrentPad->stick_x;
        stickY = gCurrentPad->stick_y;
        actor->mv->prop = 0;
        actor->bodyLean = 0.0f;
        actor->norun = 0xFF;
        actor->speed *= 0.95f;
        actor->yspd = 0.0f;
        actor->ygrav = 0.0f;
        actor->count3 = 1;
        if ((actor->CameraPtr != NULL) && (actor->CameraPtr->Mode == 0x100)) {
            stickY = 0.0f;
            stickX = 0;
        }
        climbAnimSpeed = stickY;
        if ((stickY == 0.0f) || (stickY < -40.0f)) {
            climbAnimSpeed = 40.0f;
            climbAnim = 0xA4;
            if (stickY < -40.0f) {
                stickY *= 2.0f;
            }
        } else {
            climbAnim = 0x16A;
            if (stickY > 0.0f) {
                climbAnim = 0x98;
            } else {
                climbAnimSpeed = -stickY;
            }
        }
        path = actor->mv->ropePtr;
        climbRate = path->unk2C;
        climbRate = 0.08f / climbRate;
        actor->mv->ropeProgress += stickY * climbRate * gActorTimeStep;
        if (actor->mv->ropeProgress > 1.0f) {
            actor->mv->ropeProgress = 1.0f;
        } else if (actor->mv->ropeProgress < 0.0f) {
            rope_release(actor);
            actor->ygrav = 5.0f;
        }
        actor->fallStartY = actor->ypos;
        actor->mv->side = 8;
        heading = actor->angle + ((stickX * gActorStepPercent) / 5);
        actor->fangle = heading;
        actor->langle = heading;
        actor->angle = heading;
        actor_playAnim(actor, climbAnim, climbAnimSpeed * 0.025f, 6.0f, 0.0f, 0.0f, 0);
    }
    if ((actor->mv->ladder != 0) && (actor->stunned == 0)) {
        if ((actor->CameraPtr != NULL) && (actor->CameraPtr->Mode != 0x100)) {
            climbIndex = (actor->mv->ladder & ~0x80) - 1;
#if VERSION >= VERSION_US
            climbSpeed = gCurrentPad->stick_y;
#else
            scratch = gCurrentPad->stick_y;
#endif
            climbSpot = &zones[climbIndex];
            if ((actor->inwater != 0) && (actor->ypos < actor->waterHeight)) {
                actor->mv->unk96 = 8;
            }
            if (actor->mv->unk96 != 0) {
                actor->mv->unk96 -= 1;
#if VERSION >= VERSION_US
                climbSpeed = 60.0f;
#else
                scratch = 60.0f;
#endif
            }
            actor->mv->swing_xvel = climbSpot->x;
            actor->mv->swing_zvel = climbSpot->z;
            actor->mv->gpoint = 0xA;
            actor->mv->prop = 0;
            actor->speed = 0.0f;
            actor->bodyLean = 0.0f;
            actor->norun = 0xFF;
            actor->ygrav = 0.0f;
            actor->count3 = 1;
            actor->count2 = 1;
            actor->angle = (s32) (climbSpot->yaw * 182.04445f) - 0x4000;
#if VERSION >= VERSION_US
            actor->yspd = climbSpeed * 0.14f;
#else
            actor->yspd = scratch * 0.14f;
#endif
            if (actor->mv->ladderFromTop != 0) {
                actor->yspd = 0.0f;
            }
            actor->fallStartY = actor->ypos;
            actor->mv->side = 8;
        }
    }
    if (actor->mv->grabState == 0) {
        actor_moveHorizontal(actor);
        if (actor->mv->gpoint > 0) {
            actor->mv->gpoint -= gFrameSteps;
            actor->xpos += ((actor->mv->swing_xvel - actor->xpos) * 0.2f);
            actor->zpos += ((actor->mv->swing_zvel - actor->zpos) * 0.2f);
        }
        cutscene_applyObjectTrack(actor, 0, -1);
        actor_applyGravity(actor);
        actor_resolveCollisions(actor, dc_glbl_CharNum);
#if VERSION >= VERSION_US
        if ((gPushedActorIndex != 0) && (actor->mv->pissed_up <= 0) && (actor->lifting == 0)) {
#else
        if ((gPushedActorIndex != 0) && (actor->lifting == 0)) {
#endif
            heading = actor_getDirectionAngle(movement_obj[gPushedActorIndex].xpos - actor->xpos, actor->zpos - movement_obj[gPushedActorIndex].zpos, 0);
            
            if ((actor->shad == 0.0f) && (moveSpeed > 15.0f) && (((gPlayerMoveAngle - heading) - 0x4000) & 0x8000)) {
                f32 heightDiff;

                follow = 0.1f;
                carry = 1;
                if (movement_obj[gPushedActorIndex].character_type == MODEL_SMALL_METAL_BOX) {
                    if (actor->animseq.uh == 0x7A) {
                        u16 otherFacing;
                        u16 quadrant;

                        otherFacing = movement_obj[gPushedActorIndex].langle;
                        diff = actor->angle - otherFacing;
                        quadrant = (diff + 0x2000) & 0xC000;
                        if (quadrant & 0x4000) {
                            movement_obj[gPushedActorIndex].scriptCmd = NULL;
                            movement_obj[gPushedActorIndex].intelwalk = 2;
                            movement_obj[gPushedActorIndex].angle = otherFacing + quadrant;
                            actor->angle = movement_obj[gPushedActorIndex].angle;
                            actor->mv->turn = 1;
                            actor->bodyLean *= 0.4f;
                        }
                    }
                } else {
                    pushScale = 0.3f;
                    pushAccel = 0.5f;
                    heightDiff = fabsf(actor->ypos - movement_obj[gPushedActorIndex].ypos);
                    nudgeX = heightDiff;
                    if (heightDiff > 30.0f) {
                        nudgeX = 30.0f;
                    }
                    nudgeX = (2.0f * movement_obj[gPushedActorIndex].bodyRadius) - nudgeX;
                    actor->bodyLean *= 0.6f;
                    actor->speed = movement_obj[gPushedActorIndex].stickspeed;
                    if (movement_obj[gPushedActorIndex].stickspeed < movement_obj[gPushedActorIndex].speed) {
                        nudgeZ = movement_obj[gPushedActorIndex].speed;
                    } else {
                        nudgeZ = movement_obj[gPushedActorIndex].stickspeed;
                    }
                    actor->mv->turn = ((32.0f - nudgeZ) * 0.125f);
                    if (movement_obj[gPushedActorIndex].character_type == MODEL_TNT_IMP) {
                        if (movement_obj[gPushedActorIndex].scriptVar != 1) {
                            carry = 0;
                        }
                        pushAnim = 0x23;
                        actor->mv->turn = 2;
                        follow = 0.3f;
                        if (actor->speed > 5.0f) {
                            follow = 0.6f;
                        }
#if VERSION < VERSION_US
                    } else if (movement_obj[gPushedActorIndex].character_type == MODEL_MR_BIG_COG) {
                        carry = 0;
                        if (!((gPlayerMoveAngle - 0x5200) & 0xE000)) {
                            movement_obj[gPushedActorIndex].scriptCmd = NULL;
                            movement_obj[gPushedActorIndex].intelwalk = 3;
                            actor->langle = actor->angle = 0x6200;
                            pushAnim = 0x7A;
                            carry = 1;
                        }
#endif
                    } else {
                        pushAnim = 0x18;
                    }
                    if ((pushAnim != actor->animseq.uh) && (movement_obj[gPushedActorIndex].character_type != MODEL_MR_BIG_COG)) {
                        gEventParam = 0xFF08012B;
                        pushAccel = 0.5f;
                        event_playSound1Range1800();
                    }
                    if (movement_obj[gPushedActorIndex].unk224 != 0) {
                        pushScale = movement_obj[gPushedActorIndex].unk224 * 0.01f;
                    }
                    if (carry != 0) {
                        pushAccel = 0.5f;
#if VERSION == VERSION_EU
                        nudgeX *= 1.2f; /* 60/50, presumably for PAL's 50 Hz */
#endif
                        actor_splitVelocity(actor->angle, nudgeX, 0.0f, &nudgeX, &nudgeZ, &nudgeY);
                        actor->xpos += ((((movement_obj[gPushedActorIndex].xpos - nudgeX) + movement_obj[gPushedActorIndex].unkBC) - actor->xpos) * follow);
                        actor->zpos += ((((movement_obj[gPushedActorIndex].zpos - nudgeZ) + movement_obj[gPushedActorIndex].unk148) - actor->zpos) * follow);
                        movement_obj[gPushedActorIndex].angle = actor->angle;
                    }
                    movement_obj[gPushedActorIndex].unk87 = 1;
                    nudgeX = actor->stickspeed * pushScale;
                    if (movement_obj[gPushedActorIndex].character_type == MODEL_POO_BALL) {
                        nudgeX = actor->stickspeed * 0.6f;
#if VERSION >= VERSION_US
                        actor->speed += 2.0f;
#endif
                        pushAccel = 1.0f;
                        actor->mv->turn += 3;
                    }
                    if (movement_obj[gPushedActorIndex].character_type != MODEL_TNT_IMP) {
                        if (movement_obj[gPushedActorIndex].speed < nudgeX) {
                            movement_obj[gPushedActorIndex].speed += (pushAccel * gFrameDelta);
                        }
                    } else {
                        actor->speed = movement_obj[gPushedActorIndex].speed;
                    }
                }
            }
        }
    }
    if ((gIsMultiplayer != 0) && (gCollidedActors != 0) && (actor->mv->on_fire != 0)) {
        actor_igniteTouching(actor);
    }
    actor->theta = (actor->langle + 0x4000) * 0.005493164f;
    cutscene_applyObjectTrack(actor, 0, -1);
    startX = actor->xpos;
    startZ = actor->zpos;
#if VERSION >= VERSION_US
    if (!(actor->noshove & 0x8000)) {
#else
    if ((actor->mv->unk6A != 1) && !(actor->noshove & 0x8000)) {
#endif
        actor_clampToZoneSet(actor, actor->family);
        if (actor->mvmt_control & 0x100000) {
            probeTop = 30000.0f;
        } else {
            probeTop = actor->old_ypos;
        }
#if VERSION >= VERSION_US
        if ((actor->waterHeight != -10000.0f) || ((actor->noshove & 2) == 0) || ((collision_getTriHeightAt(actor->xpos, actor->zpos, actor->floorTriVerts, actor->floorTri.v, &floorY) == 0))) {
            collision_findFloorEx(&actor->floorTriVerts, actor->floorTri.v, &floorY, &actor->waterHeight, &actor->floorMaterial, &actor->floorType, actor->xpos, actor->ypos, actor->zpos, probeTop, 0, actor, -10000.0f, actor->ypos, actor->noshove & 0x04000000);
            if (actor->waterHeight < actor->zoneWaterHeight) {
                actor->waterHeight = actor->zoneWaterHeight;
            }
        }
#else
        if ((actor->waterHeight != -10000.0f) || ((actor->noshove & 2) == 0) || (actor->mv->unk6A == 2) || ((collision_getTriHeightAt(actor->xpos, actor->zpos, actor->floorTriVerts, actor->floorTri.v, &floorY) == 0))) {
            collision_findFloorInRange(&actor->floorTriVerts, actor->floorTri.v, &floorY, &actor->waterHeight, &actor->floorMaterial, &actor->floorType, actor->xpos, actor->ypos, actor->zpos, probeTop, 0, actor, -10000.0f, actor->ypos);
            actor->propNum = gFloorQueryProp;
            if (actor->waterHeight < actor->zoneWaterHeight) {
                actor->waterHeight = actor->zoneWaterHeight;
            }
            if (actor->mv->unk6A == 2) {
                actor->mv->unk6A = 0;
                if (actor->waterHeight <= actor->ypos) {
                    actor->ygrav = 4.0f;
                }
            }
        } else {
            // matching: empty else. The debug ROM keeps this arm as a block of its own (the then-arm ends with a
            // branch over it); whatever it held compiled to no code. Without it the branch is missing (2 instructions).
        }
#endif
        if (actor->ypos < floorY) {
            snapRange = 30.0f;
        } else {
            snapRange = 15.0f;
        }
        if ((actor->noshove & 4) && (actor->mv->side <= 0) && (actor->mv->grabState == 0) && (actor->ledgeState == 0) && (actor->attach_char == 0) && ((actor->mv->bot == 0) || (actor->xpos != actor->old_xpos) || (actor->ypos != actor->old_ypos) || (actor->zpos != actor->old_zpos))) {
#if VERSION == VERSION_EU
            prevYspd = actor->yspd;
#endif
#if VERSION >= VERSION_US
            if (actor->noshove & 0x08000000) {
                D_800CBDD3 = 1;
            }
            if (actor->mv->transport == 2) {
                D_800CBDD4 = 1;
            }
#endif
            collision_resolveActorWalls(actor->old_xpos, actor->old_ypos, actor->old_zpos, actor, 1, 1);
#if VERSION >= VERSION_US
            D_800CBDD4 = 0;
            D_800CBDD3 = 0;
#endif
#if VERSION == VERSION_EU
            if (actor->stunned != 0 && actor->yspd == 0.0f && prevYspd < 0.0f && prevYspd > -20.0f) {
                typedef s32 padA; // matching: a scope with a declaration (-g3) keeps the store before the branch
                                  // over the else (as1 fills its delay slot from the target); a block-local prevYspd moves its slot, 0xBC to 0x98
                actor->yspd = prevYspd;
            }
#endif
        } else {
            gLedgeHeight1 = gLedgeHeight2 = -32768.0f;
        }
        if ((startX != actor->xpos) || (startZ != actor->zpos)) {
            scratch = -10000.0f;
            actor->mvmt_control |= 0x10000;
            if ((scratch != actor->waterHeight) || (floorY != scratch) || !(actor->noshove & 2) || (collision_getTriHeightAt(actor->xpos, actor->zpos, actor->floorTriVerts, actor->floorTri.v, &floorY) == 0)) {
#if VERSION >= VERSION_US
                collision_findFloorEx(&actor->floorTriVerts, actor->floorTri.v, &floorY, &actor->waterHeight, &actor->floorMaterial, &actor->floorType, actor->xpos, actor->ypos, actor->zpos, probeTop, 0, actor, scratch, actor->ypos, actor->noshove & 0x04000000);
#else
                collision_findFloorInRange(&actor->floorTriVerts, actor->floorTri.v, &floorY, &actor->waterHeight, &actor->floorMaterial, &actor->floorType, actor->xpos, actor->ypos, actor->zpos, probeTop, 0, actor, scratch, actor->ypos);
#endif
                if (actor->waterHeight < actor->zoneWaterHeight) {
                    actor->waterHeight = actor->zoneWaterHeight;
                }
            }
            heading = actor_getDirectionAngle(actor->xpos - startX, startZ - actor->zpos, 0);
            moveDelta = actor->angle - heading;
            if (actor->mv->transport == 2) {
                if ((moveDelta >= 0x1E01) && (moveDelta < 0xE200)) {
                    dirAngle = actor->angle - heading - 0x8000;
                    if (dirAngle & 0x8000) {
                        deflect = (dirAngle >> 2) + 0x9800;
                    } else {
                        deflect = (dirAngle >> 2) + 0x2800;
                    }
                    actor->angle = heading - deflect;
                    if (actor->mv->camjolt <= 0) {
                        if ((actor->energy == 1) || ((moveDelta >= 0x5E01) && (moveDelta < 0xA200))) {
                            actor->energy = 0;
                            particle_spawnBreakup(actor, 0xFF, 1);
                            actor_kill(actor, 8);
                        } else if (actor->energy != 0) {
#if VERSION >= VERSION_US
                            if (gIsMultiplayer == 0) {
                                gEventParam = 0xFF0201D6;
                                event_playSound1Range4000();
                            }
#else
                            gEventParam = 0xFF0201D6;
                            event_playSound1Range4000();
#endif
                            actor->energy -= 1;
                        }
                        actor->mv->camjolt = 0x14;
                        if (moveDelta >= 0x5E01) {} // matching: dead test the original evaluates
                    }
                }
#if VERSION >= VERSION_US
                if (actor->speed > 30.0f) {
                    actor->speed *= 0.7f;
                    actor->norun = 0xC;
                }
#else
                actor->speed *= 0.7f;
                actor->norun = 0xC;
#endif
                if ((actor->energy != 0) && (sound_isActorSound2Playing(actor) == 0)) {
                    gEventParam = 0xFF08030A;
                    event_playSound2Range1800();
                }
            } else {
                turnSize = actor->inwater;
                if (turnSize == 0) {
                    if (actor->shad > 60.0f) {
                        if ((moveDelta >= 0x5E01) && (moveDelta < 0xA200) && (turnSize != 0x64) /* matching: always true here, still emitted */ &&
#if VERSION >= VERSION_US
                            (actor->speed > 14.0f)) {
                            actor->speed = 14.0f;
#else
                            (actor->speed > 15.0f)) {
                            actor->speed = 15.0f;
#endif
                        }
#if VERSION >= VERSION_US
                    } else if ((actor->mv->env_suit == 0) && (actor->mv->unk1B3 == 0) && (actor->lifting == 0) && (moveDelta >= 0x5E01) && (moveDelta < 0xA200) && (((scratch = actor->speed) > 10.0f) || ((actor->mv->duck_tilt == 0) && (scratch > 2.0f)))) {
                        if (scratch > 14.0f) {
                            actor->speed = 14.0f;
                        }
                        if ((actor->mv->transport == 0) && (actor->mv->weapon_status == WEAPON_STATUS_NONE)) {
                            pushAnim = 0x7A;
                            if ((actor->count3 == 0) && (actor->count5 == 0)) {
                                actor->theta = (heading - 0x4000) * 0.005493164f;
                            }
                        }
#else
                    } else if ((actor->mv->env_suit == 0) && (actor->mv->unk1B3 == 0) && (moveDelta >= 0x5E01) && (moveDelta < 0xA200) && (((scratch = actor->speed) > 10.0f) || ((actor->mv->duck_tilt == 0) && (scratch > 2.0f)))) {
                        if (scratch > 14.0f) {
                            actor->speed = 14.0f;
                        }
                        pushAnim = 0x7A;
                        if ((actor->count3 == 0) && (actor->count5 == 0)) {
                            actor->theta = (heading - 0x4000) * 0.005493164f;
                        }
#endif
                    }
                }
            }
        }
        gFloorMaterialClass = (actor->floorMaterial >> 28) & 7;
        if (gFloorMaterialClass >= 7) {
            gFloorMaterialClass = 0;
        }
        actor->floorY = floorY;
        actor->mv->transport_surface = 0;
        physics = actor->mv->transport;
        if ((physics & 0xF) == 1) {
            if (actor->ygrav < 1.0f) {
                actor->ygrav = 5.0f;
            }
            if ((floorY + 45.0f) < actor->waterHeight) {
                actor->mv->transport_surface = 1;
                snapRange = 0.0f;
            }
        } else if (physics == 2) {
            if (floorY == -10000.0f) {
                actor->energy = 0;
                particle_spawnBreakup(actor, 0xFF, 1);
                actor_kill(actor, 8);
            }
            if (actor->mv->unk50 <= 0) {
                func_1504CA60(actor);
            }
            actor->heightOffset = 0x1E;
            actor->targetHeightOffset = actor->heightOffset;
            if ((gFrameTicks < actor->mv->itemRemaining) && (actor->energy != 0)) {
                actor->mv->itemRemaining -= gFrameTicks;
                actor->speed = 254.0f;
            } else {
                actor->mv->itemRemaining = 0;
            }
            if ((actor->mv->pressedButtons & 0x2000) && (actor->energy != 0)) {
                effect_useHeldItem(actor, actor->mv->context_b & 0x7F);
            }
        }
        if ((actor->ypos < (floorY + snapRange)) && (actor->yspd < 0.0f) && ((snapRange > 20.0f) || (actor->shad == 0.0f))) {
            actor->ypos = floorY - 1.0f;
        }
        if ((actor->mv->transport == 2) || (actor->mv->matrix_physics != 0)) {
            actor_landNonPlayer(actor, actor->floorY);
        } else {
            actor_landPlayer(actor, actor->floorY);
        }
        if (actor->mv->ladder != 0) {
            actor->vtilt = 0.0f;
            if (actor->stunned == 0) {
                if ((actor->CameraPtr != NULL) && (actor->CameraPtr->Mode != 0x100)) {
                    climbInput = gCurrentPad->stick_y;
                    climbIndex = (actor->mv->ladder & ~0x80) - 1;
                    climb = &zones[climbIndex];
                    if (actor->mv->unk96 != 0) {
                        climbInput = 60.0f;
                    }
                    climbTop = (climb->y + climb->ySize);
                    animSpeed = (climbInput * 0.025f);
                    actor->fallStartY = actor->ypos;
                    if (actor->mv->ladderFromTop != 0) {
                        actor->count5 = 0xFF;
                        actor->norun = 0xC;
                        animSpeed = 1.0f;
                        actor->unk100 |= 0x20;
                        anim = 0x31A;
                    } else {
                        if ((climbTop <= actor->ypos) && (climbInput >= 0.0f)) {
                            animSpeed = 1.0f;
                            anim = 0x206;
                        } else {
                            anim = 0x297;
                            if (climbInput >= 0.0f) {
                                anim = 0x193;
                            } else {
                                animSpeed = -(climbInput * 0.025f);
                            }
                        }
#if VERSION >= VERSION_US
                        actor->floorMaterial &= ~0x1F;
                        if (level == LEVEL_W2_WARBOSS) {
                            actor->floorMaterial |= 9;
                        } else {
                            actor->floorMaterial |= 3;
                        }
#endif
                        if ((climbTop - 80.0f) <= actor->ypos) {
                            if (!(actor->mv->ladder & 0x80)) {
                                actor->ledgeState = 2;
                                animSpeed = 3.0f;
                                anim = 0x262;
                                actor->mv->ladder = 0;
                            } else if (climbTop <= actor->ypos) {
                                animSpeed = 1.0f;
                                anim = 0x206;
                                actor->yspd = 0.0f;
                                actor->ypos = climbTop;
                            }
                        } else if (actor->ypos < climb->y) {
                            actor->norun = 0;
                            actor->mv->ladder = 0;
                            actor->ygrav = 4.0f;
                        }
                        if ((actor->mv->ladder == 0) && (actor->inwater != 0)) {
                            actor->ygrav = 0.0f;
                        }
                    }
                    if (anim != -1) {
                        actor_playAnim(actor, anim, animSpeed, 6.0f, 0.0f, 0.0f, 0);
                    }
                }
            }
            if (actor->shad == 0.0f) {
                if (actor->mv->ladderFromTop == 0) {
                    actor->mv->ladder = 0;
                    actor->norun = 6;
                    actor->ygrav = 4.0f;
                }
            }
        }
    }
    if ((actor->shad == 0.0f) && (actor->mv->transport != 2) && (actor->energy != 0) && ((actor->floorMaterial & 0x1F) == 0xE)) {
#if VERSION < VERSION_US
        CollisionHit ground;

#endif
        actor_hitScripted(actor, 1, actor->langle, -1);
        actor->reactionFlags |= 0x80;
#if VERSION < VERSION_US
        particle_startActorEmitter(actor, 11, 0, 1, 0xFF, 1, "movement_man");
        collision_initHitFromObject(&ground, actor);
        particle_spawnGroundCluster((Vec3f *)&actor->xpos, &ground, 0xFF, 1); // xpos, ypos, zpos as one Vec3f
#endif
    }
    if ((actor->floorY < -9000.0f) && (actor->yspd < -120.0f)) {
        actor->mv->over_edge += gFrameSteps;
        if (actor->mv->over_edge >= 0x24) {
            event_finishDeathOutsideCutscene();
        }
    } else {
        actor->mv->over_edge = 0;
    }
    actor_updateSlopeTilt(actor, startX, startZ, moveAngle);
    if (actor->mv->transport == 0) {
        if ((actor->shad > 5.0f) && (actor->ledgeState == 0) && (actor->norun == 0) && (actor->mv->rt_context_b == CONTEXT_B_NONE) && (actor->mv->env_suit == 0) && (actor->stunned == 0) && (actor->mv->bitten == 0) && (actor->inwater == 0) && (actor->lifting == 0) && (actor->floorY != -10000.0f) && (actor->energy != 0) && (actor->mv->pissed_up == 0) && (actor->mv->transport == 0) && (actor->slideState == 0) && ((actor->fallStartY - actor->ypos) < 450.0f)) {
            s16 ledgeAngle;
            s32 ledge;
            f32 ledgeY;

            ledge = 0;
            if (gLedgeHeight1 != -32768.0f) {
                ledgeAngle = (((actor->theta + gLedgeAngle1) - 90.0f) / 1.40625f);
                ledgeY = gLedgeHeight1;
                ledge = 1;
            } else if ((gLedgeHeight2 != -32768.0f) && (actor->speed < 10.0f)) {
                ledgeAngle = ((actor->theta + gLedgeAngle2 + 90.0f) / 1.40625f);
                ledgeY = gLedgeHeight2;
                ledge = 2;
            }
            if (ledge != 0) {
                actor->angle = (ledgeAngle << 8);
                actor->langle = actor->angle;
                actor->ypos = ledgeY - 25.0f;
                actor->xpos = gLedgeX;
                actor->zpos = gLedgeZ;
                actor->mv->hang_ledge = 1;
                actor->mv->save_done = 0;
                actor->norun = 0xFF;
                actor->ledgeState = 1;
                actor->count3 = 1;
                actor->speed = 0.0f;
                actor->yspd = 0.0f;
                actor->ygrav = 0.0f;
                actor->fallStartY = actor->ypos;
                actor_playAnim(actor, 0x42, 1.0f, 1.0f, 0.0f, 0.0f, 0);
                actor->mv->camjolt = 0xC;
            }
        }
#if VERSION >= VERSION_US
        if (actor->yspd < 5.0f) {
#else
        if ((actor->yspd < 5.0f) && (actor->mv->unk6A == 0)) {
#endif
            if ((actor->waterHeight != -10000.0f) && (actor->ypos < (actor->waterHeight - 60.0f)) && (actor->inwater != 1)) {
                f32 splashSpeed;

                splashSpeed = 4.0f;
                actor->mv->save_done = 0;
                actor->mv->prop = 0;
                actor->inwater = 1;
                actor->ob_slopex = 0.0f;
                actor->ob_slopey = 0.0f;
                actor->sliding = 0;
                actor->fallStartY = actor->ypos;
                actor->speed *= 0.5f;
                actor->angle = actor->langle;
                actor->mv->unk22 = 0;
                if (gLevelLoadState == 0) {
                    actor->mv->unk21 = 1;
                    actor->underwaterTime = 0;
                }
                if ((actor->mv->water_attribs & 1) && (gIsMultiplayer == 0)) {
                    collision_createPartSet(actor, 0x38, 0.0f, 0);
                    splashSpeed = 4.0f;
                }
                if (actor->slideState == 2) {
                    actor->angle ^= 0x8000;
                    actor->langle = actor->angle;
                    actor->speed = 20.0f;
                    actor->vtilt = -30.0f;
                }
                actor->slideState = 0;
                if ((actor->animseq.uh == 0x3C) || (actor->animseq.uh == 0x3B)) {
                    splashSpeed = 0.0f;
                    actor->yspd *= 0.5f;
                    actor->ygrav = -2.4f;
                    actor->vtilt = 89.0f;
                } else {
                    actor->yspd *= 0.4f;
                    actor->ygrav = -3.0f;
                }
                actor->stunned = 0;
                actor->wantspeed = 0.0f;
                actor->count3 = 0;
                actor->unkA9 = 0;
#if VERSION >= VERSION_US
                if ((actor->mv->ladder == 0) && (actor->energy != 0)) {
#else
                if (actor->mv->ladder == 0) {
#endif
                    event_playAnim(0xD1, 2.0f, splashSpeed);
                    actor->norun = 0;
                }
                if (actor->energy == 0) {
                    actor->norun = 0xFF;
                    actor_kill(actor, 4);
#if VERSION >= VERSION_US
                    actor->stunned = 0xFF;
#endif
                }
            }
        }
    }
    func_1505250C(actor, 1);
    if (actor->heightOffset < -0x5D) {
        actor->energy = 0;
        actor_kill(actor, 3);
    }
    if (actor->doing_hit != 0) {
        actor_testAttack(actor, dc_glbl_CharNum);
    }
    if (actor->count1 >= 9) {
        actor->count2 = 1;
    }
    if (actor->count5 != 0) {
        if (actor->count5 != 0xFF) {
            if (gFrameSteps >= actor->count5) {
                actor->count5 = 0;
            } else {
                actor->count5 -= gFrameSteps;
            }
        }
        if ((actor->animseq.uh == 0x36) || (actor->animseq.uh == 0x19D)) {
#if VERSION >= VERSION_US
            if ((actor->speed > 8.0f) && (actor->norun == 0)) {
#else
            if (actor->speed > 8.0f) {
#endif
                actor->count5 = 0;
                moveSpeed = actor->speed;
            }
        }
    } else {
        actor->speedPercent = 0;
    }
    if (actor->unkA8 != 0) {
        actor->unkA8 -= 1;
    }
    if (actor->unk102 != 0) {
        actor->unk102--;
        actor->ygrav = 5.0f;
        if (actor->unk102 == 0) {
            event_playFallAnim();
        }
    }
    if (actor->unk100 & 1) {
        if (actor->mv->rt_context_b == CONTEXT_B_NONE) {
            if (
#if VERSION >= VERSION_US
                (actor->mv->weapon_status != WEAPON_STATUS_DRAWING) && (actor->mv->weapon_status != WEAPON_STATUS_PUTTING_AWAY) &&
#endif
                (actor->inwater == 0) && (actor->stunned == 0) && (D_800CC2B1 == 0) && ((actor->norun == 0) || (actor->animseq.uh == 0x279)) && (actor->mv->pissed_up <= 0) && (actor->shad == 0.0f) && (gCurrentPad->button & 0x2000)) {
                actor->count3 = 0;
                actor->count5 = 0;
                actor->unk100 &= 0xFE;
                actor->angle = actor->langle;
            }
        }
    }
#if VERSION >= VERSION_US
    if (((actor->fallStartY - actor->ypos) > 600.0f) && (actor->mv->death_State == 0)) {
        if ((actor->mv->weapon_status != WEAPON_STATUS_DRAWING) && (actor->mv->weapon_status != WEAPON_STATUS_PUTTING_AWAY) && (actor->waterHeight == -10000.0f)) {
            if ((actor->animseq.uh != 0x101) && (actor->inwater == 0)) {
                if (actor->animseq.uh != 0xCF) {
                    s32 sound;

                    sound = 0x2007E5;
                    if (event_resolveSoundCommand(actor, &sound, 1) != 0) {
                        actor_playSound(sound, actor);
                    }
                }
#else
    if ((actor->fallStartY - actor->ypos) > 600.0f) {
        if (actor->waterHeight == -10000.0f) {
            if ((actor->animseq.uh != 0x101) && (actor->inwater == 0)) {
                if (actor->animseq.uh != 0xCF) {
                    if (actor->character_type == MODEL_WEASEL_PATTERNED_SHIRT) {
                        actor_playSound((math_random() & 1) + 0x46C, actor);
                    } else {
                        actor_playSound((math_random() & 7) + 0x169, actor);
                    }
                }
#endif
                actor->mv->prop = 0;
                actor_playAnim(actor, 0xCF, 1.0f, 2.0f, 0.0f, 0.0f, 0);
                actor->count5 = 0xC8;
            }
        }
    }
    actor->mv->duck_tilt = 0;
    actor_updateWalkAnim(actor, pushAnim, moveSpeed);
    {
        f32 dx;
        f32 dz;

        dx = actor->xpos - actor->old_xpos;
        dz = actor->zpos - actor->old_zpos;
        actor->mv->actual_speed = 2.0f * sqrtf((dx * dx) + (dz * dz));
        actor->mv->walk_attrib = 0;
#if VERSION >= VERSION_US
        if ((actor->mv->bot != 0) || (padOverridden != 0)) {
#else
        if (actor->mv->bot != 0) {
#endif
            *gCurrentPad = savedPad;
        }
        actor->mv->prevButtons = buttons;
    }
}

/* Tilts the actor toward the slope of the ground under it (pitch/roll and the unk164/unk168 lean). */
void actor_tiltToGround(Actor *actor) {
    f32 slopeX;
    f32 slopeZ;
    f32 normalX;
    f32 normalZ;
    f32 leanRate;

    if (actor->shad <= 0.0f) {
        s32 clamped;
        f32 gain;
        f32 damping;
        f32 scale;
        f32 rise;
        f32 roll;

        gain = 0.6999999881f;
        damping = 0.3000000119f;
        scale = 35.0f;
        // matching: a literal spelled unlike gain's is not CSE'd with it by IDO
        rise = 0.69999998807907104f;
        if ((actor->character_type == MODEL_TANK) || (actor->character_type == MODEL_TANK_LARGE)) {
            gain = 0.8999999762f;
            damping = 0.200000003f;
            scale = 7.0f;
            rise = 0.6000000238f;
        }
        collision_getTriSlope(actor->floorTriVerts, actor->floorTri.v, &normalX, &normalZ, &leanRate, &slopeX, &slopeZ);
        if (actor->noshove & 0x100000) {
            f32 pitch;

            collision_getTriSlope(actor->floorTriVerts, actor->floorTri.v, &normalX, &normalZ, &leanRate, &slopeX, &slopeZ);
            roll = actor_slopeToAngles(actor, slopeX, slopeZ, &pitch, 50.0f);
            pitch *= gain;
            actor->vtilt += (pitch - actor->vtilt) * damping;
            actor->lean_angle += (roll * gain - actor->lean_angle) * damping;
        }
        if (!(actor->noshove & 0x80000)) {
            return;
        }
        if (actor->unk226 != 0) {
            scale = actor->unk226;
        }
        if ((fabsf(slopeX) < 0.09000000358f) && (fabsf(slopeZ) < 0.09000000358f)) {
            slopeX = 0.0f;
            leanRate = 0.200000003f;
            slopeZ = 0.0f;
        } else {
            f32 steepness;

            clamped = 0;
            if (fabsf(slopeX) > 1.0f) {
                // matching: 1.00000000f (not 1.0f) keeps IDO from reusing the comparison's 1.0f register
                if (slopeX < 0.0f) {
                    slopeX = -1.0f;
                } else {
                    slopeX = 1.00000000f;
                }
                clamped = 1;
            }
            if (fabsf(slopeZ) > 1.0f) {
                if (slopeZ < 0.0f) {
                    slopeZ = -1.0f;
                } else {
                    slopeZ = 1.00000000f;
                }
                clamped = 1;
            }
            if (clamped && (actor->character_type == MODEL_TANK_LARGE)) {
                if (actor->speed > 15.0f) {
                    actor->speed *= 0.8000000119f;
                }
                if (actor->norun < 8) {
                    actor->norun = 6;
                }
            }
            steepness = sqrtf(slopeX * slopeX + slopeZ * slopeZ);
            slopeX *= scale;
            slopeZ *= scale;
            leanRate = steepness * rise + 0.05000000075f;
        }
    } else {
        slopeZ = 0.0f;
        slopeX = 0.0f;
        leanRate = 0.1000000015f;
    }
    actor_stepVector2D(-slopeX, -slopeZ, leanRate, &actor->ob_slopex, &actor->ob_slopey);
}


/* Ground/water tilt for a player-like actor: slides on steep slopes, then eases roll (unkC4) and pitch (unkB8). */
void actor_updateSlopeTilt(Actor *actor, f32 x, f32 z, u16 facing) {
    f32 roll;
    f32 pitch;
    f32 blend;
    f32 height;
    u8 bumped;

    roll = 0.0f;
    bumped = 0;
    blend = 0.200000003f;
#if VERSION >= VERSION_US
    height = actor->shad;
#else
    if (actor->mv->unk6A != 0) {
        return;
    }
    height = actor->shad - 20.0f;
    roll = 0.0f;
#endif
    pitch = 0.0f;
    if (actor->inwater == 0) {
        s32 wasSliding;
        f32 dx;
        f32 dy;
        f32 dz;
        f32 moved;
        f32 normalX;
        f32 normalZ;
        f32 leanRate;
        u16 moveAngle;
        f32 animSpeed;
        u16 heading;
        f32 sway;
        s16 shake;
        s32 kind;
        u16 anim;

        wasSliding = actor->sliding;
        normalX = 0.0f;
        normalZ = 0.0f;
        leanRate = 3.0f;
        if (actor->mv->transport == 2) {
            collision_getTriSlope(actor->floorTriVerts, actor->floorTri.v, &normalX, &normalZ, &leanRate, &roll, &pitch);
            if ((((roll * roll) + (pitch * pitch)) > 1.39999998f) && ((roll * roll) + (pitch * pitch) < 1000.0f)) {
                actor->nojump = 6;
                if ((height < 80.0f) && (actor->norun == 0)) {
                    mp_alignRacerToTrack(dc_glbl_CharNum, actor);
                }
            }
#if VERSION >= VERSION_US
            if (height >= 0.0f) {
#else
            if (height > 0.0f) {
#endif
                normalX = 0.0f;
                normalZ = 0.0f;
                roll = 0.0f;
                pitch = 0.0f;
                leanRate = 3.0f;
            }
#if VERSION >= VERSION_US
        } else if (((height <= 0.0f) || (actor->slideState != 0)) && (actor->mv->transport_surface == 0)) {
            collision_getTriSlope(NULL, actor->floorTri.v, &normalX, &normalZ, &leanRate, &roll, &pitch);
        }
#else
        } else if (((height < 0.0f) || (actor->slideState != 0)) && (actor->mv->transport_surface == 0)) {
            collision_getTriSlope(actor->floorTriVerts, actor->floorTri.v, &normalX, &normalZ, &leanRate, &roll, &pitch);
        }
#endif
        if ((actor->mv->transport == 0) && (actor->mv->bot == 0) &&
            (((gFloorMaterialClass == 0) && ((((roll * roll) + (pitch * pitch)) > 1.0f) || (((actor->floorMaterial >> 12) & 0xF) == 4))) ||
             ((gFloorMaterialClass != 0) && (actor->mv->env_suit != 0))) &&
            (((actor->floorMaterial >> 12) & 0xF) != 3)) {
            gFloorMaterialClass = 1;
            bumped = 1;
        }
        kind = (actor->stand_on_char != 0) ? movement_obj[actor->stand_on_char - 1].character_type : -1;
        if (gFloorMaterialClass == 0) {
            normalX = 0.0f;
            normalZ = 0.0f;
            leanRate = 3.0f;
        }
        switch (kind) {
        case 8:
            bumped = 0;
            break;
        case 0x49:
            bumped = 0;
            break;
        }
        if ((gFloorMaterialClass != 0) && (actor->shad < 5.0f) && (actor->slideState != 0)) {
            actor->sliding = 1;
            if (actor->norun != 0xFE) {
                actor->norun = gFrameSteps + 1;
            }
        } else {
            actor->sliding = 0;
        }
        dx = x - actor->old_xpos;
        dy = actor->ypos - actor->old_ypos;
        dz = z - actor->old_zpos;
        moved = 2.0f * sqrtf((dx * dx) + (dy * dy) + (dz * dz)) * gFrameDeltaInv;
        if (actor->sliding - wasSliding) { // matching: the original tests the difference (subu + bnez), not !=
            if (actor->sliding != 0) {
                actor->ob_slopex = dx * gFrameDeltaInv;
                actor->ob_slopey = dz * gFrameDeltaInv;
                actor->speed = 0.0f;
            } else {
                actor->speed = moved;
                if (moved < 22.0f) {
                    actor->speed = 22.0f;
                }
                if (actor->slideState == 3) {
                    actor->slideState = 0;
                    if (actor->norun != 0xFE) {
                        actor->norun = 0;
                    }
                    actor->speed = 17.8999996f;
                }
                actor->angle = actor_getDirectionAngle(x - actor->old_xpos, actor->old_zpos - z, 0);
                actor->ob_slopex = 0.0f;
                actor->ob_slopey = 0.0f;
                actor->ob_overslopex = 0.0f;
                actor->ob_overslopey = 0.0f;
            }
        }
        if ((gFloorMaterialClass != 0) && (actor->shad < 5.0f)) {
            animSpeed = 1.0f;
            actor->nojump = gFrameSteps + 8;
            actor->slopeAngle = actor_getDirectionAngle(-normalX, normalZ, 0);
            moveAngle = actor_getDirectionAngle(actor->xpos - actor->old_xpos, actor->old_zpos - actor->zpos, 0);
            gFloorMaterialClass = 1;
            if (actor->slideState == 0) {
                leanRate = D_800990C0[gFloorMaterialClass];
                if ((u8)(((actor->slopeAngle - moveAngle) >> 8) + 0x30) < 0x60) {
                    heading = (actor->stickspeed > 8.0f) ? facing : actor->langle;
                    if (bumped != 0) {
                        actor->slideState = 3;
                        anim = 0x28E;
                        animSpeed = 2.0f;
                    } else {
                        anim = 0xD0;
                        if ((u8)(((actor->slopeAngle - heading) >> 8) + 0x58) < 0xB0) {
                            actor->slideState = 1;
                            anim = 0x101;
                        } else {
                            actor->slideState = 2;
                        }
                    }
                    if ((actor->stunned == 0) && (actor->lifting == 0) && (actor->norun != 0xFF) && (actor->count5 < 0xFA)) {
                        if ((actor->mv->weapon_status != WEAPON_STATUS_DRAWING) && (actor->mv->weapon_status != WEAPON_STATUS_PUTTING_AWAY) && (actor->mv->death_State == 0) && (actor->mv->GrenadeThrowState == 0)) {
                            actor_playAnim(actor, anim, animSpeed, 6.0f, 0.0f, 0.0f, 0);
                        }
                    }
                }
            } else {
                leanRate = D_800990E0[gFloorMaterialClass];
            }
        }
        actor_stepVector2D(-normalX, -normalZ, leanRate, &actor->ob_slopex, &actor->ob_slopey);
        actor->ob_overslopex += (0.0f - actor->ob_overslopex) * 0.150000006f;
        actor->ob_overslopey += (0.0f - actor->ob_overslopey) * 0.150000006f;
        if (actor->slideState != 0) {
            actor->mv->xslopeangle = actor_getDirectionAngle(actor->xpos - actor->old_xpos, actor->old_zpos - actor->zpos, 0);
            if ((actor->animseq.uh == 0x28E) || (actor->animseq.uh == 0x101) || (actor->animseq.uh == 0xD0)) {
#if VERSION >= VERSION_US
                if ((actor->mv->weapon_status != WEAPON_STATUS_DRAWING) && (actor->mv->weapon_status != WEAPON_STATUS_PUTTING_AWAY)) {
                    actor->count5 = gFrameSteps + 1;
                }
#else
                actor->count5 = gFrameSteps + 1;
#endif
            }
            if (gFloorMaterialClass == 0) {
                if (actor->slideState == 2) {
                    actor->mv->xslopeangle = actor->angle = actor->slopeAngle;
#if VERSION >= VERSION_US
                    if ((actor->speed < 2.0f) && (actor->shad == 0.0f)) {
#else
                    if (actor->speed < 2.0f) {
#endif
                        if (actor->stunned == 0) {
                            actor_playAnim(actor, 0xA5, 1.39999998f, 5.0f, 0.0f, 0.0f, 0);
                            actor->count5 = 0x3C;
                            actor->norun = 0x3C;
                            actor->nojump = 0x1E;
                            actor->angle ^= 0x8000;
                            actor->langle = actor->angle;
                            actor->unk100 |= 0x20;
                        }
                        actor->slideState = 0;
                    }
                } else if (actor->speed < 12.0f) {
                    actor->slideState = 0;
                }
            }
        }
#if VERSION >= VERSION_US
        if (height <= 0.0f) {
#else
        if (height < 0.0f) {
#endif
            roll = actor_slopeToAngles(actor, roll, pitch, &pitch, 50.0f);
            if (actor->mv->transport != 2) {
                if ((actor->mv->duck_tilt == 0) && (actor->slideState == 0) && ((actor->mv->transport & 0xF) != 1)) {
                    roll *= (actor->mv->actual_speed * 0.00899999961f) + 0.200000003f;
                    pitch *= (actor->mv->actual_speed * 0.0140000004f) + 0.200000003f;
                } else {
                    roll *= 0.800000012f;
                    pitch *= 0.800000012f;
#if VERSION >= VERSION_US
                    if ((actor->mv->transport & 0xF) == 1) {
                        roll *= 0.5f;
                        pitch = 0.0f;
                    }
#endif
                }
            }
        }
        if (actor->mv->transport == 2) {
            {
                f32 yVelocity = actor->yspd;
                sway = actor->bodyLean * 6.0f;
                if (yVelocity < -30.0f) {
                    pitch -= -30.0f;
                } else {
                    pitch -= yVelocity;
                }
            }
            blend = 0.400000006f;
            if (actor->mv->camjolt > 0) {
                shake = (gActorClock & 4);
                shake -= 2;
                shake *= (u32)(actor->mv->camjolt * 2); // matching: unsigned multiply (multu)
                sway += shake;
                blend = 0.25f;
            }
#if VERSION >= VERSION_US
            if ((fabsf(actor->lean_angle) > 70.0f) && (gIsMultiplayer == 0) && (actor->energy != 0) && (actor->mv->gun_before_reload == 0)) {
#else
            if ((fabsf(actor->lean_angle) > 70.0f) && (actor->mv->gun_before_reload == 0)) {
#endif
                gEventParam = 0xFF020146;
                event_playSound1Range1800();
                actor->mv->gun_before_reload = 1;
            }
            if (fabsf(actor->lean_angle) < 20.0f) {
                actor->mv->gun_before_reload = 0;
            }
            roll += sway;
        }
        actor->vtilt += (pitch - actor->vtilt) * blend;
    } else {
        f32 depth;

        depth = (actor->waterHeight - 30.0f) - actor->ypos;
        depth += actor->speed * 6.0f;
        if (depth > 250.0f) {
            depth = 2.5f;
        } else {
            depth *= 0.00999999978f;
        }
        if ((fabsf(actor->vtilt) < 35.0f) && (depth > 0.0f)) {
            roll += actor->bodyLean * depth;
        }
        actor_stepVector2D(0.0f, 0.0f, 0.300000012f, &actor->ob_slopex, &actor->ob_slopey);
    }
    actor->lean_angle += (roll - actor->lean_angle) * blend;
}
/* Turns a surface slope into roll/pitch angles (degrees) in the actor's frame, clamped to +-limit. */
f32 actor_slopeToAngles(Actor *actor, f32 slopeX, f32 slopeZ, f32 *pitch, f32 limit) {
    f32 cosYaw;
    s32 pad; // matching: keeps the stack frame at the original size
    f32 yaw;
    f32 sinYaw;
    f32 localX;
    f32 minLimit;

    slopeZ = -slopeZ;
    yaw = actor->theta * 0.01745329238f;
    cosYaw = math_cos(yaw);
    sinYaw = math_sin(yaw);
    localX = (slopeX * cosYaw) + (slopeZ * sinYaw);
    slopeZ = (-slopeX * sinYaw) + (slopeZ * cosYaw);
    slopeX = math_atan2(localX, 1.0f) * 57.29577637f;
    slopeZ = math_atan2(slopeZ, 1.0f) * 57.29577637f;
    if (slopeX >= 180.0f) {
        slopeX -= 360.0f;
    }
    if (slopeZ >= 180.0f) {
        slopeZ -= 360.0f;
    }
    minLimit = -limit;
    if (slopeX > limit) {
        slopeX = limit;
    }
    if (slopeX < minLimit) {
        slopeX = minLimit;
    }
    if (slopeZ > limit) {
        slopeZ = limit;
    }
    if (slopeZ < minLimit) {
        slopeZ = minLimit;
    }
    *pitch = slopeZ;
    return slopeX;
}

/*
 * While mv->grabState < 4, moves the actor toward the s16 target position in its mv block
 * (all the way, or 40% per call in modes 1 and 3); otherwise clears the mode once unk28 runs out.
 * Ends the mode and sets inwater when the actor drops below waterHeight.
 */
void func_15052260(Actor *actor) {
    ActorCtl *ctrl = actor->mv;
    f32 blend;

    if (ctrl->grabState == 1 || ctrl->grabState == 3) {
        blend = 0.400000006f;
    } else {
        blend = 1.0f;
    }
#if VERSION >= VERSION_US
    actor->fallStartY = actor->ypos;
#endif

    if (ctrl->grabState < 4) {
        actor->xpos += (ctrl->holdX - actor->xpos) * blend;
        actor->ypos += ((ctrl->holdY - 80) - actor->ypos) * blend;
        actor->zpos += (ctrl->holdZ - actor->zpos) * blend;
        actor_playAnim(actor, 20, 1.0f, 6.0f, 0.0f, 0.0f, 0);
        actor->yspd = -10.0f;
    } else {
#if VERSION >= VERSION_US
        if ((s32)actor->shad == 0) {
            ctrl->grabState = 0;
        } else {
            actor_playAnim(actor, 56, 1.0f, 6.0f, 0.0f, 0.0f, 0);
        }
#else
        if ((s32)actor->shad == 0) {
            ctrl->grabState = 0;
            actor->count5 = 0;
        }
        actor_playAnim(actor, 56, 1.0f, 6.0f, 0.0f, 0.0f, 0);
#endif
        actor_applyGravity(actor);
    }
    actor->ygrav = 6.199999809f;
    if (actor->ypos < actor->waterHeight) {
        actor->ygrav = 0.0f;
        actor->yspd = 0.0f;
        actor->mv->grabState = 0;
        actor->count5 = 0;
        actor->inwater = 1;
    }
}

/* Clears inwater, underwaterTime and mv->ladder, sets gravity 4, speed 15; a living actor (in debug, any actor) also
 * gets norun 6. */
void actor_leaveWater(Actor *actor) {
    actor->underwaterTime = 0;
    actor->mv->ladder = 0;
#if VERSION >= VERSION_US
    if (actor->energy != 0) {
        actor->count3 = 0;
        actor->count5 = 0;
        actor->norun = 6;
    }
    actor->inwater = 0;
#else
    actor->count3 = 0;
    actor->count5 = 0;
    actor->inwater = 0;
    actor->norun = 6;
#endif
    actor->ygrav = 4.0f;
    actor->vtilt = 0.0f;
    actor->speed = 15.0f;
}

void func_15052458(Actor *unused) {
}

/* Calls actor_remove(actor, 1) once the actor's health reaches zero. */
void actor_removeIfDead(Actor *actor) {
    if (actor->energy == 0) {
        actor_remove(actor, 1);
    }
}

/*
 * Sets unk40 to the facing angle plus a quarter turn, in degrees, and adds amount * scale to unkB8,
 * subtracting it instead when `angle` lies in the half-turn behind that direction.
 */
void func_15052490(Actor *actor, u16 angle, f32 amount, f32 scale) {
    scale *= gActorTimeStep;

    actor->theta = (actor->langle + 0x4000) * (360.0f / 65536.0f);

    if ((angle - actor->langle + 0x4000) & 0x8000) {
        actor->vtilt -= amount * scale;
    } else {
        actor->vtilt += amount * scale;
    }
}

/* Steps heightOffset toward targetHeightOffset by a twelfth of the gap plus one, without overshooting. */
void func_1505250C(Actor *actor, s32 unused) {
    s16 target = actor->targetHeightOffset;
    s16 current = actor->heightOffset;

    if (target != current) {
        if (current < target) {
            actor->heightOffset = current + (target - current) / 12 + 1;
            if (target < actor->heightOffset) {
                actor->heightOffset = target;
            }
        } else {
            actor->heightOffset = current + (target - current) / 12 - 1;
            if (actor->heightOffset < target) {
                actor->heightOffset = target;
            }
        }
    }
}

/* Object update step shared by several behaviours: runs the common per-object helpers. */
void actor_updateCommon(Actor *obj) {
    s32 flags;

    flags = obj->task_attrib;
    if (flags & 0x80) {
        obj->task_attrib = flags & ~0x80;
        particle_spawnBoneSpriteEmitter(dc_glbl_CharNum, 3, 0x3FC, 6, 0xFF, 0);
        particle_spawnBoneSpriteEmitter(dc_glbl_CharNum, 2, 0x3FC, 6, 0xFF, 0);
    }

    if ((gCutsceneStates[0] != 1) || ((gCutsceneUpdateUnboundActors[0] != 0) && (cutscene_isActorBound(obj) == 0))) {
#if VERSION == VERSION_DEBUG
        if (obj->noshove & 0x400000) {
            zone_applyWarps(obj);
        }
#endif
        actor_stepScale(obj);
        actor_applyTaskAttrib(obj);
        obj->count2 = 10;

        if (!obj->stunned) {
            actor_updateChaseAi(obj);
        } else if (obj->carried == 0) {
            actor_updateStunned(obj, 0.05f);
        }

        // facing angle (0x10000 units per turn) rotated a quarter turn, in degrees
        obj->theta = (s16)(obj->langle + 0x4000) * (360.0f / 65536.0f);
        actor_updatePhysics(obj);

        if ((obj->shad == 0.0f) && ((obj->floorMaterial & 0x1F) == 14)) {
            obj->energy = 0;
        }

        actor_checkGrab(obj);

        if (obj->carried != 0) {
            actor_moveToHost(obj);
        } else {
            obj->lean_angle += (0.0f - obj->lean_angle) * 0.2f;
        }

        actor_updateCharacterSpecials(obj);
        if (actor_checkDeath(obj) == 0) {
            cutscene_applyObjectTrack(obj, 0, -1);
        }
    }
}

/**
 * Eases the object's unkC4 toward its turn rate: the change from prevAngle to the current moving angle,
 * scaled by 100 / gActorStepPercent.
 */
void actor_leanIntoTurn(Actor *obj, s16 prevAngle) {
    f32 blend;
    s8 direction;
    s32 divisor;
    s32 turnRate;
    s32 id;
    s32 rate;

    prevAngle = (prevAngle & 0xFFFF) - obj->angle;
    turnRate = (prevAngle * 100) / gActorStepPercent;
    id = obj->character_type;
    // matching: the redundant id == 0x29 test is emitted as its own branch
    if (((id == 0x29) || (id != 8)) && !(obj->unk22C & 8)) {
        blend = 0.07999999821f;
        divisor = 7;
        if (id == MODEL_CATFISH) {
            divisor = 40;
        }
        if (obj->unk226 == 0xFF) {
#if VERSION >= VERSION_US
            direction = turnRate >> 8;
            if ((obj->unk87 ^ direction) & 0x80) {
                turnRate = 0;
            }
            blend = 0.3000000119f;
            divisor = 4;
            obj->unk87 = direction;
#else
            divisor = 3;
            blend = 0.2f;
#endif
        }
        rate = obj->moveTurnRate;
        if (rate != 0) {
            obj->lean_angle += ( (turnRate / (rate * divisor)) - obj->lean_angle) * blend;
        }
    }
}


/**
 * Per-frame movement for a path-following object: picks a target height (the next path point, or the
 * object in targetIndex), eases ypos toward it, updates the pitch-like unkB8, then moves the object.
 */
void actor_updatePathFollower(Actor *obj) {
    f32 targetY;
    f32 climbSpeed;
    u32 pitch;
    s16 prevAngle;
    f32 floorY;
    s32 autoTilt;
    s32 heightMode; // 0: free, 1: approach targetY, 2: snapped to targetY
    f32 maxStep;
    f32 dy;
    f32 range;

    climbSpeed = (s8)obj->unk22B;
    prevAngle = obj->angle;
    floorY = gSpawnPaths[obj->listpos][0].y;
    autoTilt = 1;
    heightMode = 0;
    if (obj->character_type == MODEL_TEDIFUNKIN_U47_ICBM && obj->attach_char && obj->ob_matrix_ptr) {
        obj->ypos = movement_obj[obj->attach_char].ypos + (movement_obj[obj->attach_char - 1].scale_y * 284.0f);
    }
    obj->noshove |= 0x10000;
    obj->count2 = 10;
    if (obj->character_type == MODEL_CATFISH) {
        targetY = movement_obj[obj->targetIndex].ypos + 80.0f;
    } else {
        targetY = gSpawnPaths[obj->listpos][obj->waypoint + 1].y;
    }
    if (obj->unk224 != 0) {
        targetY = obj->unk224;
    }
    if ((obj->moveMode == MOVE_MODE_CHASE_3D) || (obj->moveMode == MOVE_MODE_FOLLOW)) {
        targetY = movement_obj[obj->targetIndex].ypos - 40.0f;
    }
    if ((obj->character_type == MODEL_TEDIFUNKIN_U47_ICBM) || (obj->character_type == MODEL_BAZOOKA_ROCKET)) {
        if (obj->scriptVar == 1) {
            autoTilt = 0;
            pitch = actor_getDirectionAngle(obj->speed, obj->yspd, 0);
            obj->vtilt = pitch * -0.005493164f;
        } else {
            heightMode = 1;
            if (movement_obj[obj->owner - 1].playernumber == 0xFF) {
                obj->vtilt *= 0.200000003f;
            }
        }
    }
    if (obj->character_type == MODEL_BULLFISH_BRUTE) {
        targetY = movement_obj[obj->targetIndex].ypos - 40.0f;
        if (obj->unk224 != 0) {
            targetY = obj->unk224;
        }
        if ((floorY < obj->ypos) && (obj->yspd > 0.0f)) {
            obj->yspd *= 0.8000000119f;
        }
        if (obj->moveMode != MOVE_MODE_FOLLOW) {
            heightMode = 1;
        }
    }
    if (floorY < targetY) {
        targetY = floorY;
    }
    if (heightMode != 0) {
        maxStep = climbSpeed * gFrameDelta;
        dy = targetY - obj->ypos;
        if ((dy < maxStep) && (-maxStep < dy)) {
            heightMode = 2;
            obj->ypos += dy * 0.150000006f;
            obj->yspd = 0.0f;
            obj->ygrav = 0.0f;
        }
    }
    if (obj->unk226 == 0xFF) {
        f32 vel;
        if (obj->mv != NULL) {
            if (gFrameTicks < obj->mv->itemRemaining) {
                obj->mv->itemRemaining -= gFrameTicks;
                if (obj->energy > 0) {
                    obj->speed = 254.0f;
                }
            } else {
                obj->mv->itemRemaining = 0;
            }
            if ((obj->mv->pressedButtons & 0x2000) && (obj->energy != 0)) {
                effect_useHeldItem(obj, obj->mv->context_b & 0x7F);
            }
        }
        func_1504CA60(obj);
        vel = -obj->yspd;
        if (vel > 30.0f) {
            vel = 30.0f;
        }
        obj->vtilt += (vel - obj->vtilt) * 0.400000006f;
    } else {
        // matching: as above, the compare needs the u32 cast
        if ((heightMode != 2) && ((u32)obj->unk226 != 0)) {
            range = obj->unk226 * 0.1000000015f;
            actor_setHoverGravity(obj, targetY, range, targetY, -range, climbSpeed, -climbSpeed);
        }
        if ((autoTilt != 0) && (obj->character_type != MODEL_HIGGINS_BOAT) && !(obj->unk22C & 8)) {
            obj->vtilt += ((obj->yspd * -2.5f) - obj->vtilt) * 0.1800000072f;
        }
    }
    if (obj->stunned != 0) {
        actor_updateStunned(obj, 0.0500000007f);
    } else {
        actor_updateChaseAi(obj);
    }
    obj->theta = (s16)(obj->langle + 0x4000) * 0.005493164f;
    actor_updatePhysics(obj);
    if (autoTilt != 0) {
        actor_leanIntoTurn(obj, prevAngle);
    }
    if (obj->character_type == MODEL_MECHANICAL_FISH_BOMB) {
        obj->taskint[0] = 0;
    }
    if (((gIsMultiplayer != 0) && (dc_glbl_CharNum < gHumanCount)) || (actor_checkDeath(obj) == 0)) {
        cutscene_applyObjectTrack(obj, 0, -1);
    }
}


/* Sets the object's immunity timer and heading (in degrees, from its facing angle) and starts animation 0. */
void func_15052EF0(Actor *obj) {
    obj->imune = 100;
    // binary angle (0x10000 per turn) to degrees, a quarter turn ahead of the facing angle
    obj->theta = (s16)(obj->langle + 0x4000) * 0.005493164f;
    actor_playAnim(obj, 0, 1.0f, 0.0f, 0.0f, 0.0f, 0);
}

/* Clears object `index`'s lifting and scriptCmd and sets its intelwalk to `walk`; returns the object. */
Actor *actor_setIntelWalk(s32 index, s32 walk) {
    Actor *obj;

    obj = &movement_obj[index];
    obj->lifting = 0;
    obj->scriptCmd = NULL;
    obj->intelwalk = walk;
    return obj;
}

/*
 * When the rider (object mount->owner) is falling below mount's top (y + height * scale_y), or always if
 * `force` is set: records it on mount (lifting), copies mount's facing angle to it and resets its state; with
 * mount in type 0x20 it is also stopped and turned to face mount's way. Otherwise the rider gets baseMtx and
 * attachFlags (a type-0x20 mount with id 0x48 takes them itself). mountWalk becomes the mount's intelwalk,
 * hitRoute the rider's intelhitroute; hideRider makes the rider invisible, and a nonzero soundCmd is played
 * through gEventParam.
 */
void actor_seatRider(Actor *mount, f32 height, s32 baseMtx, s32 attachFlags, s32 hideRider, s32 mountWalk, s32 immune, s32 hitRoute,
                   s32 force, s32 soundCmd) {
    Actor *rider;
    s32 anim;
    s32 removeMount;
    ModelAttachment *info;
    u16 pad; // matching: unused stack slot

    removeMount = FALSE;
    anim = -1;
    if (mount->character_type == 0x48) {
        info = attach_getFirst(mount);
        if (info != NULL) {
            anim = info->setId;
        }
    }
    rider = &movement_obj[mount->owner];
    if (force || ((rider->ypos < mount->ypos + height * mount->scale_y) && (rider->yspd < 0.0f))) {
        mount->lifting = mount->owner + 100;
        if (soundCmd != 0) {
            gEventParam = soundCmd;
            event_playSound2Range1800();
        }
        rider->fallStartY = rider->ypos;
        rider->angle = mount->langle;
        rider->mv->gpoint = 0;
        if (mount->type == 0x20) {
            s32 state;

            rider->yspd = 0.0f;
            state = 2;
            mount->yspd = 0.0f;
            if (mount->character_type == 0x48) {
                if (anim == 0x7A) {
                    mount->attach_char = mount->owner + 1;
                    mount->basemtx = baseMtx;
                    mount->unk101 |= attachFlags;
                    actor_playAnim(rider, 5, 1.0f, 0.0f, 0.0f, 0.0f, 0);
                    collision_createPartSet(rider, 0x79, 1.0f, 0);
                    removeMount = TRUE;
                }
            } else {
                mount->scale_y = 0.75f;
                rider->ypos = mount->ypos;
                state = 1;
                if (level == LEVEL_THE_WINDMILL) {
                    state = 0x81;
                }
            }
            rider->angle = mount->langle;
            rider->fangle = rider->angle;
            rider->langle = rider->angle;
            rider->theta = (s16)(rider->angle + 0x4000) * 0.005493164f; // binary angle to degrees
            rider->mv->transport = state;
            rider->count5 = 0;
            rider->norun = 0;
        } else {
            rider->attach_char = dc_glbl_CharNum + 1;
            rider->basemtx = baseMtx;
            rider->unk101 |= attachFlags;
            rider->norun = 0;
        }
        rider->imune = immune;
        rider->intelhitroute = hitRoute;
        rider->mv->jump_on_char = 0;
        mount->intelwalk = mountWalk;
        mount->scriptCmd = NULL;
        if (hideRider != 0) {
            actor_fadeCommand(rider, 1, 0, 0, 0);
            rider->unk101 |= 0x40;
        }
    }
    if (removeMount) {
        actor_remove(mount, 0);
    }
}

/*
 * Launches the rider (object mount->owner) with the given velocity and gravity, starts animation 50 and sets its
 * mv target x/z to mount's position, or to the translation of matrix `mtxIndex` of mount->ob_matrix_ptr.
 * mountWalk becomes the mount's intelwalk.
 */
void actor_startRiderJump(Actor *mount, f32 yVelocity, f32 gravity, s32 mountWalk, s32 mtxIndex) {
    s32 pad[2]; // matching: frame keeps 8 unused bytes above pos
    Vec3f pos;
    Actor *rider;

    rider = &movement_obj[mount->owner];
    if ((rider->norun == 0) && (rider->stunned == 0)) {
#if VERSION >= VERSION_US
        if ((rider->mv != NULL) && (rider->mv->grabState != 0)) {
            return;
        }
#endif
        rider->imune = 0xFF;
        rider->yspd = yVelocity;
        rider->ygrav = gravity;
        rider->count5 = 0xFF;
        rider->norun = 0xFF;
        rider->angle = mount->langle;
        mount->intelwalk = mountWalk;
        mount->scriptCmd = NULL;
        actor_playAnim(rider, 50, 1.3f, 4.0f, 0.0f, 0.0f, 0);
        movement_obj[mount->owner].mv->gpoint = 70;
        movement_obj[mount->owner].mv->swing_xvel = mount->xpos;
        movement_obj[mount->owner].mv->swing_zvel = mount->zpos;
        if ((mount->ob_matrix_ptr != NULL) && (mtxIndex != -1)) {
        // matching: an unused label keeps IDO from sinking the index shift below the -1 test
        joint:
            math_mtxGetTranslation(&pos, &((Mtx *)mount->ob_matrix_ptr)[mtxIndex]);
            movement_obj[mount->owner].mv->swing_xvel = pos.x;
            movement_obj[mount->owner].mv->swing_zvel = pos.z;
        }
        movement_obj[mount->owner].mv->jump_on_char = 1;
    }
}

/**
 * Death handling for obj (called once its health is 0): picks the outcome from the
 * flag byte of its gModelDefs entry. Returns 0 only when deathReaction is in 1..0xEF.
 */
s32 actor_handleDeath(Actor *obj) {
    u8 flags;

    if (obj->character_type == 0xFF) {
        actor_remove(obj, 1);
        return 1;
    }

    flags = gModelDefs[obj->character_type]->flags;
    if ((obj->deathReaction != 0) && (obj->deathReaction < 0xF0)) {
        actor_startKnockback(obj, 9);
    } else {
        s32 result = 0;

        if ((obj->deathReaction < 0xF0) && (flags & 0x20)) {
            particle_spawnPuffQuad(obj->xpos, obj->ypos + 50.0f, obj->zpos, 0.5f, 0xFF, 0);
        }
        if (flags & 4) {
            result = actor_runDeathEffect(obj);
        }
        if (flags & 2) {
            obj->type = ACTOR_TYPE_SINK_AWAY;
        } else if (flags & 0x80) {
#if VERSION == VERSION_EU
            actor_freezeUntilRemoval(obj, 1000); /* 5/6 of US, presumably for PAL's 50 Hz */
#else
            actor_freezeUntilRemoval(obj, 1200);
#endif
        } else if (flags & 1) {
            actor_fadeOutAndRemove(obj);
        } else if (flags & 0x40) {
            gSpawnDelays[obj->listpos] = 1250;
            actor_remove(obj, 1);
        } else if (result == 1) {
            actor_keepForDeathEffect(obj);
        } else if (result == 0) {
            actor_remove(obj, 1);
        }
        return 1;
    }
    return 0;
}

/**
 * Runs actor_handleDeath for obj once its health is 0 and its gModelDefs flags (or
 * unk10F == 0) allow it. Returns 0 when nothing was done.
 */
s32 actor_checkDeath(Actor *obj) {
    u8 flags;

    if (obj->energy == 0) {
        if (obj->character_type == 0xFF) {
            actor_remove(obj, 1);
            return 1;
        }
        flags = gModelDefs[obj->character_type]->flags;
        if ((flags & 0x10) ||
            ((flags & 8) && (obj->shad == 0.0f)) ||
            (obj->unk10F == 0)) {
            return actor_handleDeath(obj);
        }
    }
    return 0;
}

/** Sets obj's type to ACTOR_TYPE_FADING_OUT and starts actor_fadeCommand mode 6. */
void actor_fadeOutAndRemove(Actor *obj) {
    obj->type = ACTOR_TYPE_FADING_OUT;
    obj->bodyRadius = 0;
    obj->bodyHeight = 0;
    actor_fadeCommand(obj, 6, 0, 0, 0);
}

/* Sets ACTOR_TYPE_DEATH_EFFECT; only caller actor_handleDeath, when actor_runDeathEffect returned 1 (static). */
void actor_keepForDeathEffect(Actor *obj) {
    obj->type = ACTOR_TYPE_DEATH_EFFECT;
    obj->bodyRadius = 0;
    obj->bodyHeight = 0;
}

/* gActorUpdateHandlers[13], ACTOR_TYPE_DEATH_EFFECT (static: only setter actor_keepForDeathEffect). */
void actor_updateDeathEffect(Actor *obj) {
    obj->theta = (s16)(obj->langle + 0x4000) * 0.005493164f;
}

/* gActorUpdateHandlers[8], ACTOR_TYPE_FADING_OUT (static: only setter actor_fadeOutAndRemove). */
void actor_updateFadingOut(Actor *obj) {
    obj->theta = (s16)(obj->langle + 0x4000) * 0.005493164f;
}

// Moves the object's scale towards (targetScaleXz, targetScaleY) by at most scaleStep per call.
void actor_stepScale(Actor *obj) {
    f32 diff;
    f32 step;

    diff = obj->targetScaleXz - obj->scale_xz;
    if (diff != 0.0f) {
        step = obj->scaleStep;
        if (fabsf(diff) < step) {
            actor_setScale(obj, obj->targetScaleXz, obj->scale_y);
        } else {
            actor_setScale(obj, (diff < 0.0f ? -1 : 1) * step + obj->scale_xz, obj->scale_y);
        }
    }

    diff = obj->targetScaleY - obj->scale_y;
    if (diff != 0.0f) {
        step = obj->scaleStep;
        if (fabsf(diff) < step) {
            actor_setScale(obj, obj->scale_xz, obj->targetScaleY);
        } else {
            actor_setScale(obj, obj->scale_xz, (diff < 0.0f ? -1 : 1) * step + obj->scale_y);
        }
    }
}

void func_15053894(Actor *obj) {
    obj->count1++;
    if (obj->count1 >= 31) {
        actor_remove(obj, 1);
    }
}

/* gActorUpdateHandlers[4], ACTOR_TYPE_PROJECTILE (static: only setter event_spawnProjectile). */
void actor_updateProjectile(Actor *obj) {
    s8 done;
    s32 left;
    f32 prevY;
    s32 kind;
    s32 hitFlags;
    s32 sweep;
    s32 slot;
    f32 dx;
    f32 dy;
    f32 dz;
    f32 dist;
    f32 maxStep;
    f32 slotValue;
    s32 searchDir;
    s32 slotFlag;
    Actor *target;

    done = 0;
    kind = obj->headEffectState;
    sweep = obj->headEffectOffset[0][0];
    hitFlags = 0;
    if (((kind == 2) || (kind == 18)) && obj->headEffectTimer) {
        if (gFrameTicks < obj->headEffectTimer) {
            obj->headEffectTimer = obj->headEffectTimer - gFrameTicks;
        } else {
            // matching: dead leftover; keeps the target's dead `move a0,v0` (as1 drops the subu, not the copy)
            left = obj->headEffectTimer - gFrameTicks;
            if (left + left) {
            }
            obj->headEffectTimer = 0;
            obj->ygrav = 1.0f;
        }
    }
    if ((kind == 13) || (kind == 14)) {
        slot = mp_findRacer(obj);
        if (slot != -1) {
            if (kind == 13) {
                dist = 0.200000003f;
                searchDir = 1;
                maxStep = 200.0f;
            } else {
                dist = 0.0f;
                searchDir = -1;
                maxStep = 30.0f;
            }
            mp_updateRacer(slot, 0, dist);
#if VERSION >= VERSION_US
            obj->radarColor = 1; // 0x328
#endif
            if (obj->waypointStep == -1) {
                target = mp_findAdjacentRacer(slot, searchDir, &slotValue, &slotFlag);
#if VERSION >= VERSION_US
                if ((obj->owner != 0) && (target + 1 == &movement_obj[obj->owner])) {
                    target = NULL;
                }
#endif
            } else {
                target = &movement_obj[obj->waypointStep];
            }
#if VERSION >= VERSION_US
            if ((target != NULL) && ((target->mv->death_State != 0) || (target->imune > 0))) {
                target = NULL;
                obj->waypointStep = -1;
            }
#endif
            if (target != NULL) {
                dx = target->xpos - obj->xpos;
                dy = target->ypos - obj->ypos;
                dz = target->zpos - obj->zpos;
                dist = (dx * dx) + (dz * dz);
            } else {
#if VERSION >= VERSION_US
                slotFlag = (gMatchFlags & 0x40) != 0;
#else
                slotFlag = 0;
#endif
                slotValue = 0.5f;
            }
#if VERSION >= VERSION_US
            if (obj->count3 < 10) {
                target = NULL;
            }
#endif
            if ((target == NULL) || (dist > 1000000.0f) || (kind == 14)) {
                dx = gRaceTargetX - obj->xpos;
                dy = (gRaceTargetY + 100.0f) - obj->ypos;
                dz = gRaceTargetZ - obj->zpos;
                gRacers[slot].lateral += (slotValue - gRacers[slot].lateral) * 0.125f;
                gRacers[slot].route = slotFlag;
            } else {
                obj->waypointStep = target - movement_obj;
            }
            dist = sqrtf((dx * dx) + (dy * dy) + (dz * dz));
            if (dist > 1.0f) {
                if (dist < maxStep) {
                    maxStep = dist;
                }
                dist = maxStep / dist;
                dx *= dist;
                dy *= dist;
                dz *= dist;
#if VERSION >= VERSION_US
                obj->angle = actor_getDirectionAngle(-dx, dz, 0);
#endif
            }
            obj->xpos += dx;
            obj->ypos += dy;
            obj->zpos += dz;
            {
                f32 groundY;

                if (collision_getFloorNearY(obj->xpos, obj->zpos, obj->ypos + 50.0f, &groundY) > 0) {
                    if (obj->ypos < groundY + 50.0f) {
                        obj->ypos = groundY + 50.0f;
                    }
                }
            }
            obj->norun = 1;
            obj->unk103 = 1;
            obj->speed = 0.0f;
        }
        obj->underwaterTime++;
        obj->underwaterTime &= 1;
        if (obj->underwaterTime != 0) {
            obj->count5++;
        }
        if ((gMatchResult != 0) || (gFrontEndState != 0)) {
            obj->count5 = 1;
            done = 1;
        }
#if VERSION >= VERSION_US
        if (obj->count3 < 10) {
            obj->count3++;
        }
#else
        obj->count3++;
        if (obj->count3 > 20) {
            obj->owner = 0;
        }
#endif
    }
    if (obj->count2 < 100) {
        s32 pad[2]; // matching: unused; shifts the block's stack slots to the target's offsets
        f32 ownerDist;
        f32 climb;

        if (obj->unk102 != 0) {
            obj->count4 = 40;
        }
        obj->fangle = actor_getDirectionAngle(movement_obj[obj->homingTarget].xpos - obj->xpos, obj->zpos - movement_obj[obj->homingTarget].zpos, 0);
        if ((u8)(((obj->fangle - obj->angle) >> 8) + obj->count4) < (obj->count4 * 2)) {
            climb = ((movement_obj[obj->homingTarget].ypos + obj->unk224) - obj->ypos) * 0.1800000072f;
            ownerDist = actor_distance3D(&movement_obj[obj->homingTarget], obj);
            actor_turnMoving(obj, 0x300);
            if ((obj->unk102 != 0) && (ownerDist < (obj->speed * 16.0f))) {
                if (climb > 90.0f) {
                    climb = 90.0f;
                } else if (climb < -90.0f) {
                    climb = -90.0f;
                }
                obj->yspd += (climb - obj->yspd) * 0.1800000072f;
            }
        }
    }
    if (obj->count4 >= 9) {
        obj->count4--;
    }
    if (obj->unk103 != 0) {
        actor_moveHorizontal(obj);
    }
    switch (kind) {
    case 2:
    case 12:
    case 18:
        if (obj->speed != 0.0f) {
            obj->vtilt += 15.0f * gFrameTicks;
            if (sound_isActorSound2Playing(obj) == 0) {
                sound_playActorSound2((math_rand() % 2) + 0x22F, obj, 30000, 500, 1000);
            }
        }
        break;
    case 3:
    case 4:
    case 5:
    case 6:
    case 9:
    case 10:
    case 11:
    case 13:
    case 15:
    case 17:
        obj->vtilt = -math_atan2(obj->yspd, obj->speed) * 57.29577637f;
        switch (kind) {
        case 4:
        case 5:
        case 9:
        case 10:
        case 13:
#if VERSION == VERSION_EU
            if (obj->unkA8 < 25) { /* 5/6 of US, presumably for PAL's 50 Hz */
#else
            if (obj->unkA8 < 30) {
#endif
                obj->unkA8 += gFrameTicks;
            } else if (sound_isActorSound2Playing(obj) == 0) {
                sound_playActorSound2((math_random() % 3U) + 0x2EE, obj, 30000, 500, 1000);
            }
            break;
        case 3:
        case 6:
        case 11:
        case 17:
            if ((actor_findPlayerAhead(obj, obj->owner, 0x200, 15.0f) != -1) && (obj->unkA9 == 0)) {
                sound_playActorSound2((math_random() & 3) + 0x43E, obj, 30000, 2000, 2100);
                obj->unkA9 = 1;
            }
            break;
        }
        break;
    }
    obj->stunned = 1;
    if (obj->unk103 != 0) {
        actor_applyGravity(obj);
    }
    gPreCollisionX = obj->xpos;
    gPreCollisionY = obj->ypos;
    gPreCollisionZ = obj->zpos;
    prevY = obj->ypos;
    actor_updateFloorAndWalls(obj, obj->old_ypos);
    actor_landNonPlayer(obj, obj->floorY);
    if (sweep != 0) {
        f32 dir[3];
        f32 len;
        f32 inv;
        s32 hit;
        Actor *owner;

        dir[0] = obj->xpos - obj->old_xpos;
        dir[1] = obj->ypos - obj->old_ypos;
        dir[2] = obj->zpos - obj->old_zpos;
        len = (dir[0] * dir[0]) + (dir[1] * dir[1]) + (dir[2] * dir[2]);
        len = sqrtf(len);
        if (len != 0.0f) {
            inv = 1.0f / len;
        } else {
            inv = 9.999999747e-05f;
        }
        dir[0] *= inv;
        dir[1] *= inv;
        dir[2] *= inv;
#if VERSION >= VERSION_US
        collision_castRay(obj, obj->old_xpos, obj->old_ypos, obj->old_zpos, dir[0], dir[1], dir[2], &obj->mv->rayHit, len, 0, 0, 0, -1, 0, 0);
#else
        collision_castRay(obj, obj->old_xpos, obj->old_ypos, obj->old_zpos, dir[0], dir[1], dir[2], &obj->mv->rayHit, len, 0, 0, 0, -1, 0);
#endif
        hit = collision_applyRayHit(obj, &obj->mv->rayHit, kind);
        if (hit != 0) {
            done = 1;
            if ((hit == 1) && (obj->owner > 0)) {
                owner = &movement_obj[obj->owner - 1];
                if ((owner->mv != NULL) && (owner->mv->aimTargetTimer != 0)) {
                    if (sound_isActorSound1Playing(owner) == 0) {
                        actor_playSound((math_random() % 3U) + 0x53B, owner);
                    }
                }
            }
        }
    } else {
        if ((obj->unk103 != 0) && ((obj->mvmt_control & 0x18000) || (prevY != obj->ypos))) {
            if (obj->speed > 0.0f) {
                hitFlags = 1;
                obj->speed *= 0.5f;
                if ((kind == 0) && (obj->speed > 20.0f) && (obj->mvmt_control & 0x10000)) {
                    s32 sfx;

                    sfx = math_random() % 9U;
                    actor_playPlayerSound((sfx < 2) ? sfx + 0x18 : sfx + 0x29, obj, 30000, 0, 500, 1500, 5);
                    particle_spawnWakePuff(dc_glbl_CharNum, 0, 0x14, 0, 0x199, 4, 0xAA, 0xFF, 0);
                }
            }
        }
        if (obj->doing_hit != 0) {
            s32 hit;

            hit = actor_testAttack(obj, dc_glbl_CharNum);
            if (hit != 0) {
                gAttackHitMask = hit;
                obj->norun = 1;
                hitFlags |= 8;
                obj->speed *= 0.3000000119f;
                if (kind == 15) {
                    Actor *other;

                    other = collision_findObjectById(6);
                    if (other != NULL) {
                        if (other->stunned != 0) {
                            obj->noshove |= 0x01000000;
                            obj->count5 = 6;
                        }
                        obj->angle = actor_getDirectionAngle(other->xpos - obj->xpos, obj->zpos - other->zpos, 0);
                        obj->yspd *= 0.400000006f;
                    }
                } else {
                    s32 attacker;

                    attacker = obj->lastVictim & 0x7F;
                    if (attacker < 25) {
                        obj->angle = actor_getDirectionAngle(obj->old_xpos - movement_obj[attacker].xpos, movement_obj[attacker].zpos - obj->old_zpos, 0);
                    }
                    obj->yspd = 35.0f;
                    obj->ygrav = 6.0f;
                }
            }
        }
        if (kind == 15) {
            actor_accelerate(0.0f, obj, 1.0f, 1.0f, 0);
            actor_resolveCollisions(obj, dc_glbl_CharNum);
            if ((gCollidedActors >> 1) != 0) {
                Actor *other;

                other = collision_findObjectById(6);
                if (gCollidedActors & (1U << (other - movement_obj))) {
                    gEventParam = 0xFF0100A7;
                    event_playSound2Range4000();
                    if (other != NULL) {
                        obj->angle = actor_getDirectionAngle(obj->xpos - other->xpos, other->zpos - obj->zpos, 0);
                    }
                    obj->yspd = 38.0f;
                    obj->ygrav = 5.0f;
                    obj->speed = 40.0f;
                }
            }
        }
        if ((obj->unk103 != 0) && (obj->shad == 0.0f)) {
            hitFlags |= 2;
        }
        if (hitFlags != 0) {
            if (kind == 17) {
                obj->energy = 0;
            }
            if (gIsMultiplayer != 0) {
                obj->energy = 0;
            }
        }
        obj->theta = (obj->angle + 0x4000) * 0.005493164f;
        if (obj->shad == 0.0f) {
            obj->count1++;
            if (obj->intelwalk != 0) {
                obj->ypos = obj->old_ypos;
                done = 1;
            }
        }
    }
    if (obj->count1 >= 31) {
        done = 1;
    }
    if (--obj->count5 == 0) {
        done = 1;
    }
    if (obj->energy == 0) {
        done = 1;
    }
    if (done != 0) {
        switch (kind) {
        case 13:
            if (hitFlags & 8) {
                effect_spawnRayHitDebris((Vec3f *)&obj->xpos, 0xFF, 1); // xpos, ypos, zpos as one Vec3f
            } else {
                Vec3f vec;

                vec.x = gPreCollisionX - obj->old_xpos;
                vec.y = gPreCollisionY - obj->old_ypos;
                vec.z = gPreCollisionZ - obj->old_zpos;
                if (math_vec3Normalize(&vec, &vec, NULL, NULL) != 0) {
                    effect_spawnRaySurfaceImpact(NULL, (Vec3f *)&obj->xpos, &vec, 0xFF, 1); // xpos, ypos, zpos as one Vec3f
                }
            }
            mp_releaseSpareRacer(obj);
            break;
        case 14:
            mp_releaseSpareRacer(obj);
            break;
        }
        actor_remove(obj, 1);
        return;
    }
    obj->unk103 = 1;
}

/* gActorUpdateHandlers[5], ACTOR_TYPE_INERT (census: tools/dyntrace/dyntrace.sh --census --input walk --frames 4600 L1s2). */
void actor_updateInert(Actor *obj) {
}

void actor_triggerOwnerWhenStoodOn(Actor *obj) {
    Actor *owner;
    s32 sfx;
    s32 i;

    owner = &movement_obj[obj->attach_char - 1];

    for (i = 0; i < gPlayerCount; i++) {
        if ((movement_obj[i].stand_on_char == (obj - movement_obj) + 1) && (owner->intelwalk == 1)) {
            owner->scriptCmd = NULL;
            if (math_random() & 1) {
                owner->intelwalk = 2;
                sfx = 0x1DB;
            } else {
                owner->intelwalk = 3;
                sfx = 0x1DC;
            }
            sound_playActorSound1(sfx, owner, 0x7D00, 500, 2500);
        }
    }
}

void actor_removeAtAnimEnd(Actor *obj) {
    if (obj->anim != NULL) {
        if ((obj->anim->numFrames[0] - 1.0f) <= obj->anim->frame[0]) {
            actor_remove(obj, 0);
        }
    }
}

#if VERSION >= VERSION_US
void actor_removeWeaponProp(Actor *obj, Actor *other) {
    other->mv->weapon_status = WEAPON_STATUS_NONE;
    particle_stopObjEffect(other);
    actor_remove(obj, 0);
}
#endif

void actor_updateWeaponProp(Actor *obj) {
    AnimInstance *anim;
    Actor *other;
    AnimInstance *otherAnim;
    s32 motion;
    s32 attach;
    s32 action;
    s32 hold;
    s32 enter;
    ActorCtl *state;
    s32 index;
    u8 ready;

    anim = obj->anim;
    if (anim == NULL || obj->attach_char == 0) {
        return;
    }
    other = &movement_obj[obj->attach_char - 1];
    otherAnim = other->anim;
    if (otherAnim == NULL) {
        return;
    }
    if (obj->character_type == MODEL_ANVIL) {
        if (other->animseq.uh != 0x48 && other->animseq.uh != 0x4B) {
            actor_remove(obj, 0);
            return;
        }
        if (obj->animseq.uh == 0 && anim->frame[0] == 0.0f) {
            trail_startActorAfterimage(obj, 100, 0);
        }
        if (obj->animseq.uh == 0 && other->animseq.uh == 0x4B) {
            actor_playAnim(obj, 1, 1.0f, 3.0f, 0.0f, 0.0f, 0);
        }
        if (obj->animseq.uh == 1 && anim->numFrames[0] - 1.0f <= anim->frame[0]) {
            actor_remove(obj, 0);
        }
        return;
    }
    if (obj->character_type != MODEL_CROSSBOW && obj->character_type != MODEL_CROSSBOW_WITH_LASER && obj->character_type != MODEL_BONE_CROSSBOW) {
        return;
    }
#if VERSION >= VERSION_US
    if (obj->attach_char == 0 || other->attach_char != 0 || other->energy == 0) {
        actor_removeWeaponProp(obj, other);
        return;
    }
    state = other->mv;
    if (state->rt_context_b != 0x12 && state->rt_context_b != 0x18 && state->rt_context_b != 0x41 && state->weapon_status != WEAPON_STATUS_PUTTING_AWAY) {
        actor_removeWeaponProp(obj, other);
        return;
    }
#else
    if (obj->attach_char == 0 || other->energy == 0) {
        other->mv->weapon_status = WEAPON_STATUS_NONE;
        particle_stopObjEffect(other);
        actor_remove(obj, 0);
        return;
    }
#endif
    if (obj->character_type == MODEL_CROSSBOW) {
        enter = 0xC4;
        hold = 0xC7;
        action = 0x39;
    } else if (obj->character_type == MODEL_CROSSBOW_WITH_LASER) {
        enter = 0xFB;
        hold = 0xFC;
        action = 0x51;
    } else {
        enter = 0x2C8;
        hold = 0x2C9;
        action = 0x51;
    }
#if VERSION >= VERSION_US
    if (other->lifting != 0) {
        actor_removeWeaponProp(obj, other);
        return;
    }
#else
    if (other->lifting != 0 || (other->animseq.uh == 0xC6 && otherAnim->frame[0] >= 14.0f)) {
        other->mv->weapon_status = WEAPON_STATUS_NONE;
        particle_stopObjEffect(other);
        actor_remove(obj, 0);
        return;
    }
#endif
    if (obj->character_type == MODEL_CROSSBOW && other->stunned != 0) {
#if VERSION >= VERSION_US
        actor_removeWeaponProp(obj, other);
#else
        other->mv->weapon_status = WEAPON_STATUS_NONE;
        particle_stopObjEffect(other);
        actor_remove(obj, 0);
#endif
        return;
    }
    attach = 1;
    if (hold == other->animseq.uh) {
        motion = 2;
        if (obj->taskint[0] == 0) {
            if (otherAnim->frame[0] >= 6.0f && otherAnim->frame[0] < 11.0f) {
                obj->taskint[0] = 1;
                collision_createPartSet(obj, action, 1.0f, 0);
            }
        } else if (otherAnim->frame[0] >= 11.0f) {
            obj->taskint[0] = 0;
            collision_removePartSet(obj, action);
        }
    } else {
        if (obj->taskint[0] == 1) {
            obj->taskint[0] = 0;
            collision_removePartSet(obj, action);
        }
        if (enter == other->animseq.uh) {
            motion = 0;
        } else if (other->animseq.uh == 0xC6) {
            motion = 3;
        } else {
            motion = 1;
            attach = 0;
        }
    }
    actor_playAnim(obj, motion, 1.0f, 0.0f, 0.0f, 0.0f, 0);
    if (attach) {
        anim_copyTime(obj, other);
    }
    state = other->mv;
    if (state->rt_context_b == 0x12) {
        ready = 1;
    } else {
        ready = state->SniperState;
#if VERSION >= VERSION_US
        if (state->bot == 0) {
            index = other - movement_obj;
            // gPadTable[0] points to the per-player controller pads
            if (index < 4 && !(gPadTable[index]->button & R_TRIG)) {
                ready = 0;
            }
        }
#endif
    }
#if VERSION >= VERSION_US
    if (other->animseq.uh == 0x10A && otherAnim->blendTimer <= 0 && ready &&
        (state->buttons & 0x2000)) {
#else
    if (motion == 1 && ready && (state->buttons & 0x2000)) {
#endif
        if (obj->taskint[1] == 0) {
            particle_startObjRayBeam(other, -1, 3, 1, 0xFF, 1);
            obj->taskint[1] = 1;
        }
    } else if (obj->taskint[1] == 1) {
        obj->taskint[1] = 0;
        particle_stopObjEffect(other);
    }
}

void actor_updateCharacterSpecials(Actor *obj) {
    if (obj->character_type == MODEL_FRANKY_PITCHFORK) {
        if ((dc_glbl_CharNum + 1) != movement_obj[obj->owner].attach_char) {
            if (obj->intelwalk == 18) {
                actor_seatRider(obj, 50.0f, 0, 4, 0, 12, 0, 8, 0, 0);
            } else if (gCollidedActors & 1) {
                if (obj->task_attrib & 0x400) {
                    obj->owner = 0;
                    actor_startRiderJump(obj, 39.0f, 3.0f, 18, 0);
                }
            }
        }
    } else if (obj->character_type == MODEL_HAYBOT_COMBAT_ARMOR) {
        s16 angle;
        f32 offsetX;
        f32 offsetY;
        f32 offsetZ;
        s16 x;
        s16 z;

        actor_splitVelocity(obj->langle ^ 0x8000, 500.0f, 0.0f, &offsetX, &offsetZ, &offsetY);
        x = (s16)obj->xpos + offsetX;
        z = (s16)obj->zpos + offsetZ;
        obj->taskint[2] = (x << 16) | (z & 0xFFFF);
        if (obj->animseq.uh != 15) {
            angle = actor_getDirectionAngle(movement_obj[0].xpos - obj->xpos, obj->zpos - movement_obj[0].zpos, 0);
        } else {
            angle = obj->langle - 0x800;
        }
        angle -= obj->langle;
        angle /= 3;
        obj->langle += angle;
        obj->scale_xz = 2.0f;
        obj->scale_y = 2.0f;
        obj->theta = 90.0f;
    } else if (((obj->character_type == 0x1B) || (obj->character_type == MODEL_FLASHLIGHT)) && (obj->taskint[0] != 0)) {
        if (gIsMultiplayer != 0) {
            mp_addZone(obj->xpos, obj->ypos, obj->zpos, 900.0f);
        }
        if (gFrameTicks < obj->taskint[0]) {
#if VERSION == VERSION_EU
            if ((obj->taskint[0] >= 100) && (obj->taskint[0] < (gFrameTicks + 100))) { /* 5/6 of US, presumably for PAL's 50 Hz */
#else
            if ((obj->taskint[0] >= 120) && (obj->taskint[0] < (gFrameTicks + 120))) {
#endif
                sound_playActorSound2(0x3A1, obj, 0x7D00, 500, 1000);
            }
            obj->taskint[0] -= gFrameTicks;
        } else {
            obj->intelwalk = 6;
            obj->scriptCmd = NULL;
        }
    }
}

void actor_stickToTarget(Actor *obj, Actor *target, s32 hitIndex) {
    attach_attachInPlace(obj, target, 0x4D, hitIndex, 0, 0);
}

/* gActorUpdateHandlers[33], ACTOR_TYPE_ANIM_PROJECTILE (static: only setter event_spawnAnimProjectile). */
void actor_updateAnimProjectile(Actor *obj) {
    f32 prevX;
    f32 prevY;
    f32 prevZ;
    s32 alpha;
    s32 kind;
    f32 hoverHeight;
    s32 hitFlags;
    s32 timer;
    Actor *target;

    kind = obj->headEffectState;
    hitFlags = 0;
    hoverHeight = 0.0f;

    switch (kind) {
    case 0x1F:
        obj->vtilt += obj->speed * gFrameTicks;
        if (obj->taskint[0] == 1) {
            sound_playActorSound1(0x230, obj, 0x7D00, 500, 2500);
            obj->taskint[0] = 0;
        }
        break;
    case 0x42: {
        s32 hit;

        hoverHeight = 25.0f;
        if ((obj->ygrav != 0.0f) && ((obj->yspd > 0.0f) || (obj->shad > hoverHeight))) {
            obj->vtilt = -math_atan2(obj->yspd, obj->speed) * 57.29577637f;
        }
        hit = collision_findHitSphereTarget(obj, 40.0f, 10.0f, &target, 0xF, MODEL_RAPTOR);
        if (hit != 0) {
            actor_stickToTarget(obj, target, hit - 1);
            actor_remove(obj, 1);
            return;
        }
        break;
    }
    case 0x4E:
        hoverHeight = 25.0f;
        if (obj->shad > hoverHeight) {
            obj->vtilt += gFrameTicks * 3;
        }
        break;
    case 0x35:
        obj->vtilt += gFrameTicks * 16;
        break;
    case 0x88:
        obj->vtilt = -math_atan2(obj->yspd, obj->speed) * 57.29577637f;
        obj->doing_hit = 16;
        if (actor_testAttack(obj, dc_glbl_CharNum) != 0) {
            actor_remove(obj, 1);
            return;
        }
        break;
    }
    actor_moveHorizontal(obj);
    obj->stunned = 1;
    actor_applyGravity(obj);
    prevX = obj->xpos;
    prevY = obj->ypos;
    prevZ = obj->zpos;
    actor_updateFloorAndWalls(obj, obj->old_ypos);
    if ((obj->waterHeight != -10000.0f) && (obj->ypos <= obj->waterHeight) && (obj->waterHeight <= obj->old_ypos)) {
        obj->speed *= 0.1000000015f;
        obj->taskint[0] = 2;
        obj->ygrav = 0.0f;
        obj->yspd = -3.0f;
    } else if ((prevX != obj->xpos) || (prevY != obj->ypos) || (prevZ != obj->zpos)) {
        hitFlags = 1;
        if ((kind == 0x1F) && (obj->taskint[0] != 2)) {
            sound_playActorSound1((math_random() % 5U) + 0x3A4, obj, 0x7D00, 500, 2500);
        }
    }
    actor_landNonPlayer(obj, obj->floorY);
    if (obj->shad <= hoverHeight) {
        obj->count1++;
        hitFlags |= 2;
        if ((obj->floorMaterial & 0x1F) == 0xE) {
            particle_spawnRandomChannelParticle((Vec3f *)&obj->xpos, 0xFF, 0); // xpos, ypos, zpos as one Vec3f
            actor_remove(obj, 1);
            return;
        }
        if (kind == 0x42) {
            f32 t;
            f32 y;

            gEventParam = 0xFF0100B0;
            if (obj->ygrav != 0.0f) {
                event_playSound2Range1800();
            }
            // matching: the int 0 stores below (not 0.0f) steer where IDO materializes its shared FP zero
            y = obj->ypos;
            obj->ygrav = 0;
            t = y - obj->old_ypos;
            obj->yspd = 0;
            obj->speed = 0;
            obj->ypos = obj->floorY + hoverHeight;
            if (t != 0.0f) {
                t = (obj->ypos - obj->old_ypos) / t;
            } else {
                t = 0;
            }
            obj->xpos = obj->old_xpos + ((obj->xpos - obj->old_xpos) * t);
            obj->zpos = obj->old_zpos + ((obj->zpos - obj->old_zpos) * t);
        } else if (obj->ypos < obj->waterHeight) {
            obj->ygrav = 0.0f;
            obj->yspd = 0.0f;
            obj->speed = 0.0f;
        } else if ((obj->yspd > 5.0f) && (kind == 0x1F) && (obj->taskint[0] != 2)) {
            sound_playActorSound1(0x39E, obj, 0x7D00, 500, 2500);
            obj->taskint[0] = 2;
        }
    }
    obj->theta = (obj->angle + 0x4000) * 0.005493164f;
    if ((hitFlags != 0) && (kind == 0x35)) {
        sound_playActorUntracked(0x360, obj, 0x4E20, 500, 2500);
        if (obj->waterHeight < obj->ypos) {
            Vec3f pos;

            pos.x = obj->xpos;
            pos.y = obj->ypos + 20.0f;
            pos.z = obj->zpos;
            particle_spawnSmallDebrisBurst(&pos, 0xFF, 1);
        }
        actor_remove(obj, 1);
        return;
    }
    timer = --obj->count5;
    if ((timer == 0) || (obj->count1 >= 31)) {
        actor_remove(obj, 1);
        return;
    }
    if (timer < 10) {
        alpha = (timer * 255) / 10;
    } else if (obj->count1 >= 21) {
        alpha = ((30 - obj->count1) * 255) / 10;
    } else {
        alpha = 255;
    }
    attach_setAlpha(obj, kind, alpha, 0);
    if (kind == 0x1F) {
        Camera *player;
        f32 distSq;

        player = camera_global_Cameras;
        distSq = ((player->eye.x - obj->xpos) * (player->eye.x - obj->xpos)) +
                 ((player->eye.y - obj->ypos) * (player->eye.y - obj->ypos)) +
                 ((player->eye.z - obj->zpos) * (player->eye.z - obj->zpos));
        if (distSq < 900.0f) {
            camera_startEnvelope(player, 8, 0);
            sound_playAt(0x2E1, 0x6D60, 0, 0, 0, obj->xpos, obj->ypos, obj->zpos, 500, 1000);
            sound_stopActorSound1(obj);
            actor_remove(obj, 1);
        }
    }
}

void actor_playImpactSound(s32 arg0, f32 x, f32 y, f32 z, s32 arg4) {
    static const u16 gImpactSounds[6] = { 0x2B1, 0x2B5, 0x2B6, 0x2B7, 0x2BD, 0x2BE }; // sound ids
    s32 sfx;
    s32 range;

    range = 1000;
    if (arg4 == 1) {
        sfx = 1549;
        range = 100;
    } else {
        sfx = gImpactSounds[math_random() % 6U];
    }
    sound_playAt(sfx, 32700, math_random() % 500U, 0, 0, x, y, z, range, 3000);
}

void actor_freezeUntilRemoval(Actor *obj, s32 duration) {
    obj->type = ACTOR_TYPE_FROZEN_UNTIL_REMOVAL;
    actor_playAnim(obj, obj->animseq.uh, 0, 0.0f, 0.0f, 0.0f, 0);
    obj->bodyRadius = 0;
    obj->bodyHeight = 0;
    obj->scriptTimer = duration;
}

void actor_updateFrozenRemoval(Actor *obj) {
    obj->theta = (s16)(obj->langle + 0x4000) * 0.005493164f;
    obj->noshove |= 0x1000000;

    if (gFrameSteps < obj->scriptTimer) {
        obj->scriptTimer -= gFrameTicks;
    } else {
        obj->scriptTimer = 0;
        if (obj->ob_matrix_ptr == NULL) {
            actor_remove(obj, 1);
        }
    }
}

void actor_updateSinkAway(Actor *obj) {
    obj->theta = (s16)(obj->langle + 0x4000) * 0.005493164f;
    obj->noshove |= 0x1000000;
    obj->ypos -= gFrameDelta;

    if (obj->ypos < (obj->floorY - 100.0f)) {
        actor_remove(obj, 0);
    }
}

void actor_startOverEdge(Actor *obj) {
#if VERSION >= VERSION_US
    s32 sfx = 0x2007E4;
#else
    s32 sfx = 0x7E4;
#endif

    if (!(obj->hiddenBones & 0x1000) && event_resolveSoundCommand(obj, &sfx, 1)) {
        actor_playSound(sfx, obj);
    }
    obj->mv->over_edge = 100;
    actor_fadeCommand(obj, 2, 0, 6, 0);
    obj->norun = 200;
    obj->count5 = 200;
    obj->fallStartY = 70000.0f;
    obj->type = ACTOR_TYPE_OVER_EDGE;
    obj->ygrav = 0.0f;
    obj->yspd = 0.0f;
    obj->speed = 0.0f;
    actor_kill(obj, 9);
}

void actor_updateOverEdge(Actor *obj) {
    obj->mv->over_edge += gFrameSteps;
    if (obj->mv->over_edge >= 141) {
#if VERSION >= VERSION_US
        gEliminatedPlayers |= 1 << (obj - movement_obj);
        if (gEliminatedPlayers != 0) {
            obj->imune = 0xFF;
            obj->stunned = 0xFF;
            obj->norun = 0xFF;
            obj->noshove |= 0x200;
            obj->bodyRadius = 0;
            obj->bodyHeight = 0;
            obj->alpha = 0;
            obj->energy = 0;
            obj->type = ACTOR_TYPE_INERT;
            obj->speed = 0.0f;
            obj->yspd = 0.0f;
            obj->ygrav = 0.0f;
            return;
        }
#endif
        event_finishDeathOutsideCutscene();
    }
    obj->energy = 0;
    obj->scale_xz *= 0.9499999881f;
    obj->scale_y *= 0.9499999881f;
    obj->speed *= 0.9499999881f;
}
