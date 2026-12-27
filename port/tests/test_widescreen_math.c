#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "conker/collision.h"
#include "conker/env.h"
#include "conker/prop.h"
#include "conker/view.h"
#include "port/mathasm.h"
#include "widescreen_math.h"

/* State for view_setupView and view_widenFov. */
u8 gDrawBufferIndex;
float gViewFovOffset, gNearPlaneOverride, gFarPlaneOverride;
float gFrustumSlopeX[2]; /* X and Y, as read by quadinview.c */
float __libm_qnan_f = NAN;
static MtxF identity;
static int player;
static float k;

/* view_allocViews always passes zero for the alternate setup path. */
float math_atan2(float y, float x) {
    (void)y;
    (void)x;
    abort();
}

#define CHECK(test) do { \
    if (!(test)) { \
        fprintf(stderr, "line %d, layout %d, player %d, buffer %d, K %g: %s\n", \
                __LINE__, gScreenLayout, player, gDrawBufferIndex, k, #test); \
        exit(1); \
    } \
} while (0)

static void viewport(WideAspect target, int w, int h, int x, int y, int width, int height) {
    WideViewport v = wide_viewport(target, w, h);
    CHECK(v.x == x && v.y == y && v.width == width && v.height == height);
}

static void testViewport(void) {
    WideAspect capped = wide_target(3440, 1440);
    CHECK(capped.width == 146 && capped.height == 81 && wide_scale(capped) == 4.0f / 3);
    viewport(capped, 3440, 1440, 440, 0, 2560, 1440);
    viewport(capped, 2561, 1080, 320, 0, 1920, 1080);
    viewport(capped, 1280, 1024, 0, 152, 1280, 720);
    viewport(capped, 0, 0, 0, 0, 0, 0);
    viewport(wide_target(0, 720), 1280, 720, 0, 0, 0, 0);
    viewport(wide_target(1600, 1000), 1920, 1080, 96, 0, 1728, 1080);
    WideAspect narrow = wide_target(876, 900);
    CHECK(wide_scale(narrow) == 1.0f);
    viewport(narrow, 876, 900, 0, 121, 876, 657);
    viewport(narrow, 864, 648, 0, 0, 864, 648);
    CHECK(!wide_viewport(capped, 1, 648).height && !wide_viewport(narrow, 648, 0).height);
    CHECK(wide_viewport(capped, 2, 648).height == 2);
    /* A recording from before version 1.1.0 has the shape of its window for all 292 columns. It keeps its bars. */
    WideAspect old = wide_stored(16, 9);
    CHECK(old.width == 16 && old.height == 9 && wide_scale(old) == 384.0f / 292);
    viewport(old, 2560, 1440, 17, 0, 2525, 1440);
    old = wide_stored(1280, 800);
    CHECK(old.width == 1280 && old.height == 800);
}

/* Each window gives a shape that a movie can store (65535 at most) and that the game takes back unchanged. The 288
 * columns have the form of the window, within an eighth of a pixel at 4400 lines, from 4:3 to 16:9. */
static void testShapes(void) {
    for (int h = 200; h < 4400; h += 37) {
        for (int w = h; w < 3 * h; w += 23) {
            WideAspect a = wide_target(w, h), b = wide_stored(a.width, a.height);
            CHECK(a.width == b.width && a.height == b.height);
            CHECK(a.width > 0 && a.width <= 65535 && a.height > 0 && a.height <= 65535);
            /* 73 divides the width of a new shape, and only then the target can get an extra pair (wideColumns). A
             * movie takes each one: these are the limits of native_movie.py and of the launcher's movie.cpp. */
            CHECK(a.width % 73 == 0);
            CHECK((a.width == 292 && a.height == 216) || (a.width == 146 && a.height == 81) ||
                  (a.width * 216LL > a.height * 292LL && a.width * 81LL < a.height * 146LL));
            double form = (double)w / h;
            form = form < 4 / 3.0 ? 4 / 3.0 : form > 16 / 9.0 ? 16 / 9.0 : form;
            CHECK(fabs(a.width * 288.0 / (a.height * 292.0) - form) * h < 0.125);
            CHECK(fabsf(wide_scale(a) - (float)(form * 3 / 4)) < 2e-5f);
        }
    }
    WideAspect a = wide_target(1920, 1200);
    CHECK(a.width == 73 && a.height == 45);
    a = wide_target(1280, 730); /* 16:9 when it is reduced, which is the shape of an old recording */
    CHECK(a.width == 1168 && a.height == 657);
    a = wide_target(1919, 1080);
    CHECK(a.width == 73 * 897 && a.height == 36347);
    a = wide_stored(21, 9);
    CHECK(a.width == 146 && a.height == 81);
    a = wide_stored(4, 3);
    CHECK(a.width == 292 && a.height == 216);
    a = wide_stored(0, 9);
    CHECK(!a.width && !a.height);
}

