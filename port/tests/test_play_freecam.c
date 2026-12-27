/* The free camera (port/src/play/play_freecam.c) in a small world: a flat floor, and a wall, water and a ceiling where a
   case wants them. The game's functions around it are stubs. The real ones run in test_side_replay with a look script. */
#include "../src/play/play_freecam.h"
#include "../src/play/play_look.h"
#include "../src/play/widescreen_views.h"
#include "conker/actor.h"
#include "conker/collision.h"
#include "conker/cont.h"
#include "conker/cutscene.h"
#include "conker/game.h"
#include "conker/math.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define DEG (3.14159265f / 180.0f)

u8 gPlayerChannels[4] = {0, 1, 2, 3}, gFrameRateDivider, gSpawnCutsceneActive, gCutsceneStates[2];
s32 gFrameTicks = 2;
f32 gFrameDelta = 1.0f;
static unsigned features = PORT_LOOK_CAMERA;
static f32 look[4][2], wallZ, waterY, edgeZ, curb, block; /* edgeZ: the ground ends there. curb: the height of a low wall there.
                                                       block: the ground behind that wall is as high as the wall */
static f32 pushZ; /* camera_collide moves the eye to here, off a wall that the arm does not meet */
static int failures, reserved, paused;

unsigned port_lookFeatures(void) { return features; }
void port_lookAngle(int port, s32 ticks, unsigned owner, f32 angle[2]) {
    (void)ticks;
    angle[0] = owner == PORT_LOOK_CAMERA ? look[port][0] : 1e6f;
    angle[1] = look[port][1];
}
unsigned port_lookOwner(const Camera *camera) {
    return (features & PORT_LOOK_CAMERA) && !paused && port_freeCameraTakes(camera) ? PORT_LOOK_CAMERA : 0;
}
static int asked; /* questions to the collision */
static f32 turned[4][2];
void port_sideTurned(int player, float right, float up) { turned[player][0] += right; turned[player][1] += up; }
static int cuts;
void port_sideCut(int player) { cuts += player == 0; }
void wide_reserveSky(void) { reserved = 1; }
f32 math_angleDiff(f32 from, f32 to) { return remainderf(to - from, 360.0f); }
void math_normalizeDegrees(f32 *angle) { *angle = fmodf(fmodf(*angle, 360.0f) + 360.0f, 360.0f); }

/* The floor at y = 0, the wall at z = wallZ and the water at waterY, all without an end. */
s32 collision_castRayWorld(f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz, void *entry, CollisionTri *tri, f32 *hitX, f32 *hitY,
                           f32 *hitZ, f32 *distance, s32 *object, s32 *surface, f32 longest) {
    static const CollisionTri flat = {{{0, 0, 0}, {0, 0, 9}, {9, 0, 0}}}, upright = {{{0, 0, 0}, {0, 9, 0}, {9, 0, 0}}};
    const f32 ways[3] = {dy < 0.0f ? -y / dy : 1e9f, wallZ != 0.0f && dz * (wallZ - z) > 0.0f ? (wallZ - z) / dz : 1e9f,
                         waterY != 0.0f && dy * (waterY - y) > 0.0f ? (waterY - y) / dy : 1e9f};
    int i, best = 0;
    asked++;
    (void)entry, (void)object, (void)surface;
    for (i = 1; i < 3; i++) if (ways[i] < ways[best]) best = i;
    if (curb != 0.0f && y + dy * (edgeZ - z) / dz < curb && dz > 0.0f && z < edgeZ && (edgeZ - z) / dz < ways[best]) {
        *tri = upright, *distance = (edgeZ - z) / dz, *hitX = x, *hitY = y + dy * *distance, *hitZ = edgeZ;
        return *distance <= longest;
    }
    if (best == 0 && edgeZ != 0.0f && z + dz * ways[0] > edgeZ) return 0;
    if (ways[best] > longest) return 0;
    *tri = best == 1 ? upright : flat;
    *hitX = x + dx * ways[best], *hitY = y + dy * ways[best], *hitZ = z + dz * ways[best];
    *distance = ways[best];
    return 1;
}

void collision_findFloorInRange(void **tri, Vec3s *vertices, f32 *floorY, f32 *water, u32 *flags, s16 *type, f32 x, f32 y,
                                f32 z, f32 from, u16 group, Actor *actor, f32 least, f32 most) {
    (void)tri, (void)vertices, (void)flags, (void)type, (void)x, (void)y, (void)from, (void)group, (void)actor,
        (void)least, (void)most;
    asked++;
    *floorY = edgeZ != 0.0f && z > edgeZ ? block != 0.0f && y + 50.0f >= block ? block : -1700.0f : 0.0f;
    *water = waterY != 0.0f ? waterY : -10000.0f;
}

/* The automatic camera: it puts the eye behind the target at its distance and its height, at once. */
static int follows, heights;
void __real_camera_updateFollow(Camera *c) {
    follows++;
    c->blocked = 1;
    c->eye.x = c->target.x + c->IdealTripodMagnitude * sinf(c->CameraAngleRad);
    c->eye.z = c->target.z + c->IdealTripodMagnitude * cosf(c->CameraAngleRad);
}
void __real_camera_easeHeight(Camera *c) { heights++; c->eye.y = c->baseY + c->height; }
void __wrap_camera_updateFollow(Camera *camera);
void __wrap_camera_easeHeight(Camera *camera);
void __real_camera_collide(Camera *c) { if (pushZ != 0.0f) c->eye.z = fminf(c->eye.z, pushZ); }
void __wrap_camera_collide(Camera *camera);

/* How actor_updateAll takes the direction that the left stick counts from. An older free camera has no such wrapper. */
s32 gCameraYawAngle, gActorFrameCount, level;
void __real_zone_updateActor(Actor *actor) { (void)actor; }
void __wrap_zone_updateActor(Actor *actor) __attribute__((weak));
static f32 walkingBy(Camera *c, Actor *a) {
    gActorFrameCount++;
    gCameraYawAngle = (c->LockedCameraAngle == 999.0f ? c->CameraAngle : c->LockedCameraAngle) * (65536.0f / 360.0f);
    a->CameraPtr = c;
    if (__wrap_zone_updateActor) __wrap_zone_updateActor(a);
    return gCameraYawAngle * (360.0f / 65536.0f);
}
/* camera_blendYaw */
static void blend(Camera *c) {
    c->LockedCamAngleK = fminf(c->LockedCamAngleK + 0.006f, 1.0f);
    if (c->LockedCamAngleK == 1.0f) c->LockedCameraAngle = 999.0f;
    else c->LockedCameraAngle += math_angleDiff(c->LockedCameraAngle, c->CameraAngle) * c->LockedCamAngleK;
}

