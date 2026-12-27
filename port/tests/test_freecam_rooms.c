/* The free camera (port/src/play/play_freecam.c) in random rooms: steps, blocks, low walls, side walls, ceilings, edges and
   water, with constant input. The room is a list of boxes. The C turn is the game's own (camera_updateManualOrbit), and
   collide() is a model of camera_collide. Each rule has a letter, and main prints how often it broke:
   a: in a look up the view never turns down, and in a look down never up    b: without input the camera comes to rest
   c: after a look away and back the distance is there again    d: input moves the view, or something stands in the way
   e: a C turn turns the view    f: a slow look has no jump
   Then the player walks and turns in rooms with doors, posts, low ceilings, corners, steps, crates, stairs and corridors, also with
   the camera's wide box of a few places:
   g: the eye is never in a solid    h: the player is not hidden for more than 2 pictures
   i: without a turn, the view does not swing to the left and right    j: no view nearer than 30 stays, but for the wide box
   Two exceptions are the game's own, and they are counted apart, with their largest step. With a wall less than 48 behind the
   player, or 30 more where the camera's box counts, camera_collide holds the eye nearer than this file puts it. A beam up to
   the sky is no such wall. And with less than 107 between the ground and the ceiling, the box has almost no place. Rules h and
   i do not count while camera_collide moves the box along a post or a corner.
   A large run is "test_freecam_rooms -1 40000". */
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

#define DEG (3.14159265f / 180.0f)
#define FAR 9000.0f
#define NONE (-10000.0f)

u8 gPlayerChannels[4] = {0, 1, 2, 3}, gFrameRateDivider, gSpawnCutsceneActive, gCutsceneStates[2];
s32 gFrameTicks = 2;
f32 gFrameDelta = 1.0f;
void camera_updateManualOrbit(Camera *camera);

typedef struct { f32 low[3], high[3]; } Box;
static Box boxes[8];
static int count, broken[10], verbose, beam, thin, forced[4], passing, narrow, slid, asked, most;
static f32 step[4], boxWidth = 30.0f, boxHeight = 60.0f, tripod = 370.0f;
static long long total, pictures, held_, beams[2];
static f32 faced; /* the direction before camera_collide */
static f32 look[2], water;
static f32 lean, foot; /* a wall that leans over the player: solid where z + lean * y is more than foot */
static unsigned seed;
static const char *story;
static unsigned room;

static f32 between(f32 value, f32 low, f32 high) { return fminf(fmaxf(value, low), high); }
static f32 pick(f32 low, f32 high) {
    seed = seed * 1664525u + 1013904223u;
    return low + (high - low) * (f32)(seed >> 8) / 16777216.0f;
}

unsigned port_lookFeatures(void) { return PORT_LOOK_CAMERA; }
void port_lookAngle(int port, s32 ticks, unsigned owner, f32 angle[2]) {
    (void)port, (void)ticks, (void)owner;
    memcpy(angle, look, sizeof(look));
}
unsigned port_lookOwner(const Camera *camera) { return port_freeCameraTakes(camera) ? PORT_LOOK_CAMERA : 0; }
void port_sideTurned(int player, float right, float up) { (void)player, (void)right, (void)up; }
static int cuts;
void port_sideCut(int player) { (void)player, cuts++; }
void wide_reserveSky(void) {}
f32 math_angleDiff(f32 from, f32 to) { return remainderf(to - from, 360.0f); }
void math_normalizeDegrees(f32 *angle) { *angle = fmodf(fmodf(*angle, 360.0f) + 360.0f, 360.0f); }
void math_rotateAroundY(Vec3f *from, Vec3f *around, f32 angle, Vec3f *to) {
    const f32 x = from->x - around->x, z = from->z - around->z;
    to->x = cosf(angle * DEG) * x + sinf(angle * DEG) * z + around->x;
    to->z = -sinf(angle * DEG) * x + cosf(angle * DEG) * z + around->z;
}

/* The nearest side of a box on the way from AT along WAY. AXIS gets the direction of that side. */
static f32 cast(const f32 at[3], const f32 way[3], int *axis) {
    f32 best = 1e9f;
    int b, i;
    for (b = 0; b < count; b++) {
        f32 in = 0.0f, out = 1e9f;
        int side = -1;
        for (i = 0; i < 3; i++) {
            f32 near, far;
            if (fabsf(way[i]) < 1e-6f) {
                if (at[i] <= boxes[b].low[i] || at[i] >= boxes[b].high[i]) out = -1.0f;
                continue;
            }
            near = ((way[i] > 0.0f ? boxes[b].low[i] : boxes[b].high[i]) - at[i]) / way[i];
            far = ((way[i] > 0.0f ? boxes[b].high[i] : boxes[b].low[i]) - at[i]) / way[i];
            if (near > in) in = near, side = i;
            out = fminf(out, far);
        }
        if (side >= 0 && in < out && in < best) best = in, *axis = side;
    }
    return best;
}

s32 collision_castRayWorld(f32 x, f32 y, f32 z, f32 dx, f32 dy, f32 dz, void *entry, CollisionTri *tri, f32 *hitX, f32 *hitY,
                           f32 *hitZ, f32 *distance, s32 *object, s32 *surface, f32 longest) {
    static const CollisionTri sides[3] = {{{{0, 0, 0}, {0, 0, 9}, {0, 9, 0}}}, {{{0, 0, 0}, {0, 0, 9}, {9, 0, 0}}},
                                          {{{0, 0, 0}, {0, 9, 0}, {9, 0, 0}}}};
    const f32 at[3] = {x, y, z}, way[3] = {dx, dy, dz};
    int axis = 1;
    f32 best = cast(at, way, &axis);
    asked++;
    (void)entry, (void)object, (void)surface;
    if (water != NONE && dy * (water - y) > 0.0f && (water - y) / dy < best) best = (water - y) / dy, axis = 1;
    if (lean > 0.0f && dz + lean * dy > 0.0f && foot > z + lean * y && (foot - z - lean * y) / (dz + lean * dy) < best) {
        best = (foot - z - lean * y) / (dz + lean * dy), axis = 3;
    }
    if (best > longest) return 0;
    if (axis == 3) {
        const CollisionTri wall = {{{0, 0, 0}, {90, 0, 0}, {0, 90, -90.0f * lean}}};
        *tri = wall;
    } else {
        *tri = sides[axis];
    }
    *distance = best;
    *hitX = x + dx * best, *hitY = y + dy * best, *hitZ = z + dz * best;
    return 1;
}

