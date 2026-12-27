/* ADR 0024 step 3. Exercise the play link against synthetic game data.
   Only resource loading, destruction and the GPU receiver are stand-ins. */
#define _POSIX_C_SOURCE 200809L
#include <ultra64.h>
#include <float.h>
#include <math.h>
#include <signal.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "conker/actor.h"
#include "conker/boot.h"
#include "conker/camera.h"
#include "conker/collision.h"
#include "conker/cutscene.h"
#include "conker/env.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/level.h"
#include "conker/player.h"
#include "conker/sched.h"
#include "conker/swarm.h"
#include "conker/view.h"
#include "port/host.h"
#include "port/mathasm.h"
#include "port/memory.h"
#include "../rt64/inproc.h"
#include "../src/picture/picture_assets.h"
#include "../src/play/widescreen_views.h"
#include "../src/play/widescreen_hud.h"
#include "nocore.h"

static int player;
void hudCases(void);
void irisWithBars(void);
void gfx_allocDisplayLists(void);
extern f32 gFrustumSlopeX[2], gCullFarZ;
extern u8 *gShadowFaceFlags, *gShadowFaceFlagsEnd;
static float k;
#define EXPECT(expr) do { if (!(expr)) port_fatal("views:%d layout %d player %d buffer %d K %g: %s", \
    __LINE__, gScreenLayout, player, gDrawBufferIndex, k, #expr); } while (0)

static ModelDef model;
static SwarmActor member;
static int destroyed;

s32 __wrap_model_loadDef(s32 id, s32 mode) {
    (void)mode;
    EXPECT(id == 0);
    gModelDefs[id] = &model;
    return 0;
}

s32 __wrap_model_loadAnimTable(s32 id, s32 mode) {
    (void)mode;
    EXPECT(id == 0);
    return 0;
}

void __wrap_effect_destroyObject(void *obj) {
    EXPECT(obj == &member.header);
    destroyed++;
}

s32 __wrap_effect_spawnAttachments(Actor *obj) {
    EXPECT(obj == movement_obj);
    return 0;
}

/* Test the actual actor mask, fade bits, attached child, scripted hide and
   flag-8 spawn. Only this player looks toward the test point. */
static void visibility(float halfWidth, int sign) {
    static SpawnRecord spawn;
    static u8 used;
    static u16 delay;
    gSpawnInUse = &used;
    gSpawnDelays = &delay;
    gSpawnRecords = &spawn;
    used = 0;
    spawn = (SpawnRecord){.x = sign * 4300 * halfWidth, .y = -150, .z = -4000, .flags = 8};
    for (int i = 0; i <= gScreenLayout; ++i)
        gViewMatrices[i][0][0] = gViewMatrices[i][2][2] = i == player ? 1 : -1;
    Actor *a = &movement_obj[5], *child = a + 1;
    *a = (Actor){.alpha = 255, .playernumber = 255, .xpos = spawn.x, .zpos = spawn.z};
    int bit = 1 << player;
    int mask = k > 1 ? 15 ^ bit : 15;
    actor_updateCulling(5);
    EXPECT(a->cullMask == mask);
    EXPECT(a->playerFadeBits == ((mask & ((2 << gScreenLayout) - 1)) << 4));
    *child = (Actor){.alpha = 255, .playernumber = 255, .attach_char = 6};
    actor_updateCulling(6);
    EXPECT(child->cullMask == mask);
    a->forcedCullMask = bit;
    actor_updateCulling(5);
    EXPECT(a->cullMask == 15);

    if (k > 1) {
        EXPECT(!collision_trySpawnRecord(0, 0) && !used);
        gViewMatrices[player][0][0] = gViewMatrices[player][2][2] = -1;
    }
    EXPECT(collision_trySpawnRecord(0, 0) == 1 && used);
    EXPECT(movement_obj[0].xpos == spawn.x);
    for (int i = 0; i <= gScreenLayout; ++i) guMtxIdentF(gViewMatrices[i]);
}

/* These tests read the global slopes from the last draw. Flag 2 lets
   swarm_updateFlight destroy a member outside both cameras in mode 1. */
static void slopes(float oldX, int sign) {
    static u8 flags[8];
    static struct { ZoneNode node; u8 faces[3]; } cell;
    int x = sign * 1070 / oldX;
    int bit = 1 << player;
    gShadowFaceFlags = flags;
    gShadowFaceFlagsEnd = flags + sizeof(flags);
    gCurMapQuadTree = &cell.node;
    cell.node = (ZoneNode){.x = x, .z = -1000, .halfSize = 1, .views = 16};
    cell.faces[0] = 0x80; /* face zero, absolute index */
    Gfx dl[] = {gsSP1Triangle(0, 1, 2, 0), gsSPEndDisplayList()}, out[8];
    for (int hidden = 0; hidden < 2; ++hidden) {
        int visible = k > 1 && !hidden;
        cell.node.hiddenViews = hidden ? bit : 0;
        Gfx *end = gfx_copyLevelDlCulled(dl, out, gViewMatrices[player], 0, 0, bit);
        EXPECT(cell.node.views == (16 | (visible ? bit : 0)));
        EXPECT(flags[0] == visible && (end != out) == visible);
    }
    gMatchState.mode = gScreenLayout == 1;
    for (int i = 0; i <= gMatchState.mode; ++i) {
        member = (SwarmActor){.flags = 2, .alpha = 255, .x = x, .z = -1000};
        gViewMatrices[0][0][0] = gViewMatrices[0][2][2] = i ? -1 : 1;
        destroyed = 0;
        swarm_updateFlight(&member);
        EXPECT(destroyed == (k == 1));
        member.x *= 2;
        swarm_updateFlight(&member);
        EXPECT(destroyed == (k == 1) + 1);
    }
    guMtxIdentF(gViewMatrices[0]);
}