static Camera cameras[2];
static f32 ways[2]; /* the direction that the left stick counts from after the last frame */
static Actor actors[2];
static ActorCtl controls[2];
static OSContPad pads[2];

static void start(void) {
    int i;
    memset(cameras, 0, sizeof(cameras));
    memset(actors, 0, sizeof(actors));
    memset(controls, 0, sizeof(controls));
    memset(pads, 0, sizeof(pads));
    memset(look, 0, sizeof(look));
    memset(turned, 0, sizeof(turned));
    wallZ = waterY = 0.0f;
    gCutsceneStates[0] = gFrameRateDivider = gSpawnCutsceneActive = 0;
    for (i = 0; i < 2; i++) {
        Camera *c = &cameras[i];
        c->CNumber = (u8)i;
        c->mv = &controls[i];
        c->CharPtr = &actors[i];
        c->PadPtr = &pads[i];
        c->mv->height = 100;
        c->CharPtr->ceilingY = 20000.0f;
        c->Mode = 1;
        c->AvailableModes = 0xe;
        c->SHitsPIPOutXZ = -1.0f;
        c->IdealTripodMagnitude = 370.0f;
        c->height = 185.0f;
        c->target.y = 75.0f;
        c->eye.y = 185.0f;
        c->eye.z = 370.0f;
        c->LockedCameraAngle = 999.0f;
        c->LockedCamAngleK = 1.0f;
        port_freeCameraFrame(c); /* the state of the case before */
        c->Snap = 1;
        port_freeCameraFrame(c);
        c->Snap = 0;
    }
}

static f32 rises; /* how far the player goes up in a frame: camera_moveFocus moves the target after level_runHook */

/* One frame of a camera. AUTOMATIC is the turn that the game makes before the look input. */
static void frame(int i, f32 right, f32 up, f32 automatic) {
    Camera *c = &cameras[i];
    look[i][0] = right;
    look[i][1] = up;
    port_freeCameraFrame(c);
    port_freeCameraFollow(c);
    c->target.y += rises;
    c->CameraAngle += automatic;
    math_normalizeDegrees(&c->CameraAngle);
    c->CameraAngleRad = c->CameraAngle * DEG;
    __wrap_camera_updateFollow(c);
    __wrap_camera_easeHeight(c);
    __wrap_camera_collide(c);
    blend(c);
    ways[i] = walkingBy(c, &actors[i]); /* the player moves before the next picture */
}

/* frame() with the game's floor rule (camera_updateFloorHeights): the eye stays 40 above the floor that the last eye
   had below it. */
static void frameWithFloor(f32 up) {
    Camera *c = &cameras[0];
    f32 water;
    frame(0, 0, up, 0);
    c->eye.y = fmaxf(c->eye.y, c->floorY + 40.0f);
    collision_findFloorInRange(NULL, NULL, &c->floorY, &water, NULL, NULL, c->eye.x, c->eye.y, c->eye.z, 0, 0, NULL, 0, 0);
}

static f32 between(f32 value, f32 low, f32 high) { return fminf(fmaxf(value, low), high); }

static f32 pitch(const Camera *c) {
    return atan2f(c->eye.y - c->target.y, hypotf(c->eye.x - c->target.x, c->eye.z - c->target.z)) / DEG;
}

static f32 arm(const Camera *c) {
    return hypotf(hypotf(c->eye.x - c->target.x, c->eye.z - c->target.z), c->eye.y - c->target.y);
}

static void check(int good, const char *what) {
    if (!good) {
        fprintf(stderr, "play_freecam: %s (yaw %g, pitch %g, arm %g)\n", what, cameras[0].CameraAngle, pitch(&cameras[0]),
                arm(&cameras[0]));
        failures++;
    }
}

static int close_(f32 value, f32 want, f32 room) {
    return fabsf(value - want) <= room;
}

static void turns(void) {
    Camera *c = &cameras[0];
    Camera before;
    int i;
    f32 held;
    start();
    frame(0, 0, 0, 5);
    before = *c;
    check(close_(c->CameraAngle, 5, 0.01f) && c->eye.y == 185.0f && c->blocked == 1 && c->SHitsOffLastFrame == 0,
          "without look input the automatic camera runs alone");
    check(!reserved, "no sky buffer without look input");
    held = pitch(c);
    frame(0, 30, 0, 5);
    check(close_(c->CameraAngle, 335, 0.01f), "the view turns by the look angle in the same frame, and not by the game");
    check(close_(turned[0][0], 30, 0.01f) && !turned[1][0], "the pictures get the turn");
    __wrap_camera_updateFollow(c);
    __wrap_camera_easeHeight(c);
    check(close_(c->CameraAngle, 335, 0.01f), "one look angle turns the view once");
    check(close_(pitch(c), held, 0.1f) && close_(arm(c), arm(&before), 1.0f), "the view starts where it was");
    check(close_(c->eye.x, c->target.x + hypotf(c->eye.x, c->eye.z) * sinf(-25 * DEG), 0.1f), "the eye is on the new line");
    check(reserved && c->SHitsOffLastFrame == 1, "the sky buffer, and no turn of the game around an obstacle");
    for (i = 0; i < 59; i++) frame(0, 0, 0, 5);
    check(close_(c->CameraAngle, 335, 0.05f), "the hold");
    c->CharMoved = 0;
    for (i = 0; i < 300; i++) frame(0, 0, 0, 5);
    check(close_(c->CameraAngle, 335, 0.2f), "the hold goes on while the player stands");
    paused = 1;
    frame(0, 40, 40, 5);
    check(close_(c->CameraAngle, 335, 0.2f) && close_(pitch(c), held, 0.1f), "no look input in the pause, and the hold stays");
    paused = 0;
    frame(0, 0, 10, 0);
    check(close_(pitch(c), held - 10, 0.1f), "up and down in the same frame");
}