static f32 floorAt(f32 x, f32 y, f32 z) {
    f32 best = NONE;
    int b;
    for (b = 0; b < count; b++) {
        if (x > boxes[b].low[0] && x < boxes[b].high[0] && z > boxes[b].low[2] && z < boxes[b].high[2] && boxes[b].high[1] <= y) {
            best = fmaxf(best, boxes[b].high[1]);
        }
    }
    return best;
}
static f32 roofAt(f32 x, f32 y, f32 z) {
    f32 best = 1e9f;
    int b;
    for (b = 0; b < count; b++) {
        if (x > boxes[b].low[0] && x < boxes[b].high[0] && z > boxes[b].low[2] && z < boxes[b].high[2] && boxes[b].low[1] >= y) {
            best = fminf(best, boxes[b].low[1]);
        }
    }
    return best;
}
void collision_findFloorInRange(void **tri, Vec3s *vertices, f32 *floorY, f32 *waterY, u32 *flags, s16 *type, f32 x, f32 y,
                                f32 z, f32 from, u16 group, Actor *actor, f32 least, f32 most) {
    (void)tri, (void)vertices, (void)flags, (void)type, (void)from, (void)group, (void)actor, (void)least, (void)most;
    asked++;
    *floorY = floorAt(x, y + 50.0f, z); /* as in the game: also a floor up to 50 above, and any floor if there is no other */
    if (*floorY == NONE) *floorY = floorAt(x, 1e9f, z);
    *waterY = water;
}

static Camera camera;
static Actor actor;
static ActorCtl control;
static OSContPad pad;

void __real_camera_updateFollow(Camera *c) {
    c->eye.x = c->target.x + c->IdealTripodMagnitude * sinf(c->CameraAngleRad);
    c->eye.z = c->target.z + c->IdealTripodMagnitude * cosf(c->CameraAngleRad);
}
void __real_camera_easeHeight(Camera *c) { c->eye.y = c->baseY + c->height; }
void __wrap_camera_updateFollow(Camera *camera);
void __wrap_camera_easeHeight(Camera *camera);
/* The camera's box is 30 to each side and 60 up. The game moves it from prevEye to the eye. A wall or a beam on the way moves it
   out to the side, and a ceiling moves it down. */
void __real_camera_collide(Camera *c) {
    const f32 wide = c->wallProbeWidth, tall = c->wallProbeHeight;
    int turn, b, i;
    for (turn = 0; turn < 3; turn++) {
        for (b = 0; b < count; b++) {
            f32 *eye[3], from[3], least = 1e9f, place = 0.0f;
            int axis = -1;
            eye[0] = &c->eye.x, eye[1] = &c->eye.y, eye[2] = &c->eye.z;
            from[0] = c->prevEye.x, from[1] = c->prevEye.y, from[2] = c->prevEye.z;
            if (c->eye.y + tall <= boxes[b].low[1] || c->eye.y >= boxes[b].high[1]) continue;
            if (c->eye.x <= boxes[b].low[0] - wide || c->eye.x >= boxes[b].high[0] + wide) continue;
            if (c->eye.z <= boxes[b].low[2] - wide || c->eye.z >= boxes[b].high[2] + wide) continue;
            for (i = 0; i < 3; i += 2) { /* out on the side where the way began */
                const f32 low = boxes[b].low[i] - wide, high = boxes[b].high[i] + wide;
                const f32 to = from[i] < (low + high) / 2 ? low : high;
                const int before = from[i] <= boxes[b].low[i] || from[i] >= boxes[b].high[i];
                if (before && fabsf(*eye[i] - to) < least) least = fabsf(*eye[i] - to), axis = i, place = to;
            }
            if (axis >= 0) *eye[axis] = place;
            else if (c->eye.y < boxes[b].low[1]) c->eye.y = boxes[b].low[1] - tall;
        }
    }
    if (lean > 0.0f) c->eye.z = fminf(c->eye.z, foot - lean * (c->eye.y + tall) - wide);
}
/* The first form of the free camera had no such wrapper. */
void __wrap_camera_collide(Camera *camera) __attribute__((weak));

static f32 pitch(void) {
    return atan2f(camera.eye.y - camera.target.y, hypotf(camera.eye.x - camera.target.x, camera.eye.z - camera.target.z)) / DEG;
}
static f32 away(void) { return hypotf(camera.eye.x - camera.target.x, camera.eye.z - camera.target.z); }

static void angles(void) {
    camera.CameraAngleRad = atan2f(camera.eye.x - camera.target.x, camera.eye.z - camera.target.z);
    camera.CameraAngle = camera.CameraAngleRad / DEG;
    math_normalizeDegrees(&camera.CameraAngle);
}

/* Whether the camera's box meets something on its whole way, from the place where camera_collide begins to the eye. */
static int meets(void) {
    int i, b;
    for (i = 0; i <= 8; i++) {
        const f32 part = (f32)i / 8.0f, x = camera.prevEye.x + part * (camera.eye.x - camera.prevEye.x),
                  y = camera.prevEye.y + part * (camera.eye.y - camera.prevEye.y), z = camera.prevEye.z + part * (camera.eye.z - camera.prevEye.z);
        for (b = 0; b < count; b++) {
            if (x > boxes[b].low[0] - boxWidth && x < boxes[b].high[0] + boxWidth && z > boxes[b].low[2] - boxWidth &&
                z < boxes[b].high[2] + boxWidth && y + boxHeight > boxes[b].low[1] && y < boxes[b].high[1]) {
                return 1;
            }
        }
    }
    return 0;
}

/* One picture in the order of camera_update. */
static void frame(f32 right, f32 up, int buttons) {
    const int near = away() < 47.9f;
    camera.prevEye = camera.eye; /* camera_update */
    asked = 0;
    look[0] = right, look[1] = up;
    pad.button = (u16)buttons;
    port_freeCameraFrame(&camera);
    port_freeCameraFollow(&camera);
    __wrap_camera_updateFollow(&camera);
    __wrap_camera_easeHeight(&camera);
    camera.eye.y = fmaxf(camera.eye.y, camera.floorY + 40.0f);
    camera_updateManualOrbit(&camera);
    angles();
    const f32 x = camera.eye.x, z = camera.eye.z;
    faced = camera.CameraAngle;
    held_ += meets();
    if (__wrap_camera_collide) __wrap_camera_collide(&camera);
    else __real_camera_collide(&camera);
    slid = hypotf(camera.eye.x - x, camera.eye.z - z) > 1.0f ? 4 : slid - (slid > 0);
    total += asked, pictures++;
    if (asked > most) most = asked;
    camera.floorY = fmaxf(floorAt(camera.eye.x, camera.eye.y, camera.eye.z), water);
    angles();
    /* The game's own exception: with a wall less than 48 behind the player, camera_collide holds the eye nearer than this file
       puts it, and lets go where the eye passes the top of that wall. */
    /* The other one: the camera's box does not fit between the ground and the ceiling. */
    narrow -= narrow > 0;
    if (roofAt(camera.eye.x, camera.eye.y, camera.eye.z) - fmaxf(floorAt(camera.eye.x, camera.eye.y, camera.eye.z), water) <
        camera.wallProbeHeight + 47.0f) {
        narrow = 6;
    }
    passing = near != (away() < 47.9f) ? 5 : passing - (passing > 0);
    if (verbose) {
        printf("  %6.2f  seen %6.2f  distance %6.1f  height %6.1f  yaw %6.1f\n", up, pitch(), away(), camera.eye.y, camera.CameraAngle);
    }
}

