#include <ultra64.h>
#include "version.h"

#include "conker/camera.h"
#include "conker/prop.h"


/* Empty in US; debug clears three words of game/Prop/Pendulum/pendulum.c's .bss. */
void camera_emptyLevelSetupBarnOutside(Camera *camera) {
#if VERSION == VERSION_DEBUG
    D_800D98C0 = 0;
    D_800D98C4 = 0;
    D_800D98C8 = 0;
#endif
}
