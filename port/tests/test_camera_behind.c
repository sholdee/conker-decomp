/* C-down puts the camera behind the player, also while the mouse or the stick moves (port/src/play/play_freecam.c). This test
   has the game's own camera_updateFollow, camera_loadDistancePreset and springs. The world is empty. */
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
#include <stdlib.h>
#include <string.h>

u8 gPlayerChannels[4] = {0, 1, 2, 3}, gFrameRateDivider, gSpawnCutsceneActive, gCutsceneStates[2], gIsMultiplayer;
s32 gFrameTicks = 2, gRawFrameTicks = 2;
f32 gCameraAvoidTargetDist;
s32 level;
static f32 look[2];
static int failures;

unsigned port_lookFeatures(void) { return PORT_LOOK_CAMERA; }
void port_lookAngle(int port, s32 ticks, unsigned owner, f32 angle[2]) {
    (void)port, (void)ticks, (void)owner;
    memcpy(angle, look, sizeof(look));
}
unsigned port_lookOwner(const Camera *camera) { return port_freeCameraTakes(camera) ? PORT_LOOK_CAMERA : 0; }
void port_sideTurned(int player, float right, float up) { (void)player, (void)right, (void)up; }
void port_sideCut(int player) { (void)player; }
s32 gCameraYawAngle, gActorFrameCount;
void __real_zone_updateActor(Actor *actor) { (void)actor; }
void wide_reserveSky(void) {}
u32 math_random(void) { return 0; }
s32 collision_castRayWorld(f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz, void *entry, CollisionTri *tri, f32 *hitX, f32 *hitY,
                           f32 *hitZ, f32 *distance, s32 *object, s32 *surface, f32 longest) {
    (void)x, (void)y, (void)z, (void)dx, (void)dy, (void)dz, (void)entry, (void)tri, (void)hitX, (void)hitY, (void)hitZ,
        (void)distance, (void)object, (void)surface, (void)longest;
    return 0;
}
void collision_findFloorInRange(void **tri, Vec3s *vertices, f32 *floorY, f32 *water, u32 *flags, s16 *type, f32 x, f32 y,
                                f32 z, f32 from, u16 group, Actor *actor, f32 least, f32 most) {
    (void)tri, (void)vertices, (void)flags, (void)type, (void)x, (void)y, (void)z, (void)from, (void)group, (void)actor,
        (void)least, (void)most;
    *floorY = 0.0f;
    *water = -10000.0f;
}
/* Only a wall needs these. */
void math_vec3Diff(const Vec3f *from, const Vec3f *to, Vec3f *out) { (void)from, (void)to, (void)out, abort(); }
void math_vec3Unit(Vec3f *from, Vec3f *out) { (void)from, (void)out, abort(); }
void math_cross3(f32 *a, f32 *b, f32 *out) { (void)a, (void)b, (void)out, abort(); }
f32 math_dot3(f32 *a, f32 *b) { (void)a, (void)b, abort(); }
f32 gFrameDelta = 1.0f;
void __real_camera_collide(Camera *c) { (void)c; }
void __real_camera_easeHeight(Camera *c) { c->eye.y = c->baseY + c->height; }
void __wrap_camera_easeHeight(Camera *camera);

static Camera camera;
static Actor actor;
static ActorCtl control;
static OSContPad pad;

/* One frame: the look input, and C-down up (0), pressed (1) or held (2). It returns the turn of the view. */
static f32 frame(f32 right, f32 up, int down) {
    const f32 before = camera.CameraAngle;
    look[0] = right;
    look[1] = up;
    pad.button = down ? D_CBUTTONS : 0;
    camera.CameraButtons = down == 1 ? D_CBUTTONS : 0;
    port_freeCameraFrame(&camera);
    port_freeCameraFollow(&camera);
    camera_updateFollow(&camera); /* the wrapper */
    __wrap_camera_easeHeight(&camera);
    return math_angleDiff(before, camera.CameraAngle);
}