static void box(f32 x0, f32 x1, f32 y0, f32 y1, f32 z0, f32 z1) {
    const Box made = {{x0, y0, z0}, {x1, y1, z1}};
    boxes[count++] = made;
}

/* The player stands at 0/0 on a floor of height 0. The eye is behind him, at +z. */
static void begin(f32 tall, f32 ceiling, f32 yaw) {
    memset(&camera, 0, sizeof(camera));
    memset(&actor, 0, sizeof(actor));
    memset(&control, 0, sizeof(control));
    camera.mv = &control, camera.CharPtr = &actor, camera.PadPtr = &pad;
    control.height = 100;
    actor.ceilingY = ceiling;
    camera.Mode = 1;
    camera.wallProbeWidth = boxWidth;
    camera.wallProbeHeight = boxHeight;
    camera.AvailableModes = 0xe;
    camera.SHitsPIPOutXZ = -1.0f;
    camera.IdealTripodMagnitude = tripod;
    camera.height = 185.0f;
    camera.waterY = water;
    camera.target.y = tall;
    camera.CameraAngle = yaw;
    camera.CameraAngleRad = yaw * DEG;
    camera.eye.y = 185.0f;
    camera.eye.x = 370.0f * sinf(yaw * DEG);
    camera.eye.z = 370.0f * cosf(yaw * DEG);
    camera.LockedCameraAngle = 999.0f;
    camera.LockedCamAngleK = 1.0f;
    camera.Snap = 1;
    port_freeCameraFrame(&camera); /* the state of the case before */
    camera.Snap = 0;
    frame(0, 0.001f, 0);
}

static void fail(int rule, const char *what, f32 one, f32 two) {
    if ((narrow || ((!beam || thin) && (passing || away() < 47.9f))) && (rule == 0 || rule == 5)) {
        const int kind = narrow ? 2 : passing ? 1 : 0;
        forced[kind]++;
        step[kind] = fmaxf(step[kind], fabsf(two - one));
        return;
    }
    if (slid && (rule == 7 || rule == 8)) {
        forced[3]++;
        return;
    }
    beams[0] += beam;
    if (broken[rule]++ < 3 || verbose) {
        printf("%c room %u, %s: %s (%g, %g), seen %g, distance %g\n", 'a' + rule, room, story, what, one, two, pitch(), away());
    }
}

/* Nothing is in the way of a view at this pitch: free to all sides of the camera's box, and high above the ground. */
static int open_(f32 at) {
    int side, axis;
    f32 far;
    for (side = -1; side <= 1; side++) {
        const f32 x = 40.0f * (f32)side * cosf(camera.CameraAngleRad), z = -40.0f * (f32)side * sinf(camera.CameraAngleRad);
        const f32 from[3] = {x, camera.target.y, z}, way[3] = {sinf(camera.CameraAngleRad) * cosf(at * DEG), sinf(at * DEG),
                                                               cosf(camera.CameraAngleRad) * cosf(at * DEG)};
        const f32 head[3] = {x, camera.target.y + camera.wallProbeHeight + 2.0f, z};
        if (cast(from, way, &axis) < 480.0f || cast(head, way, &axis) < 480.0f) return 0;
        for (far = 40.0f; far < 420.0f; far += 10.0f) {
            const f32 y = camera.target.y + far * tanf(at * DEG);
            if (y < fmaxf(floorAt(x + far * way[0] / cosf(at * DEG), y + 60, z + far * way[2] / cosf(at * DEG)), water) + 42) return 0;
            if (y > actor.ceilingY - camera.wallProbeHeight - 2) return 0;
        }
    }
    return 1;
}

/* A look of UP degrees in each picture. */
static void looks(f32 up, int pictures) {
    int i, still = 0;
    for (i = 0; i < pictures; i++) {
        const f32 before = pitch();
        frame(0, up, 0);
        if ((pitch() - before) * (up > 0 ? 1.0f : -1.0f) > 1.0f) fail(0, up > 0 ? "a look up turned down" : "a look down turned up", before, pitch());
        if (fabsf(up) <= 1.0f && fabsf(pitch() - before) > 6.5f) fail(5, "a jump in a slow look", before, pitch());
        still = fabsf(pitch() - before) < 0.02f ? still + 1 : 0;
        if (still == 10) {
            const f32 next = pitch() - (up > 0 ? 2.0f : -2.0f);
            if (next > -35.0f && next < 65.0f && open_(next)) fail(3, up > 0 ? "a look up stands still" : "a look down stands still", up, next);
        }
    }
}

static void rests(void) {
    f32 low = 1e9f, high = -1e9f, near = 1e9f, far = 0.0f;
    int i;
    for (i = 0; i < 30; i++) frame(0, 0, 0);
    for (i = 0; i < 20; i++) {
        frame(0, 0, 0);
        low = fminf(low, pitch()), high = fmaxf(high, pitch());
        near = fminf(near, away()), far = fmaxf(far, away());
    }
    if (high - low > 0.5f) fail(1, "the view does not rest", low, high);
    if (far - near > 12.0f) fail(1, "the distance does not rest", near, far);
}

/* The view goes to a pitch and rests there. */
static void goes(f32 to) {
    int i;
    for (i = 0; i < 200 && fabsf(pitch() - to) > 0.05f; i++) frame(0, between(pitch() - to, -1.0f, 1.0f), 0);
    for (i = 0; i < 90; i++) frame(0, 0, 0);
}

