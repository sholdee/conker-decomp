#include <ultra64.h>
#include "version.h"
#include "conker/camera.h"


// Resets four distance parameters to their defaults, then (not in debug) calls camera_placeAtObject when
// the target is moving slowly and the value at 0x370 exceeds 1.5 * unk374.
void camera_resetDistances(Camera *camera) {
#if VERSION >= VERSION_US
    Actor *target;
#endif

    if (camera->cmd.type != 0 || camera->cmdRunning == 0) {
        camera->height = 117.0f;
        camera->idealHeight = 117.0f;
        camera->IdealTripodMagnitude = 370.0f;
        camera->YOffsetTget = 77.0f;
    }
#if VERSION >= VERSION_US
    target = camera->CharPtr;
    if (target->speed < 50.0f && camera->TonyHitsClear == 0) {
        if (camera->TripodMagnitude - camera->IdealTripodMagnitude > 0.5f * camera->IdealTripodMagnitude) {
            camera_placeAtObject(camera, target);
        }
    }
#endif
}
