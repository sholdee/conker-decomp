/* The aiming dot (port/src/play/play_reticle.c) without the game: when it shows, where it is, and that its ray gives back all
   that the game's ray writes. LOOK_DOT is PORT_LIVE_DOT here, as in the test program. */
#define _POSIX_C_SOURCE 200809L
#include "../src/play/play_reticle.h"
#include "../src/play/play_look.h"
#include "../src/play/play_ranges.h"
#include "../src/play/widescreen_hud.h"
#include "conker/actor.h"
#include "conker/effect.h"
#include "conker/gfx.h"
#include "conker/math.h"
#include "conker/particle.h"
#include "conker/save.h"
#include "conker/view.h"
#include "port/host.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(ok, ...) do { if (!(ok)) { failures++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* The game. */
static Camera cameras[4];
static ActorCtl controls[2];
static Actor actors[2];
static RenderView views[4];
static WorldObject objects[3], many[8];
Camera *camera_global_Cameras = cameras;
RenderView *gViews = views;
WorldObject *db_Object_array = objects;
s32 gScreenLayout, gWorldObjectCount = 3;
static void *blockTable[8];
static u8 delayTable[8];
void **gObjectBlocks = blockTable;
u8 *gObjectBlockDelays = delayTable;
static s16 sides[5][4], heights[5][2];
void *gMapTriXZBounds[4] = {0, 0, sides, 0}, *gMapTriYBounds[4] = {0, 0, heights, 0};
s32 gMapTriCounts[4] = {0, 0, 5, 0}, gCurMap = 1;
u16 gPortSurfSets[48];
static const Vec3f muzzlePoint;
static u8 muzzleBone = 9;
const Vec3f *gGunMuzzlePoints[2] = {&muzzlePoint, &muzzlePoint};
u8 *gGunMuzzleBones[2] = {&muzzleBone, &muzzleBone};
void *(*port_borrowed)(s32 size);
static int play = 1;
int port_lookPlaying(void) { return play; }
/* As the host's: nothing gives a block back. The table keeps each block, so the leak check of the address sanitizer sees them, and
   a ray that takes a new block each time fills it. */
static void *hostBlocks[32];
void *host_alloc(unsigned bytes) {
    unsigned i = 0;
    while (i < 32 && hostBlocks[i] != NULL) i++;
    if (i == 32) { printf("FAIL: more than 32 blocks of the host\n"); exit(1); }
    return hostBlocks[i] = calloc(1, bytes);
}
void port_fatal(const char *format, ...) { printf("fatal: %s\n", format); exit(1); }
const char *host_getenv(const char *name) { return getenv(name); }
void port_lookScriptRay(int after) { (void)after; }
static int drawn;
void port_lookScriptDot(int view, const Vec3f *point, const f32 screen[2]) { (void)view; (void)point; (void)screen; drawn++; }