static void rooms(int number) {
    static const f32 speeds[] = {0.25f, 0.5f, 1.0f, 1.0f, 2.0f, 6.0f};
    char text[200];
    f32 ceiling, speed, tall, height, held, far, yaw;
    int kind, i;
    count = 0;
    room = (unsigned)number;
    seed = (unsigned)number * 2654435761u + 7u;
    for (i = 0; i < 4; i++) pick(0, 1);
    kind = number % 10;
    beam = kind == 9, thin = 0;
    beams[1] += beam;
    water = NONE;
    ceiling = 20000.0f;
    height = pick(10, 260);
    far = pick(40, 330);
    if (kind == 1) box(-FAR, FAR, -9000, 0, -FAR, far); /* the edge of a high place */
    else box(-FAR, FAR, -9000, 0, -FAR, FAR);
    if (kind == 2 || kind == 8) box(-FAR, FAR, 0, height = pick(4, 60), far, FAR); /* a step */
    if (kind == 3) box(-FAR, FAR, 0, height, far, FAR);                            /* a block, or a wall */
    if (kind == 4) box(-FAR, FAR, 0, height, far, far + 12);                       /* a low wall */
    if (kind == 5) box(-FAR, FAR, 0, 3000, far, FAR);
    if (kind == 5 || kind == 6) box(pick(38, 160), FAR, 0, 3000, -FAR, FAR);       /* a side wall */
    if (kind == 7) water = pick(10, 90);
    if (kind == 8 || pick(0, 1) < 0.25f) box(-FAR, FAR, ceiling = pick(115, 420), 9000, -FAR, FAR);
    if (kind == 9) { /* a beam up to the sky, or a thin roof that the eye can be above */
        thin = number / 10 % 2; /* the free camera can miss a plank that is narrower than the camera's box */
        const f32 end = far + pick(thin ? 60 : 12, 200);
        height = pick(120, 400);
        box(-FAR, FAR, height, thin ? height + pick(5, 30) : 3000, far, end);
    }
    tall = kind == 7 ? fmaxf(pick(45, 110), water - 50) : pick(45, 110);
    yaw = pick(-60, 60);
    speed = speeds[(int)pick(0, 5.99f)];
    snprintf(text, sizeof(text), "kind %d, far %.0f, height %.0f, ceiling %.0f, water %.0f, tall %.0f, yaw %.0f, speed %g", kind, far,
             height, ceiling, water, tall, yaw, speed);
    story = text;
    begin(tall, ceiling, yaw);
    rests();
    goes(held = pick(0, 45));
    held = pitch();
    far = away();
    looks(speed, (int)(110 / speed));
    rests();
    looks(-speed, (int)(110 / speed));
    rests();
    looks(speed, (int)(40 / speed));
    rests();
    goes(held);
    /* Beside a wall the view keeps its turn to the side up to 5 degrees, which can change the distance there. */
    if (kind == 5 && far < 100.0f && away() > 0.75f * far && away() < 1.33f * far) far = away();
    if (fabsf(pitch() - held) < 0.2f && far > 47.0f && away() > 47.0f && (away() < 0.9f * far || away() > 1.1f * far)) {
        const f32 back = away();
        /* At the edge of a step, a part of a degree decides. */
        goes(held + 0.3f);
        if (away() < 0.9f * far || away() > 1.1f * far) {
            goes(held - 0.3f);
            if (away() < 0.9f * far || away() > 1.1f * far) fail(2, "another distance after a look away", far, back);
        }
    }
    /* C-right and C-left, from a high view and from a low one. */
    for (i = 0; i < 4; i++) {
        f32 turned = 0.0f;
        int k;
        goes(i < 2 ? 60.0f : 0.0f);
        for (k = 0; k < 40; k++) {
            const f32 before = camera.CameraAngle;
            frame(0, 0, i & 1 ? 1 : 2);
            turned += math_angleDiff(before, camera.CameraAngle);
        }
        for (k = 0; k < 40; k++) {
            const f32 before = camera.CameraAngle;
            frame(0, 0, 0);
            turned += math_angleDiff(before, camera.CameraAngle);
        }
        /* The game's own turn in the open is about 130 degrees. A wall can take some of it. */
        if ((i & 1 ? turned : -turned) < 90.0f) fail(4, "a C turn", turned, camera.CameraAngle);
        rests();
    }
}

static int solid(void) {
    const f32 at[3] = {camera.eye.x, camera.eye.y, camera.eye.z};
    int b, i;
    for (b = 0; b < count; b++) {
        for (i = 0; i < 3 && at[i] > boxes[b].low[i] + 1.0f && at[i] < boxes[b].high[i] - 1.0f;) i++;
        if (i == 3) return 1;
    }
    return 0;
}

static int hidden(void) {
    const f32 at[3] = {camera.target.x, camera.target.y, camera.target.z};
    const f32 way[3] = {camera.eye.x - at[0], camera.eye.y - at[1], camera.eye.z - at[2]};
    int axis;
    return cast(at, way, &axis) < 0.98f;
}

enum { DOOR, POST, SOFFIT, CORNER, SHELF, CRATE, STAIRS, CORRIDOR };

static const char *place_(int kind) {
    static char text[120];
    const f32 far = pick(62, 320);
    f32 high = 0.0f, wide = 0.0f;
    int i;
    count = 0;
    water = NONE;
    beam = thin = 0;
    box(-FAR, FAR, -9000, 0, -FAR, FAR);
    if (kind == DOOR) {
        high = pick(130, 260), wide = pick(45, 120);
        box(-FAR, -wide, 0, 3000, far, far + 30), box(wide, FAR, 0, 3000, far, far + 30), box(-wide, wide, high, 3000, far, far + 30);
    } else if (kind == POST) {
        wide = pick(-60, 60);
        box(wide - 15, wide + 15, 0, 3000, far, far + 30);
    } else if (kind == SOFFIT) {
        box(-FAR, FAR, high = pick(130, 330), 9000, far, FAR);
    } else if (kind == CORNER) {
        box(-FAR, FAR, 0, 3000, far, FAR), box(wide = pick(62, 200), FAR, 0, 3000, -FAR, FAR);
    } else if (kind == SHELF) {
        high = pick(20, 200);
        box(-FAR, FAR, 0, high, far, FAR), box(-FAR, FAR, high + pick(110, 300), 9000, far, FAR);
    } else if (kind == CRATE) {
        high = pick(20, 140), wide = pick(30, 120);
        box(-wide, wide, 0, high, far, far + wide);
    } else if (kind == STAIRS) {
        high = pick(20, 140);
        for (i = 0; i < 4; i++) box(-FAR, FAR, 0, high * (f32)(i + 1) / 4.0f, far + 40.0f * (f32)i, i == 3 ? FAR : far + 40.0f * (f32)(i + 1));
    } else {
        box(wide = pick(62, 130), FAR, 0, 3000, -FAR, FAR), box(-FAR, -pick(62, 130), 0, 3000, -FAR, FAR);
        if (pick(0, 1) < 0.5f) box(-FAR, FAR, high = pick(220, 420), 9000, -FAR, FAR);
    }
    snprintf(text, sizeof(text), "walk, kind %d, far %.0f, height %.0f, width %.0f, box %.0f", kind, far, high, wide, boxWidth);
    return text;
}

/* A step of the player, who stays 58 from what stands in the way. */
static void walks(f32 way, f32 speed) {
    const f32 x = camera.target.x + speed * sinf(way), z = camera.target.z + speed * cosf(way);
    int b;
    for (b = 1; b < count; b++) {
        if (x > boxes[b].low[0] - 58 && x < boxes[b].high[0] + 58 && z > boxes[b].low[2] - 58 && z < boxes[b].high[2] + 58 &&
            boxes[b].high[1] > 5 && boxes[b].low[1] < 120) {
            return;
        }
    }
    camera.eye.x += x - camera.target.x, camera.eye.z += z - camera.target.z;
    camera.target.x = x, camera.target.z = z;
    actor.ceilingY = fminf(roofAt(x, 1, z), 20000.0f);
}