static Vec3f project(MtxF m, float x, float y, int inside) {
    Vec3f p;
    float w;
    math_transformPointW(m, x, y, -100, &p.x, &p.y, &p.z, &w);
    p.x /= w;
    p.y /= w;
    p.z /= w;
    EXPECT((fabsf(p.x) <= 1 && fabsf(p.y) <= 1) == inside);
    return p;
}

static void point(MtxF old, float x, float y, int wasInside, int inside) {
    RenderView *v = &gViews[player];
    Vec3f before = project(old, x, y, wasInside);
    Vec3f p = project(v->projection, x, y, inside);
    Vec3f fixed = project(gViewProjMatrices[player], x, y, inside);
    EXPECT(before.y == p.y && before.z == p.z);
    float unit = 0.5f / (65536 * 100); /* half a 16.16 unit, W = 100 */
    EXPECT(fabsf(fixed.x - p.x) <= fabsf(x) * unit + 3 * FLT_EPSILON);
    EXPECT(fabsf(fixed.y - p.y) <= fabsf(y) * unit + 3 * FLT_EPSILON);
    EXPECT(fabsf(fixed.z - p.z) <= 101 * unit + 3 * FLT_EPSILON);
    EXPECT(!!view_testCylinderInView(v, gViewMatrices[player], x, y, -100, 0, 0, gDefaultFar) == inside);
}

static void cameraProjection(float scale) {
    RenderView *v = &gViews[player];
    MtxF original, fixed;
    u16 norm;
    guPerspectiveF(original, &norm, v->frustumFovY, v->frustumFovX, 1, 15000, scale);
    guMtxL2F(fixed, &v->projectionMtx[gDrawBufferIndex]);
    EXPECT(v->projection[0][0] == original[0][0] / k && v->projection[1][1] == original[1][1]);
    EXPECT(fabsf(fixed[0][0] - v->projection[0][0]) <= 0.5f / 65536);
}

static void zoomCamera(void) {
    static Actor viewer = {.energy = 1};
    static OSContPad pad = {.button = R_TRIG | U_CBUTTONS};
    Camera *c = &camera_global_Cameras[player];
    RenderView *v = &gViews[player];
    Mtx inactive = v->projectionMtx[1 - gDrawBufferIndex];
    *c = (Camera){.mv = c->mv, .CNumber = player, .CharPtr = &viewer, .PadPtr = &pad,
                  .CharContext = 0x24, .SpringTime = 1};
    c->mv->SniperState = 2;
    for (int i = 0; i < 2; ++i) {
        EXPECT(camera_updateFirstPersonAim(c) == 1);
        EXPECT(v->frustumFovX < v->fovX && v->frustumFovY < v->fovY);
        cameraProjection(v->perspScale);
    }
    EXPECT(v->perspScale < 1);
    EXPECT(!memcmp(&inactive, &v->projectionMtx[1 - gDrawBufferIndex], sizeof(inactive)));
    c->mv->SniperState = 0;
    v->perspScale = 1;
}

extern u16 *gSeqPathKeyCounts[2], *gSeqChannelKeyCounts[2];
static void cameraCut(void) {
    static SeqTrackInfo track = {.type = 1};
    static SeqTrackState state = {.unk34 = 3, .unk3C = -12, .unk40 = -5};
    static u16 one = 1;
    static CamMsgQueue queue;
    queue = (CamMsgQueue){0};
    gCameraMsgQueues = &queue;
    gSeqCameraTrack = 0;
    gSeqTrackInfos[0] = &track;
    gSeqTrackStates[0] = &state;
    gSeqPathKeyCounts[0] = gSeqChannelKeyCounts[0] = &one;
    gSeqTrackCounts[0] = gCutsceneStates[0] = 1;
    camera_global_Cameras[0].Mode = 0x40000;
    gPaused = 1; /* The camera can process a shot without a floor query. */
    cutscene_applyTracks(0);
    camera_processMessages(camera_global_Cameras);
    EXPECT(gViewFovOffset == 3 && gViews[0].frustumFovX == gViews[0].fovX - 12 + 3);
    cameraProjection(1);
    cutscene_finish(0, 0);
    EXPECT(gViewFovOffset == 0 && gViews[0].frustumFovX == gViews[0].fovX - 12);
    cameraProjection(1);
    gPaused = 0;
}