static void limits(void) {
    Camera *c = &cameras[0];
    int i;
    start();
    for (i = 0; i < 30; i++) frame(0, 0, -20, 0);
    check(close_(pitch(c), 65, 0.1f), "the highest view");
    check(close_(turned[0][1], 16.6f - 65, 0.5f) && !turned[0][0], "the pictures get the turn that the limit left");
    frame(0, 0, 5, 0);
    check(close_(pitch(c), 60, 0.1f), "back from the limit at once");
    for (i = 0; i < 30; i++) frame(0, 0, 20, 0);
    check(c->eye.y >= 40.0f - 0.1f && pitch(c) < -30.0f, "the lowest view, off the ground");
    for (i = 0; i < 30; i++) frame(0, 0, 20, 0);
    frame(0, 0, -5, 0);
    check(pitch(c) > -31.0f, "back from the ground at once");
    /* The ground cuts the arm of a view from below. That is no wall behind the player, so the eye stays below him. */
    for (i = 45; i <= 110; i++) {
        f32 before;
        int k;
        start();
        c->target.y = (f32)i;
        frame(0, 0.1f, 0, 0);
        for (k = 0; k < 40; k++) {
            before = pitch(c);
            frame(0, 3, 4, 0);
            check(pitch(c) < before + 0.1f, "a view up never turns down");
        }
        check(c->eye.y <= c->target.y && c->eye.y >= 39.9f, "the lowest view of a small player");
        check(hypotf(c->eye.x, c->eye.z) >= 47.9f, "and not too near");
    }
    start();
    wallZ = 35;
    c->target.y = 67.5f;
    for (i = 0; i < 20; i++) frame(0, i ? 0 : 0.1f, 4, 0);
    check(hypotf(c->eye.x, c->eye.z) >= 59.9f && c->eye.y >= 39.9f, "with a wall too, the view goes to the side");
    wallZ = 0;
    start();
    c->eye.y = 75 + 900;
    c->height = 975;
    frame(0, 1, 0, 0);
    check(pitch(c) > 66.0f, "a camera of the game above the limit stays");
    for (i = 0; i < 100; i++) frame(0, 0, 0.01f, 0);
    check(hypotf(c->eye.x, c->eye.z) >= 47.9f, "never so near that the game turns the camera round");
}

/* A slow look up and down, one degree in a frame, for each height of the player, distance of a wall and ceiling. The view
   never jumps: the largest step is less than a frame of the full stick gives. */
static void slow(void) {
    static const f32 ceilings[] = {20000.0f, 60.0f, 110.0f};
    Camera *c = &cameras[0];
    int way, i, wall, k;
    f32 tall;
    for (way = -1; way <= 1; way += 2) {
        for (i = 0; i < 3; i++) {
            for (tall = 45.0f; tall < 111.0f; tall += 7.5f) {
                for (wall = 30; wall < 300; wall += 5) {
                    f32 most = 0.0f, before;
                    start();
                    c->target.y = tall;
                    actors[0].ceilingY = tall + ceilings[i];
                    wallZ = wall == 30 ? 0.0f : (f32)wall;
                    for (k = 0; k < 90; k++) frame(0, k ? 0 : 0.1f, k < 30 ? -5.0f * way : 0.001f, 0);
                    for (k = 0; k < 110; k++) {
                        before = pitch(c);
                        frame(0, 0, (f32)way, 0);
                        most = fmaxf(most, fabsf(pitch(c) - before));
                    }
                    if (most > 6.5f) {
                        fprintf(stderr, "play_freecam: a jump of %g degrees, player %g, wall %d\n", most, tall, wall);
                        failures++;
                    }
                }
            }
        }
    }
}

/* A player near the edge of a high place. The eye goes over the edge and back, and the view does not jump. */
static void edge(void) {
    Camera *c = &cameras[0];
    f32 before;
    int k;
    for (edgeZ = 50.0f; edgeZ < 300.0f; edgeZ += 7.0f) {
        start();
        c->waterY = -10000.0f;
        c->target.y = 67.5f;
        frameWithFloor(0.1f);
        for (k = 0; k < 160; k++) {
            before = pitch(c);
            frameWithFloor(k < 60 ? 1.0f : -1.0f);
            check(fabsf(pitch(c) - before) < 6.5f, "the edge of a high place");
        }
    }
    /* The C buttons turn a view that the ground keeps near the player. */
    start();
    c->target.y = 67.5f;
    for (k = 0; k < 20; k++) frame(0, 0, 4, 0);
    c->orbitSpeed = 5.0f; /* camera_updateManualOrbit then turned the eye by 2 degrees */
    c->CameraAngle = 20.0f; /* and a wall by the rest */
    frame(0, 0, 0, 0);
    check(close_(c->CameraAngle, 2, 0.1f), "a C button in a view from below, and no turn from a wall");
    /* On a slope the game's floor below the eye is higher. The ray along the arm sees the slope, so nothing gets shorter. */
    start();
    c->target.y = 67.5f;
    frame(0, 0, 25, 0);
    before = arm(c);
    c->floorY = 25.0f;
    frame(0, 0, 0, 0);
    check(arm(c) > before - 2.0f, "the arm on a slope");
    /* A swimmer: the eye stays above the water, and the arm grows after a wall also in a view from below. */
    start();
    wallZ = 100.0f;
    for (k = 0; k < 8; k++) frame(0, 0, 4, 0);
    check(pitch(c) < -5 && arm(c) < 120, "a view from below in front of a wall");
    c->floorY = waterY = 60.0f;
    wallZ = 0.0f;
    for (k = 0; k < 60; k++) frame(0, 0, 0, 0);
    check(arm(c) > 125, "the arm of a swimmer");
    waterY = 0.0f;
    /* A low wall at the edge cuts the arm to nothing. The eye goes near the player, and the view keeps its angle. */
    for (edgeZ = 30.0f; edgeZ < 60.0f; edgeZ += 2.0f) {
        start();
        curb = 45.0f;
        c->target.y = 67.5f;
        frame(0, 0, 0.1f, 0);
        for (k = 0; k < 40; k++) {
            before = pitch(c);
            frame(0, 0, 1.0f, 0);
            check(fabsf(pitch(c) - before) < 2.0f, "a low wall behind the player");
        }
        curb = 0.0f;
    }
    edgeZ = 0.0f;
}

