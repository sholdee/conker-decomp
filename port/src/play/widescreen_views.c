/* ADR 0024. The game still owns both projections and all camera angles. */
#include <ultra64.h>
#include <stdint.h>
#include "conker/camera.h"
#include "conker/cutscene.h"
#include "conker/env.h"
#include "conker/game.h"
#include "conker/gfx.h"
#include "conker/level.h"
#include "conker/view.h"
#include "port/host.h"
#include "port/mathasm.h"
#include "widescreen_math.h"
#include "widescreen_views.h"
#include "widescreen_hud.h"

/* Zero before startup also bypasses every adjustment. Keep play state in
   BSS after the game globals. Their addresses can occur in GBI payloads. */
static float scaleX;

int wide_enabled(void) {
    return scaleX > 1;
}

float wide_horizontalScale(void) {
    return scaleX;
}

void wide_start(int enabled, int width, int height) {
    scaleX = enabled ? wide_scale(wide_stored(width, height)) : 1.0f;
}

void __real_guPerspectiveF(MtxF, u16 *, f32, f32, f32, f32, f32);
void __wrap_guPerspectiveF(MtxF matrix, u16 *norm, f32 y, f32 x, f32 near, f32 far, f32 scale) {
    __real_guPerspectiveF(matrix, norm, y, x, near, far, scale);
    if (scaleX <= 1 || !gViews) return;
    /* view_buildProjection converts this fresh result to fixed point next.
       HUD, shadow and the split-screen overlay have no player destination. */
    for (int i = 0; i <= gScreenLayout && i < 4; ++i) {
        if (matrix == gViews[i].projection) {
            wide_projection(matrix, scaleX);
            return;
        }
    }
}

void __real_view_buildFrustumPlanes(s32);
void __wrap_view_buildFrustumPlanes(s32 view) {
    __real_view_buildFrustumPlanes(view);
    if (scaleX > 1) wide_planes(gViews[view].frustumPlanes, scaleX);
}

void __real_view_setFrustumSlopes(s32);
void __wrap_view_setFrustumSlopes(s32 view) {
    __real_view_setFrustumSlopes(view);
    /* Keep the last draw's slope for update calls before the next draw. */
    if (scaleX > 1) gFrustumSlopeX = wide_slopeX(gFrustumSlopeX, scaleX);
}

/* The original and extra passes visit disjoint faces, at most six in
   total including the Barn underside. Each 360 x 360 face has 6 x 12
   tiles of four vertices each. Keep the game's smaller heap allocations
   unchanged and reserve the full 1,728 vertices per view and buffer. The
   wide view needs them. The free camera takes them at 4:3 too: there the
   game has room for 304 vertices, and a steep view with the normal lens
   needs up to 292 (test_widescreen_views.c). */
enum { skyVertices = 6 * (360 / 60) * (360 / 30) * 4 };
static Vtx *sky[4][2];
static unsigned skyStride;
static int freeSky; /* the free camera can look up and down in this game */

void wide_reserveSky(void) {
    freeSky = 1;
}

static Vtx *skyBuffer(int player, int buffer) {
    if (!sky[0][0]) {
        u8 *first = wide_guarded(skyVertices * sizeof(Vtx), 8, &skyStride);
        for (int i = 0; i < 8; ++i)
            sky[i / 2][i % 2] = (Vtx *)(first + i * skyStride);
    }
    return sky[player][buffer];
}

static float skyAngle(float angle, float low) {
    while (angle < low) angle += 360;
    while (angle >= low + 360) angle -= 360;
    return angle;
}

typedef struct {
    int missing, set, x, y, z;
    char axis;
} SkyFace;

/* Reject a whole face only when its four corners lie outside the same
   clip plane. The tile test alone includes a generous margin. */
static int skyFaceVisible(MtxF matrix, const SkyFace *face) {
    int outside = 15;
    for (int i = 0; i < 4; ++i) {
        int u = (i & 1) ? 360 : 0;
        int v = (i & 2) ? 360 : 0;
        int x = face->x + (face->axis == 'x' ? 0 : u);
        int y = face->y - (face->axis == 'y' ? 0 : v);
        int z = face->z + (face->axis == 'x' ? u : 0) - (face->axis == 'y' ? v : 0);
        float cx, cy, cz, w;
        math_transformPointW(matrix, x * 8, y * 8, z * 8, &cx, &cy, &cz, &w);
        outside &= (cx < -w) | ((cx > w) << 1) | ((cy < -w) << 2) | ((cy > w) << 3);
    }
    return !outside;
}

