#include <ultra64.h>
#include "conker/actor.h"
#include "conker/camera.h"
#include "conker/script.h"
#include "version.h"


/* Updates AvailableModes bits (0x4, 0x4000, 0x10000, 0x1000000) from script_query queries; the first two
   checks are skipped when task 0x27 / task 0x0A is done. */
void camera_levelHookTheWindmill(Camera *camera) {
    if (!TASK_IS_DONE(TASK_27)) {
        if (script_query(0, 0x2000, ACTOR_QUERY_ATTACHED_TO_SPAWN) != -1) {
            if (camera_pushMode(camera, camera->Mode, 0, camera->Tightness, CAMERA_MODE_PICKED_UP) != 0) {
                camera->AvailableModes |= 0x1000000;
                camera_attachToObject(camera, movement_obj[0].attach_char - 1);
            }
        } else if (camera_popMode(camera, CAMERA_MODE_PICKED_UP) != 0) {
            camera_attachToObject(camera, 0);
        }
    }
    camera->AvailableModes &= ~0x4000;
    if (!TASK_IS_DONE(TASK_0A)) {
        if (script_query(1, 0x2000, ACTOR_QUERY_IS_LIFTING, script_query(0, 0x2014, ACTOR_QUERY_FIND_SPAWN) | 0x2000) != 0) {
#if VERSION >= VERSION_US
            camera->AvailableModes |= 0x1000000;
#endif
            if ((camera->Mode & 1) && camera_pushMode(camera, camera->Mode, 0, camera->Tightness, CAMERA_MODE_NORMAL) != 0) {
                camera->DistIndex = 3;
                camera->AvailableModes &= ~4;
                camera_loadDistancePreset(camera);
            }
        } else if (camera_popMode(camera, CAMERA_MODE_NORMAL) != 0) {
            camera_loadDistancePreset(camera);
#if VERSION >= VERSION_US
            camera->AvailableModes &= ~0x1000000;
#endif
        }
    }
#if VERSION == VERSION_EU
    if (script_query(1, 0x4080, ZONE_QUERY_CONTAINS, 0x9000) != 0) { /* EU tests zone 0x80, US zone 0x82 */
#else
    if (script_query(1, 0x4082, ZONE_QUERY_CONTAINS, 0x9000) != 0) {
#endif
        camera->AvailableModes |= 0x10000;
    } else {
        camera->AvailableModes &= ~0x10000;
    }
}