/* The eye stands above a block behind the player. The game holds it 40 above the top, but the look up must go on. */
static void overBlock(void) {
    Camera *c = &cameras[0];
    f32 before;
    int k;
    for (edgeZ = 90.0f; edgeZ < 260.0f; edgeZ += 10.0f) {
        for (block = 100.0f; block < 330.0f; block += 20.0f) {
            curb = block;
            start();
            c->waterY = -10000.0f;
            c->target.y = 67.5f;
            c->eye.y = 390.0f;
            c->eye.z = 185.0f;
            if (edgeZ > 185.0f || block > 340.0f) c->eye.z = edgeZ - 30.0f;
            frameWithFloor(-0.1f);
            for (k = 0; k < 110; k++) {
                before = pitch(c);
                frameWithFloor(1.0f);
                /* A block nearer than 100 is a near wall: the eye goes up over the head there, and the view stays high. */
                check(pitch(c) < before + (edgeZ < 100.0f ? 8.0f : 0.5f) && pitch(c) > before - 6.5f, "a slow look up with a block behind");
            }
            check(pitch(c) < (edgeZ < 100.0f ? 11.0f : -5.0f), "a view from below with a block behind");
        }
    }
    /* A hill without a wall in the way: the ray does not see the block. The eye stops within 3 units in front of it. */
    edgeZ = 200.0f, block = 100.0f, curb = 1.0f;
    start();
    c->waterY = -10000.0f;
    c->target.y = 67.5f;
    c->eye.y = 390.0f;
    c->eye.z = 185.0f;
    frameWithFloor(-0.1f);
    for (k = 0; k < 110; k++) {
        before = c->eye.z;
        frameWithFloor(1.0f);
        if (before > edgeZ && c->eye.z <= edgeZ) break;
    }
    check(k < 110 && c->eye.z > edgeZ - 3.0f, "the arm ends at the block");
    /* A player who is lower than usual: no place on the arm is 40 above the ground. The arm keeps its length. */
    edgeZ = curb = block = 0.0f;
    start();
    c->waterY = -10000.0f;
    c->target.y = 20.0f;
    c->eye.y = 100.0f;
    for (k = 0; k < 60; k++) {
        frameWithFloor(pitch(c) > 2.0f ? 0.5f : 0.0f);
        check(hypotf(c->eye.x - c->target.x, c->eye.z - c->target.z) > 100.0f, "a low player keeps the distance");
    }
}

/* A wall behind the player. A slow look up comes to a view from below where the wall leaves some room, and back. If the
   player walks to the wall and away, the view does not jump. */
static void nearWall(void) {
    Camera *c = &cameras[0];
    f32 before, held;
    int i, k;
    for (i = 93; i < 300; i += 3) {
        start();
        c->target.y = 67.5f;
        wallZ = (f32)i;
        frame(0, 0, 0.1f, 0);
        for (k = 0; k < 70; k++) {
            before = pitch(c);
            frame(0, 0, 1, 0);
            check(pitch(c) < before + 0.5f && pitch(c) > before - 6.5f, "a slow look up with a wall behind");
        }
        check(pitch(c) < -5, "a view from below with a wall behind");
        for (k = 0; k < 90; k++) {
            before = pitch(c);
            frame(0, 0, -1, 0);
            check(pitch(c) > before - 0.5f && pitch(c) < before + 6.5f, "and a slow look down");
        }
        check(pitch(c) > 40, "a view from above with a wall behind");
    }
    for (held = -30.0f; held < 65.0f; held += 5.0f) {
        start();
        c->target.y = 100.0f;
        frame(0, 0, 0.1f, 0);
        for (k = 0; k < 40; k++) frame(0, 0, between(pitch(c) - held, -4, 4), 0);
        for (k = 0; k < 480; k++) {
            before = pitch(c);
            wallZ = k < 240 ? 270.0f - k : 30.0f + (k - 240);
            frame(0, 0, 0, 0);
            check(fabsf(pitch(c) - before) < 6.5f, "a walk to a wall and away");
        }
    }
    wallZ = 0.0f;
    /* The arm is free, but the game moves the eye off a wall beside it. So the player sees a steeper view than the held one,
       and a slow look up must still come down. */
    for (pushZ = 60.0f; pushZ < 200.0f; pushZ += 10.0f) {
        start();
        c->target.y = 67.5f;
        frame(0, 0, 0.1f, 0);
        for (k = 0; k < 60; k++) frame(0, 0, -1, 0);
        for (k = 0; k < 110; k++) {
            before = pitch(c);
            frame(0, 0, 1, 0);
            check(pitch(c) < before + 0.5f && pitch(c) > before - 6.5f, "a slow look up beside a wall");
        }
        check(pitch(c) < -5.0f, "a view from below beside a wall");
    }
    pushZ = 0.0f;
}

