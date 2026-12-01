#include <ultra64.h>
#include "version.h"
#include "conker/camera.h"
#include "conker/script.h"



/* Debug's hook does nothing. */
void camera_levelHookBarnOutside(Camera *camera) {
#if VERSION >= VERSION_US
    if (script_query(1, 0x4047, ZONE_QUERY_CONTAINS, 0x2000) != 0) {
        camera->AvailableModes |= 0x1000;
    } else {
        camera->AvailableModes &= ~0x1000;
    }
#endif
}