/* env_drawSkybox and env_drawSkyFace share a translation unit, so a
   linker wrapper cannot change the face test between them. Visit only
   the faces the original angle tests skipped. Let the game's tile test
   decide which parts of those faces the wider camera can see. */
static Gfx *missingSkyFaces(Gfx *gfx, Vtx *vertices, int used) {
    Camera *camera = &camera_global_Cameras[gCurrentView];
    CamOffset *offset = &gCameraOffsets[gCurrentView];
    float pitch = skyAngle(360 - (camera->CameraPitch + offset->rot.x), -180);
    float yaw = skyAngle(360 - (camera->TrueCameraAngle + offset->rot.y), 0);
    float roll = skyAngle(camera->Roll + offset->rot.z, -180);
    int extent = env_getSkyExtent(camera->eye.x, camera->eye.y, camera->eye.z, pitch, yaw);
    if (extent < 0) extent = 0;
    if (level == LEVEL_W3_HORROR_INTRO) {
        yaw -= 119;
        if (yaw < 0) yaw += 360;
    }
    MtxF rotation, matrix;
    env_buildCameraRotation(rotation, pitch, yaw, roll);
    guMtxL2F(matrix, &gSkyMatrices[2 * gCurrentView + gDrawBufferIndex]);

    /* Match sky.c's comparisons, including the asymmetric wrap at yaw
       zero in the two-player layout. Barn reuses face zero underneath. */
    int angle = gScreenLayout == 1 ? 95 : 80;
    const SkyFace faces[] = {
        {yaw > angle && yaw < 360 - angle, 0, -180, 180, -180, 'z'},
        {yaw < 270 - angle || yaw > 270 + angle, 1, -180, 180, -180, 'x'},
        {yaw < 180 - angle || yaw > 180 + angle, 2, -180, 180, 180, 'z'},
        {yaw < 90 - angle || yaw > 90 + angle, 3, 180, 180, -180, 'x'},
        {pitch < -90 - angle || pitch > -90 + angle, 4, -180, 180, 180, 'y'},
        {pitch < 90 - angle || pitch > 90 + angle, 0, -180, -180, 180, 'y'},
    };
    int first = level == LEVEL_W1_VOLCANO_INSIDE ? 4 : 0;
    int end = level == LEVEL_W1_BARN_OUTSIDE && extent >= 300 ? 6 : 5;
    s32 *textures = gSkyTextureSets[gLevelHeader->skyTextureSet];
    u8 sizes[] = {1, 4}, shifts[] = {1, 2}, tlutCounts[] = {255, 15}, tiles[] = {0, 1};
    s16 palettes[] = {0x800, 0x400};
    SkyTile queue[4];
    s32 pending = 0, last = -1;
    for (int i = first; i < end; ++i) {
        const SkyFace *face = &faces[i];
        if (!face->missing || !skyFaceVisible(matrix, face)) continue;
        gfx = env_drawSkyFace(gfx, &vertices, textures[face->set], NULL, 2, 360, 360, 60, 30,
                              face->x, face->y, face->z, face->axis, rotation, extent,
                              &pending, &used, queue, &last, sizes, shifts, palettes, tlutCounts, tiles, face->set);
    }

    /* env_drawSkyFace emits groups of four tiles. Flush the partial
       group with the same load length and palette as env_drawSkybox. */
    if (!pending) return gfx;
    gSPVertex(gfx++, (u32)(uintptr_t)&vertices[used], pending, 0);
    for (int i = 0; i < pending; i += 4) {
        int format = queue[i / 4].format;
        u32 texture = queue[i / 4].texture;
        gDPPipeSync(gfx++);
        gDPSetTextureImage(gfx++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, texture);
        gDPLoadBlock(gfx++, G_TX_LOADTILE, 0, 0, 2047, 0);
        gDPSetTextureImage(gfx++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, texture + palettes[format]);
        gDPLoadSync(gfx++);
        gDPLoadTLUTCmd(gfx++, G_TX_LOADTILE - 1, tlutCounts[format]);
        if (format != last) {
            gSPTexture(gfx++, 0xFFFF, 0xFFFF, 0, tiles[format], G_ON);
            last = format;
        }
        gSP1Triangle(gfx++, i + 2, i, i + 1, 0);
        gSP1Triangle(gfx++, i + 3, i, i + 2, 0);
    }
    return gfx;
}

