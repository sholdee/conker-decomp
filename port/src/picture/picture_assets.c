#include "picture_assets.h"
#ifdef PORT_WIDE_VIEWS
#include "widescreen_hud.h"
#endif
#include "picture_shadow.h"
#include "conker/camera.h"
#include "conker/view.h"
#include "conker/light.h"
#include "conker/level.h"
#include "conker/env.h"
#include "conker/hud.h"
#include <stdint.h>

/* Linked data sits above N64 RAM. Use the extents in the game source to
   constrain sublists and DMA reads, including pointers into an array. */
extern const Gfx gFrameSetupDL[5];
extern Gfx gObjectPassBeginDL[6], gObjectPassEndDL[5], gPlayerMarkerRenderTeardownDl[2];
extern Gfx gSpriteRenderDl[7], gSpriteEndDl[1], gHudSpriteDl[6], gText2DSetupDL[5];
extern Gfx gHudModelTexOnDl[3], gHudModelTexOffDl[2];
extern Gfx gTimedEffectRenderSetupDl[5], gTimedEffectRenderResetDl[5];
extern Gfx gDynModelRenderSetupDl[9], gDynModelRenderResetDl[2];
extern Gfx gEffectObjRenderSetupDl[4], gEffectObjRenderResetDl[2];
extern Gfx gModelEffectRenderSetupDl[4], gModelEffectRenderTeardownDl[2];
extern Gfx gFadeBurstRenderSetupDl[6], gFadeBurstRenderTeardownDl[3];
extern Gfx gStyleParticleSetupDl[4], gStyleParticleEndDl[2];
extern Gfx gStreakParticleSetupDl[3];
extern Gfx gSpriteParticleSetupDl[6], gSpriteParticleResetDl[6];
extern Gfx gBlobShadowSetupDl[12], gQuadParticleSetupDl[4], gQuadParticleEndDl[2];
extern Gfx gBoltRenderSetupDl[4], gBoltRenderTeardownDl[2];
extern Gfx gLightningRenderSetupDl[4], gLightningRenderTeardownDl[2];
extern Gfx gStripRenderSetupDl[5], gStripRenderResetDl[5], gTracerRenderSetupDl[4];
extern Gfx gEffectActorRenderSetupDl[4], gEffectActorRenderTeardownDl[2];
extern Gfx gRingRenderSetupDl[4], gRingRenderResetDl[2], gQuadEffectRenderSetupDl[7];
extern Gfx gRopeRenderSetupDl[5], gRopeRenderResetDl[5];
extern Gfx gFloorSpriteSetupDl[5], gFloorSpriteEndDl[3], gPuffQuadSetupDl[7];
extern Gfx gScreenSpriteSetupDl[5], gScreenSpriteTeardownDl[6], gTexQuadSetupDl[3], gTexQuadResetDl[2];
extern Mtx gIdentityMtx, gHudProjection;
extern Mtx gHudBlockMtx[6][2];
extern Mtx gViewOrthoMtxs[4]; /* modeleffect.c: the projection of model effects drawn in screen space (Cog Land task 5,292) */
extern LookAt gLookAts[2];
extern Ambient gViewAmbients[4][2];
extern u8 gFont0Bitmaps[95][0xe0];
extern u64 gUcodeText[], gAltUcodeText[], *gUcodeData, *gAltUcodeData;
extern s8 gLoadedUcode, gLoadedAltUcodeOffset;

static u32 levelSpriteSetup;
void __real_sprite_drawLevelSprites(Gfx **gfx, s32 pass);
void __wrap_sprite_drawLevelSprites(Gfx **gfx, s32 pass) {
    static const Gfx call = gsSPDisplayList(0);
    Gfx *start = *gfx;
    __real_sprite_drawLevelSprites(gfx, pass);
    /* Both queued billboards and the level sprites begin with this same setup. */
    if (!levelSpriteSetup && *gfx != start && start->words.w0 == call.words.w0)
        levelSpriteSetup = start->words.w1;
}

