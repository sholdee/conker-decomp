#include <ultra64.h>
#include "version.h"
#include "conker/camera.h"
#include "conker/game.h"
#include "conker/script.h"



/* Sets flag bits in camera->AvailableModes: 0x01000000 while in water, and level-specific bits
 * from script_query queries for the levels LEVEL_WMP_TUNNELS, LEVEL_WMP_BEACH_WAR and LEVEL_WMP_MAIN_WAR
 * (debug: the water bit only). */
void camera_levelHook15(Camera *camera) {
#if VERSION >= VERSION_US
    s32 queryFlags;

    queryFlags = camera->CNumber | 0x9000;
    if (camera->CharPtr->inwater == 1) {
#else
    if (camera->CharPtr->inwater) {
#endif
        camera->AvailableModes |= 0x01000000;
    } else {
        camera->AvailableModes &= ~0x01000000;
    }

#if VERSION >= VERSION_US
    if (level == LEVEL_WMP_TUNNELS) {
        if (script_query(1, 0x406D, ZONE_QUERY_CONTAINS, queryFlags) != 0) {
            camera->AvailableModes |= 0x200;
        } else {
            camera->AvailableModes &= ~0x200;
        }
    } else if (level == LEVEL_WMP_BEACH_WAR) {
        if (script_query(1, 0x403C, ZONE_QUERY_CONTAINS, queryFlags) != 0 ||
            script_query(1, 0x403D, ZONE_QUERY_CONTAINS, queryFlags) != 0) {
            camera->AvailableModes |= 0x200;
        } else {
            camera->AvailableModes &= ~0x200;
        }
    } else if (level == LEVEL_WMP_MAIN_WAR) {
        if (script_query(1, 0x4053, ZONE_QUERY_CONTAINS, queryFlags) != 0 ||
            script_query(1, 0x4054, ZONE_QUERY_CONTAINS, queryFlags) != 0 ||
            script_query(1, 0x4056, ZONE_QUERY_CONTAINS, queryFlags) != 0 ||
            script_query(1, 0x4057, ZONE_QUERY_CONTAINS, queryFlags) != 0) {
            camera->AvailableModes |= 0x20000000;
        } else {
            camera->AvailableModes &= ~0x20000000;
        }

        if (script_query(1, 0x4058, ZONE_QUERY_CONTAINS, 0x9000) != 0 ||
            script_query(1, 0x4059, ZONE_QUERY_CONTAINS, 0x9000) != 0) {
            camera->AvailableModes |= 0x80000000;
        } else {
            camera->AvailableModes &= ~0x80000000;
        }
    } else if (level == LEVEL_WMP_TUNNELS) {
        // Unreachable (0x34 is handled above), but the original code has this check.
        if (script_query(1, 0x406E, ZONE_QUERY_CONTAINS, queryFlags) != 0) {
            camera->AvailableModes |= 0x20000000;
        } else {
            camera->AvailableModes &= ~0x20000000;
        }
    }
#endif
}