Gfx *__real_env_drawSky(Gfx *, s32);
static Gfx *drawSky(Gfx *gfx, s32 id) {
    if ((scaleX <= 1 && !freeSky) || gLevelHeader->skyMode != 4 || (unsigned)gCurrentView >= 4 ||
        gCurrentView > gScreenLayout || gDrawBufferIndex >= 2) return __real_env_drawSky(gfx, id);
    int player = gCurrentView, buffer = gDrawBufferIndex;
    Vtx **slot = &gSkyQuadVtx[player][buffer];
    Vtx *saved = *slot;
    *slot = skyBuffer(player, buffer);
    Gfx *end = __real_env_drawSky(gfx, id);
    *slot = saved;
    if (scaleX <= 1) return end; /* the game's own faces fill the 4:3 view */
    /* A hidden or solid sky never loads the sky matrix. Count loads
       only to locate free storage. No triangle determines visibility. */
    int loaded = 0, used = 0;
    for (Gfx *p = gfx; p < end; ++p) {
        unsigned op = p->words.w0 >> 24;
        if (op == G_MTX && p->words.w1 == (u32)(uintptr_t)&gSkyMatrices[2 * player + buffer]) loaded = 1;
        if (op == G_VTX) used += (p->words.w0 >> 12) & 255;
    }
    if (!loaded) return end;
    /* Insert before env_drawSky restores the scissor and backface culling. */
    if (end - gfx < 3 || end[-3].words.w0 >> 24 != G_RDPPIPESYNC ||
        end[-2].words.w0 >> 24 != G_SETSCISSOR || end[-1].words.w0 >> 24 != G_GEOMETRYMODE)
        port_fatal("unexpected end of sky display list");
    Gfx sync = end[-3], scissor = end[-2], cull = end[-1];
    end = missingSkyFaces(end - 3, sky[player][buffer], used);
    *end++ = sync;
    *end++ = scissor;
    *end++ = cull;
    return end;
}

Gfx *__wrap_env_drawSky(Gfx *gfx, s32 id) {
    Gfx *end = drawSky(gfx, id);
#ifdef PORT_WIDE_CAPACITY_TEST
    wide_measureSky(gfx, end);
#endif
    return end;
}

/* The only shots with side bars: the castle tower before
   the throne room. Object 247 of this level is the flat picture of the castle,
   just wide enough for the original view. Four scenes use it: 2, 11, 21 and 22.
   Their first camera track shows the tower. Scene 2 keeps the picture after its
   cut to the throne room, but the cut itself changes the camera track.
   Read the live scene each time, so that a skip or a restart leaves nothing behind. */
int wide_towerShot(void) {
    enum { towerCamera = 0, worldObjectTrack = 3, castlePicture = 247 };
    if (level != LEVEL_W5_THRONE_ROOM || gCutsceneStates[0] != 1 || gSeqCameraTrack != towerCamera) return 0;
    for (int i = 0; i < gSeqTrackCounts[0]; ++i) {
        const SeqTrackInfo *track = &gSeqTrackInfos[0][i];
        if (track->type == worldObjectTrack && track->targetId == castlePicture) return 1;
    }
    return 0;
}

/* Cover what the wide view adds at the left and right. The bars are the last
   draw of the picture, so they hide everything there, the rain included. */
Gfx *wide_drawSideBars(Gfx *end) {
    if (scaleX <= 1 || !wide_towerShot()) return end;
    if (end[-2].words.w0 >> 24 != G_RDPFULLSYNC || end[-1].words.w0 >> 24 != G_ENDDL)
        port_fatal("unexpected end of display list");
    Gfx sync = end[-2], last = end[-1];
    end -= 2;
    /* The game masks two columns at each edge. Keep the same part of the
       picture visible. Cover a column in full if its edge divides it. */
    int center = gScreenWidth / 2, half = (int)((center - 2) / scaleX + 0.001f); /* 108 at 4/3 */
    end = view_setScissor(end, 0xFF, 0, 0, 0, 0);
    end = env_fillRect(end, 0, 0, center - half - 1, gScreenHeight, 0, 0, 0);
    end = view_fillRect(end, center + half, 0, gScreenWidth, gScreenHeight);
    *end++ = sync;
    *end++ = last;
    return end;
}

/* The software walker reads the same vertex loads as the RT64 sender.
   Never let a load cross into another buffer. The stride is 0 without the
   large buffers. */
u32 __real_port_pictureAssetBytes(u32);
u32 __wrap_port_pictureAssetBytes(u32 address) {
    u32 offset = address - (u32)(uintptr_t)sky[0][0];
    if (offset < 8 * skyStride && offset % skyStride < skyVertices * sizeof(Vtx))
        return skyVertices * sizeof(Vtx) - offset % skyStride;
    return __real_port_pictureAssetBytes(address);
}