static int wrongMap;
void collision_selectMap(s32 map) { gCurMap = map; }
static RayHit answer;
static Vec3f rayFrom, rayDir;
static Actor *shooter;
static f32 rayLongest;
static int rays, borrowed, more;
/* As the real ray: it selects another map, writes the list of surfaces, and moves the triangles of two objects. */
void collision_castRay(Actor *self, f32 ox, f32 oy, f32 oz, f32 dx, f32 dy, f32 dz, RayHit *out, f32 longest, s32 a, s32 b, s32 c,
                       s8 d, void *e, s32 f) {
    int i;
    (void)a; (void)b; (void)c; (void)d; (void)e; (void)f;
    rays++;
    shooter = self;
    rayFrom.x = ox; rayFrom.y = oy; rayFrom.z = oz;
    rayDir.x = dx; rayDir.y = dy; rayDir.z = dz;
    rayLongest = longest;
    wrongMap += gCurMap != 1;
    collision_selectMap(2);
    for (i = 0; i < 48; i++) gPortSurfSets[i] = (u16)(1000 + i);
    for (i = 0; i < 2; i++) {
        CHECK(port_borrowed != NULL, "the ray takes memory from the game");
        if (port_borrowed != NULL) {
            u8 *block = port_borrowed((objects[i].numVertices << 4) + more);
            memset(block, 0xAB, (size_t)objects[i].numVertices << 4);
            gObjectBlocks[i] = block;
            borrowed++;
        }
        gObjectBlockDelays[i] = 3;
        ((s16 *)gMapTriXZBounds[2])[i * 4] = 77;
        ((s16 *)gMapTriYBounds[2])[i * 2] = 78;
    }
    if (objects[0].numVertices != 0 && !more) {
        CHECK((u8 *)gObjectBlocks[1] == (u8 *)gObjectBlocks[0] + (objects[0].numVertices << 4), "two objects share a block");
    }
    *out = answer;
}
static Vec3f muzzle = {10.0f, 20.0f, 30.0f};
void particle_getGunAxes(Actor *obj, Vec3f *out, Vec3f *forward, Vec3f *axis1, Vec3f *axis2, const Vec3f *localPos, u8 bone) {
    (void)obj;
    CHECK(localPos == &muzzlePoint && bone == 9, "another gun");
    *out = muzzle;
    *forward = (Vec3f){0.0f, 0.0f, 1.0f};
    *axis1 = (Vec3f){1.0f, 0.0f, 0.0f};
    *axis2 = (Vec3f){0.0f, 1.0f, 0.0f};
}
static int plane;
void particle_intersectAimPlane(Actor *obj, Vec3f *position, Vec3f *direction, Vec3f *axis0, Vec3f *axis1, Vec3f *pointBuf,
                                Vec3f *dirBuf, Vec3f **outPoint, Vec3f **outDir, Vec3f *outDist) {
    (void)obj; (void)position; (void)direction; (void)axis0; (void)axis1; (void)outDist;
    *outPoint = *outDir = NULL;
    if (plane) {
        *pointBuf = (Vec3f){0.0f, 0.0f, 0.0f};
        *dirBuf = (Vec3f){1.0f, 0.0f, 0.0f};
        *outPoint = pointBuf;
        *outDir = dirBuf;
    }
}
s32 math_vec3Normalize(Vec3f *v, Vec3f *out, f32 *length, f32 *inverse) {
    const f32 l = sqrtf(v->x * v->x + v->y * v->y + v->z * v->z);
    (void)inverse;
    *length = l;
    if (l == 0.0f) return 0;
    *out = (Vec3f){v->x / l, v->y / l, v->z / l};
    return 1;
}
static Vec3f projected;
static f32 place[2] = {200.0f, 90.0f};
static int visible = 1;
s32 math_projectToScreen(f32 *pos, f32 *screen, f32 *a, f32 *depth, f32 *inverse, int view) {
    (void)a; (void)depth; (void)inverse; (void)view;
    projected = *(Vec3f *)pos;
    screen[0] = place[0];
    screen[1] = place[1];
    return visible;
}
void __real_gfx_updateObjectShadows(void) {}
void __wrap_gfx_updateObjectShadows(void);
static Gfx *fadeAt;
Gfx *__real_screen_drawViewFade(Gfx *gfx, s32 view) {
    (void)view;
    fadeAt = gfx;
    gDPFillRectangle(gfx++, 2, 0, 144, 107);
    return gfx;
}
Gfx *__wrap_screen_drawViewFade(Gfx *gfx, s32 view);
static float markX;
static int markView = -1;
void wide_hudDot(Gfx *first, Gfx *end, int view, float x) {
    CHECK(end > first, "an empty mark");
    markView = view;
    markX = x;
}

/* The fade alone gets the placement of the whole view, never the dot in front of it. */
static int fillView = -1, fills;
void wide_viewFill(Gfx *first, Gfx *end, int view) {
    CHECK(first == fadeAt && end == first + 1, "the fade of the view");
    fillView = view;
    fills++;
}

static Gfx list[64];
/* One frame of a view: the ray and the picture. Returns the number of commands of the dot. */
static int frame(int view) {
    memset(list, 0, sizeof(list));
    __wrap_gfx_updateObjectShadows();
    fills = 0;
    CHECK(__wrap_screen_drawViewFade(list, view) == fadeAt + 1 && fills == 1 && fillView == view, "one fade of view %d", view);
    return (int)(fadeAt - list);
}

