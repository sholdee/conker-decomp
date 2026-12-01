#include <ultra64.h>

#include "conker/camera.h"
#include "version.h"


void camera_levelHookInsideSafe(Camera *camera) {
#if VERSION >= VERSION_US
    camera->AvailableModes |= 0x10;
#endif
    if (camera->DistIndex == 3) {
        camera->DistMask = 5;
        camera->DistIndex = 2;
        camera_loadDistancePreset(camera);
    }
}