static void matrices(float zoom) {
    RenderView *v = &gViews[player];
    /* The first-person camera scales its vertical delta by the base angle ratio.
       A cut clears the global offset and reapplies the player's angles. */
    view_recordFovChange(player, zoom, zoom * (v->fovY / v->fovX), 1);
    Mtx fov = v->projectionMtx[gDrawBufferIndex];
    view_setClipPlanes(player, 2, 12000);
    Mtx saved = v->projectionMtx[gDrawBufferIndex];
    gDrawBufferIndex ^= 1;
    view_reapplyFovChanges();
    EXPECT(!memcmp(&fov, &v->projectionMtx[gDrawBufferIndex], sizeof(fov)));
    view_reapplyClipPlanes();
    EXPECT(!memcmp(&saved, &v->projectionMtx[gDrawBufferIndex], sizeof(saved)));
    gDrawBufferIndex ^= 1;
    view_updateMatrices();
    RenderView previous = *v;
    view_updateMatrices();
    EXPECT(!memcmp(v, &previous, sizeof(previous)));

    /* A shadow builder uses guPerspectiveF on a private matrix. The HUD
       calls guPerspective. Neither can pick up the player's correction. */
    MtxF old;
    Mtx hud, fixed;
    u16 norm;
    guPerspectiveF(old, &norm, v->frustumFovY, v->frustumFovX, 2, 12000, 1);
    guPerspective(&hud, &norm, v->frustumFovY, v->frustumFovX, 2, 12000, 1);
    guMtxF2L(old, &fixed);
    EXPECT(!memcmp(&fixed, &hud, sizeof(hud)) && v->perspNorm == norm);
    EXPECT(v->projection[0][0] == old[0][0] / k);
    EXPECT(!memcmp(&old[0][1], &v->projection[0][1], 15 * sizeof(float)));
    if (k == 1) EXPECT(!memcmp(&fixed, &saved, sizeof(fixed)));
    float tx = tan(v->frustumFovX * M_PI / 360);
    float ty = tan(v->frustumFovY * M_PI / 360);
    EXPECT(fabs(atan(1 / v->projection[0][0]) - atan(k * tx)) < 1e-6);
    for (int i = 0; i < 2; ++i) {
        float *n = v->frustumPlanes[i];
        EXPECT(fabsf(math_dot3(n, n) - 1) < 1e-6f);
    }
    float slope = 1 - v->frustumFovX / v->fovX + v->frustumSlopeX;
    float farZ = gCullFarZ;
    view_setFrustumSlopes(player);
    view_setFrustumSlopes(player);
    EXPECT(gFrustumSlopeX[0] == slope / k && gCullFarZ == farZ);
    EXPECT(gFrustumSlopeX[1] == 1 - v->frustumFovY / v->fovY + v->frustumSlopeY);
    for (int sign = -1; sign <= 1; sign += 2) {
        for (int delta = -1; delta <= 1; delta += 2) {
            float d = sign * (100 + delta * 0.1f);
            int in = delta < 0;
            point(old, d * tx, 5, in, in || k > 1);
            point(old, d * tx * k, 5, in && k == 1, in);
            point(old, 5, d * ty, in, in);
        }
        if (zoom == 0) {
            visibility(tx, sign);
            slopes(slope, sign);
        }
    }
}

/* Give each tile a distinct address so the display list identifies it. */
static int tiles;
s32 __wrap_texture_getAddress(s32 index, s32 *size, s32 lifetime, s32 countUse) {
    (void)size;
    (void)lifetime;
    (void)countUse;
    ++tiles;
    return index * 0x1000;
}

/* Project the submitted quads through the fixed sky matrix and viewport.
   Test the corners and edge midpoints as well as the center. Either
   winding is valid because the sky disables backface culling. */
static void skyCoverage(Vtx *vertices, int count, float pitch, float yaw, int roll) {
    RenderView *view = &gViews[player];
    Vp *vp = &view->viewports[gDrawBufferIndex];
    MtxF matrix;
    guMtxL2F(matrix, &gSkyMatrices[2 * player + gDrawBufferIndex]);
    float xs[] = {view->left, view->centerX, view->right};
    float ys[] = {view->top, view->centerY, view->bottom};
    int covered[3][3] = {0};
    for (int i = 0; i < count; i += 4) {
        float x[4], y[4];
        for (int j = 0; j < 4; ++j) {
            s16 *p = vertices[i + j].v.ob;
            float z, w;
            math_transformPointW(matrix, p[0], p[1], p[2], &x[j], &y[j], &z, &w);
            EXPECT(w > 0);
            x[j] = (vp->vp.vtrans[0] + vp->vp.vscale[0] * x[j] / w) / 4;
            y[j] = (vp->vp.vtrans[1] - vp->vp.vscale[1] * y[j] / w) / 4;
        }
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 3; ++col) {
                int positive = 0, negative = 0;
                for (int j = 0; j < 4; ++j) {
                    int next = (j + 1) % 4;
                    float side = (x[next] - x[j]) * (ys[row] - y[j]) - (y[next] - y[j]) * (xs[col] - x[j]);
                    positive |= side > 0;
                    negative |= side < 0;
                }
                covered[row][col] |= positive != negative;
            }
        }
    }
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col)
            if (!covered[row][col])
                port_fatal("sky gap at (%g,%g) pitch %g yaw %g roll %d layout %d player %d buffer %d K %g",
                           xs[col], ys[row], pitch, yaw, roll, gScreenLayout, player, gDrawBufferIndex, k);
}

/* Only the child writes the first byte beyond the buffer. Restore the
   default fault handlers there so the parent can inspect the signal. */
