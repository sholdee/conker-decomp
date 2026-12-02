#include <ultra64.h>
#include "structs.h"

/* This file's .bss. */
Camera *gSavedCameras; // saved cameras (one per view)

#include <math.h>
#include "conker/actor.h"
#include "conker/camera.h"
#include "conker/collision.h"
#include "conker/cont.h"
#include "conker/cutscene.h"
#include "conker/game.h"
#include "conker/light.h"
#include "conker/math.h"
#include "conker/script.h"
#include "conker/sight.h"
#include "conker/view.h"
#include "conker/zone.h"
#include "version.h"

s32 gCameraCutsceneExitSkips = 0; // number of coming message-6 (leave cutscene mode) events to ignore (set by camera command 27 in game/Script/CameraCmd/cameracmd.c)
#if VERSION >= VERSION_US
s32 gSavedSniperStates[4] = { 0 }; // per view: SniperState saved over a camera switch
s32 gSavedAimStates[4] = { 0 }; // per view: aim state saved over a camera switch
#endif
static Vec3f gCamShotFocusOffset = { 0.0f, 0.0f, -400.0f };

/*
 * Per-frame camera message pump: handles a pending unk734 request, then drains the camera's
 * message queue (camera_popMessage) and applies each message by type.
 * matching: in the braced cases, `break` follows the closing brace (as1 orders the case-end
 * branch by source line).
 */