/* ObjectUpdate keeps its fixed modelview matrix private. Its one builder call
   provides the native address before the display list references the matrix. */
static Mtx *objectMatrix;
void __real_func_151EFE88(Mtx *matrix);
void __wrap_func_151EFE88(Mtx *matrix) {
    __real_func_151EFE88(matrix);
    objectMatrix = matrix;
}

/* HudOverlay builds its private projection in the Cheats screen and the
   single-player HUD. Both builders also serve unrelated callers. */
static int drawingHudOverlay;
static Mtx *hudMatrix;

Gfx *__real_hud_drawModeOverlay(Gfx *gfx);
Gfx *__wrap_hud_drawModeOverlay(Gfx *gfx) {
    drawingHudOverlay = 1;
    Gfx *end = __real_hud_drawModeOverlay(gfx);
#ifdef PORT_WIDE_VIEWS
    wide_hudCards(gfx, end);
#endif
    drawingHudOverlay = 0;
    return end;
}

void __real_guPerspective(Mtx *matrix, u16 *normalize, f32 fovy, f32 aspect, f32 near, f32 far, f32 scale);
void __wrap_guPerspective(Mtx *matrix, u16 *normalize, f32 fovy, f32 aspect, f32 near, f32 far, f32 scale) {
    __real_guPerspective(matrix, normalize, fovy, aspect, near, far, scale);
    if (drawingHudOverlay) hudMatrix = matrix;
}

void __real_func_151EF954(Mtx *matrix, f32 l, f32 r, f32 b, f32 t, f32 near, f32 far, f32 scale);
void __wrap_func_151EF954(Mtx *matrix, f32 l, f32 r, f32 b, f32 t, f32 near, f32 far, f32 scale) {
    __real_func_151EF954(matrix, l, r, b, t, near, far, scale);
    if (drawingHudOverlay) hudMatrix = matrix;
}

#define ASSET(x) { &(x), sizeof(x) }

u32 port_pictureAssetBytes(u32 address) {
    static const struct { const void *object; u32 bytes; } assets[] = {
        ASSET(gFrameSetupDL), ASSET(gObjectPassBeginDL), ASSET(gObjectPassEndDL),
        ASSET(gPlayerMarkerRenderTeardownDl), ASSET(gSpriteRenderDl), ASSET(gSpriteEndDl),
        ASSET(gHudSpriteDl), ASSET(gText2DSetupDL), ASSET(gIdentityMtx), ASSET(gHudProjection),
        ASSET(gHudBlockMtx), ASSET(gHudWaterStage.mtx), ASSET(gHudModelTexOnDl), ASSET(gHudModelTexOffDl),
        ASSET(gTimedEffectRenderSetupDl), ASSET(gTimedEffectRenderResetDl),
        ASSET(gDynModelRenderSetupDl), ASSET(gDynModelRenderResetDl),
        ASSET(gEffectObjRenderSetupDl), ASSET(gEffectObjRenderResetDl),
        ASSET(gModelEffectRenderSetupDl), ASSET(gModelEffectRenderTeardownDl),
        ASSET(gFadeBurstRenderSetupDl), ASSET(gFadeBurstRenderTeardownDl),
        ASSET(gStyleParticleSetupDl), ASSET(gStyleParticleEndDl), ASSET(gStreakParticleSetupDl),
        ASSET(gSpriteParticleSetupDl), ASSET(gSpriteParticleResetDl),
        ASSET(gBlobShadowSetupDl), ASSET(gQuadParticleSetupDl), ASSET(gQuadParticleEndDl),
        ASSET(gBoltRenderSetupDl), ASSET(gBoltRenderTeardownDl), ASSET(gLightningRenderSetupDl),
        ASSET(gLightningRenderTeardownDl), ASSET(gStripRenderSetupDl), ASSET(gStripRenderResetDl),
        ASSET(gTracerRenderSetupDl), ASSET(gEffectActorRenderSetupDl), ASSET(gEffectActorRenderTeardownDl),
        ASSET(gRingRenderSetupDl), ASSET(gRingRenderResetDl), ASSET(gQuadEffectRenderSetupDl),
        ASSET(gRopeRenderSetupDl), ASSET(gRopeRenderResetDl), ASSET(gFloorSpriteSetupDl),
        ASSET(gFloorSpriteEndDl), ASSET(gPuffQuadSetupDl), ASSET(gScreenSpriteSetupDl),
        ASSET(gScreenSpriteTeardownDl), ASSET(gTexQuadSetupDl), ASSET(gTexQuadResetDl),
        ASSET(gModelOpaRenderModes), ASSET(gModelXluRenderModes), ASSET(gModelShadowRenderModes),
        ASSET(gModelOpaNoZRenderModes), ASSET(gModelXluNoZRenderModes),
        ASSET(gEffectOpaRenderModes), ASSET(gEffectXluRenderModes),
        ASSET(gEffectOpaNoZRenderModes), ASSET(gEffectXluNoZRenderModes),
        ASSET(gWorldObjectOpaRenderModes), ASSET(gWorldObjectXluRenderModes),
        ASSET(gPadLight), ASSET(gLookAts), ASSET(gViewAmbients), ASSET(gFont0Bitmaps),
        ASSET(gViewOrthoMtxs)
    };
    if (levelSpriteSetup && address - levelSpriteSetup < 9*sizeof(Gfx))
        return 9*sizeof(Gfx) - (address - levelSpriteSetup);
    if (objectMatrix && address == (u32)(uintptr_t)objectMatrix) return sizeof(*objectMatrix);
    if (hudMatrix && address == (u32)(uintptr_t)hudMatrix) return sizeof(*hudMatrix);
    for (unsigned i = 0; i < sizeof(assets)/sizeof(assets[0]); i++) {
        u32 offset = address - (u32)(uintptr_t)assets[i].object;
        if (offset < assets[i].bytes) return assets[i].bytes - offset;
    }
    u32 bytes = port_effectAssetBytes(address);
    return bytes ? bytes : port_shadowAssetBytes(address);
}

