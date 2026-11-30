#include <ultra64.h>
#include "conker/camera.h"
#include "conker/script.h"

void camera_levelHookMachineGunNest(Camera *camera) {
    if (script_query(1, 0x403E, ZONE_QUERY_CONTAINS, 0x2000) != 0) {
        camera->AvailableModes |= 0x20;
        return;
    }
    camera->AvailableModes &= ~0x20;
}