void camera_processMessages(Camera *cam) {
    CamMsg *msg;

    cam->cmdState.cmdReceived = 0;
    if (cam->LastMagsZone != 0 && camera_isQueueEmpty(cam)) {
        if (script_query(1, cam->LastMagsZone, ZONE_QUERY_CONTAINS, 0x9000) && cam->LastMagsZoneConsider) {
            camera_queueMessage(cam, 1, &zones[cam->LastMagsZone & 0xFFF]);
            cam->cmd.id = cam->LastMagsZone & 0xFFF;
        } else {
            cam->LastMagsZone = 0;
            cam->LastMagsZoneConsider = 0;
        }
    }
    if (camera_isQueueEmpty(cam)) {
        if (cam->Mode & 1) {
            camera_popMode(cam, CAMERA_MODE_FIXED);
        }
        return;
    }
    while (!camera_isQueueEmpty(cam)) {
        msg = camera_popMessage(cam);
        switch (msg->type) {
        case 5:
            cam->CharContext = cam->mv->rt_context_b;
            // debug: case 0 has only the AimState and DoingAim stores, and there is no default
            switch (cam->CharContext) {
            case 0:
#if VERSION >= VERSION_US
                camera_popMode(cam, CAMERA_MODE_AIM);
                cam->mv->AimState = 0;
                cam->mv->SniperState = 0;
                cam->SideHitsClear = 1;
                cam->SHitsOffLastFrame = 2;
#endif
                cam->mv->AimState = 0;
                cam->DoingAim = 0;
#if VERSION >= VERSION_US
                camera_leaveFirstPersonAim(cam);
                gSavedSniperStates[cam->CNumber] = 0;
                gSavedAimStates[cam->CNumber] = 0;
                break;
            default:
                gSavedSniperStates[cam->CNumber] = cam->mv->SniperState;
                gSavedAimStates[cam->CNumber] = cam->mv->AimState;
#endif
                break;
            }
            camera_stopEnvelope(cam);
            if (cam->AimTargetOn) {
                sight_resetPlayerEffects(cam);
                cam->AimTargetOn = 0;
            }
            gSavedCameras[msg->arg.index] = camera_global_Cameras[cam->CNumber];
            camera_pushMode(cam, 0x40000, 0, 0, CAMERA_MODE_CUTSCENE);
            cam->SpecialFlags |= 4;
            cam->CutbackAngle = -1.0f;
            break;
        case 6:
        {
            f32 angle;

#if VERSION >= VERSION_US
            cam->CharContext = cam->mv->rt_context_b;
#endif
            if (gCameraCutsceneExitSkips != 0) {
                gCameraCutsceneExitSkips--;
            } else if (cam->Mode == 0x40000) {
                angle = cam->CutbackAngle;
                if (gPendingCutbackAngle != 999.0f) {
                    angle = gPendingCutbackAngle;
                    gPendingCutbackAngle = 999.0f;
                }
                camera_popMode(cam, CAMERA_MODE_CUTSCENE);
                if (gCutsceneSkipped) {
                    cam->transition.endYaw = 999.0f;
                    cam->transition.duration = 0;
                    cam->transition.state = 0;
                }
                if (cam->transition.duration == 0) {
                    camera_global_Cameras[cam->CNumber] = gSavedCameras[msg->arg.index];
                    cam->PadPtr = gPadTable[cam->CNumber];
                    cam->CameraButtons = gButtonsPressed[cam->CNumber];
#if VERSION >= VERSION_US
                    cam->CharContext = cam->mv->rt_context_b;
#endif
                    cam->Snap = 1;
                    camera_runCommand(cam);
#if VERSION == VERSION_DEBUG
                    if (cam->Mode == 0x100) {
                        cam->CameraButtons |= 0x10;
                        cam->PadPtr->button |= 0x10;
                        angle = cam->aim.targetYaw;
                    } else {
                        cam->mv->AimState = 0;
                        cam->DoingAim = 0;
                    }
#else
                    if (gSavedAimStates[cam->CNumber] != 0) {
                        cam->CameraButtons |= 0x10;
                        cam->PadPtr->button |= 0x10;
                        angle = cam->aim.targetYaw;
                    } else if (gSavedSniperStates[cam->CNumber] != 0) {
                        if ((cam->CharContext == 12 && cam->CharPtr->animseq.uh != 0x76) || cam->CharContext == 27 || (cam->PadPtr->button & 0x10)) {
                            cam->CameraButtons |= 0x10;
                            cam->PadPtr->button |= 0x10;
                            cam->mv->SniperState = gSavedSniperStates[cam->CNumber];
                            sight_startPlayerEffects(cam, cam->CharContext);
                            angle = cam->aim.targetYaw;
                        } else {
                            cam->mv->AimState = 0;
                            cam->DoingAim = 0;
                            gSavedSniperStates[cam->CNumber] = 0;
                            gSavedAimStates[cam->CNumber] = 0;
                            camera_leaveFirstPersonAim(cam);
                        }
                    } else {
                        cam->mv->AimState = 0;
                        cam->DoingAim = 0;
                        camera_leaveFirstPersonAim(cam);
                    }
#endif
                    camera_moveFocus(cam);
                    if (cam->SpecialFlags & 2) {
                        angle = cam->CharPtr->theta - 180.0f;
                    }
                    cam->CameraAngle = angle;
                    cam->CameraAngleRad = angle * 0.01745329238f;
                    cam->savedTarget = cam->target;
                    cam->savedEye = cam->eye;
                    cam->prevTarget = cam->target;
                    cam->prevEye = cam->eye;
                    zone_updateGlobal(gFrameTicks);
                    zone_updateActor(&movement_obj[cam->CNumber]);
                    camera_runCommand(cam);
                    camera_updateAngleOffsets(cam, 0, 0);
                    camera_runModeHandler(cam);
                    camera_moveFocus(cam);
                    cam->SpecialFlags |= 4;
                    cam->CharTrackingSpeed = 0.0f;
                    cam->CharTrackingSpeedVel = 0.0f;
                    cam->DontMoveTilCharacterDoes = 1;
                    cam->Snap = 1;
                    cam->CharTrackingSpeedTarget = 1.0f;
                } else {
                    cam->PadPtr = gPadTable[cam->CNumber];
                    cam->CameraButtons = gButtonsPressed[cam->CNumber];
                    camera_startTransition(cam, gCutsceneEndTransitionTime, gCutsceneEndTransitionYaw);
                    cam->Snap = 0;
                }
            }
        }
            break;
        case 8:
        {
            CamShot *data = msg->arg.data;
            cam->CutbackAngle = data->yaw;
        }
            break;
        case 9:
            cam->zoneWaterY = *msg->arg.value;
            break;
        case 10:
        {
            CamShot *data;

            data = msg->arg.data;
            cam->transition.duration = data->duration;
            if (data->yaw == 999.0f) {
                cam->transition.endYaw = cam->CharPtr->theta - 180.0f;
            } else {
                cam->transition.endYaw = data->yaw;
            }
        }
            break;
        case 7:
        {
            CamShot *data;
            f32 surface;
            Vec3f pos;
            f32 angle;
            f32 x; // matching: stack-slot pads that place pos and angle in the frame
            f32 y;

            data = msg->arg.data;
            cam->eye.x = data->eye.x;
            cam->eye.y = data->eye.y;
            cam->eye.z = data->eye.z;
            if (data->mode == 0 || data->mode == 2) {
                cam->focus.x = data->at.look.focus.x;
                cam->focus.y = data->at.look.focus.y;
                cam->focus.z = data->at.look.focus.z;
                cam->FOVX = data->at.look.fovX;
                cam->FOVY = data->at.look.fovY;
                cam->TgetFOVX = data->at.look.fovX;
                cam->TgetFOVY = data->at.look.fovY;
                cam->target = cam->focus;
                cam->Roll = data->at.look.roll;
                cam->APitchAngle = 0.0f;
                cam->YawAngle = 0.0f;
                cam->AddOnPitch = 0.0f;
            } else {
                pos = gCamShotFocusOffset;
                while (data->at.aim.roll > 180.0f) {
                    data->at.aim.roll -= 360.0f;
                }
                while (data->at.aim.pitch > 180.0f) {
                    data->at.aim.pitch -= 360.0f;
                }
                while (data->at.aim.yaw > 180.0f) {
                    data->at.aim.yaw -= 360.0f;
                }
                cam->Roll = data->at.aim.roll;
                angle = data->at.aim.pitch * 0.01745329238f;
                pos.y = sinf(angle) * -pos.z;
                pos.z = cosf(angle) * pos.z;
                if (gCameraSnapTimers[0]) {
                    cam->CameraAngle = data->at.aim.yaw;
                    cam->TrueCameraAngle = data->at.aim.yaw;
                    cam->CameraAngleRad = cam->CameraAngle * 0.01745329238f;
                    cam->TrueCameraAngleRad = cam->TrueCameraAngle * 0.01745329238f;
                } else {
                    x = cam->CameraAngle; // matching: dead store steers register allocation
                }
                angle = cam->CameraAngle;
                angle += math_angleDiff(cam->CameraAngle, data->at.aim.yaw) / 1.0f;
                angle *= 0.01745329238f;
                pos.x = sinf(angle) * pos.z;
                pos.z = cosf(angle) * pos.z;
                pos.x += data->eye.x;
                pos.y += data->eye.y;
                pos.z += data->eye.z;
                cam->FOVX = data->at.aim.fovX;
                cam->FOVY = data->at.aim.fovY;
                cam->TgetFOVX = data->at.aim.fovX;
                cam->TgetFOVY = data->at.aim.fovY;
                cam->focus.x = pos.x;
                cam->focus.y = pos.y;
                cam->focus.z = pos.z;
                cam->target = cam->focus;
                cam->APitchAngle = 0.0f;
                cam->YawAngle = 0.0f;
                cam->AddOnPitch = 0.0f;
            }
            if (gCutsceneStates[data->scene] == 1) {
                gViewFovOffset = data->fovOffset;
                view_widenFov(cam->CNumber, cam->FOVX, cam->FOVY, 1.0f, 0.0f);
            }
            if (gCameraSnapTimers[0]) {
                light_easePlayerLight(0);
            }
            if (!gPaused) {
                collision_findFloorInRange(&cam->TrianglePtr, cam->floorTri.v, &surface, &cam->waterY, &cam->Attributes, 0,
                              cam->eye.x, cam->eye.y, cam->eye.z, cam->eye.y, 0, 0, -10000.0f, cam->eye.y);
                camera_updateStatus(cam);
            }
        }
            break;
        case 1:
            cam->cmd.type = msg->arg.zone->subTypeData;
            cam->cmd.data1 = msg->arg.zone->data1;
            cam->cmd.data2 = msg->arg.zone->data2;
            cam->cmd.data3 = msg->arg.zone->data3;
            cam->cmd.x = msg->arg.zone->x;
            cam->cmd.y = msg->arg.zone->y;
            cam->cmd.z = msg->arg.zone->z;
            cam->cmd.halfLength = msg->arg.zone->xSize;
            cam->cmd.ySize = msg->arg.zone->ySize;
            cam->cmd.zSize = msg->arg.zone->zSize;
            cam->cmd.cosPitch = msg->arg.zone->cosPitch;
            cam->cmd.sinPitch = msg->arg.zone->sinPitch;
            cam->cmd.cosYaw = msg->arg.zone->cosYaw;
            cam->cmd.sinYaw = msg->arg.zone->sinYaw;
            cam->cmdState.cmdReceived = 1;
            break;
        }
    }
}
