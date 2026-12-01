#include <ultra64.h>
#include "version.h"

#include "conker/camera.h"
#include "conker/game.h"


void camera_levelSetupVolcanoRace(Camera *camera) {
#if VERSION >= VERSION_US
    if (level == LEVEL_W1_VOLCANO_RACE) {
        camera->DistIndex = 2;
        camera->DistMask = 4;
        camera_loadDistancePreset(camera);
    }
#else
    /* debug: a tight camera that snaps to its targets, on every level of this setup */
    camera->Tightness = 0;
    camera->Snap = 1;
#endif
}
