#include "picture_shadow.h"
#include <stdint.h>

/* The game aligns the image within its backing object when the level starts. */
extern u8 gShadowTexBuffer[0x1040];
extern s32 gShadowTex;
extern Mtx gShadowProjMtxs[8][2];
extern Vp gShadowViewports[4];

static u32 clearList, receiverList, textureViewport;

static u32 imageAddress(void) {
    return ((u32)(uintptr_t)gShadowTexBuffer + 63) & ~63u;
}

int port_shadowTarget(u32 address, u32 cimg) {
    static const Gfx image = gsDPSetColorImage(G_IM_FMT_CI, G_IM_SIZ_8b, PORT_SHADOW_SIDE, 0);
    return cimg == image.words.w0 && address == (u32)gShadowTex && address == imageAddress();
}

static u32 bytesLeft(u32 address, u32 base, u32 size) {
    u32 offset = address - base;
    return base && offset < size ? size - offset : 0;
}

u32 port_shadowAssetBytes(u32 address) {
    const struct { u32 address, size; } spans[] = {
        {imageAddress(), PORT_SHADOW_BYTES},
        {(u32)(uintptr_t)gShadowViewports, sizeof(gShadowViewports)},
        {(u32)(uintptr_t)gShadowProjMtxs, sizeof(gShadowProjMtxs)},
        {clearList, 10 * sizeof(Gfx)}, {receiverList, 7 * sizeof(Gfx)}, {textureViewport, sizeof(Vp)}
    };
    for (unsigned i=0; i<sizeof(spans)/sizeof(spans[0]); i++) {
        u32 remaining = bytesLeft(address, spans[i].address, spans[i].size);
        if (remaining) return remaining;
    }
    return 0;
}

Gfx *__real_shadow_drawRealTime(Gfx *begin, s32 view);

Gfx *__wrap_shadow_drawRealTime(Gfx *begin, s32 view) {
    Gfx *end = __real_shadow_drawRealTime(begin, view);
    if (clearList && receiverList && textureViewport) return end;
    static const Gfx call = gsSPDisplayList(0), viewport = gsSPViewport(0);
    static const Gfx normalize = gsSPPerspNormalize(0);
    static const Gfx projection = gsSPMatrix(0, G_MTX_PROJECTION | G_MTX_LOAD | G_MTX_NOPUSH);

    /* RealTimeShadow keeps these three objects private. Its clear call follows
       the CI8 target, and its receiver call immediately precedes the viewport
       for this view. Read only the commands the producer actually returned. */
    for (const Gfx *p=begin; p<end; p++) {
        if (end-p >= 5 && port_shadowTarget(p->words.w1, p->words.w0) &&
            p[1].words.w0 == call.words.w0 && p[2].words.w0 == normalize.words.w0 &&
            p[3].words.w0 == viewport.words.w0 && p[4].words.w0 == projection.words.w0 &&
            bytesLeft(p[4].words.w1, (u32)(uintptr_t)gShadowProjMtxs, sizeof(gShadowProjMtxs)) >= sizeof(Mtx)) {
            clearList = p[1].words.w1;
            textureViewport = p[3].words.w1;
        }
        if (end-p >= 2 && p[0].words.w0 == call.words.w0 && p[1].words.w0 == viewport.words.w0 &&
            (u32)view < 4 && p[1].words.w1 == (u32)(uintptr_t)&gShadowViewports[view])
            receiverList = p[0].words.w1;
    }
    return end;
}
