#include "../src/picture/picture_shadow.h"
#include <stdio.h>
#include <stdint.h>

u8 gShadowTexBuffer[0x1040];
s32 gShadowTex;
Mtx gShadowProjMtxs[8][2];
Vp gShadowViewports[4];
static Gfx clearList[10], receiverList[7];
static Vp viewport;
static int emit;

Gfx *__wrap_shadow_drawRealTime(Gfx *gfx, s32 view);
Gfx *__real_shadow_drawRealTime(Gfx *gfx, s32 view) {
    if (!emit) return gfx;
    gDPSetColorImage(gfx++, G_IM_FMT_CI, G_IM_SIZ_8b, 64, gShadowTex);
    if (emit == 1) return gfx;
    gSPDisplayList(gfx++, clearList);
    gSPPerspNormalize(gfx++, 0x8000);
    gSPViewport(gfx++, &viewport);
    gSPMatrix(gfx++, &gShadowProjMtxs[1][0], G_MTX_PROJECTION | G_MTX_LOAD | G_MTX_NOPUSH);
    gSPDisplayList(gfx++, receiverList);
    gSPViewport(gfx++, &gShadowViewports[view]);
    return gfx;
}

#define CHECK(condition) do { if (!(condition)) { fprintf(stderr, "line %d: %s\n", __LINE__, #condition); return 1; } } while (0)

int main(void) {
    Gfx gfx[8];
    gShadowTex = (s32)(((u32)(uintptr_t)gShadowTexBuffer + 63) & ~63u);
    CHECK(port_shadowTarget((u32)gShadowTex, 0xff48003f));
    CHECK(!port_shadowTarget((u32)gShadowTex+8, 0xff48003f));
    CHECK(!port_shadowTarget((u32)gShadowTex, 0xff10003f));
    CHECK(port_shadowAssetBytes((u32)gShadowTex+4095) == 1);
    CHECK(port_shadowAssetBytes((u32)gShadowTex+4096) == 0);
    CHECK(port_shadowAssetBytes((u32)(uintptr_t)&gShadowProjMtxs[7][1]) == sizeof(Mtx));
    CHECK(port_shadowAssetBytes((u32)(uintptr_t)&gShadowViewports[3]) == sizeof(Vp));
    for (emit=0; emit<2; emit++) {
        __wrap_shadow_drawRealTime(gfx, 1);
        CHECK(port_shadowAssetBytes((u32)(uintptr_t)clearList) == 0);
        CHECK(port_shadowAssetBytes((u32)(uintptr_t)&viewport) == 0);
        CHECK(port_shadowAssetBytes((u32)(uintptr_t)receiverList) == 0);
    }
    CHECK(__wrap_shadow_drawRealTime(gfx, 1) == gfx+7);
    CHECK(port_shadowAssetBytes((u32)(uintptr_t)&clearList[9]) == sizeof(Gfx));
    CHECK(port_shadowAssetBytes((u32)(uintptr_t)&viewport) == sizeof(Vp));
    CHECK(port_shadowAssetBytes((u32)(uintptr_t)&receiverList[6]) == sizeof(Gfx));
    return 0;
}