static int guardFault(void *base, size_t bytes) {
    volatile u8 *data = base;
    data[bytes - 1] = 0;
    pid_t child = fork();
    EXPECT(child >= 0);
    if (!child) {
        test_noCoreFile();
        if (signal(SIGSEGV, SIG_DFL) == SIG_ERR || signal(SIGBUS, SIG_DFL) == SIG_ERR)
            _exit(1);
        data[bytes] = 0;
        _exit(0);
    }
    int status;
    EXPECT(waitpid(child, &status, 0) == child);
    return WIFSIGNALED(status) && (WTERMSIG(status) == SIGSEGV || WTERMSIG(status) == SIGBUS);
}

static int largeSky; /* the wide view or the free camera: the sky goes to the guarded buffers */

static int sky(float pitch, float yaw, int roll, int height, int coverage) {
    static Gfx commands[5000];
    static u32 first[4][2];
    /* Give the unmodified path room for the whole cube too. We measure
       its demand even when the synthetic pose exceeds a game's budget. */
    static Vtx vertices[6 * 72 * 4];
    Camera *camera = &camera_global_Cameras[player];
    camera->CameraPitch = -pitch;
    camera->TrueCameraAngle = -yaw;
    camera->Roll = roll;
    camera->eye.y = height;
    gCurrentView = player;
    gSkyQuadVtx[player][gDrawBufferIndex] = vertices;
    tiles = 0;
    Gfx *end = env_drawSky(commands, level);
    EXPECT(end - commands < 5000);
    EXPECT(gSkyQuadVtx[player][gDrawBufferIndex] == vertices);
    /* In the Barn reproducer the last column of the front face reaches
       the left edge. Its two middle rows straddle the horizon. */
    int column = gSkyTextureSets[gLevelHeader->skyTextureSet][0] + 5 * 12;
    int count = 0, images = 0, triangles = 0, horizon = 0;
    for (Gfx *p = commands; p != end; ++p) {
        unsigned op = p->words.w0 >> 24;
        if (op == G_TRI1) ++triangles;
        if (op == G_SETTIMG) {
            ++images;
            if (p->words.w1 == (u32)(column + 5) * 0x1000) horizon |= 1;
            if (p->words.w1 == (u32)(column + 6) * 0x1000) horizon |= 2;
        }
        if (op != G_VTX) continue;
        u32 address = p->words.w1;
        if (!largeSky) {
            EXPECT(address == (u32)(uintptr_t)&vertices[count]);
        } else {
            if (!count && !first[player][gDrawBufferIndex]) {
                for (int i = 0; i < 4; ++i)
                    for (int b = 0; b < 2; ++b)
                        EXPECT(address != first[i][b]);
                first[player][gDrawBufferIndex] = address;
                EXPECT(guardFault(port_hostPtr(address), sizeof(vertices)));
            }
            EXPECT(address == first[player][gDrawBufferIndex] + count * sizeof(Vtx));
            EXPECT(port_pictureAssetBytes(address) == sizeof(vertices) - count * sizeof(Vtx));
        }
        count += (p->words.w0 >> 12) & 255;
    }
    EXPECT(count == tiles * 4 && count <= 6 * 72 * 4);
    EXPECT(images == tiles * 2 && triangles == tiles * 2);
    if (coverage) {
        EXPECT(end - commands >= 3 && end[-3].words.w0 >> 24 == G_RDPPIPESYNC);
        EXPECT(end[-2].words.w0 >> 24 == G_SETSCISSOR);
        EXPECT(end[-1].words.w0 >> 24 == G_GEOMETRYMODE && end[-1].words.w1 == G_CULL_BACK);
        Vtx *base = !largeSky ? vertices : port_hostPtr(first[player][gDrawBufferIndex]);
        skyCoverage(base, count, pitch, yaw, roll);
        if (!gScreenLayout && k > 1.3f && yaw == 80.25f && !pitch && !roll) EXPECT(horizon == 3);
    }
    return count;
}

static void skyThresholds(void) {
    level = LEVEL_W1_BARN_OUTSIDE;
    gLevelHeader->skyTextureSet = 2;
    int angle = gScreenLayout == 1 ? 95 : 80;
    for (int sign = -1; sign <= 1; sign += 2) {
        for (int step = -4; step <= 4; ++step) {
            float offset = sign * (angle + step * 0.25f);
            for (int face = 0; face < 360; face += 90)
                sky(0, face + offset, 0, 3400, 1);
            sky(sign * 90 - offset, 0, 0, 3400, 1);
            sky(sign * 90 - offset, 0, 90, 3400, 1);
        }
    }
    gLevelHeader->skyTextureSet = 0;
}