static long long close_, moved, jumps;
static f32 largest;
static void walk(int number) {
    /* Look slowly up and down, turn, walk fast and slowly, turn fast, look fast. */
    static const f32 speeds[6] = {0.0f, 0.0f, 8.0f, 2.0f, 0.0f, 0.0f};
    int act, i;
    room = (unsigned)number;
    for (act = 0; act < 6; act++) {
        f32 last[3] = {0}, tall, yaw, speed, way, before, high;
        int hide = 0, near = 0;
        seed = (unsigned)number * 2654435761u + 99u;
        for (i = 0; i < 4; i++) pick(0, 1);
        story = place_(number % 8);
        tall = pick(55, 110), yaw = pick(-70, 70), speed = pick(0.3f, 4), way = pick(0, 6.28f);
        begin(tall, fminf(roofAt(0, 1, 0), 20000.0f), yaw);
        for (i = 0; i < 20; i++) frame(0, 0, 0);
        goes(pick(-30, 60));
        before = camera.CameraAngle, high = pitch();
        for (i = 0; i < 180; i++) {
            const int moves = i < 140;
            const f32 right = !moves ? 0.0f : act == 1 ? speed : act == 4 ? 12.0f : 0.0f;
            const f32 up = !moves ? 0.0f : act == 0 ? (i < 70 ? speed : -speed) / 2 : act == 5 ? (i < 35 ? -6.0f : 6.0f) : 0.0f;
            if (moves) walks(way, speeds[act]);
            frame(right, up, 0);
            moved++;
            close_ += away() < 30.0f;
            if (solid()) fail(6, "the eye in a solid", camera.eye.y, camera.target.y);
            high = fabsf(pitch() - high) - fabsf(right) - fabsf(up);
            jumps += high > 6.5f;
            largest = fmaxf(largest, high);
            high = pitch();
            hide = hidden() ? hide + 1 : 0;
            if (hide == 3) fail(7, "the player is hidden", (f32)act, (f32)i);
            near = !moves && away() < 30.0f ? near + 1 : 0;
            if (near == 30 && boxWidth < 60.0f) fail(9, "a near view that stays", (f32)act, (f32)i);
            last[0] = last[1], last[1] = last[2], last[2] = math_angleDiff(before, camera.CameraAngle);
            before = camera.CameraAngle;
            if (right == 0.0f && last[0] * last[1] < 0.0f && last[1] * last[2] < 0.0f &&
                fminf(fminf(fabsf(last[0]), fabsf(last[1])), fabsf(last[2])) > 1.5f) {
                fail(8, "the view swings", (f32)act, (f32)i);
            }
        }
    }
}

/* How steady the walks were. More than these numbers is a fault, for the 3,000 rooms that the test runs. */
static int measured(const char *size, int near, int steps, f32 step_) {
    const int bad = moved < 2000000 && (close_ > near || jumps > steps || largest > step_);
    printf("freecam_rooms: walks, box %s: %lld pictures, %lld nearer than 30, %lld steps above 6.5 degrees (largest %.1f), the box met something "
           "in %lld%s\n", size, moved, close_, jumps, largest, held_, bad ? ": WORSE" : "");
    close_ = moved = jumps = held_ = 0, largest = 0.0f;
    return bad;
}

/* Fixed places. Each of them once broke a rule. */
static int faults;
static void room_(f32 tall, f32 ceiling, f32 yaw, f32 to) {
    int i;
    begin(tall, ceiling, yaw);
    for (i = 0; i < 20; i++) frame(0, 0, 0);
    goes(to);
}
static void empty(void) {
    count = 0, water = NONE, beam = thin = 0, boxWidth = 30.0f, boxHeight = 60.0f, tripod = 530.0f;
    box(-FAR, FAR, -9000, 0, -FAR, FAR);
}
static void check(int good, const char *what, f32 seen) {
    if (!good) printf("freecam_rooms: %s (%.2f)\n", what, seen), faults++;
}
static void waits(int pictures) {
    while (pictures-- > 0) frame(0, 0, 0);
}
static f32 from(f32 yaw) {
    return fabsf(math_angleDiff(yaw, camera.CameraAngle));
}

/* Conker walks as the left stick says, and his way counts from the view, as in the game. STICK 0 is toward the camera. He comes
   as near as STAY to a wall and slides along it. */
