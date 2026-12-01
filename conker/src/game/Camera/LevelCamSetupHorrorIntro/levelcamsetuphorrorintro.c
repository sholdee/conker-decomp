#include <ultra64.h>

#include "conker/camera.h"
#include "version.h"


/* Empty in US; debug's version has a body (it sets AvailableModes bit 31). */
void camera_emptyLevelSetupHorrorIntro(Camera *camera) {
#if VERSION == VERSION_DEBUG
    camera->AvailableModes |= 0x80000000;
#endif
}
