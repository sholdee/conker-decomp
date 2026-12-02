#include <ultra64.h>
#include "conker/gfx.h"
#include "conker/level.h"
#include "conker/light.h"
#include "conker/music.h"
#include "conker/view.h"
#include "version.h"

void music_initLevelViewState() {
    s32 i;
    s32 j;

    gDefaultNear = gLevelHeader->nearPlane;
    gDefaultFar = gLevelHeader->farPlane;
    gCullFarZ = 100.0f - gDefaultFar;

    level_initTintWaves();

    for (j = 0; j < 4; j++) {
        for (i = 0; i < 3; i++) {
            gTintPrimColors[j][i] = 0;
            gTintEnvColors[j][i] = 0;
        }
    }

    for (i = 0; i < 3; i++) {
        D_800D9B84[i] = 0;
        D_800D9B88[i] = 0;
    }

    D_800D9B8B = 0xFF;
    D_800D9B8C = 0xFF;
    gViewGfxLightMax = 0xB;

    for (i = 0; i <= gScreenLayout; i++) {
        gViewGfxLights[i] = light_allocGfxLights(gViewGfxLightMax);
    }

    for (j = 0; j <= gScreenLayout; j++) {
        for (i = 0; i < 2; i++) {
            gViewAmbients[j][i].l.col[0] = gViewAmbients[j][i].l.colc[0] = 0xFF;
            gViewAmbients[j][i].l.col[1] = gViewAmbients[j][i].l.colc[1] = 0xFF;
            gViewAmbients[j][i].l.col[2] = gViewAmbients[j][i].l.colc[2] = 0xFF;
        }
    }

#if VERSION >= VERSION_US
    /* debug does not reset the FOV and clip changes */
    for (i = 0; i <= gScreenLayout; i++) {
        gFovChanges[i].x = -1.0f;
    }

    gFovChangePending = 0;
    for (i = 0; i <= gScreenLayout; i++) {
        gViewClips[i].near = -1.0f;
    }
    gClipChangePending = 0;
#endif
}