static int blocked(f32 x, f32 z, f32 stay) {
    int b;
    for (b = 1; b < count; b++) {
        if (x > boxes[b].low[0] - stay && x < boxes[b].high[0] + stay && z > boxes[b].low[2] - stay && z < boxes[b].high[2] + stay) return 1;
    }
    return 0;
}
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
static int held; /* C buttons in the walk */
static void steersAndTurns(f32 stick, f32 stay, f32 turn) {
    pad.stick_x = (s8)(70.0f * sinf(stick * DEG)), pad.stick_y = (s8)(-70.0f * cosf(stick * DEG));
    const f32 way = (walkingBy(&camera, &actor) + stick) * DEG;
    const f32 fromX = camera.target.x, fromZ = camera.target.z, x = fromX + 9.0f * sinf(way), z = fromZ + 9.0f * cosf(way);
    if (!blocked(x, fromZ, stay)) camera.target.x = x;
    if (!blocked(camera.target.x, z, stay)) camera.target.z = z;
    camera.eye.x += camera.target.x - fromX, camera.eye.z += camera.target.z - fromZ;
    camera.CharMoved = hypotf(camera.target.x - fromX, camera.target.z - fromZ) > 0.5f;
    frame(turn, 0, held);
    blend(&camera);
}
static void steers(f32 stick, f32 stay) {
    steersAndTurns(stick, stay, 0);
}
static void closedLoop(int corners) {
    static const f32 sticks[6] = {0, 30, -30, 90, -90, 60}, stays[3] = {24, 34, 58};
    int kind, k, i, all = 0, steps = 0, back = 0, near = 0, head = 0, apart = 0;
    f32 largest_ = 0.0f, off;
    for (kind = 0; kind < 4; kind++) {
        for (k = 0; k < 18; k++) {
            f32 last = 0.0f;
            int since = 99;
            empty();
            if (kind < 3) box(-FAR, FAR, 0, 3000, 300, FAR);
            if (kind == 1 || kind == 3) box(300, FAR, 0, 3000, -FAR, FAR);
            if (kind == 2) box(100, FAR, 0, 3000, -FAR, FAR), box(-FAR, -100, 0, 3000, -FAR, FAR);
            begin(65, 20000, kind == 3 ? 90 : 0);
            waits(20);
            goes(25);
            frame(0.1f, 0, 0);
            for (i = 0; i < 100; i++) {
                const f32 before = camera.CameraAngle;
                f32 step_;
                steers(sticks[k % 6], stays[k / 6]);
                step_ = math_angleDiff(before, camera.CameraAngle);
                largest_ = fmaxf(largest_, fabsf(step_));
                all++, near += away() < 30.0f, head += away() < 12.0f, since++;
                if (fabsf(step_) > 20.0f) {
                    steps++;
                    back += since < 12 && last * step_ < 0.0f;
                    last = step_, since = 0;
                }
            }
            pad.stick_x = pad.stick_y = 0;
        }
    }
    /* A small turn by the player while the wall turns the view. His way goes to the view and does not stop on the way. */
    empty();
    box(-FAR, FAR, 0, 3000, 300, FAR);
    begin(65, 20000, 0);
    waits(20);
    goes(25);
    frame(0.1f, 0, 0);
    for (i = 0; i < 44; i++) steers(15, 34);
    frame(3, 0, 0);
    for (i = 0; i < 40; i++) steers(15, 34);
    off = from(walkingBy(&camera, &actor));
    check(off < 10.0f, "his way stops before it is the view's", off);
    /* A turn at one straight wall. After it, the wall turns the view to the side, and his way goes there once, also if the hand
       shakes a bit after the turn. */
    for (kind = 0; kind < 2; kind++) {
        empty();
        box(-FAR, FAR, 0, 3000, 300, FAR);
        begin(65, 20000, 0);
        waits(20);
        goes(25);
        frame(0.1f, 0, 0);
        for (i = 0; i < 44; i++) steers(50, 34);
        for (i = 0; i < 70; i++) {
            steersAndTurns(50, 34, i < 16 ? 4.0f : kind && i % 5 == 0 ? i / 5 % 2 ? 0.15f : -0.15f : 0.0f);
        }
        off = from(walkingBy(&camera, &actor));
        check(off < 1.0f && fabsf(math_angleDiff(camera.CameraAngle, 12.83f)) > 60.0f, "his way is not the view's after a turn", off);
    }
    /* The same turn ends straight above him in a corner. The view has no direction there, so his way does not take it. */
    empty();
    box(-FAR, FAR, 0, 3000, 300, FAR), box(173, FAR, 0, 3000, -FAR, FAR);
    begin(65, 20000, 0);
    waits(20);
    goes(25);
    frame(0.1f, 0, 0);
    for (i = 0; i < 32; i++) steers(10, 29);
    steersAndTurns(10, 29, -3);
    for (i = 0, k = 0; i < 120; i++) {
        const f32 before = camera.CameraAngle;
        steers(10, 29);
        k += from(before) > 20.0f;
    }
    check(k <= 6, "his way takes the view from straight above him", (f32)k);
    /* The same at random walls: cases in which his way is more than 30 degrees from a view that stands still, for a second. */
    for (k = 0; k < corners; k++) {
        int run = 0, most = 0;
        seed = (unsigned)k * 2654435761u + 977u;
        const f32 stay = k % 2 ? pick(24, 34) : 58, stick = pick(0, 70) * (k % 4 < 2 ? 1 : -1), turn = pick(10, 90) * (k % 8 < 4 ? 1 : -1);
        const int turns = (int)pick(5, 40);
        empty();
        box(-FAR, FAR, 0, 3000, 300, FAR);
        begin(65, 20000, pick(-60, 60));
        waits(20);
        goes(pick(-20, 50));
        frame(0.1f, 0, 0);
        for (i = (int)pick(26, 54); i > 0; i--) steers(stick, stay);
        for (i = 0; i < turns + 180; i++) {
            const f32 before = camera.CameraAngle;
            steersAndTurns(stick, stay, i < turns ? turn / (f32)turns : 0.0f);
            run = i >= turns && from(before) < 0.5f && from(gCameraYawAngle * (360.0f / 65536.0f)) > 30.0f ? run + 1 : 0;
            most = run > most ? run : most;
        }
        apart += most > 30;
    }
    printf("freecam_rooms: random walls: his way stayed apart from a still view after a turn in %d of %d cases\n", apart, corners);
    check(apart * 8 <= corners, "his way stays apart from the view after a turn", (f32)apart);
    /* A small turn in a corner, standing, in the walk or in water, and a hand that keeps turning. His way goes to the view of that moment and not after the view:
       the corner turns the view again because he walks. */
    for (kind = 0; kind < 4; kind++) {
        int turns = 0;
        empty();
        box(-FAR, FAR, 0, 3000, 300, FAR), box(104, FAR, 0, 3000, -FAR, FAR);
        begin(65, 20000, 0);
        waits(20);
        goes(25);
        frame(0.1f, 0, 0);
        for (i = 0; i < 32; i++) steers(0, 24);
        actor.inwater = kind == 2;
        if (kind == 0) {
            frame(-3, 0, 0);
        } else {
            steersAndTurns(0, 24, -3);
        }
        for (i = 0; i < 120; i++) {
            const f32 before = camera.CameraAngle;
            steersAndTurns(0, 24, kind == 3 ? 0.5f : 0.0f);
            turns += fabsf(math_angleDiff(before, camera.CameraAngle)) > 20.0f;
        }
        actor.inwater = 0;
        check(turns <= 2, "his way and the view turn each other in a corner", (f32)turns);
    }
    /* The automatic camera comes back while he walks beside the walls of a corner. */
    for (kind = 0; kind < 60; kind++) {
        int turns = 0;
        const f32 stick = (f32)(kind % 12) * 10.0f - 55.0f;
        empty();
        box(-FAR, FAR, 0, 3000, 300, FAR), box(120 + 60 * (f32)(kind / 12), FAR, 0, 3000, -FAR, FAR);
        begin(65, 20000, 0);
        waits(20);
        goes(25);
        frame(-3, 0, 0);
        for (i = 0; i < 400; i++) {
            const f32 before = camera.CameraAngle;
            steers(stick, 34);
            turns += fabsf(math_angleDiff(before, camera.CameraAngle)) > 20.0f;
        }
        check(turns <= 3, "his way and the view turn each other in the return", (f32)turns);
    }
    /* The same in random corners: 0 the return, 1 water, 2 a hand that keeps turning, 3 a held C button. A few swings are left where
       Conker walks through below the eye: straight above him, a direction means nothing. */
    for (kind = 0; kind < 4; kind++) {
        int cases = 0, most = 0, sum = 0;
        for (k = 0; k < corners; k++) {
            int swings = 0, since = 99;
            f32 last = 0.0f;
            seed = (unsigned)k * 2654435761u + 2187u + (unsigned)kind;
            const int tight = k % 2; /* he walks along the wall close to the corner: there the two turn each other most easily */
            const f32 stay = tight ? pick(24, 34) : 58, side = tight ? pick(95, 220) : pick(90, 450), stick = tight ? pick(-20, 20) : pick(-55, 55);
            const f32 turn = pick(0.1f, 3) * (k % 4 < 2 ? 1 : -1);
            empty();
            box(-FAR, FAR, 0, 3000, 300, FAR), box(side, FAR, 0, 3000, -FAR, FAR);
            begin(65, 20000, pick(-60, 60));
            waits(20);
            goes(pick(-20, 50));
            frame(0.1f, 0, 0);
            for (i = (int)pick(26, 54); i > 0; i--) steers(stick, stay);
            actor.inwater = kind == 1;
            steersAndTurns(stick, stay, pick(-9, 9));
            for (i = 0; i < (kind == 0 ? 300 : 120); i++) {
                const f32 before = camera.CameraAngle;
                f32 step_;
                held = kind == 3 ? k % 4 < 2 ? R_CBUTTONS : L_CBUTTONS : 0;
                steersAndTurns(stick, stay, kind == 2 ? turn : 0.0f);
                step_ = math_angleDiff(before, camera.CameraAngle);
                since++;
                if (fabsf(step_) > 20.0f) {
                    swings += since < 12 && last * step_ < 0.0f;
                    last = step_, since = 0;
                }
            }
            held = 0, actor.inwater = 0;
            sum += swings, cases += swings > 1, most = swings > most ? swings : most;
        }
        printf("freecam_rooms: corners, kind %d: %d with more than one swing to and fro, at most %d, %d in all\n", kind, cases, most, sum);
        check(cases * 100 <= corners && most <= 3, "his way and the view turn each other in random corners", (f32)kind);
    }
    pad.stick_x = pad.stick_y = 0;
    printf("freecam_rooms: walks by the stick: %d pictures, %d turns above 20 degrees (largest %.0f), %d back, %d nearer than 30, %d nearer "
           "than 12\n", all, steps, largest_, back, near, head);
    check(steps <= 20 && back == 0 && head == 0 && near <= 90, "a walk toward the camera turns the view to and fro", (f32)steps);
}