static void testSky(void) {
    static const int pitches[] = {-90, -15, -10, -5, 0, 5, 10, 15, 90};
    int peak = 0;
    level = LEVEL_W1_BARN_OUTSIDE;
    for (unsigned i = 0; i < sizeof(pitches) / sizeof(*pitches); ++i) {
        for (int yaw = 0; yaw < 360; yaw += 5) {
            for (int roll = 0; roll <= 90; roll += 45) {
                int n = sky(pitches[i], yaw, roll, 3400, 0);
                if (n > peak) peak = n;
            }
        }
    }
    int capacity = gScreenLayout == 1 ? 0x1c0 : 0x130;
    EXPECT((peak > capacity) == (k > 1 && gScreenLayout != 1));
    int underside = sky(90, 45, 0, 3000, 0);
    EXPECT(underside > sky(90, 45, 0, 2980, 0));
    if (!gScreenLayout) {
        int seam = sky(-10, 45, 90, 3400, 0);
        if (k == 1) EXPECT(seam == 292);
        if (k > 1.3f) EXPECT(seam == 328);
    }
    level = LEVEL_W5_BANK_ENTRANCE;
    int shortSky = sky(0, 45, 0, 0, 0);
    level = LEVEL_W2_TANK_FACTORY;
    EXPECT(sky(0, 45, 0, 0, 0) > shortSky);
    port_log("layout %d buffer %d K %.5f: peak %d sky vertices, game capacity %d",
             gScreenLayout, gDrawBufferIndex, k, peak, capacity);
}

/* The free camera at 4:3 looks up and down at any angle. The game's own room is enough for each of them with the
   normal lens, but only 12 vertices are left. So the free camera takes the large buffer, and sky() tests its guard.
   With two views the game's face tests leave gaps at steep angles, but no level shows this sky in a match. */
static void steepSky(void) {
    int peak = 0, at = 0;
    level = LEVEL_W1_BARN_OUTSIDE;
    for (int pitch = -90; pitch <= 90; pitch += 3) {
        for (int yaw = 0; yaw < 360; yaw += 3) {
            int n = sky(pitch, yaw, 0, 3400, !gScreenLayout);
            if (n > peak) peak = n, at = pitch;
        }
    }
    EXPECT(peak <= (gScreenLayout == 1 ? 0x1c0 : 0x130));
    port_log("free camera, layout %d buffer %d: peak %d sky vertices at pitch %d", gScreenLayout, gDrawBufferIndex, peak, at);
}

extern OSScTask gGfxTasks[2];
static uint64_t lifetime;
/* Only a child can reach the fatal stop. Return its message. */
static const char *sendFailure(void) {
    static char text[512];
    int fd[2], status;
    EXPECT(!pipe(fd));
    pid_t child = fork();
    EXPECT(child >= 0);
    if (!child) {
        test_noCoreFile();
        if (signal(SIGABRT, SIG_DFL) == SIG_ERR || dup2(fd[1], 2) != 2) _exit(1);
        cutscene_sendGfxTask(0, 1);
        _exit(0);
    }
    close(fd[1]);
    size_t size = 0;
    ssize_t got;
    while ((got = read(fd[0], text + size, sizeof(text) - 1 - size)) > 0) size += got;
    text[size] = 0;
    close(fd[0]);
    EXPECT(waitpid(child, &status, 0) == child);
    if (status && !size) return "stopped without a message";
    return status ? text : "";
}

/* The game's send puts the bars after its last draw, before the final full
   sync, and stops if a full list has no room for them. */
static void sendTower(int shot) {
    Gfx *base = gDisplayListBuffers[gDrawBufferIndex];
    Gfx *p = base;
    gDPFillRectangle(p++, 1, 1, 290, 215);
    gDPFullSync(p++);
    gSPEndDisplayList(p++);
    gDisplayListHead = p;
    cutscene_sendGfxTask(0, 0);
    OSMesg msg;
    EXPECT(!osRecvMesg(&gSchedTaskQueue, &msg, OS_MESG_NOBLOCK));
    const OSTask_t *task = &((OSScTask *)msg)->list.t;
    --gPendingGfxTasks;
    int count = task->data_size / sizeof(Gfx), fills = 0;
    EXPECT((Gfx *)task->data_ptr == base && count == 3 + (shot ? wideBarCommands : 0));
    for (int i = 1; i < count - 2; ++i) fills += base[i].words.w0 >> 24 == G_FILLRECT;
    EXPECT(base[0].words.w0 >> 24 == G_FILLRECT && fills == (shot ? 2 : 0));
    EXPECT(base[count - 2].words.w0 >> 24 == G_RDPFULLSYNC && base[count - 1].words.w0 >> 24 == G_ENDDL);

    if (k == 1) return;
    /* Eight free commands are just enough for the bars. */
    for (int room = wideBarCommands - 1; room <= wideBarCommands; ++room) {
        p = base + gDisplayListLimit - room;
        gDPFullSync(&p[-2]);
        gSPEndDisplayList(&p[-1]);
        gDisplayListHead = p;
        const char *failure = sendFailure();
        if (shot && room < wideBarCommands)
            EXPECT(strstr(failure, "wide display list outside its guarded buffer"));
        else EXPECT(!*failure);
    }
}

/* The tracks follow the four tower scenes and their
   neighbors. The game's own event code picks and changes the camera. */
static void play(int id, const SeqTrackInfo *tracks, int count, SeqEvent *events, int eventCount) {
    static u16 counts[8];
    static SeqQueueEntry queue[8];
    static SeqTrackInfo infos[8];
    cutscene_resetScene(0);
    EXPECT(!wide_towerShot());
    memset(infos, 0, sizeof(infos));
    memcpy(infos, tracks, count * sizeof(*tracks));
    memset(gSeqEventTracks[0], 0, sizeof(gSeqEventTracks[0]));
    gSeqEventTracks[0][0] = events;
    counts[0] = eventCount;
    gSeqTrackEventCounts[0] = counts;
    gSeqEventQueue = queue;
    gSeqEventQueueSize = 8;
    gSeqTrackInfos[0] = infos;
    gSeqTrackCounts[0] = count;
    gCutsceneIds[0] = id;
    gCutsceneStates[0] = 1;
    gSeqCameraTrack = cutscene_pickCameraTrack(0, 0);
}