static void obstacles(void) {
    Camera *c = &cameras[0];
    int i;
    start();
    wallZ = 200;
    frame(0, 0.1f, 0, 0);
    check(c->eye.z < 169 && c->eye.z > 150, "in front of the wall at once");
    check(c->blocked == 0 && close_(hypotf(c->eye.x - c->prevEye.x, c->eye.z - c->prevEye.z), 10, 0.1f), "a short way for the box");
    frame(0, 90, 0, 0);
    check(arm(c) < 260, "the arm gets longer slowly");
    start();
    frame(0, 0.1f, 0, 0);
    wallZ = 35;
    frame(0, 40, 0, 0);
    const f32 lifted = pitch(c);
    check(lifted > 50, "a fast turn to a wall lifts the eye at once");
    /* No pitch gives a distance there, so after the turn the view goes evenly to the nearest side with room, and stays. */
    for (i = 0; i < 60; i++) {
        const f32 before = c->CameraAngle;
        frame(0, 0, 0, 0);
        check(remainderf(before - c->CameraAngle, 360.0f) > -0.01f && remainderf(before - c->CameraAngle, 360.0f) < 6.1f, "evenly to the side");
        check(i < 30 || close_(before, c->CameraAngle, 0.01f), "and there it stays");
    }
    check(hypotf(c->eye.x, c->eye.z) >= 59.9f, "to the side of a wall right behind the player");
    for (i = 0; i < 10; i++) frame(0, -0.02f, -0.02f, 0);
    const f32 seen = c->CameraAngle;
    wallZ = 0;
    for (i = 0; i < 60; i++) frame(0, 0, 0, 0);
    check(fabsf(remainderf(seen - c->CameraAngle, 360.0f)) > 30.0f && close_(c->CameraAngle, 319.9f, 0.5f), "without the wall it comes back");
    start();
    frame(0, 0.1f, 0, 0);
    wallZ = 35;
    for (i = 0; i < 10; i++) {
        const f32 before = pitch(c);
        frame(0, 0, 0, 0);
        check(pitch(c) < before + 5.1f && pitch(c) > before - 0.1f, "to the place over the head in small steps");
    }
    check(c->eye.y > 75 + 60 && hypotf(c->prevEye.x, c->prevEye.z) < 35, "a wall right behind the player: over the head");
    for (i = 0; i < 40; i++) frame(0, 0, -5, 0);
    check(hypotf(c->eye.x, c->eye.z) >= 47.9f, "not nearer from above");
    start();
    actors[0].ceilingY = 105;
    frame(0, 0.1f, 0, 0);
    wallZ = 35;
    frame(0, 0, 0, 0);
    check(c->eye.y < 105, "not through a ceiling right above the head");
    wallZ = 0;
    start();
    actors[0].ceilingY = 90;
    for (i = 0; i < 60; i++) frame(0, 0, 0.1f, 0);
    check(arm(c) > 150, "the distance stays where the box has no room at all");
    for (i = 40; i < 120; i++) {
        start();
        frame(0, 0.1f, 0, 0);
        wallZ = (f32)i;
        for (int k = 0; k < 10; k++) frame(0, 0, 0, 0);
        check(arm(c) > 59, "no wall behind the player brings the eye nearer");
    }
    start();
    frame(0, 0.1f, 0, 0);
    wallZ = 35;
    frame(0, 0, 0, 0);
    c->eye.z = -1; /* camera_collide moved the eye to the other side of the player */
    c->CameraAngle = 180;
    frame(0, 10, 0, 0);
    check(close_(c->CameraAngle, 349.9f, 0.05f), "the direction stays there");
    wallZ = 0;
    start();
    frame(0, 0, 1, 0);
    rises = 100;
    frame(0, 0, 1, 0);
    rises = 0;
    check(pitch(c) > 14 && pitch(c) < 17, "the pitch stays when the player flies up");
    start();
    frame(0, 90, 0, 0);
    for (i = 0; i < 60; i++) frame(0, 0, 0, 0);
    check(arm(c) > 370, "the full arm again");
    start();
    waterY = 60;
    for (i = 0; i < 20; i++) frame(0, 0, 10, 0);
    check(c->eye.y >= 99.9f, "above the water");
    start();
    waterY = 100;
    frame(0, 0.1f, -30, 0);
    check(arm(c) > 300, "the surface of the water is no wall for a player who stands in it");
    wallZ = 200;
    frame(0, 0, 0, 0);
    check(c->eye.z < 169 && c->eye.z > 150, "but the wall behind it is one, at its real distance");
    wallZ = 0;
    start();
    actors[0].ceilingY = 160;
    for (i = 0; i < 90; i++) frame(0, 0, -5, 0);
    check(c->eye.y <= 160 - 40 + 0.5f, "below the ceiling");
    /* A look up against the water, the ground or a roof goes no further. The look back starts at once from what is seen. */
    for (i = 0; i < 5; i++) {
        static const f32 waters[] = {60, 90, 110, 0, 0}, targets[] = {75, 75, 95, 20, 75}, roofs[] = {20000, 20000, 20000, 20000, 160};
        const f32 way = i < 4 ? 1.0f : -1.0f;
        f32 before;
        int k;
        start();
        waterY = waters[i];
        c->target.y = targets[i];
        actors[0].ceilingY = roofs[i];
        if (waterY == 0.0f) c->waterY = -10000.0f;
        for (k = 0; k < 60; k++) frameWithFloor(way);
        before = pitch(c);
        for (k = 0; k < 40; k++) frameWithFloor(way);
        check(fabsf(pitch(c) - before) < 0.5f, "the look goes no further");
        for (k = 0; k < 3; k++) frameWithFloor(-way);
        check(fabsf(pitch(c) - before) > 0.5f, "a look back starts at once");
    }
    /* The player walks along the edge of a low roof: the game finds the roof in one frame and the high ceiling in the next. */
    start();
    c->target.y = 67.5f;
    for (i = 0; i < 40; i++) frame(0, 0, -5, 0);
    for (i = 0; i < 40; i++) {
        const f32 before = pitch(c);
        actors[0].ceilingY = i & 1 ? 349.0f : 123.0f;
        frame(0, 0, 0, 0);
        check(i == 0 || fabsf(pitch(c) - before) < (i < 20 ? 6.5f : 1.5f), "the edge of a low roof");
    }
    for (i = 0; i < 60; i++) {
        const f32 before = pitch(c);
        frame(0, 0, 0, 0);
        check(fabsf(pitch(c) - before) < 6.5f, "the view goes up slowly after the roof");
    }
    check(pitch(c) > 60 && arm(c) > 250, "and it comes back");
}