/* Synthetic full sky at yaw 45, pitch -10, roll 90. The 80 degree
 * face tests in env_drawSkybox admit faces 0, 3 and 4. Count the tile
 * centers from env_drawSkyFace without writing any game vertices. */
static int skyVertices(float scale) {
    MtxF rotation;
    env_buildCameraRotation(rotation, -10, 45, 90);
    gFrustumSlopeX[0] = wide_slopeX(1.66f, scale);
    gFrustumSlopeX[1] = 2;
    int count = 0;
    for (int row = 0; row < 12; ++row) {
        for (int col = 0; col < 6; ++col) {
            int u = -1440 + 480 * col + 240;
            int v = 1440 - 240 * row - 120;
            count += view_getQuadViewDepth(rotation, u, v, -1440, 480, 240, 20000) != 0;
            count += view_getQuadViewDepth(rotation, 1440, v, u, 480, 240, 20000) != 0;
            count += view_getQuadViewDepth(rotation, u, 1440, v, 480, 240, 20000) != 0;
        }
    }
    return count * 4;
}

static Vec3f project(MtxF m, float x, float y, int inside) {
    Vec3f p;
    float w;
    math_transformPointW(m, x, y, -100, &p.x, &p.y, &p.z, &w);
    p.x /= w;
    p.y /= w;
    p.z /= w;
    CHECK((fabsf(p.x) <= 1 && fabsf(p.y) <= 1) == inside);
    return p;
}

static Vec3f testProjection(RenderView *v, float x, float y, int inside) {
    CHECK((view_testCylinderInView(v, identity, x, y, -100, 0, 0, gDefaultFar) != 0) == inside);
    MtxF fixed;
    guMtxL2F(fixed, &v->projectionMtx[gDrawBufferIndex]);
    Vec3f p = project(v->projection, x, y, inside);
    Vec3f q = project(fixed, x, y, inside);
    /* Half a 16.16 unit per coefficient, plus float arithmetic. Both
     * scales give exact W. Depth uses two coefficients, at Z=-100 and 1. */
    float unit = 0.5f / 65536 / (-100 * fixed[2][3]);
    CHECK(fabsf(p.x - q.x) <= fabsf(x) * unit + 3 * FLT_EPSILON);
    CHECK(fabsf(p.y - q.y) <= fabsf(y) * unit + 3 * FLT_EPSILON);
    CHECK(fabsf(p.z - q.z) <= 101 * unit + 3 * FLT_EPSILON);
    return q;
}

/* At z = -100 the clip edge is 100 tan(angle / 2). Test both sides of
 * each edge, including the strip between the old and new frusta. */
static void testPoint(RenderView *old, RenderView *wide, float x, float y, int insideOld, int insideWide) {
    Vec3f before = testProjection(old, x, y, insideOld);
    Vec3f after = testProjection(wide, x, y, insideWide);
    CHECK(before.y == after.y && before.z == after.z);
}