int port_pictureUcode(const u64 *text, const u64 *data) {
    if (text == gUcodeText && data == gUcodeData) return gLoadedUcode;
    if (text == gAltUcodeText && data == gAltUcodeData) return gLoadedUcode + gLoadedAltUcodeOffset;
    return -1;
}

u32 port_pictureRowCapacity(const u16 *pixels) {
    if (!pixels || !camera_global_Cameras || gScreenLayout < 0 || gScreenLayout >= 4 ||
        gScreenWidth <= 0 || gScreenWidth > 1024) return 0;
    for (int i = 0; i <= gScreenLayout; i++) {
        if (pixels == camera_global_Cameras[i].HitsZBufferHoriDataPtr) {
            /* camera_initViews requests alignment class 2: heap_alloc rounds the payload to 16 bytes. */
            return ((u32)gScreenWidth + 7) & ~7u;
        }
    }
    return 0;
}

u16 *port_pictureRowBuffer(int i) {
    if (!camera_global_Cameras || gScreenLayout < 0 || gScreenLayout >= 4 || i < 0 || i > gScreenLayout) return NULL;
    return camera_global_Cameras[i].HitsZBufferHoriDataPtr;
}

/* MapBackground builds 256 rows of four RGBA32 texels as host words. */
u32 port_pictureGradientBytes(u32 address) {
    if (!gLevelHeader || gLevelHeader->skyMode != 2 || !gSkyData) return 0;
    u32 offset = address - (u32)(uintptr_t)gSkyData;
    unsigned bytes = 256 * 4 * sizeof(u32);
    return offset < bytes ? bytes - offset : 0;
}

#ifdef PORT_RT64_FEATURES
/* The existing asset wrappers know the addresses of these two private matrices. */
void port_sidePrivate(u32 *identity, u32 *hud) {
    *identity = (u32)(uintptr_t)objectMatrix;
    *hud = (u32)(uintptr_t)hudMatrix;
}
#endif