/* Cases that an early form of the free camera got wrong. test_freecam_rooms has the general rules. */
static void reviewed(void) {
    f32 late[3];
    Camera *c = &cameras[0];
    f32 before, turned = 0.0f;
    int i, k;
    /* A low step behind the player: the view swung to and fro. */
    start();
    c->target.y = 67.5f;
    edgeZ = 60.0f, curb = block = 35.0f;
    for (k = 0; k < 120; k++) {
        before = pitch(c);
        frameWithFloor(1.0f);
        check(pitch(c) < before + 0.1f && pitch(c) > before - 1.5f, "a slow look up above a low step");
    }
    /* A block of 90, 130 behind: the arm stayed at 130 after a look up and back. */
    start();
    c->target.y = 67.5f;
    edgeZ = 130.0f, curb = block = 90.0f;
    frameWithFloor(0.001f);
    before = pitch(c);
    for (k = 0; k < 60; k++) frameWithFloor(1.0f);
    check(hypotf(c->eye.x, c->eye.z) < 131.0f, "a look up in front of a block");
    for (k = 0; k < 90 && pitch(c) < before; k++) frameWithFloor(-1.0f);
    for (k = 0; k < 30; k++) frameWithFloor(0.0f);
    check(hypotf(c->eye.x, c->eye.z) > 340.0f, "the distance comes back over the block");
    /* A low wall of 70: the view jumped by 35 to 47 degrees. */
    for (i = 60; i <= 80; i += 2) {
        start();
        c->target.y = 67.5f;
        edgeZ = (f32)i, curb = 70.0f, block = 0.0f;
        for (k = 0; k < 90; k++) {
            before = pitch(c);
            frame(0, 0, 0.5f, 0);
            check(fabsf(pitch(c) - before) < 6.5f, "a slow look up in front of a low wall");
        }
    }
    edgeZ = curb = block = 0.0f;
    /* A wall beside the arm: a look back did nothing. */
    for (pushZ = 44.0f; pushZ <= 60.0f; pushZ += 2.0f) {
        start();
        c->target.y = 67.5f;
        for (k = 0; k < 60; k++) frame(0, 0, 0.5f, 0);
        before = pitch(c);
        for (k = 0; k < 10; k++) frame(0, 0, -0.5f, 0);
        check(pitch(c) > before + 1.0f, "a slow look back beside a wall");
    }
    pushZ = 0.0f;
    /* A wall behind the player: a hand that shakes changes nothing that stays, and a look into the stop is not kept. */
    for (i = 0; i < 2; i++) {
        start();
        frame(0, 0.1f, 0, 0);
        before = pitch(c);
        wallZ = 84.0f;
        for (k = 0; k < 40; k++) frame(0, 0, 0, 0);
        check(pitch(c) > before + 10.0f, "higher in front of the wall");
        if (i == 0) frame(0, 0, 0.05f, 0), frame(0, 0, -0.05f, 0);
        for (k = 0; i == 1 && k < 60; k++) frame(0, 0, 1.0f, 0);
        port_freeCameraLate(c, late);
        check(late[0] == late[1] && late[2] > late[0] + 2.0f, "the late look does not turn further into the stop");
        check(close_(arm(c) * cosf(late[2] * DEG), 48.0f, 0.1f), "with a short arm, the eye does not come over his head");
        wallZ = 0.0f;
        for (k = 0; k < 60; k++) frame(0, 0, 0, 0);
        port_freeCameraLate(c, late);
        check(late[1] < late[0] - 5.0f && late[2] > late[0] + 5.0f, "and it turns both ways after the wall");
        check(close_(pitch(c), before, 0.2f), "the held pitch after the wall");
    }
    /* Back to a wall, two units in each frame, with the look down: near it the pitch has no room at all. That is a stop for the moment,
       and no view that turns only to the side (play_look.c). */
    start();
    for (k = 0; k < 200 && pitch(c) < 30.0f; k++) frame(0, 0, -0.5f, 0);
    for (wallZ = 300.0f, k = 0; wallZ > 60.0f; wallZ -= 2.0f) {
        frame(0, 0, 0, 0);
        port_freeCameraLate(c, late);
        k += late[1] == late[2];
    }
    check(k > 0, "a stop without any room up and down");
    wallZ = 0.0f;
    /* The late look near the ground: the lowest pitch at which the eye with this arm has its 40 above the ground. It asks nothing. */
    start();
    c->target.y = 67.0f;
    frame(0, 0, 0.5f, 0);
    asked = 0;
    port_freeCameraLate(c, late);
    check(asked == 0, "the late look asks the collision nothing");
    check(close_(late[0], pitch(c), 0.01f) && late[1] < late[0] - 2.0f && close_(c->target.y + arm(c) * sinf(late[1] * DEG), 40.0f, 0.1f),
          "the lowest pitch above the ground");
    for (k = 0; k < 60; k++) frame(0, 0, 1.0f, 0); /* the game goes on with a shorter arm */
    port_freeCameraLate(c, late);
    check(late[0] < -20.0f && late[1] > late[0] - 0.6f, "at the ground, no late look up");
    check(late[2] > late[0] + 20.0f, "but down");
    /* Water that he stands in. */
    start();
    waterY = 20.0f;
    c->target.y = 87.0f;
    frame(0, 0, 0.5f, 0);
    port_freeCameraLate(c, late);
    check(close_(c->target.y + arm(c) * sinf(late[1] * DEG), 60.0f, 0.1f), "the lowest pitch above the water");
    waterY = 0.0f;
    /* A step down at 200. The eye behind it can be low, but the line to it passes over the ground of the player. */
    start();
    edgeZ = 200.0f;
    c->target.y = 67.0f;
    frame(0, 0, 0.5f, 0);
    port_freeCameraLate(c, late);
    check(c->eye.z > 200.0f && late[1] < late[0] && close_(c->target.y + arm(c) * sinf(late[1] * DEG), 40.0f, 0.1f), "the lowest pitch at a ledge");
    for (k = 0; k < 20; k++) frame(0, 0, 1.0f, 0);
    port_freeCameraLate(c, late);
    check(c->eye.y > 40.0f || late[1] == late[0], "below it, only the game turns the view up");
    edgeZ = 0.0f;
    /* And below a ceiling. */
    start();
    const f32 open = actors[0].ceilingY;
    actors[0].ceilingY = 240.0f;
    frame(0, 0, -0.5f, 0);
    port_freeCameraLate(c, late);
    before = c->target.y + arm(c) * sinf(late[2] * DEG);
    check(late[2] > late[0] && close_(before, 240.0f - fmaxf(c->wallProbeHeight, 40.0f) - 1.0f, 0.2f), "the highest pitch below a ceiling");
    /* The room above him grows back slowly, and so does the late look. */
    actors[0].ceilingY = open;
    frame(0, 0, 0, 0);
    port_freeCameraLate(c, late);
    check(close_(c->target.y + arm(c) * sinf(late[2] * DEG), before, 0.2f), "the highest pitch just after a ceiling");
    /* Behind an edge, the ground is 30 higher. */
    start();
    edgeZ = 200.0f;
    block = 30.0f;
    c->target.y = 87.0f;
    frame(0, 0, 0.5f, 0);
    port_freeCameraLate(c, late);
    check(c->eye.z > 200.0f && close_(c->target.y + arm(c) * sinf(late[1] * DEG), 70.0f, 0.1f), "the lowest pitch above higher ground");
    pushZ = 150.0f; /* the game moves the eye back, in front of the edge */
    frame(0, 0, 0, 0);
    port_freeCameraLate(c, late);
    check(c->eye.z == 150.0f && close_(c->target.y + arm(c) * sinf(late[1] * DEG), 40.0f, 0.1f), "the ground where the game put the eye");
    pushZ = 0.0f;
    frame(0, 0, 0, 0);
    port_freeCameraLate(c, late);
    check(close_(c->target.y + arm(c) * sinf(late[1] * DEG), 70.0f, 0.1f), "the higher ground again");
    /* Without the free camera, the ground that it found last does not count. */
    c->Snap = 1;
    port_freeCameraFrame(c);
    c->Snap = 0;
    c->floorY = 0.0f;
    port_freeCameraLate(c, late);
    check(close_(c->target.y + arm(c) * sinf(late[1] * DEG), 40.0f, 0.1f), "the ground of the game's own camera");
    edgeZ = block = 0.0f;
    /* An eye that the game holds lower or higher than that has no late turn that way, and none back. */
    start();
    frame(0, 0, 0.5f, 0);
    actors[0].floorY = c->eye.y;
    port_freeCameraLate(c, late);
    check(late[1] == late[0] && late[2] > late[0], "an eye below the ground of the player");
    start();
    frame(0, 0, 0.5f, 0);
    actors[0].ceilingY = c->eye.y;
    port_freeCameraLate(c, late);
    check(late[2] == late[0] && late[1] < late[0], "an eye above the ceiling of the player");
    /* A low ceiling: the C turn went back. */
    start();
    actors[0].ceilingY = 150.0f;
    for (k = 0; k < 40; k++) frame(0, 0, -5, 0);
    before = c->CameraAngle;
    for (k = 0; k < 40; k++) {
        c->orbitSpeed = fminf(0.5f * (f32)k, 10.0f); /* camera_updateManualOrbit turns the eye by this */
        c->CameraAngle += c->orbitSpeed / 2.5f;
        turned += c->orbitSpeed / 2.5f;
        frame(0, 0, 0, 0);
    }
    c->orbitSpeed = 0.0f;
    frame(0, 0, 0, 0);
    check(close_(c->CameraAngle - before, turned, 1.0f) && turned > 100.0f, "a C turn under a low ceiling");
}

