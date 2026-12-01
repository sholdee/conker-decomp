#include <ultra64.h>
#include "conker/camera.h"
#include "conker/script.h"
#include "version.h"



void camera_levelHookCogLand(Camera *camera) {
    if (script_query(3, 0x2000, ACTOR_QUERY_FIND_ZONE, 0x401B, 0x401C, 0x401D) != 0) {
        script_command(1, 0x2000, ACTOR_CMD_ADD_WALK_ATTRIB, 2);
#if VERSION == VERSION_DEBUG
        script_command(1, 0x2000, ACTOR_CMD_SET_NOJUMP, 10);
#endif
    }
    if (script_query(1, 0x4006, ZONE_QUERY_CONTAINS, 0x2000) != 0) {
        camera->AvailableModes |= 0x400000;
    } else {
        camera->AvailableModes &= 0xFFBFFFFF;
    }
    camera->AvailableModes |= 0x400000;
    if (script_query(1, 0x4030, ZONE_QUERY_CONTAINS, 0x2000) != 0) {
        camera->AvailableModes |= 0x1000000;
    } else {
        camera->AvailableModes &= 0xFEFFFFFF;
    }
}