static void testEdges(RenderView *old, RenderView *wide) {
    double halfX = old->frustumFovX * M_PI / 360;
    double halfY = old->frustumFovY * M_PI / 360;
    double newHalfX = atan(k * tan(halfX));
    CHECK(fabs(wide->projection[0][0] / -wide->projection[2][3] - 1 / tan(newHalfX)) < 1e-6);
    for (int side = -1; side <= 1; side += 2) {
        for (int delta = -1; delta <= 1; delta += 2) {
            float d = side * (100.0f + delta * 0.1f);
            int in = delta < 0;
            testPoint(old, wide, d * tan(halfX), 5, in, in || k > 1);
            testPoint(old, wide, d * tan(newHalfX), 5, in && k == 1, in);
            testPoint(old, wide, 5, d * tan(halfY), in, in);

            /* view_setFrustumSlopes adjusts both slopes for zoom.
             * Widescreen changes only the horizontal boundary. */
            float slopeX = (old->frustumFovX / old->fovX - 1.0f) * -1.0f + old->frustumSlopeX;
            float slopeY = (old->frustumFovY / old->fovY - 1.0f) * -1.0f + old->frustumSlopeY;
            float changed = wide_slopeX(slopeX, k);
            CHECK(changed == slopeX / k);
            CHECK(slopeY == (gDrawBufferIndex ? 2.1f : 2.0f));
            CHECK(prop_isOutsideFrustum(identity, d * k / slopeX, 0, -100, 1, 1000,
                                        changed, slopeY, NULL, NULL) == !in);
            CHECK(prop_isOutsideFrustum(identity, 0, d / slopeY, -100, 1, 1000,
                                        changed, slopeY, NULL, NULL) == !in);

            /* Test the clamped scissor edges too. view_projectPoint adds
             * five pixels to each half extent before the divide by W. */
            float edge = side < 0 ? old->left : old->right;
            float u = (edge - old->centerX) / (old->halfWidth + 5);
            for (int i = 0; i < 2; ++i) {
                RenderView *v = i ? wide : old;
                float x = (100 + delta * 0.1f) * u * tan(i ? newHalfX : halfX);
                float sx, sy, depth;
                guMtxL2F(gViewProjMatrices[player], &v->projectionMtx[gDrawBufferIndex]);
                view_projectPoint(player, x, 0, -100, &sx, &sy, &depth);
                CHECK((sx >= v->left && sx <= v->right) == in);
                CHECK(sy == v->centerY);
                float y = d * v->halfHeight / (v->halfHeight + 5) * tan(halfY);
                view_projectPoint(player, 0, y, -100, &sx, &sy, &depth);
                CHECK((sy >= v->top && sy <= v->bottom) == in);
                CHECK(sx == v->centerX);
            }
        }
    }
}

static void testView(void) {
    RenderView *v = &gViews[player];
    view_setupView(player, gScreenLayout, 1023, 0);
    if (gDrawBufferIndex) {
        view_widenFov(player, -10, -5, 0.75f, 2);
    }
    view_buildFrustumPlanes(player);
    RenderView old = *v;
    wide_projection(v->projection, k);
    guMtxF2L(v->projection, &v->projectionMtx[gDrawBufferIndex]);
    wide_planes(v->frustumPlanes, k);
    if (k == 1) {
        CHECK(memcmp(old.projection, v->projection, sizeof(old.projection)) == 0);
        CHECK(memcmp(old.projectionMtx, v->projectionMtx, sizeof(old.projectionMtx)) == 0);
        CHECK(memcmp(old.frustumPlanes, v->frustumPlanes, sizeof(old.frustumPlanes)) == 0);
    }
    CHECK(v->projection[0][0] == old.projection[0][0] / k);
    CHECK(memcmp(&old.projection[0][1], &v->projection[0][1], 15 * sizeof(float)) == 0);
    CHECK(memcmp(old.frustumPlanes + 2, v->frustumPlanes + 2, 6 * sizeof(float)) == 0);
    for (int i = 0; i < 2; ++i) {
        float *p = v->frustumPlanes[i];
        CHECK(fabsf(math_dot3(p, p) - 1) < 1e-6f);
    }
    testEdges(&old, v);
}

int main(void) {
    static RenderView views[4];
    static Vp viewports[4];
    gViews = views;
    gViewports = viewports;
    gDefaultNear = 1;
    gDefaultFar = 1000;
    gScreenWidth = 292;
    gScreenHeight = 216;
    view_initLayouts(gScreenWidth, gScreenHeight);
    /* view_allocViews scales 290 by 0.8 and rounds down to a multiple of four. */
    gTwoPlayerWidthScale = 232.0f / 290.0f;
    guMtxIdentF(identity);
    testViewport();
    testShapes();
    /* A wider tile test alone can exceed the 0x130 single-view allocation. */
    int original = skyVertices(1);
    int expanded = skyVertices(wide_scale(wide_target(16, 9)));
    printf("Synthetic sky needs %d vertices at original aspect and %d at 16:9. Capacity is %d.\n",
           original, expanded, 0x130);
    CHECK(original == 292);
    CHECK(expanded == 328);
    const int sizes[][2] = {{864, 648}, {1600, 1000}, {1920, 1080}};
    const float scales[] = {1, 1.2f, 4.0f / 3};
    for (int i = 0; i < 3; ++i) {
        int w = sizes[i][0], h = sizes[i][1];
        WideAspect target = wide_target(w, h);
        k = wide_scale(target);
        CHECK(fabsf(k - scales[i]) < 1e-7f);
        viewport(target, w, h, 0, 0, w, h);
        for (gScreenLayout = 0; gScreenLayout < 4; ++gScreenLayout) {
            for (player = 0; player <= gScreenLayout; ++player) {
                for (gDrawBufferIndex = 0; gDrawBufferIndex < 2; ++gDrawBufferIndex) {
                    testView();
                }
            }
        }
    }
    return 0;
}
