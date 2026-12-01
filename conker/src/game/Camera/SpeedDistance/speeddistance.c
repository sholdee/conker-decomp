#include <ultra64.h>
#include "version.h"
#include "conker/camera.h"
#include "conker/game.h"
#include "conker/script.h"

/* This file's .rodata front-end data (as literals, IDO allocates the FP registers of camera_scaleBySpeed differently). */
static const struct {
    f32 speedScale; /* 1 / 170: the speed as a 0..1 fraction */
    f32 fovRange;   /* field of view gained at full speed */
} D_800A08D0 = { 1.0f / 170.0f, 24.599998f };


/* Unless camera->Mode is 0x40: with SpecialFlags bit 0x80 set, scales distances (height/idealHeight/IdealTripodMagnitude/TgetFOVX/TgetFOVY)
 * by the clamped xz speed (0..170, as a 0..1 fraction) and sets AvailableModes flags from script_query queries;
 * otherwise zeroes YOffsetTget/TgetFOVX/TgetFOVY when camera_popMode(camera, CAMERA_MODE_TRANSPORT) succeeds. On LEVEL_W1_VOLCANO_RACE, also mirrors
 * a script_query query into AvailableModes bit 0x1000. */
void camera_scaleBySpeed(Camera *camera) {
    if (camera->Mode == 0x40) {
        return;
    }

    if (camera->SpecialFlags & 0x80) {
        f32 speedFrac;
        s32 found;

        speedFrac = (camera->CharPtr->speed < 0.0f)
                    ? 0.0f
                    : ((170.0f < camera->CharPtr->speed) ? 170.0f : camera->CharPtr->speed);
        speedFrac = speedFrac * D_800A08D0.speedScale;
        if (camera_pushMode(camera, 8, 0, camera->Tightness, CAMERA_MODE_TRANSPORT) != 0) {
            camera->AvailableModes |= 0x1300080;
            camera->AvailableModes &= ~6;
            camera->DistIndex = 1;
            camera->DistMask = 2;
        }
        camera->IdealTripodMagnitude = -194.0f * speedFrac + 280.0f;
        camera->idealHeight = camera->height = 34.0f * speedFrac + 75.0f;
#if VERSION >= VERSION_US
        if (level == LEVEL_W1_VOLCANO_RACE) {
            found = script_query(4, camera->CNumber | 0x2000, ACTOR_QUERY_FIND_ZONE, 0x4027, 0x4035, 0x4036, 0x4037);
        } else {
            found = script_query(5, camera->CNumber | 0x2000, ACTOR_QUERY_FIND_ZONE, 0x400A, 0x400B, 0x400C, 0x400D, 0x400E);
        }
        if (found != 0) {
            camera->AvailableModes |= 0x10000000;
        } else {
            if (camera->CharPtr->count3 != 0) {
                camera->YOffsetTget = -30.0f;
            } else {
                camera->YOffsetTget = 123.0f;
            }
            camera->AvailableModes &= ~0x10000000;
        }
#else
        if (level == LEVEL_W1_VOLCANO_RACE) {
            found = script_query(4, 0x2000, ACTOR_QUERY_FIND_ZONE, 0x4027, 0x4035, 0x4036, 0x4037);
        } else {
            found = script_query(5, 0x2000, ACTOR_QUERY_FIND_ZONE, 0x400A, 0x400B, 0x400C, 0x400D, 0x400E);
        }
        if (found != 0) {
            camera->YOffsetTget = 123.0f;
            camera->AvailableModes |= 0x20000000;
        } else {
            if (camera->CharPtr->count3 != 0) {
                camera->YOffsetTget = -30.0f;
            } else {
                camera->YOffsetTget = 123.0f;
            }
            camera->AvailableModes &= ~0x20000000;
        }
#endif
        camera->TgetFOVX = camera->TgetFOVY = D_800A08D0.fovRange * speedFrac + 10.0f;
#if VERSION >= VERSION_US
        if (camera->Snap != 0) {
            /* sic: each target FOV is copied onto itself (a load and a store per field in the ROM). A snap
             * elsewhere copies the target into the current value, so FOVX/FOVY were presumably meant. */
            camera->TgetFOVX = camera->TgetFOVX;
            camera->TgetFOVY = camera->TgetFOVY;
        }
#endif
    } else if (camera_popMode(camera, CAMERA_MODE_TRANSPORT) != 0) {
        camera->YOffsetTget = camera->TgetFOVX = camera->TgetFOVY = 0.0f;
    }

#if VERSION >= VERSION_US
    if (level == LEVEL_W1_VOLCANO_RACE) {
        if (script_query(1, 0x4039, ZONE_QUERY_CONTAINS, 0x9000) != 0) {
            camera->AvailableModes |= 0x1000;
        } else {
            camera->AvailableModes &= ~0x1000;
        }
    }
#endif
}
