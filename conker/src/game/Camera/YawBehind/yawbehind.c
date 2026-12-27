#include <ultra64.h>
#include "version.h"
#include "conker/camera.h"
#include "conker/game.h"
#include "conker/math.h"



/**
 * Eases the camera yaw toward the yaw behind its actor (or straight to the saved target yaw when the camera
 * is instant), then runs the three follow-up camera updates.
 */
void camera_easeYawBehind(Camera *camera, f32 yawOffset) {
    f32 angle;
    f32 speed;
    f32 limit;
    s32 mode;
    s32 active;
    Vec3f position;

    active = (camera->SpecialFlags & 0x10) != 0;
    if (active) {
        active = (camera->PadPtr->button & 0x10) != 0;
    }
    if (!active && (gIsMultiplayer || camera->CharContext == 9 || camera->CharContext == 59) && camera->mv->unk1B3) {
#if VERSION >= VERSION_US
        if (gIsMultiplayer) {
            camera->targetSpeed = 5.0f;
            camera->targetLimit = 8.0f;
            math_springTo(&camera->speed, 5.0f, &camera->speedVel, 1.0f, 2.0f, camera->SpringTime);
            math_springTo(&camera->limit, camera->targetLimit, &camera->limitVel, 1.0f, 2.0f, camera->SpringTime);
            math_springAngleTo(&camera->CameraAngle, camera->CharPtr->theta - 180.0f, &camera->AutoBehindAngleVel, camera->speed, camera->limit, camera->SpringTime);
        } else {
            math_springAngleTo(&camera->CameraAngle, camera->CharPtr->theta - 180.0f, &camera->AutoBehindAngleVel, 5.0f, 8.0f, camera->SpringTime);
        }
#else
        math_springAngleTo(&camera->CameraAngle, camera->CharPtr->theta - 180.0f, &camera->AutoBehindAngleVel, 9.0f, 10.0f, camera->SpringTime);
#endif
        camera->CameraAngleRad = camera->CameraAngle * (3.1415927f / 180.0f);
    } else if (!camera->unk698) {
        angle = ((camera->CharPtr->theta + camera->CharPtr->mod_angle * (360.0f / 65536)) - 180.0f) - yawOffset;
        if (active && camera->CharContext != 28) {
            /* port: tank.c stores the gun yaw by position in s16 half [0] of taskint[0], and the N64 reads it as
               the top 16 bits of the word; on the host those bits are half [1], the gun pitch, so read half [0]
               (ADR 0013) */
#ifdef NATIVE_PORT
            angle -= ((s16 *)&camera->CharPtr->taskint[0])[0] * 0.02f;
#else
            angle -= (camera->CharPtr->taskint[0] >> 16) * 0.02f;
#endif
        }
        if (camera->CharContext == 9 || camera->CharContext == 56 || camera->CharContext == 57 || camera->CharContext == 55 ||
            camera->CharContext == 59 || camera->CharContext == 18) {
            angle -= camera->mv->pssd_waist_tilt * (360.0f / 65536);
        }
        math_normalizeDegrees(&angle);
        if (camera->Snap) {
            if (camera->mv->savedCameraYaw != 999.0f) { // 999.0f: "no saved yaw" sentinel
                camera->CameraAngle = camera->mv->savedCameraYaw;
                position = camera->mv->savedCameraEye;
                camera->eye = position;
                camera->prevEye = position;
                camera->mv->savedCameraYaw = 999.0f;
            } else {
                camera->CameraAngle = angle;
            }
            camera->AutoBehindAngleVel = 0.0f;
        } else {
#if VERSION >= VERSION_US
            if (active || camera->blocked) {
#else
            if (active) {
#endif
                speed = 4.0f;
                limit = 6.0f;
            } else {
                mode = camera->CharContext;
                if ((mode == 9 && gIsMultiplayer) || mode == 56 || mode == 57 || mode == 55 || mode == 59 ||
                    mode == 18) {
                    speed = 2.0f;
                    limit = 6.0f;
                } else if (camera->AvailableModes & 0x200000) {
                    speed = 1.0f;
                    limit = 2.8f;
                } else {
                    speed = 0.75f;
                    limit = 2.2f;
                }
            }
            if (!gFrameRateDivider) {
                math_springAngleTo(&camera->CameraAngle, angle, &camera->AutoBehindAngleVel, speed, limit, camera->SpringTime);
            }
        }
        camera->CameraAngleRad = camera->CameraAngle * (3.1415927f / 180.0f);
    }
    camera_updateFloorHeights(camera);
    camera_updateFollow(camera);
    camera_easeHeight(camera);
}