/* Conker's way while the view goes to the side of a wall by itself. */
static void toTheSide(s8 x, s8 y) {
    int i;
    start();
    frame(0, 30, 0, 0);
    for (i = 0; i < 20; i++) frame(0, 0, 0, 0);
    pads[0].stick_x = x;
    pads[0].stick_y = y;
    frame(0, 0, 0, 0);
    wallZ = 40.0f;
    for (i = 0; i < 40; i++) frame(0, 0, 0, 0);
}
/* Goes on for N frames, and tells the largest step of the way. */
static f32 largestStep(int n) {
    f32 most = 0.0f;
    while (n--) {
        const f32 before = ways[0];
        frame(0, 0, 0, 0);
        most = fmaxf(most, fabsf(math_angleDiff(before, ways[0])));
    }
    return most;
}
static void walks(void) {
    Camera *c = &cameras[0], saved;
    f32 side, before, step = 0.0f;
    int i;
    toTheSide(0, 0);
    side = c->CameraAngle;
    check(fabsf(math_angleDiff(side, 330.0f)) > 30.0f && close_(ways[0], side, 0.1f), "his way is the view's while the stick rests");
    pads[0].stick_y = -70;
    frame(0, 0, 0, 0);
    check(close_(ways[0], side, 0.1f), "the first step beside a wall goes by the view");
    /* The same while the player turns the view and the game holds the eye off the wall. */
    start();
    wallZ = pushZ = 34.0f;
    for (i = 0; i < 24; i++) {
        pads[0].stick_y = 0;
        frame(0, 5, 0, 0);
        c->CameraAngle = atan2f(c->eye.x - c->target.x, c->eye.z - c->target.z) / DEG; /* camera_updateAngles */
        math_normalizeDegrees(&c->CameraAngle);
        pads[0].stick_y = -70;
        step = fmaxf(i == 0 ? 0.0f : step, fabsf(math_angleDiff(walkingBy(c, &actors[0]), c->CameraAngle)));
    }
    pushZ = 0.0f;
    check(step < 0.1f, "the first step in a turn at a wall goes by the view");
    toTheSide(0, -70);
    check(close_(c->CameraAngle, side, 1.0f) && close_(ways[0], 330.0f, 3.1f), "his way stays while the stick is held");
    check(c->LockedCameraAngle == 999.0f && c->LockedCamAngleK == 1.0f, "the game's own field has nothing of it");
    before = ways[0];
    frame(0, 1.5f, 0, 0);
    check(close_(ways[0], 330.0f - 1.5f, 3.1f) && fabsf(math_angleDiff(before, ways[0])) > 1.4f, "a small turn of the player turns it");
    pads[0].stick_x = 25; /* 20 degrees */
    frame(0, 0, 0, 0);
    check(close_(ways[0], 330.0f, 3.1f), "a small turn of the stick keeps it");
    pads[0].stick_x = 70;
    frame(0, 0, 0, 0);
    check(close_(ways[0], c->CameraAngle, 0.1f), "a new direction of the stick counts from the view");
    /* The 30 degrees count from the stick of the moment in which the wall begins to turn the view, not from the first push. */
    start();
    frame(0, 30, 0, 0);
    for (i = 0; i < 20; i++) frame(0, 0, 0, 0);
    pads[0].stick_y = -70;
    frame(0, 0, 0, 0);
    pads[0].stick_x = 33; /* 25 degrees */
    frame(0, 0, 0, 0);
    wallZ = 40.0f;
    for (i = 0; i < 40; i++) frame(0, 0, 0, 0);
    before = ways[0];
    pads[0].stick_x = 46; /* 33 degrees */
    frame(0, 0, 0, 0);
    check(fabsf(math_angleDiff(before, c->CameraAngle)) > 30.0f && close_(ways[0], before, 3.1f), "8 degrees of the stick keep it");
    /* Without a wall, he goes exactly along the view, also with small turns. */
    start();
    frame(0, 5, 0, 0);
    pads[0].stick_y = -70;
    step = 0.0f;
    for (i = 0; i < 180; i++) {
        frame(0, i % 12 == 0 ? 1.5f : 0, 0, 0);
        step = fmaxf(step, fabsf(math_angleDiff(ways[0], c->CameraAngle)));
    }
    check(step < 0.01f, "small turns of the player turn his way");
    toTheSide(0, -70);
    pads[0].stick_y = 0;
    frame(0, 0, 0, 0);
    check(close_(ways[0], c->CameraAngle, 0.1f), "the stick rests");
    toTheSide(0, -70);
    pads[0].stick_y = -5;
    frame(0, 0, 0, 0);
    check(close_(ways[0], c->CameraAngle, 0.1f), "a stick that is almost in the middle rests");
    /* The player's turn, a free view and the return: his way goes to the view evenly. */
    toTheSide(0, -70);
    frame(0, 5, 0, 0);
    step = largestStep(40);
    check(step < 6.1f && close_(ways[0], c->CameraAngle, 3.1f), "the player turns the view");
    toTheSide(0, -70);
    wallZ = 0.0f;
    step = largestStep(60);
    check(step < 6.1f && close_(ways[0], c->CameraAngle, 0.1f), "the wall ends");
    toTheSide(0, -70);
    c->CharMoved = 1;
    step = largestStep(200);
    check(step < 6.1f && close_(ways[0], c->CameraAngle, 0.1f), "the automatic camera comes back");
    toTheSide(0, -70);
    actors[0].inwater = 1;
    before = ways[0];
    step = largestStep(40);
    check(step < 0.1f && close_(ways[0], before, 0.1f), "water is no exception");
    actors[0].inwater = 0;
    /* What ends it at once, and nothing old comes back afterwards. */
    toTheSide(0, -70);
    controls[0].transport = 2;
    frame(0, 0, 0, 0);
    check(close_(ways[0], c->CameraAngle, 0.1f), "no such way on a vehicle");
    controls[0].transport = 0;
    step = largestStep(10);
    check(step < 0.1f && close_(ways[0], c->CameraAngle, 0.1f), "after the vehicle, his way is the view's");
    toTheSide(0, -70);
    c->DoingAim = 1;
    port_freeCameraFrame(c);
    check(close_(walkingBy(c, &actors[0]), c->CameraAngle, 0.1f), "no such way in an aim");
    toTheSide(0, -70);
    c->SpecialMove = 2;
    c->LockedCameraAngle = 77.0f;
    c->LockedCamAngleK = 0.0f;
    check(close_(walkingBy(c, &actors[0]), 77.0f, 0.1f), "the game's own swing has its own way");
    toTheSide(0, -70);
    level++;
    check(close_(walkingBy(c, &actors[0]), c->CameraAngle, 0.1f), "a new level");
    toTheSide(0, -70);
    side = ways[0];
    if (__wrap_zone_updateActor) __wrap_zone_updateActor(&actors[0]), __wrap_zone_updateActor(&actors[0]);
    check(close_(walkingBy(c, &actors[0]), side, 0.1f), "a second question in one frame changes nothing");
    frame(0, 5, 0, 0); /* now his way goes to the view, by 4 degrees in a frame */
    side = ways[0];
    if (__wrap_zone_updateActor) __wrap_zone_updateActor(&actors[0]), __wrap_zone_updateActor(&actors[0]);
    step = fabsf(math_angleDiff(side, walkingBy(c, &actors[0])));
    check(step > 3.0f && step < 5.0f, "a second question in one frame turns his way further");
    c->PadPtr = NULL; /* the start of a level asks before the camera has one */
    check(close_(walkingBy(c, &actors[0]), c->CameraAngle, 0.1f), "a camera without a pad");
    c->PadPtr = &pads[0];
    /* A cutscene saves the camera, moves it and brings it back at another angle (camera_processMessages). */
    toTheSide(0, -70);
    saved = *c;
    gCutsceneStates[0] = 1;
    port_freeCameraFrame(c);
    blend(c);
    gCutsceneStates[0] = 0;
    *c = saved;
    c->Snap = 1;
    port_freeCameraFrame(c);
    c->Snap = 0;
    wallZ = 0.0f;
    c->CameraAngle = 90.0f, c->CameraAngleRad = 90.0f * DEG;
    c->eye.x = 370.0f, c->eye.z = 0.0f;
    check(close_(walkingBy(c, &actors[0]), 90.0f, 0.1f), "the first step after a cutscene goes by the view");
}