static void clockTo(int time) {
    gCutscenePrevTimes[0] = gCutsceneTimes[0];
    gCutsceneTimes[0] = time;
    cutscene_dispatchEvents(0, 0);
}

static void towerShots(void) {
    enum { camera = 1, actor = 2, object = 3, picture = 247, shade = 252 };
#define TRACK(kind, id) {.type = (kind), .targetId = (id)}
#define AT(time) {.value = (time)}
#define CUT(track) {.type = 3, .value = (track)}
    static const SeqTrackInfo intro[] = {TRACK(camera, 0), TRACK(actor, 19), TRACK(actor, 17),
                                         TRACK(object, picture), TRACK(object, shade), TRACK(camera, 0)};
    static const SeqTrackInfo tower[] = {TRACK(camera, 0), TRACK(object, picture)};
    static const SeqTrackInfo room[] = {TRACK(camera, 0), TRACK(actor, picture), TRACK(object, shade), TRACK(object, 251)};
    /* Four header events, then absolute times and camera cuts. The game's loop
       reads one event past the count, so one more follows that is not counted. */
    SeqEvent introEvents[] = {AT(225), AT(1500), AT(-9999), AT(0), AT(300), CUT(0), AT(900), CUT(5), AT(1500), CUT(5), AT(0)};
    SeqEvent towerEvents[] = {AT(0), AT(130), AT(-9999), AT(0), AT(0), CUT(0), AT(130), CUT(0), AT(0)};
    SeqEvent roomEvents[] = {AT(0), AT(1300), AT(-9999), AT(0), AT(0), CUT(0), AT(0)};
    static const int next[][2] = {{11, 13}, {21, 12}, {22, 8}};
    int savedLevel = level;
    camera_global_Cameras[0].SpecialFlags = 0;

    /* The whole first shot of scene 2, and nothing of its throne room part. */
    for (int again = 0; again < 2; ++again) {
        level = LEVEL_THE_WINDMILL;
        play(2, intro, 6, introEvents, 10);
        EXPECT(!wide_towerShot());
        level = LEVEL_W5_THRONE_ROOM;
        play(2, intro, 6, introEvents, 10);
        for (int time = 225; time <= 1500; ++time) {
            clockTo(time);
            EXPECT(wide_towerShot() == (time < 900));
        }
        gCutsceneStates[0] = 0;
        EXPECT(!wide_towerShot());
    }
    for (int i = 0; i < 3; ++i) {
        play(next[i][0], tower, 2, towerEvents, 8);
        for (int time = 0; time <= 130; ++time) {
            clockTo(time);
            EXPECT(wide_towerShot());
        }
        /* State 2 hands over to the chained scene. Its old tracks are still there. */
        gCutsceneStates[0] = 2;
        EXPECT(!wide_towerShot());
        play(next[i][1], room, 4, roomEvents, 6);
        EXPECT(gSeqCameraTrack == 0 && !wide_towerShot());
        clockTo(1);
        EXPECT(!wide_towerShot());
    }
    play(1, room, 1, roomEvents, 6);
    EXPECT(!wide_towerShot());
    /* Other levels use the same number for another object. */
    for (level = 0; level < LEVEL_COUNT; ++level) {
        play(11, tower, 2, towerEvents, 8);
        EXPECT(wide_towerShot() == (level == LEVEL_W5_THRONE_ROOM));
    }
    level = LEVEL_W5_THRONE_ROOM;

    /* Every column that the original view lacks is black, and also the one
       that the original edge divides. All others keep the picture. */
    for (int shot = 0; shot < 2; ++shot) {
        play(11, shot ? tower : room, shot ? 2 : 4, towerEvents, 8);
        Gfx list[16] = {gsDPFillRectangle(1, 1, 290, 215), gsDPFullSync(), gsSPEndDisplayList()};
        Gfx *end = wide_drawSideBars(list + 3);
        sendTower(k > 1 && shot);
        if (k == 1 || !shot) {
            EXPECT(end == list + 3 && list[1].words.w0 >> 24 == G_RDPFULLSYNC);
            continue;
        }
        EXPECT(end == list + 3 + wideBarCommands);
        EXPECT(end[-2].words.w0 >> 24 == G_RDPFULLSYNC && end[-1].words.w0 >> 24 == G_ENDDL);
        char black[292] = {0};
        int bars = 0;
        u32 mode = 0, color = 1, image = 0, scissor = 0;
        for (Gfx *g = list + 1; g < end; ++g) {
            u32 a = g->words.w0, b = g->words.w1;
            if (a >> 24 == G_RDPSETOTHERMODE) mode = a;
            if (a >> 24 == G_SETFILLCOLOR) color = b;
            if (a >> 24 == G_SETCIMG) image = b;
            if (a >> 24 == G_SETSCISSOR) scissor = b;
            if (a >> 24 != G_FILLRECT) continue;
            ++bars;
            EXPECT((mode & G_CYC_FILL) == G_CYC_FILL && color == 0x00010001);
            EXPECT(image == (u32)(uintptr_t)gFramebuffers[gDrawBufferIndex] && scissor == (290u << 14 | 216u << 2));
            EXPECT(!(b & 0xfff) && (a & 0xfff) >= 215 * 4);
            for (unsigned x = b >> 14; x <= (a >> 14 & 1023); ++x) black[x] = 1;
        }
        EXPECT(bars == 2);
        irisWithBars();
        for (int x = 2; x < 290; ++x) {
            /* Whole columns at 16:9 (108) and 16:10 (120), so the rounding of k must not add one. */
            float left = 146 - 144 / k - 0.001f, right = 146 + 144 / k + 0.001f;
            EXPECT(black[x] == (x < left || x + 1 > right));
        }
    }
    cutscene_resetScene(0);
    level = savedLevel;
}