static void reset(void) {
    int i;
    memset(cameras, 0, sizeof(cameras));
    memset(controls, 0, sizeof(controls));
    memset(actors, 0, sizeof(actors));
    for (i = 0; i < 2; i++) {
        cameras[i].mv = actors[i].mv = &controls[i];
        cameras[i].CharPtr = &actors[i];
        actors[i].energy = 6;
        controls[i].weapon_status = WEAPON_STATUS_READY;
        cameras[i].CharContext = controls[i].rt_context_b = 0x3B;
        cameras[i].DoingAim = controls[i].AimState = 2;
        views[i].centerX = 146.0f;
        views[i].centerY = 108.0f;
    }
    answer = (RayHit){0};
    answer.hitType = 1;
    answer.pos = (Vec3f){100.0f, 0.0f, 200.0f};
    gScreenLayout = 0;
    play = visible = 1;
    plane = 0;
    place[0] = 200.0f;
    place[1] = 90.0f;
}

static void shows(void) {
    static const u8 hidden[] = {0, 9, 0x12, 0x14, 0x16, 0x1B, 0x1F, 0x23, 0x24, 0x38, 0x3F, 0x41};
    unsigned i;
    reset();
    CHECK(frame(0) > 0 && markView == 0 && markX == 200.0f, "the gun of zone 0x3B has no dot");
    for (i = 0; i < sizeof(hidden); i++) {
        reset();
        cameras[0].CharContext = controls[0].rt_context_b = hidden[i];
        controls[0].SniperState = 2;
        CHECK(frame(0) == 0, "zone 0x%x has a dot in first person", hidden[i]);
        controls[0].SniperState = 0;
        CHECK(frame(0) == 0, "zone 0x%x has a dot", hidden[i]);
    }
    for (i = 0; i < 4; i++) {
        if (i == 2) continue;
        reset(); cameras[0].DoingAim = (u8)i;
        CHECK(frame(0) == 0, "a dot in step %u of the aim", i);
        reset(); controls[0].AimState = (u8)i;
        CHECK(frame(0) == 0, "a dot before the shots go to the gun's ray");
        reset(); cameras[0].CharContext = controls[0].rt_context_b = 0x18; controls[0].SniperState = (u8)i;
        CHECK(frame(0) == 0, "a dot in step %u of the first-person aim", i);
    }
    reset(); play = 0; rays = 0; CHECK(frame(0) == 0 && rays == 0, "a dot in a cutscene or the pause");
    reset(); controls[0].weapon_status = WEAPON_STATUS_DRAWING; CHECK(frame(0) == 0, "a dot without a ready weapon");
    reset(); controls[0].bot = 1; CHECK(frame(0) == 0, "a dot for a bot");
    reset(); actors[0].energy = 0; CHECK(frame(0) == 0, "a dot after the death");
    reset(); cameras[0].CharContext = 0; CHECK(frame(0) == 0, "a dot while the camera has another zone");
    reset(); visible = 0; CHECK(frame(0) == 0, "a dot behind the eye");
    reset(); cameras[0].CharPtr = NULL; CHECK(frame(0) == 0, "a dot without a character");
    /* The pause can start between the ray and the picture. */
    reset(); __wrap_gfx_updateObjectShadows(); play = 0; __wrap_screen_drawViewFade(list, 0);
    CHECK(fadeAt == list, "a dot in the first picture of the pause");
    /* Two players: each view has its own dot, and one player has no view of the second. */
    reset(); CHECK(frame(1) == 0, "a dot in a view that does not exist");
    gScreenLayout = 1;
    CHECK(frame(1) > 0 && markView == 1 && frame(0) > 0 && markView == 0, "two views");
    cameras[0].DoingAim = 0;
    CHECK(frame(0) == 0 && frame(1) > 0, "only the second player aims");
    gScreenLayout = 0;
    CHECK(frame(1) == 0, "the dot of a view that ended");
}

