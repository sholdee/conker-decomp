#include <ultra64.h>
#include "version.h"
#include "conker/camera.h"
#include "conker/script.h"

static s32 gTankFactoryTransportOn = 0; /* 1 while the camera is in the transport mode this hook set */

/*
 * When both script_query queries succeed, switch flags 0x405D-0x4061 on and (unless Mode is 0x100
 * or cmdRunning is set) put the camera into its transport mode and set gTankFactoryTransportOn. Otherwise leave that
 * state, switch the flags off again and mirror query 0x4040 into bit 0x80 of AvailableModes. Debug has no zone
 * flags, no query 0x4040 and no Mode/cmdRunning test.
 */
void camera_levelHookTankFactory(Camera *camera)
{
    s32 firstResult;
    s32 secondResult;

    firstResult = script_query(0, script_query(0, 0x2006, ACTOR_QUERY_FIND_SPAWN) | 0x2000, ACTOR_QUERY_LIFTING);
    secondResult = script_query(0, 0x2000, ACTOR_QUERY_ATTACHED_TO_SPAWN);
    if (firstResult != 0 && secondResult != 0) {
#if VERSION >= VERSION_US
        script_command(0, 0x405D, ZONE_CMD_DISABLE);
        script_command(0, 0x405E, ZONE_CMD_DISABLE);
        script_command(0, 0x405F, ZONE_CMD_DISABLE);
        script_command(0, 0x4060, ZONE_CMD_DISABLE);
        script_command(0, 0x4061, ZONE_CMD_DISABLE);
        if (camera->Mode != 0x100 && camera->cmdRunning == 0)
#endif
        {
            if (camera_pushMode(camera, 8, 0, 0, CAMERA_MODE_TRANSPORT)) {
                camera->AvailableModes |= 0x01100004;
                camera->AvailableModes &= ~2;
                camera->CharTrackingSpeedTarget = 0.0f;
                camera_attachToObject(camera, camera->CharPtr->attach_char - 1);
                camera->SpecialFlags |= 0x10;
            }
            camera->IdealTripodMagnitude = 550.0f;
            camera->Tightness = 0;
            camera->height = camera->idealHeight = 320.0f;
            camera->YOffsetTget = 180.0f;
            gTankFactoryTransportOn = 1;
#if VERSION >= VERSION_US
            script_command(0, 0x405C, ZONE_CMD_ENABLE);
#endif
        }
    } else {
        if (camera_popMode(camera, CAMERA_MODE_TRANSPORT)) {
            camera->YOffsetTget = 0.0f;
            camera_attachToObject(camera, camera->CNumber);
            camera->SpecialFlags &= ~0x10;
            camera->CharTrackingSpeedTarget = 0.0f;
            gTankFactoryTransportOn = 0;
        }
#if VERSION >= VERSION_US
        script_command(0, 0x405C, ZONE_CMD_DISABLE);
        script_command(0, 0x405D, ZONE_CMD_ENABLE);
        script_command(0, 0x405E, ZONE_CMD_ENABLE);
        script_command(0, 0x405F, ZONE_CMD_ENABLE);
        script_command(0, 0x4060, ZONE_CMD_ENABLE);
        script_command(0, 0x4061, ZONE_CMD_ENABLE);
        if (script_query(1, 0x4040, ZONE_QUERY_CONTAINS, 0x9000)) {
            camera->AvailableModes |= 0x80;
        } else {
            camera->AvailableModes &= ~0x80;
        }
#endif
    }
}
