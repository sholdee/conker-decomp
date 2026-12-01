#include <ultra64.h>

#include "conker/camera.h"
#include "conker/script.h"
#include "version.h"


void camera_levelHookDogFish(Camera *camera) {
    if (script_query(1, 0x403F, ZONE_QUERY_CONTAINS, 0x2000)) {
        camera->AvailableModes |= 0x1000000;
    } else {
        camera->AvailableModes &= 0xFEFFFFFF;
    }
    if (script_query(1, 0x4019, ZONE_QUERY_CONTAINS, 0x2000)) {
        script_command(1, 0x9000, CAMERA_CMD_SET_Y_OFFSET, 0xA0);
        return;
    }
#if VERSION >= VERSION_US
    if (script_query(1, 0x4044, ZONE_QUERY_CONTAINS, 0x2000)) {
        script_command(1, 0x9000, CAMERA_CMD_SET_Y_OFFSET, 0);
        return;
    }
#endif
    if (script_query(4, 0x2000, ACTOR_QUERY_FIND_ZONE, 0x401B, 0x401C, 0x401D, 0x401E)) {
        script_command(1, 0x9000, CAMERA_CMD_SET_Y_OFFSET, -0x96);
        return;
    }
    script_command(1, 0x9000, CAMERA_CMD_SET_Y_OFFSET, 0);
}