/* The player looks to THETA, and the look input holds the view at YAW and low. */
static void start(f32 theta, f32 yaw) {
    memset(&camera, 0, sizeof(camera));
    memset(&actor, 0, sizeof(actor));
    memset(&control, 0, sizeof(control));
    camera.mv = &control;
    camera.CharPtr = &actor;
    camera.PadPtr = &pad;
    control.height = 100;
    actor.ceilingY = 20000.0f;
    actor.theta = theta;
    camera.Mode = 1;
    camera.AvailableModes = 0xe;
    camera.SHitsPIPOutXZ = -1.0f;
    camera.SpringTime = 1.0f / 30.0f;
    camera.DistIndex = 2;
    camera_loadDistancePreset(&camera);
    camera.target.y = 75.0f;
    camera.eye.y = camera.height;
    camera.eye.z = camera.IdealTripodMagnitude;
    camera.Snap = 1;
    port_freeCameraFrame(&camera); /* the state of the case before */
    camera.Snap = 0;
    frame(-yaw, 0, 0);
    frame(0, 15, 0);
}

static void check(int good, const char *what, f32 theta, f32 yaw) {
    if (!good) {
        fprintf(stderr, "camera_behind: %s (player %g, view %g: angle %g, eye %g, distance %g)\n", what, theta, yaw,
                camera.CameraAngle, camera.eye.y, hypotf(camera.eye.x, camera.eye.z));
        failures++;
    }
}

static int behind(f32 theta, f32 room) {
    return fabsf(math_angleDiff(camera.CameraAngle, theta - 180.0f)) <= room;
}

int main(void) {
    f32 theta, turn, height, step = 0.0f;
    int i, input, longest = 0;
    for (theta = 0.0f; theta < 360.0f; theta += 30.0f) {
        for (turn = -180.0f; turn < 180.0f; turn += 30.0f) {
            const f32 yaw = theta + 180.0f + turn;
            /* Input 1 comes in the frame of the press alone, input 2 in each frame until the turn has ended. */
            for (input = 0; input < 3; input++) {
                const f32 move = input == 2 ? 3.0f : 0.0f;
                start(theta, yaw);
                height = camera.height;
                check(camera.eye.y < 100.0f && fabsf(math_angleDiff(camera.CameraAngle, yaw)) < 0.1f, "the held view", theta, yaw);
                frame(input ? 0.05f : 0.0f, 0, 1);
                check(camera.eye.y == height, "the game's height from the press on", theta, yaw);
                for (i = 0; i < 60 && !behind(theta, 2.0f); i++) {
                    frame(move, move, 0);
                    check(camera.eye.y == height, "the look input waits for the turn", theta, yaw);
                }
                check(behind(theta, 2.0f), "a short press puts the camera behind the player", theta, yaw);
                longest = i > longest ? i : longest;
                frame(10, 0, 0);
                step = frame(10, 0, 0);
                check(fabsf(step + 10.0f) < 0.1f && !camera.DoingAlignBehind, "the look input after the turn", theta, yaw);
            }
            /* A long press locks the camera behind the player, at another distance and height. */
            start(theta, yaw);
            height = camera.height;
            for (i = 0; i < 200; i++) frame(3, 3, i ? 2 : 1);
            check(behind(theta, 0.1f) && camera.LockedBehind && camera.height == 150.0f && camera.eye.y == 150.0f,
                  "the button holds the camera there", theta, yaw);
            frame(3, 0, 0);
            check(!camera.LockedBehind && camera.height == height, "the game's own height is back after it", theta, yaw);
        }
    }
    /* The player walks: the game ends its turn at the release, so the look input is back too. */
    start(0, 0);
    camera.CharMoved = 1;
    frame(3, 0, 1);
    frame(3, 0, 0);
    step = frame(3, 0, 0);
    check(fabsf(step + 3.0f) < 0.1f, "no wait while the player walks", 0, 0);
    /* A cutscene, an aim or a new level ends the wait. */
    start(0, 90);
    frame(3, 0, 1);
    camera.Snap = 1;
    frame(0, 0, 0);
    camera.Snap = 0;
    camera.DoingAlignBehind = 1;
    step = frame(3, 0, 0);
    check(fabsf(step + 3.0f) < 0.1f, "no wait after the start of a camera", 0, 90);
    /* A turn that never ends, because the player turns to and fro: the look input comes back after a time. */
    start(10, 90);
    frame(3, 0, 1);
    for (i = 0; i < 50; i++) {
        actor.theta = i & 1 ? 10.0f : 170.0f;
        step = frame(3, 0, 0);
    }
    check(fabsf(step + 3.0f) < 0.1f, "no wait without an end", 0, 0);
    printf("camera_behind: the longest turn takes %d frames, %d failures\n", longest, failures);
    return failures != 0;
}
