#include <ultra64.h>
#include "version.h"
#include "conker/camera.h"
#include "conker/script.h"


void camera_levelHookHorrorIntro(Camera *camera) {
    if (camera->CharContext == 0x3B) {
#if VERSION >= VERSION_US
        script_command(0, 0x405C, ZONE_CMD_DISABLE);
#endif
        if (camera->Mode != 0x100 && camera->cmdRunning == 0) {
            if (camera_pushMode(camera, 8, 0, 0, CAMERA_MODE_NORMAL) != 0) {
                camera->AvailableModes |= 0x300000;
                camera->AvailableModes &= ~4;
                camera->DistIndex = 1;
                camera->DistMask = 3;
                camera_loadDistancePreset(camera);
            }
#if VERSION >= VERSION_US
            camera->Tightness = 0;
#endif
            camera->height = 125.0f;
            camera->idealHeight = 125.0f;
            camera->IdealTripodMagnitude = 220.0f;
            camera->YOffsetTget = 30.0f;
        } else {
            camera->YOffsetTget = 0.0f;
        }
    } else if (camera->Mode == 8) {
        if (camera->cmdRunning == 0) {
            camera_popMode(camera, CAMERA_MODE_NORMAL);
#if VERSION >= VERSION_US
            script_command(0, 0x405C, ZONE_CMD_ENABLE);
#endif
        }
    }

#if VERSION >= VERSION_US
    if (script_query(1, 0x4054, ZONE_QUERY_CONTAINS, 0x9000) != 0 && script_query(1, 0x405E, ZONE_QUERY_CONTAINS, 0x9000) == 0) {
        camera->AvailableModes |= 0x80000000;
    } else {
        camera->AvailableModes &= ~0x80000000;
    }
#endif
}