static void places(void) {
    f32 least = 90.0f, lowest = 999.0f, edge, before;
    int i;
    /* A surface behind a wall, 52 above the target. A turn passes the wall. The surface is no ceiling, and the eye stays over
       the head. */
    empty();
    box(-FAR, FAR, 0, 3000, 38, 43), box(-FAR, FAR, 120, 135, 45, 140);
    room_(68, 20000, 180, 57);
    for (i = 0; i < 60; i++) {
        frame(6, 0, 0);
        least = fminf(least, pitch()), lowest = fminf(lowest, camera.eye.y - camera.target.y);
    }
    check(least > 40.0f, "a surface behind a wall turns the view", least);
    check(lowest > 55.0f, "the eye is in the player's head", lowest);
    /* A C turn, and the game's own speed of it runs out for a long time. A hand that shakes at a wall is no turn, so the view
       comes back when the wall is gone. */
    empty();
    begin(70, 20000, 0);
    waits(20);
    for (i = 0; i < 6; i++) frame(0, 0, 1);
    waits(25);
    before = camera.CameraAngle;
    box(-FAR, FAR, 0, 3000, 40, 90);
    waits(60);
    for (i = 0; i < 40; i++) frame(i % 2 ? 0.15f : -0.15f, 0, 0);
    count--;
    waits(120);
    check(from(before) < 1.0f, "a hand that shakes after a C turn takes the side of the wall", from(before));
    /* A hand that goes 3 counts there and 2 and 1 back is no turn either. */
    empty();
    begin(70, 20000, 0);
    waits(20);
    before = camera.CameraAngle;
    box(-FAR, FAR, 0, 3000, 40, 90);
    waits(60);
    for (i = 0; i < 42; i++) frame(i % 3 == 0 ? 0.15f : i % 3 == 1 ? -0.1f : -0.05f, 0, 0);
    count--;
    waits(120);
    check(from(before) < 1.0f, "small turns there and back take the side of the wall", from(before));
    /* A wall of 170 close behind and a ledge. The game moves the eye to over the wall, and the line there is below its top. */
    empty();
    box(-FAR, FAR, 0, 170, 34, 44), box(-FAR, FAR, 195, 225, 66, FAR);
    begin(75, 20000, 68);
    waits(10);
    for (i = 0; i < 10; i++) frame(0, -4, 0);
    for (i = 0, before = 0.0f; i < 120; i++) {
        frame(i < 29 ? 2.35f : 0, 0, 0);
        before += solid();
    }
    check(before == 0.0f, "the eye goes down into the wall", before);
    /* The other side of a wall and a corner is near to this one, and Conker walks. The step is small, but it is a cut. */
    empty();
    box(-FAR, 55.1f, 0, 199.8f, 76.26f, FAR), box(54.52f, FAR, 0, 3000, -FAR, FAR);
    begin(70, 20000, -13.87f);
    waits(6);
    cuts = 0, edge = 0.0f;
    for (i = 0; i < 20; i++) {
        const f32 last = camera.CameraAngle;
        const int marked = cuts;
        if (i > 4 && camera.target.x + 9.08f < 24.52f) camera.target.x += 9.08f;
        if (i > 4 && camera.target.z + 2.19f < 46.26f) camera.target.z += 2.19f;
        frame(0, i < 6 ? -6 : 0, 0);
        if (i > 4 && cuts == marked) edge = fmaxf(edge, from(last));
    }
    check(cuts == 1 && edge < 9.0f, "a change of the side is not marked as a cut", (f32)cuts);
    /* A wall of 155 with a ledge behind it. The view turns past it and looks up and down. */
    empty();
    box(-FAR, FAR, 0, 155, 39, 65), box(-FAR, FAR, 100, 108, 48, FAR);
    begin(69, 20000, -158);
    for (i = 0, before = 0.0f; i < 60; i++) {
        const f32 last = pitch();
        frame(5.93f, i < 30 ? -0.99f : 0.99f, 0);
        before = fmaxf(before, fabsf(pitch() - last));
    }
    check(before < 17.0f, "a ledge behind a wall turns the view", before);
    /* Less than 100 between the ground and the ceiling: no place for the camera's box, but the eye keeps its distance. */
    empty();
    box(-FAR, FAR, 90, 9000, -FAR, FAR);
    room_(55, 90, 0, -10);
    check(away() > 60.0f, "a low room holds the eye near", away());
    /* A turn goes below a thin roof, which stands on a wall. The eye does not come above the roof. */
    lowest = 0.0f;
    for (edge = 0.0f; edge <= 60.0f; edge += 5.0f) {
        empty();
        box(-FAR, edge, 125, 129, 16, FAR), box(-FAR, edge, 0, 125, 38, 45);
        room_(75, 20000, 90, 65);
        for (i = 0; i < 90; i++) {
            frame(1, 0, 0);
            if (hidden() && pitch() < 60.0f) lowest = fmaxf(lowest, camera.eye.y);
        }
    }
    check(lowest < 125.0f, "the eye is above a thin roof, and the player is hidden", lowest);
    /* A ceiling, and a platform below the line. The platform is no ceiling, and the view does not go
       below the target. */
    least = 90.0f;
    for (edge = 5.0f; edge <= 60.0f; edge += 5.0f) {
        empty();
        box(-FAR, edge, 170, 190, 16, FAR), box(-FAR, edge, 85, 95, 47, FAR);
        room_(75, 20000, 90, 65);
        for (i = 0; i < 90; i++) frame(1, 0, 0), least = fminf(least, pitch());
    }
    check(least > 0.0f, "a platform below the line turns the view", least);
    /* A wall close behind the player leans over him, and he turns the view. The wall is no ceiling: lower, the eye would come
       nearer to his head. */
    lowest = 0.0f;
    for (edge = 8.0f; edge <= 60.0f; edge += 4.0f) {
        empty();
        lean = 0.4f, foot = edge + lean * 68.0f;
        begin(68, 20000, 0);
        for (i = 0; i < 30; i++) {
            frame(i & 1 ? 3 : -3, 0, 0);
            lowest = i > 9 ? fmaxf(lowest, pitch()) : lowest;
        }
        lean = 0.0f;
    }
    check(lowest < 75.0f, "a leaning wall counts as a ceiling", lowest);
    /* A hand that shakes after a turn, and after a look. The held direction does not take the shown one. */
    for (i = 0; i < 2; i++) {
        int k;
        empty();
        room_(75, 20000, 0, 20);
        frame(i ? 0 : 3, i ? -3 : 0, 0);
        before = i ? pitch() : camera.CameraAngle;
        box(-FAR, FAR, 0, 3000, i ? 84.0f : 40.0f, 90);
        waits(60);
        for (k = 0; k < 40; k++) frame(i ? 0 : k & 1 ? -0.15f : 0.15f, i ? k & 1 ? 0.05f : -0.05f : 0, 0);
        count--;
        waits(120);
        check(i ? fabsf(pitch() - before) < 0.5f : from(before) < 0.5f, i ? "a shaking look is kept" : "a shaking turn is kept",
              i ? pitch() : from(before));
    }
    /* An exact corner. The view does not change its side without a real turn, and it goes not further than 112 degrees. */
    least = lowest = 0.0f;
    for (edge = 46.0f; edge <= 52.0f; edge += 0.5f) {
        empty();
        box(-FAR, FAR, 0, 3000, edge, 60), box(edge, 60, 0, 3000, -FAR, FAR);
        room_(75, 20000, 45, 20);
        waits(120);
        for (i = 0; i < 260; i++) {
            frame(i % 20 ? 0 : i / 20 % 2 ? 0.2f : -0.2f, 0, 0);
            before = i < 60 ? faced : before; /* the first shakes can find a side where there was none */
            least = fmaxf(least, fabsf(math_angleDiff(faced, before)));
            lowest = fmaxf(lowest, fabsf(math_angleDiff(45, faced)));
        }
    }
    check(least < 6.0f, "the view changes its side in a corner", least);
    check(lowest < 112.5f, "the view goes too far to the side", lowest);
    /* The automatic camera comes back from the side of a wall. */
    empty();
    room_(75, 20000, 0, 20);
    box(-FAR, FAR, 0, 3000, 40, 45);
    waits(90);
    least = from(0), lowest = 0.0f, camera.CharMoved = 1;
    for (i = 0; i < 300; i++) {
        before = faced;
        frame(0, 0, 0);
        lowest = fmaxf(lowest, fabsf(math_angleDiff(before, faced)));
    }
    check(least > 40.0f && lowest < 6.5f, "the return to the automatic camera jumps", lowest);
}

