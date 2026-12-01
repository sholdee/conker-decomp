#include <ultra64.h>

#include "conker/camera.h"
#include "version.h"


void camera_emptyLevelSetupHorrorIntro(Camera *camera) {
#if VERSION == VERSION_DEBUG
    camera->AvailableModes |= 0x80000000;
#endif
}