static int received;
void conker_gpu_vi(const uint32_t regs[14], const uint16_t *pixels, const uint32_t *comparison) {
    (void)regs;
    (void)pixels;
    (void)comparison;
    port_fatal("unexpected VI");
}

/* A CPU write of a framebuffer before a task (live_rdp.c): nothing to check here. */
void conker_gpu_write(uint32_t address, const uint16_t *pixels, uint32_t count) {
    (void)address;
    (void)pixels;
    (void)count;
}

void conker_gpu_task(const uint32_t header[6], const uint32_t *commands, const uint8_t *payload,
                     const uint16_t *colors[2], uint32_t pixels, const ConkerSideList *side) {
    (void)commands;
    (void)payload;
    (void)colors;
    (void)pixels;
    EXPECT(header[1] == (unsigned)++received && side);
    const ConkerSubmission *s = &side->submission;
    EXPECT(s->buffer == gDrawBufferIndex && s->layout == gScreenLayout);
    if (s->buffer == 0) EXPECT(s->cameraSerial != lifetime);
    else EXPECT(s->cameraSerial == lifetime);
    lifetime = s->cameraSerial;
    int count = 0;
    unsigned tag = 0;
    for (unsigned i = 0; i < side->matrixCount; ++i) {
        const ConkerMatrix *m = &side->matrices[i];
        if (m->source == SIDE_IDENTITY) continue;
        while (tag < side->drawCount && side->draws[tag].command.index < m->command.index) ++tag;
        EXPECT(tag < side->drawCount && side->draws[tag].command.index == m->command.index);
        const ConkerDraw *d = &side->draws[tag];
        EXPECT(d->command.view == m->command.view && d->matrix == m->address);
        EXPECT(m->reason == SIDE_RESOLVED && m->range >= 0);
        if (s->layout && m->command.view == s->layout + 1) {
            EXPECT(m->source == SIDE_PROJECTION && !strcmp(d->role, "overlay"));
            EXPECT(i + 1 == side->matrixCount);
            continue;
        }
        EXPECT(!strcmp(d->role, "world"));
        int draw = count / 5;
        EXPECT(draw <= s->layout);
        int owner = s->layout - draw;
        EXPECT(s->players[draw] == owner && m->command.view == owner);
        EXPECT(side->ranges[m->range].owner == owner);
        EXPECT(m->source == (count % 5 == 1 || count % 5 == 4 ? SIDE_VIEW : SIDE_PROJECTION));
        ++count;
    }
    EXPECT(count == 5 * (s->layout + 1));
    if (s->layout) EXPECT(side->matrices[side->matrixCount - 1].command.view == s->layout + 1);
    EXPECT(side->drawCount && side->draws[side->drawCount - 1].command.view == (s->layout ? s->layout + 1 : 0));
}

static void draw(void) {
    int b = gDrawBufferIndex;
    Gfx *p = gDisplayListBuffers[b];
    int overlay = gScreenLayout ? gScreenLayout + 1 : 0;
    for (int i = 0; i <= gScreenLayout; ++i) {
        gViewPlayers[i] = gScreenLayout - i;
        gCurrentView = gViewPlayers[i];
        gSPViewport(p++, (u32)(uintptr_t)&gViews[overlay].viewports[0]);
        p = view_emitRspSetup(p, gCurrentView);
        p = game_drawObjectGroup5Pass(p, gCurrentView);
    }
    if (overlay) {
        view_setupView(overlay, 0, 1023, 0);
        gSPMatrix(p++, (u32)(uintptr_t)&gViews[overlay].projectionMtx[b], G_MTX_PROJECTION | G_MTX_LOAD);
    }
    gSPViewport(p++, (u32)(uintptr_t)&gViews[overlay].viewports[b]);
    p = view_setScissor(p, 0xff, 0, 0, 0, 0);
    gSPEndDisplayList(p++);
    OSTask *task = &gGfxTasks[b].list;
    task->t.type = M_GFXTASK;
    task->t.ucode = gUcodeText;
    task->t.ucode_data = gUcodeData;
    task->t.ucode_data_size = 0x800;
    task->t.data_ptr = (u64 *)gDisplayListBuffers[b];
    task->t.data_size = (p - gDisplayListBuffers[b]) * sizeof(Gfx);
    OSMesg msg;
    EXPECT(!osSendMesg(&gSchedTaskQueue, &gGfxTasks[b], OS_MESG_BLOCK));
    EXPECT(!osRecvMesg(&gSchedTaskQueue, &msg, OS_MESG_NOBLOCK));
    osSpTaskStartGo(&((OSScTask *)msg)->list);
}