/* A wall close behind Conker and a ledge at another height. The view turns and looks up and down. The camera's box can end in the
   wall for a picture, because its way begins at the last eye where the line has no free part. More than that is a fault. */
static void ledges(int rooms) {
    int number, i, inside = 0, longest = 0;
    for (number = 0; number <= rooms; number++) {
        int stays = 0;
        /* The last one is a room of a larger run in which the eye once stayed in the wall. */
        seed = (unsigned)(number < rooms ? number : 7113) * 2654435761u + 5u;
        for (i = 0; i < 4; i++) pick(0, 1);
        const f32 at = pick(20, 90), high = pick(10, 260), thick = pick(5, 60), edge = at + pick(-10, 60), over = pick(70, 300);
        const f32 slab = pick(4, 40), yaw = pick(-180, 180), turn = pick(-6, 6), up = pick(-4, 4), moves = pick(0, 1), tall = pick(55, 100);
        empty();
        box(-FAR, FAR, 0, high, at, at + thick), box(-FAR, FAR, over, over + slab, edge, edge + pick(20, 300));
        begin(tall, 20000, yaw);
        waits(20);
        goes(pick(-20, 60));
        for (i = 0; i < 120; i++) {
            frame(i < 60 ? turn : 0, moves < 0.5f && i < 60 ? i < 30 ? up : -up : 0, 0);
            stays = solid() ? stays + 1 : 0;
            inside += stays > 0;
            if (stays > longest) longest = stays;
        }
    }
    printf("freecam_rooms: ledges: the eye was in a solid in %d pictures of %d rooms, at most %d in a row\n", inside, rooms, longest);
    check(longest <= 2 && inside <= 5 + rooms / 100, "the eye stays in a wall", (f32)inside);
}

int main(int argc, char **argv) {
    const int only = argc > 1 ? atoi(argv[1]) : -1, all = argc > 2 ? atoi(argv[2]) : 3000;
    int i, sum = 0;
    if (only >= 0) {
        verbose = 1;
        if (argc > 2) {
            if (atoi(argv[2]) == 2) boxWidth = 70.0f, boxHeight = 140.0f, tripod = 600.0f;
            walk(only);
        }
        else rooms(only);
        return 0;
    }
    places();
    closedLoop(all > 3000 ? 10000 : 300);
    ledges(3000);
    tripod = 370.0f; /* for the random rooms */
    sum += faults;
    if (argc > 1 && atoi(argv[1]) == -2) return sum;
    for (i = 0; i < all; i++) rooms(i);
    if (all <= 3000) rooms(5625); /* a room of a larger run that once broke a rule */
    beam = thin = 0;
    printf("freecam_rooms: constant input: the camera's box met something on its way in %lld of %lld pictures, %lld faults in %lld rooms with a beam\n",
           held_, pictures, beams[0], beams[1]);
    held_ = 0;
    for (i = 0; i < all / 3; i++) walk(i);
    sum += measured("30/60", 20, 100, 32.0f);
    if (all <= 3000) walk(8048), close_ = moved = jumps = held_ = 0, largest = 0.0f; /* rooms of a larger run that once broke a rule */
    boxWidth = 70.0f, boxHeight = 140.0f, tripod = 600.0f;
    for (i = 0; i < all / 6; i++) walk(i);
    sum += measured("70/140", 10000, 1700, 110.0f);
    if (all <= 3000) walk(722), walk(1522);
    if (most > 760) printf("freecam_rooms: too many questions\n"), sum++;
    for (i = 0; i < 10; i++) sum += broken[i];
    printf("freecam_rooms: %.1f questions to the collision in a picture, at most %d\n", (double)total / (double)pictures, most);
    printf("freecam_rooms: forced by the game: %d nearer than 48 to a wall (largest step %.1f), %d where that begins or ends (%.1f), "
           "%d with no room between ground and ceiling (%.1f)\n", forced[0], step[0], forced[1], step[1], forced[2], step[2]);
    printf("freecam_rooms: walks: %d times the camera's box slid along something\n", forced[3]);
    printf("freecam_rooms: %d rooms, broken a %d, b %d, c %d, d %d, e %d, f %d, walks g %d, h %d, i %d, j %d\n", all, broken[0], broken[1],
           broken[2], broken[3], broken[4], broken[5], broken[6], broken[7], broken[8], broken[9]);
    return sum != 0;
}
