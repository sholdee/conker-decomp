#include <ultra64.h>
#include "conker/camera.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/script.h"
#include "version.h"

/*
 * A file of its own before game/Effects/PropEmitter/propemitter: in EU, zero padding after
 * effect_levelHook12 puts effect_spawnPropEmitter on a new 16-aligned object start (ACCOUNTING.md,
 * "File boundaries").
 */

/* Sets camera distances when camera->CharContext is 9 (else when camera->Mode is 8), and flag bits in
 * camera->AvailableModes from script_query queries for the maps LEVEL_W2_FLAMETUNNEL, LEVEL_W2_LIFTTUNNEL and
 * LEVEL_W2_LAB. */
void effect_levelHook12(Camera *camera) {
    if (camera->CharContext == 9) {
#if VERSION >= VERSION_US
        if (level == LEVEL_W2_FLAMETUNNEL) {
            script_command(0, 0x4044, ZONE_CMD_DISABLE);
        }
#endif
        if ((camera->Mode != 0x100) && (camera->cmdRunning == 0)) {
            if (camera_pushMode(camera, 8, 0, 0, CAMERA_MODE_NORMAL) != 0) {
                camera->AvailableModes |= 0x300000;
                camera->AvailableModes &= ~4;
                camera->DistIndex = 1;
                camera->DistMask = 3;
                camera_loadDistancePreset(camera);
            }
            camera->height = 125.0f;
            camera->idealHeight = 125.0f;
            camera->IdealTripodMagnitude = 220.0f;
            camera->YOffsetTget = 30.0f;
        } else {
            camera->YOffsetTget = 0.0f;
        }
    } else {
#if VERSION >= VERSION_US
        if ((camera->Mode == 8) && (camera->cmdRunning == 0) && (camera_popMode(camera, CAMERA_MODE_NORMAL) != 0)) {
            camera->idealHeight = 110.0f;
            camera->height = 110.0f;
            camera->IdealTripodMagnitude = 300.0f;
        }
        if (level == LEVEL_W2_FLAMETUNNEL) {
            script_command(0, 0x4044, ZONE_CMD_ENABLE);
        }
#else
        if ((camera->Mode == 8) && (camera->cmdRunning == 0)) {
            camera_popMode(camera, CAMERA_MODE_NORMAL);
        }
#endif
    }
#if VERSION >= VERSION_US
    if (level == LEVEL_W2_LAB) {
        camera->AvailableModes &= 0x7FFFFFFF;
    } else if (level == LEVEL_W2_FLAMETUNNEL) {
        if (script_query(1, 0x4042, ZONE_QUERY_CONTAINS, 0x9000) != 0) {
            camera->AvailableModes &= 0x7FFFFFFF;
        } else {
            camera->AvailableModes |= 0x80000000;
        }
        if (script_query(1, 0x4044, ZONE_QUERY_CONTAINS, 0x2000) != 0) {
#if VERSION == VERSION_EU
            camera->AvailableModes |= 0x1010; /* EU leaves bit 0x20000000 alone */
#else
            camera->AvailableModes |= 0x20001010;
#endif
            camera->AvailableModes &= ~8;
        } else {
#if VERSION == VERSION_EU
            camera->AvailableModes &= ~0x1010;
#else
            camera->AvailableModes &= ~0x20001010;
#endif
            camera->AvailableModes |= 8;
        }
    }
    if (level == LEVEL_W2_LIFTTUNNEL) {
        if (script_query(1, 0x406E, ZONE_QUERY_CONTAINS, 0x9000) != 0) {
            camera->AvailableModes |= 0x200;
        } else {
            camera->AvailableModes &= ~0x200;
        }
        if (script_query(1, 0x406F, ZONE_QUERY_CONTAINS, 0x9000) != 0) {
            camera->AvailableModes |= 0x80000000;
        } else {
            camera->AvailableModes &= 0x7FFFFFFF;
        }
    }
#else
    /* debug tests one zone, in every map that uses the hook */
    if (script_query(1, 0x406A, ZONE_QUERY_CONTAINS, 0x2000) != 0) {
        camera->AvailableModes &= ~0x1000;
    } else {
        camera->AvailableModes |= 0x1000;
    }
#endif
}
