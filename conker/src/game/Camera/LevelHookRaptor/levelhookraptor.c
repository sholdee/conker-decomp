#include <ultra64.h>
#include "conker/camera.h"
#include "conker/player.h"
#include "conker/script.h"
#include "version.h"

void camera_levelHookRaptor(Camera *camera) {
    if (player_getStat(camera->CharPtr->playernumber, 1) == 9) {
        camera_popMode(camera, CAMERA_MODE_ZONES);
        if (camera_pushMode(camera, 8, 0, camera->Tightness, CAMERA_MODE_TRANSPORT) != 0) {
            camera->DoingAim = 0;
            camera->AvailableModes |= 0x1300000;
            camera->AvailableModes &= -5;
            camera_updatePlayerAngle(camera);
        }
#if VERSION >= VERSION_US
        camera->height = 150.0f;
        camera->idealHeight = 150.0f;
        camera->IdealTripodMagnitude = 340.0f;
        camera->SpecialFlags |= 0x800;
        camera->YOffsetTget = -6.0f;
#else
        camera->IdealTripodMagnitude = 397.0f;
        camera->SpecialFlags |= 0x800;
        camera->height = 398.0f;
        camera->idealHeight = 398.0f;
        camera->YOffsetTget = -186.0f;
#endif
    } else {
        camera->SpecialFlags &= ~0x800;
    }
#if VERSION >= VERSION_US
    if (script_query(1, 0x401A, ZONE_QUERY_CONTAINS, 0x9000) || script_query(1, 0x401B, ZONE_QUERY_CONTAINS, 0x9000)) {
        camera->AvailableModes |= 0x10000;
    } else {
        camera->AvailableModes &= 0xFFFEFFFF;
    }
#endif
}