static void returns(void) {
    Camera *c = &cameras[0];
    f32 last;
    int i, longest = 0;
    start();
    frame(0, 90, 0, 0);
    frame(0, 0, 30, 0);
    c->CharMoved = 1;
    last = c->CameraAngle;
    for (i = 0; i < 60; i++) frame(0, 0, 0, 1);
    check(close_(c->CameraAngle, last, 0.05f), "two seconds of hold also while the player walks");
    check(c->SHitsOffLastFrame == 1, "the hold leaves out the check for a blocked view");
    c->SHitsOffLastFrame = 0; /* camera_clearZRow */
    frame(0, 0, 0, 1);
    check(math_angleDiff(last, c->CameraAngle) < 0.1f, "the return starts slowly");
    check(c->SHitsOffLastFrame == 0, "the check for a blocked view is back in the first frame of the return");
    for (i = 0; i < 400 && c->eye.y != 185.0f; i++) {
        frame(0, 0, 0, 1);
        check(c->SHitsOffLastFrame == 0, "and it stays");
        longest = i;
    }
    check(longest > 45 && longest < 200 && c->eye.y == 185.0f, "the automatic camera is back");
    start();
    frame(0, 90, 0, 0);
    c->CameraButtons = pads[0].button = D_CBUTTONS;
    frame(0, 0, 0, 1);
    check(c->eye.y == 185.0f && c->blocked == 1, "C-down gives the camera back at once");
}

/* Each state in which the game moves the camera itself. */
static void states(void) {
    Camera *c = &cameras[0];
    int i;
    for (i = 0; i < 18; i++) {
        start();
        frame(0, 10, 0, 0);
        switch (i) {
        case 0: c->Mode = 0x80; break;
        case 1: c->Mode = 0x40; break;
        case 2: c->AvailableModes = 0xc; break;
        case 3: c->AvailableModes |= 0x200000; break;
        case 4: c->mv->death_State = 1; break;
        case 5: c->mv->SniperState = 1; break;
        case 6: c->DoingAim = 2; break;
        case 7: c->Snap = 1; break;
        case 8: c->DoingRail = 1; break;
        case 9: gCutsceneStates[0] = 1; break;
        case 10: c->transition.state = 1; break;
        case 11: c->mv->ladder = 1; break;
        case 12: c->mv->bot = 1; break;
        case 13: c->unk698 = 1; break;
        case 14: gFrameRateDivider = 1; break;
        case 15: gSpawnCutsceneActive = 1; break;
        case 16: c->mv = NULL; break;
        case 17: c->CNumber = 4; break;
        }
        check(!port_freeCameraTakes(c), "the game's own camera");
        c->SHitsOffLastFrame = 0;
        frame(0, 10, 0, 0);
        check(c->SHitsOffLastFrame == 0 && c->eye.y == 185.0f, "no look input there");
    }
    start();
    c->Mode = 0x100;
    c->DoingAim = 3;
    c->MCache[CAMERA_MODE_AIM] = 1;
    c->savedAvailableModes[CAMERA_MODE_AIM] = 0xe;
    c->aim.savedTargetDistance = 370;
    c->aim.savedHeight = 185;
    c->IdealTripodMagnitude = 100;
    c->height = 60;
    c->mv->AimState = 1;
    check(port_freeCameraTakes(c), "the stick after an aim");
    look[0][0] = 0;
    port_freeCameraFollow(c);
    check(c->DoingAim == 3, "without look input the camera swings back");
    look[0][0] = 5;
    port_freeCameraFollow(c);
    check(c->DoingAim == 0 && c->mv->AimState == 0, "look input ends the swing");
    check(c->IdealTripodMagnitude == 370 && c->height == 185, "with the distance and the height from before the aim");
    start();
    frame(0, 10, 0, 0);
    frame(1, 0, 0, 7);
    check(close_(cameras[1].CameraAngle, 7, 0.01f) && cameras[1].blocked == 1, "the other player keeps the automatic camera");
    frame(1, -20, 0, 7);
    frame(0, 0, 0, 3);
    check(close_(cameras[1].CameraAngle, 27, 0.01f) && close_(c->CameraAngle, 350, 0.01f), "each player has a camera");
    features = 0;
    start();
    frame(0, 30, 0, 5);
    check(close_(c->CameraAngle, 5, 0.01f) && c->eye.y == 185.0f, "the switch is off");
    features = PORT_LOOK_CAMERA;
}

int main(void) {
    turns();
    slow();
    edge();
    nearWall();
    overBlock();
    limits();
    obstacles();
    reviewed();
    walks();
    returns();
    states();
    check(follows > 0 && follows == heights, "the game's functions run each time");
    if (!failures) puts("play_freecam: OK");
    return failures != 0;
}
