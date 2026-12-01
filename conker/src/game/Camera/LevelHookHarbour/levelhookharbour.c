#include <ultra64.h>
#include "version.h"
#include "conker/camera.h"


void camera_levelHookHarbour(Camera *camera) {
    camera->AvailableModes &= ~0x4000;
#if VERSION >= VERSION_US
    camera->AvailableModes |= 0x4;
    camera->AvailableModes &= ~0x1010;
    if (camera->CharPtr->inwater != 0) {
        camera->AvailableModes |= 0x1010;
        camera->AvailableModes &= ~0x4;
        camera->IdealTripodMagnitude = 750.0f;
    } else {
        if (750.0f == camera->IdealTripodMagnitude) {
            camera->DistIndex = 3;
            camera_loadDistancePreset(camera);
        }
    }
#else
    /* debug: a tight camera, and in water a normal-mode slot of its own */
    camera->Tightness = 1;
    if (camera->CharPtr->inwater != 0) {
        if (camera_pushMode(camera, camera->Mode, 0, 0, CAMERA_MODE_NORMAL) != 0) {
            camera->AvailableModes &= ~0x4004;
            camera->IdealTripodMagnitude = 800.0f;
        }
    } else if (camera_popMode(camera, CAMERA_MODE_NORMAL) != 0) {
        camera_loadDistancePreset(camera);
    }
#endif
}