static void points(void) {
    reset();
    frame(0);
    CHECK(rayFrom.x == 10.0f && rayDir.z == 1.0f && fabsf(rayLongest - 9999.0f * 1.01f) < 1.0f, "the ray of the gun: %f %f", rayDir.z, rayLongest);
    CHECK(projected.x == 100.0f && projected.z == 200.0f, "the hit of the gun: %f", projected.x);
    plane = 1;
    frame(0);
    CHECK(rayFrom.x == 10.0f && rayDir.x > 0.999f && rayDir.y < 0.0f, "the ray to the point on the line of sight: %f %f", rayDir.x, rayDir.y);
    answer.hitType = 0;
    frame(0);
    CHECK(fabsf(projected.x - 4000.0f) < 1.0f && projected.y == 0.0f, "no hit: %f", projected.x);
    /* The gun stands beside the eye. The far point keeps its place in the picture, which the eye sees. */
    controls[0].aimEye = (Vec3f){0.0f, 0.0f, 0.0f};
    cameras[0].eye = (Vec3f){0.0f, 0.0f, 50.0f};
    frame(0);
    CHECK(fabsf((projected.z - 50.0f) / projected.x + 50.0f / 9999.0f) < 1e-5f && fabsf(projected.x - 4000.0f) < 1.0f,
          "a far point beside the line from the eye: %f, %f", projected.x, projected.z);
    reset();
    cameras[0].CharContext = controls[0].rt_context_b = 0x18;
    controls[0].SniperState = 2;
    controls[0].aimEye = cameras[0].eye = (Vec3f){1.0f, 2.0f, 3.0f};
    controls[0].aimDir = (Vec3f){0.0f, 0.0f, -1.0f};
    CHECK(frame(0) > 0 && rayFrom.z == 3.0f && rayDir.z == -1.0f && rayLongest == 0.0f && projected.x == 100.0f, "zone 0x18");
    answer.hitType = 0;
    CHECK(frame(0) > 0 && projected.x == 1.0f && projected.z == -3997.0f, "zone 0x18 without a hit: %f", projected.z);
    CHECK(shooter == &actors[0], "the ray can hit the player himself");
    /* A hit behind the end of the view keeps its direction. */
    answer.hitType = 1;
    answer.pos = (Vec3f){1.0f, 2.0f, -9000.0f};
    CHECK(frame(0) > 0 && fabsf(projected.z + 3997.0f) < 0.1f, "a far hit: %f", projected.z);
    answer.pos = (Vec3f){NAN, 2.0f, 5.0f};
    CHECK(frame(0) == 0, "a dot at no place");
}

/* The game queues the ray of a shot before the camera ends the swing into the aim, so the dot takes the ray of the queue. */
static void queued(void) {
    static const struct { u8 work; int eye; } cases[] = {{0, 0}, {4, 0}, {4 | 2, 0}, {8, 0}, {1, 1}, {1 | 2, 1}, {1 | 4, 0}, {2, 0}};
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        reset();
        controls[0].aimEye = (Vec3f){1.0f, 2.0f, 3.0f};
        controls[0].aimDir = (Vec3f){0.0f, 0.0f, -1.0f};
        controls[0].deferredActions = cases[i].work;
        CHECK(frame(0) > 0 && rayFrom.x == (cases[i].eye ? 1.0f : 10.0f) && rayDir.z == (cases[i].eye ? -1.0f : 1.0f) &&
              shooter == &actors[0], "the ray of the work %u: %f, %f", cases[i].work, rayFrom.x, rayDir.z);
        CHECK(controls[0].deferredActions == cases[i].work, "the queue of the game");
    }
}

static unsigned side(const Gfx *g, int shift, int low) { return (low ? g->words.w1 : g->words.w0) >> shift & 0xFFF; }

