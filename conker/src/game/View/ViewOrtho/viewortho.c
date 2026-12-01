#include <ultra64.h>

#include "conker/effect.h"
#include "conker/view.h"

void view_buildOrthoMatrices(void) {
    f32 halfWidth;
    f32 halfHeight;
    f32 farPlane;
    f32 one;
    f32 half;
    s32 i;

    i = 0;
    if (gScreenLayout >= 0) {
        farPlane = 20000.0f;
        one = 1.0f;
        half = 0.5f;
        do {
            func_151EF954(
                &gViewOrthoMtxs[i],
                -(halfWidth = gViews[i].width * half),
                halfWidth,
                -(halfHeight = gViews[i].height * half),
                halfHeight,
                one,
                farPlane,
                one);
            i = (i + 1) & 0xFF;
        } while (gScreenLayout >= i);
    }
}

void view_initGroundDecalQueue(void) {
    gGroundDecalQueue = effect_newQueue(4, 300, 0);
}
