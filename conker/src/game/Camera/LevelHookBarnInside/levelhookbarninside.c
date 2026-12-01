#include <ultra64.h>
#include "version.h"
#include "conker/camera.h"
#include "conker/script.h"

static s32 D_80088710 = 999; /* queued flag query (0x900x), 999 for none */

/*
 * Per-frame camera setup driven by script_query queries. Saves the camera mode in slot 0 (Camera is the
 * camera: Mode, DistIndex preset, IdealTripodMagnitude, height, SpecialFlags) or restores it,
 * then saves/restores slot 3 depending on the 0xBC/0xBB queries; YOffsetTget follows the C-down button.
 */
void camera_levelHookBarnInside(Camera *camera) {
    s32 resultBC;
    s32 resultBB;
    s32 i;

    if (!script_query(0, 0x5000 | TASK_3C, TASK_QUERY_IS_DONE)) {
        if (camera_pushMode(camera, camera->Mode, 0, 0, CAMERA_MODE_NORMAL)) {
            camera->AvailableModes |= 0x20000;
            camera->AvailableModes &= ~4;
            camera->DistIndex = 3;
            camera_loadDistancePreset(camera);
            camera->Snap = 1;
        }
#if VERSION >= VERSION_US
        camera->IdealTripodMagnitude = 650.0f;
        camera->height = 450.0f;
        camera->idealHeight = 450.0f;
#else
        camera->IdealTripodMagnitude = 700.0f;
        camera->height = 500.0f;
        camera->idealHeight = 500.0f;
#endif
    } else {
        script_command(0, 0x4000, ZONE_CMD_ENABLE);
#if VERSION >= VERSION_US
        if (camera->Mode == 1 && camera_popMode(camera, CAMERA_MODE_NORMAL)) {
#else
        if (camera_popMode(camera, CAMERA_MODE_NORMAL)) {
#endif
            camera->DistIndex = 2;
            camera_loadDistancePreset(camera);
        }
        if (script_query(1, 0x4024, ZONE_QUERY_CONTAINS, 0x2000)) {
            D_80088710 = 0x9003;
        } else if (script_query(1, 0x4025, ZONE_QUERY_CONTAINS, 0x2000)) {
            D_80088710 = 0x9009;
        } else if (script_query(1, 0x4026, ZONE_QUERY_CONTAINS, 0x2000)) {
            D_80088710 = 0x900A;
        } else if (script_query(1, 0x4027, ZONE_QUERY_CONTAINS, 0x2000)) {
            D_80088710 = 0x900B;
        }
        {
            // matching: loading through a pointer makes ugen (not uopt) hold the value, in $t8
            s32 *p = &D_80088710;

            if (*p != 999) {
                script_command(5, 0x4000, ZONE_CMD_SET_PARAMS, 2, 0, *p & 0xFFF, 0, 0);
            }
        }
        for (i = 0; i < 3; i++) {
            if (script_query(1, i + 0x400C, ZONE_QUERY_CONTAINS, 0x2000) || script_query(1, 0x4014, ZONE_QUERY_CONTAINS, 0x2000)) {
                script_command(1, 0x2000, ACTOR_CMD_ADD_WALK_ATTRIB, 2);
#if VERSION == VERSION_DEBUG
                script_command(1, 0x2000, ACTOR_CMD_SET_NOJUMP, 10);
#endif
            }
        }
        if (script_query(1, 0x4000, ZONE_QUERY_CONTAINS, 0x2000)) {
#if VERSION == VERSION_DEBUG
            script_command(1, 0x2000, ACTOR_CMD_SET_NOJUMP, 10);
#endif
            script_command(2, 0x9000, CAMERA_CMD_SET_AVAILABLE_MODES, 1, 0x80000);
            script_command(1, 0x9000, CAMERA_CMD_SET_Y_OFFSET, 0x55);
        } else {
            script_command(2, 0x9000, CAMERA_CMD_SET_AVAILABLE_MODES, 0, 0x80000);
            script_command(1, 0x9000, CAMERA_CMD_SET_Y_OFFSET, 0);
        }
    }
    resultBC = script_query(0, script_query(0, 0x200A, ACTOR_QUERY_FIND_SPAWN) | 0x2000, ACTOR_QUERY_LIFTING);
    resultBB = script_query(0, 0x2000, ACTOR_QUERY_ATTACHED_TO_SPAWN);
    if (resultBC != 0 && resultBB != -1) {
        camera->SpecialFlags |= 0x100;
    } else {
        camera->SpecialFlags &= ~0x100;
    }
    if (resultBC != 0 && resultBB != -1) {
        if (camera_pushMode(camera, camera->Mode, 0, 0, CAMERA_MODE_TRANSPORT)) {
#if VERSION >= VERSION_US
            camera->AvailableModes |= 0x100002;
#else
            camera->AvailableModes |= 0x100004;
#endif
            camera->CharTrackingSpeedTarget = 0.0f;
            camera_attachToObject(camera, camera->CharPtr->attach_char - 1);
            camera->Tightness = 0;
        }
#if VERSION >= VERSION_US
        camera->IdealTripodMagnitude = 650.0f;
        camera->idealHeight = 450.0f;
        camera->height = 450.0f;
        if (camera->PadPtr->button & D_CBUTTONS) {
            camera->YOffsetTget = 0.0f;
        } else {
            camera->YOffsetTget = 135.0f;
        }
#else
        camera->IdealTripodMagnitude = 700.0f;
        camera->height = 500.0f;
        camera->idealHeight = 500.0f;
        camera->YOffsetTget = 200.0f;
#endif
    } else if (camera_popMode(camera, CAMERA_MODE_TRANSPORT)) {
        camera_attachToObject(camera, camera->CNumber);
        camera->CharTrackingSpeedTarget = 0.0f;
        camera->YOffsetTget = 0.0f;
    }
}
