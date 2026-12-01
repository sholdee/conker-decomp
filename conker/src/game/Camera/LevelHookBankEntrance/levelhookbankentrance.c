#include <ultra64.h>
#include "conker/camera.h"
#include "conker/prop.h"
#include "conker/script.h"
#include "version.h"

#if VERSION >= VERSION_US
/* Camera hook: sets bit 31 of the camera's AvailableModes while query 0x401C holds, clears it otherwise. */
void camera_levelHookBankEntrance(Camera *camera) {
    if (script_query(1, 0x401C, ZONE_QUERY_CONTAINS, 0x9000) != 0) {
        camera->AvailableModes |= 0x80000000;
    } else {
        camera->AvailableModes &= ~0x80000000;
    }
}
#endif

void camera_levelUpdateWaveChains(s32 unused) {
    prop_updateWaveChains();
}