int main(void) {
    static LevelHeader header;
    static ActorCtl control;
    static u8 formats[5 * 72];
    OSMesg queue[2];
    EXPECT(!wide_overlapsKseg1(0x9ffff000u, 0x1000));
    EXPECT(wide_overlapsKseg1(0x9ffff000u, 0x1001));
    EXPECT(wide_overlapsKseg1(0xa0000000u, 1));
    EXPECT(wide_overlapsKseg1(0xbfffffffu, 1));
    EXPECT(!wide_overlapsKseg1(0xc0000000u, 1));
    EXPECT(wide_overlapsKseg1(0x90000000u, 0x70000000u));
    host_installFaultHandler();
    host_mapFixed(PORT_RAM_BASE, PORT_RAM_SIZE, 3, "view fixture");
    osCreateMesgQueue(&gSchedTaskQueue, queue, 2);
    gHeapEnd = PORT_RAM_BASE + 0x400000;
    heap_init();
    gLoadedUcode = 4;
    gLoadedAltUcodeOffset = 0;
    gUcodeData = gUcodeText + 1;
    gLevelHeader = &header;
    header.nearPlane = gFogNear = 1;
    header.farPlane = gFogFar = 15000;
    header.skyMode = 4;
    header.ucode = 6; /* the one that is loaded */
    gSkyMatrices = allocate_memory(8 * sizeof(Mtx), 1, 2, 0);
    gSkyData = formats;
    gModelDefs[0] = &model;
    gEffectModelSlots[0].resource = &model;
    static Gfx modelList[] = {gsSPEndDisplayList()};
    gEffectModelSecondDls[0] = modelList;
    camera_global_Cameras = allocate_memory(4 * sizeof(Camera), 1, 2, 0);
    for (int i = 0; i < 4; ++i) camera_global_Cameras[i].mv = &control;
    gScreenWidth = 292;
    gScreenHeight = 216;
    view_initLayouts(292, 216);
    for (int b = 0; b < 2; ++b) {
        gFramebuffers[b] = allocate_memory(292 * 216 * 2, 1, 2, 0);
        gViewMtxBuffers[b] = allocate_memory(4 * sizeof(Mtx), 1, 2, 0);
        for (int i = 0; i < 4; ++i) {
            guMtxIdentF(gViewMatrices[i]);
            guMtxF2L(gViewMatrices[i], &gViewMtxBuffers[b][i]);
        }
    }
    /* {16, 9} is the shape in a recording from before version 1.1.0. */
    static const int sizes[][2] = {{146, 81}, {292, 216}, {73, 45}, {146, 81}, {16, 9}, {292, 216}};
    for (int aspect = 0; aspect < 6; ++aspect) {
        k = aspect ? (float)(sizes[aspect][0] * 216) / (sizes[aspect][1] * 292) : 1;
        /* The last case is 4:3 with the free camera. It comes last, because its sky buffers stay. */
        if (aspect == 5) wide_reserveSky();
        largeSky = k > 1 || aspect == 5;
        for (int layout = 0; layout < 4; ++layout) {
            gDrawBufferIndex = 0;
            /* Case zero disables the option on 16:9. */
            wide_start(aspect != 0, sizes[aspect][0], sizes[aspect][1]);
            header.gfxCount = 512;
            gfx_allocDisplayLists();
            for (int b = 0; b < 2; ++b) {
                Gfx *base = gDisplayListBuffers[b];
                EXPECT(wide_listSpan(base, 8) == (k > 1));
                if (k > 1) {
                    EXPECT(gDisplayListLimit == 0xb0000 / 8);
                    EXPECT(wide_listSpan(base, 0xb0000));
                    EXPECT(!wide_listSpan(base, 0xb0008));
                    EXPECT(!wide_listSpan(base + 1, 8));
                    base[gDisplayListLimit - 1].words.w0 = 0;
                    if (!layout) EXPECT(guardFault(base, gDisplayListLimit * sizeof(Gfx)));
                }
            }
            view_allocViews(layout, 1);
            if (layout) {
                player = layout + 1;
                RenderView *overlay = &gViews[player];
                MtxF original;
                u16 norm;
                guPerspectiveF(original, &norm, overlay->fovY, overlay->fovX, 1, 15000, overlay->perspScale);
                EXPECT(overlay->projection[0][0] == original[0][0]);
            }
            for (; gDrawBufferIndex < 2; ++gDrawBufferIndex) {
                for (player = 0; player <= layout; ++player) {
                    view_setupView(player, layout, 1023, 0);
                    zoomCamera();
                    if (!player) cameraCut();
                    gViewFovOffset = 3;
                    matrices(-12);
                    gViewFovOffset = 0;
                    matrices(0);
                    skyThresholds();
                }
                player = layout;
                testSky();
                if (k == 1) steepSky();
                draw();
                hudCases();
                if (!layout) towerShots();
            }
            heap_free(gDisplayListBuffers[0]);
            heap_free(gDisplayListBuffers[1]);
        }
    }
    EXPECT(received == 48);
    return 0;
}
