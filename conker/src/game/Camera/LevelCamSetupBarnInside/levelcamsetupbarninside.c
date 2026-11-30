#include <ultra64.h>

#include "conker/camera.h"
#include "conker/script.h"


void camera_levelSetupBarnInside(Camera *camera) {
    s32 i;

    script_command(0, 0x4014, ZONE_CMD_ENABLE);
    for (i = 0 ; i < 3; i++)
    {
      script_command(0, i + 0x400C, ZONE_CMD_ENABLE);
    }
}