static void shape(void) {
    int i, count = 0, n;
    const Gfx *square[2] = {0};
    Gfx want[2];
    reset();
    n = frame(0);
    for (i = 0; i < n; i++) if (list[i].words.w0 >> 24 == G_FILLRECT && count < 2) square[count++] = &list[i];
    CHECK(count == 2, "%d squares", count);
    /* The state of the draws: a sync before and after, dark and half clear, then white. */
    CHECK(list[0].words.w0 >> 24 == (G_RDPPIPESYNC & 0xFF) && list[n - 1].words.w0 >> 24 == (G_RDPPIPESYNC & 0xFF), "no sync");
    CHECK(list[3].words.w0 >> 24 == (G_SETPRIMCOLOR & 0xFF) && list[3].words.w1 == 160 && square[0] == &list[4] &&
          list[5].words.w0 >> 24 == (G_SETPRIMCOLOR & 0xFF) && list[5].words.w1 == 0xFFFFFFFF && square[1] == &list[6], "the colors: %x %x",
          (unsigned)list[3].words.w1, (unsigned)list[5].words.w1);
    gDPSetCombineMode(&want[0], G_CC_PRIMITIVE, G_CC_PRIMITIVE);
    gDPSetOtherMode(&want[1], 0x002CFF, 0x504344);
    CHECK(memcmp(&list[1], want, sizeof(want)) == 0, "the modes of the draws: %x %x", (unsigned)list[1].words.w1, (unsigned)list[2].words.w1);
    if (count != 2) return;
    for (i = 0; i < 2; i++) {
        const unsigned left = side(square[i], 12, 1), right = side(square[i], 12, 0), top = side(square[i], 0, 1), bottom = side(square[i], 0, 0);
        CHECK(!((left | right | top | bottom) & 3), "square %d has parts of a pixel", i);
        CHECK(left + right == 1600 && top + bottom == 720 && right - left == bottom - top, "square %d: %u %u %u %u", i, left, right, top, bottom);
        CHECK(right - left == (i ? 8u : 16u), "square %d has the size %u", i, right - left);
    }
    place[0] = 200.4f; place[1] = 89.6f;
    frame(0);
    CHECK(list[4].words.w1 == square[0]->words.w1 && list[4].words.w1 == ((198u * 4) << 12 | 88u * 4), "the nearest pixel: %x", (unsigned)list[4].words.w1);
    views[0].centerX = 146.5f; place[1] = 107.9f;
    for (i = 0; i < 2; i++) {
        place[0] = i ? 146.6f : 146.4f;
        frame(0);
        CHECK(side(&list[4], 12, 1) == 145 * 4, "the middle of a view with an odd width moves: %u", side(&list[4], 12, 1));
    }
    views[0].centerX = 146.0f;
    place[0] = 146.2f;
    frame(0);
    CHECK(markX == 146.0f, "a hit on the line of sight is not in the middle: %f", markX);
    place[0] = 147.0f;
    frame(0);
    CHECK(markX == 147.0f, "a hit beside the line of sight is in the middle");
    place[0] = -30.0f;
    i = frame(0);
    CHECK(i == n - 2, "a square outside the picture: %d of %d commands", i, n);
}

static void trace(void) {
    int i;
    reset();
    objects[0].numVertices = 7;
    objects[1].numVertices = 9;
    objects[2].numVertices = 0;
    blockTable[1] = &failures;
    delayTable[1] = 2;
    for (i = 0; i < 5; i++) sides[i][0] = (s16)i, heights[i][0] = (s16)-i;
    for (i = 0; i < 48; i++) gPortSurfSets[i] = (u16)i;
    rays = borrowed = wrongMap = 0;
    for (i = 0; i < 3; i++) CHECK(frame(0) > 0, "no dot from ray %d", i);
    CHECK(rays == 3 && borrowed == 6 && wrongMap == 0, "%d rays, %d blocks, %d wrong maps", rays, borrowed, wrongMap);
    CHECK(gObjectBlocks == blockTable && gObjectBlockDelays == delayTable && blockTable[0] == NULL && blockTable[1] == (void *)&failures &&
          delayTable[0] == 0 && delayTable[1] == 2, "the blocks of the objects");
    CHECK(gMapTriXZBounds[2] == (void *)sides && gMapTriYBounds[2] == (void *)heights, "the places of the bounds");
    for (i = 0; i < 5; i++) CHECK(sides[i][0] == i && heights[i][0] == -i, "the bounds of triangle %d", i);
    for (i = 0; i < 48; i++) CHECK(gPortSurfSets[i] == i, "surface %d", i);
    CHECK(gCurMap == 1 && port_borrowed == NULL, "map %d", gCurMap);
}

/* A ray that needs more memory than there is for it: no dot in this picture, and the game goes on. */
static void memory(void) {
    int i;
    reset();
    objects[0].numVertices = objects[1].numVertices = 8;
    CHECK(frame(0) > 0, "no dot");
    more = 1 << 20;
    CHECK(frame(0) == 0 && port_borrowed == NULL && gCurMap == 1, "a dot from a ray without its memory");
    more = 0;
    CHECK(frame(0) > 0, "no dot after it");
    for (i = 0; i < 8; i++) many[i].numVertices = 0xFFFF;
    db_Object_array = many;
    gWorldObjectCount = 8;
    rays = 0;
    CHECK(frame(0) == 0 && rays == 0, "a ray in a level that is too large");
    db_Object_array = objects;
    gWorldObjectCount = 3;
}

int main(int argc, char **argv) {
    (void)argv;
    if (argc > 1) { /* off */
        reset();
        CHECK(frame(0) == 0 && rays == 0 && drawn == 0, "a dot without the setting");
        return failures != 0;
    }
    setenv("LOOK_DOT", "1", 1);
    shows();
    points();
    queued();
    shape();
    trace();
    memory();
    printf("play_reticle: %d failures\n", failures);
    return failures != 0;
}
