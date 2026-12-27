/* The free camera (play_freecam.h). No strict program compiles this file.
   Which rule can change what, in this order:
   1. The held yaw and the held pitch: only look input, the C buttons and the return to the automatic camera (turn).
   2. The shown yaw: the held one, or beside a wall close behind the player the nearest side that has room (besideWall).
   3. The shown pitch: the nearest one to the held one, first up and then down, at which the eye has a place (shownPitch).
   4. The distance on that line: the farthest free place (stands). In at once, out slowly.
   5. The height: always on that line, also after camera_collide moved the eye off a wall.
   Each picture calculates 2 to 5 new from the held values and the room, and the view goes to a new yaw or pitch in even steps.
   Nothing goes back into the held values, so two rules cannot move the view to and fro. test_freecam_rooms holds this. */
#include "play_freecam.h"
#include "play_look.h"
#include "play_side.h"
#include "widescreen_views.h"
#include "conker/actor.h"
#include "conker/collision.h"
#include "conker/cont.h"
#include "conker/cutscene.h"
#include "conker/game.h"
#include "conker/math.h"
#include <math.h>
#include <string.h>

#define DEG (3.14159265f / 180.0f)
#define PITCH_LOW (-35.0f) /* the eye below the target: the player looks up */
#define PITCH_HIGH 65.0f
#define FREE_TICKS 120     /* the hold after the last look input */
#define BEHIND_TICKS 90    /* the most time that the turn behind the player keeps the look input away */
#define RETURN_TICKS 90.0f /* the automatic camera comes back in this time */
#define REACH 48.0f        /* the smallest distance in x/z: below 42, the game turns the camera by 90 degrees */
#define LIFT 2.5f          /* degrees in 1/60 s: how fast the room can turn the view up or down, besides the input */
#define ASIDE 3.0f         /* the same to the side */
#define FURTHEST 112.0f    /* the farthest turn to the side: out of a corner. The game itself turns such a camera by 90 degrees */
#define REST 12            /* ticks after a turn, before the view goes to the side: a turn goes past the wall over the head. And
                              ticks after a low ceiling, before the room grows */
#define SETTLED 18         /* ticks after a turn, when Conker's way can go to the view that a wall has turned since then */
#define ROOM 62.0f         /* the room that the view looks for at the side: from here on, a look up has an effect */
#define QUESTIONS 300      /* to the collision for the side and the pitch, at most. Each place has a third of that */
#define STEP 4.0f          /* of the search for a pitch */
#define EDGE 0.3f
#define SLIDE 60.0f        /* along a wall at a flat angle, the arm gets no shorter than this, and the box slides */
#define OVER 65.0f         /* near a wall the eye goes up over the head, to stay this far from the target */
#define CLEAR 69.0f        /* a wall that leaves this distance in x/z does not lift the eye */
#define GROUND 40.0f       /* the game's own distance to the floor, the water and the ceiling */
#define WALL 0.7f          /* a surface less level than this is a wall. A floor has 1 */
#define OPEN 1e6f          /* the room without a ceiling */
#define NONE (-10000.0f)   /* the game's value for no floor and no water */

typedef struct {
    u8 on;     /* the player turned the camera */
    u8 fresh;  /* the look angle of this frame is not used yet */
    s16 behind; /* C-down has the camera: the ticks that are left for the game's turn after the release of the button */
    f32 begin; /* the direction of the camera before this frame moved it */
    f32 yaw;   /* the held direction, without the game's automatic turn of this frame */
    f32 pitch; /* the held height of the eye above the target, in degrees */
    f32 shown; /* the pitch of the last picture. The held one takes it if the player looks back from a stop */
    f32 aside; /* the shown yaw less the held one */
    f32 goal;  /* where that goes: 0, or the side that has room */
    f32 again[2]; /* the turn to the side and the look up or down, each added up while it goes on in the same direction */
    f32 arm;   /* the distance from the target to the eye, if nothing stands between them */
    f32 reach; /* how far out in x/z the eye may be. It grows slowly, also while something shortens the arm of the picture */
    f32 put;   /* the distance in x/z of this picture, before the wall rules of the game */
    f32 turned; /* the turn by the C buttons, in degrees */
    f32 delta; /* gFrameDelta of the last picture that this file moved, or 0: with it the C buttons turned the camera */
    f32 y;     /* the height of the eye of this frame */
    f32 ground; /* the height that the eye needs at its place */
    f32 room;  /* how high above the target the eye can go below the ceiling over the player. It grows slowly */
    f32 from;  /* the distance in x/z at which the way of camera_collide begins */
    s32 quiet; /* ticks without look input */
    s32 rest;  /* ticks without a turn to the side */
    f32 walk;    /* the direction that the left stick counts from. This and all below are for walks() */
    f32 push[2]; /* the left stick when it began to count, or 0 if there is no such direction */
    f32 to;      /* where that direction goes. Only the player and a free view set it, never a wall, or the two turn each other */
    int apart;   /* that direction is not the one of the view */
    s32 place;   /* the level */
    s32 walked;  /* gActorFrameCount, when it was last asked */
    f32 mine;    /* the player's own turn since then */
    int took;    /* 1: a turn by the player began, 2: walks() has taken the view of that moment, 3: the turn ended */
    f32 last;    /* the shown yaw of the last frame, and the ticks in which it stood still */
    s32 still;
    s32 idle[2]; /* ticks without any input to the side, and up or down */
    s32 roof;  /* ticks until the room above can grow */
    f32 back;  /* 0 to 1: how much of the automatic camera is back */
} FreeCamera;

static FreeCamera views[4];
static int questions; /* to the collision, that are left in this picture */

static f32 between(f32 value, f32 low, f32 high) {
    return value < low ? low : value > high ? high : value;
}

/* The states in which the C buttons turn the camera today (camera_update and camera_updateManualOrbit). MODE is the mode
   of the camera, or the one below an aim that ends. */
static int free_(const Camera *camera, s32 mode, s32 available) {
    return camera->CNumber < 4 && camera->mv != NULL && camera->CharPtr != NULL && camera->mv->bot == 0 &&
           (mode == 1 || mode == 2 || mode == 8 || mode == 0x800) && (available & 2) && !(available & 0x200000) &&
           camera->mv->death_State == 0 && camera->unk698 == 0 && camera->mv->SniperState == 0 &&
           camera->mv->ladder == 0 && camera->transition.state == 0 && camera->Snap == 0 && camera->DoingRail == 0 &&
           gFrameRateDivider == 0 && gSpawnCutsceneActive == 0 && gCutsceneStates[0] == 0;
}

static int allowed(const Camera *camera) {
    return camera->DoingAim == 0 && free_(camera, camera->Mode, camera->AvailableModes);
}

/* The player released R, and the camera still swings back (camera_updateAim). */
static int swingsBack(const Camera *camera) {
    return camera->DoingAim == 3 && camera->Mode == 0x100 &&
           free_(camera, camera->MCache[CAMERA_MODE_AIM], camera->savedAvailableModes[CAMERA_MODE_AIM]);
}

int port_freeCameraTakes(const Camera *camera) {
    return allowed(camera) || swingsBack(camera);
}

int port_freeCameraDrops(int player) {
    return views[player & 3].behind > 0;
}

/* The turn that the player asks for. Only the owner of the look input may use it: there is none in the pause, a cutscene, the
   front end and the demo. The hold goes on in the pause. */
static int asks(const Camera *camera, f32 angle[2]) {
    angle[0] = angle[1] = 0.0f;
    if (port_lookOwner(camera) == PORT_LOOK_CAMERA) {
        port_lookAngle(gPlayerChannels[camera->CNumber], gFrameTicks, PORT_LOOK_CAMERA, angle);
    }
    return angle[0] != 0.0f || angle[1] != 0.0f;
}

/* The pitch and the arm of the eye as it is. */
static f32 eyePitch(const Camera *camera, f32 *arm) {
    const f32 x = camera->eye.x - camera->target.x, y = camera->eye.y - camera->target.y,
              z = camera->eye.z - camera->target.z;
    const f32 flat = sqrtf(x * x + z * z);
    *arm = sqrtf(flat * flat + y * y);
    return atan2f(y, flat) / DEG;
}

/* The pitch and the arm that the automatic camera eases to (camera_updateFollow and camera_easeHeight). */
static f32 gameView(const Camera *camera, f32 *arm) {
    const f32 above = camera->target.y - camera->baseY, body = camera->CharPtr->heightOffset + camera->mv->height * 0.75f;
    f32 distance = camera->IdealTripodMagnitude, height = camera->height;
    if (camera->SHitsPIPOutXZ != -1.0f && camera->SHitsPIPOutXZ != 0.0f) {
        distance = camera->SHitsPIPOutXZ; /* the check for a blocked view stores the real ones here for half a second */
        height = camera->SHitsPIPOutY;
    }
    if (camera->cmdState.maxDistance != 0.0f && camera->cmdState.maxDistance < distance) {
        distance = camera->cmdState.maxDistance;
    }
    if (camera->SpecialFlags & 0x400) {
        height *= 1.5f;
    }
    if (camera->SpecialFlags & 0x40) { /* a rope */
        distance = 420.0f;
        height = 0.0f;
        *arm = distance;
    } else {
        /* The floor below the eye changes the height at each step. The length of the arm must not follow it. */
        *arm = sqrtf(distance * distance + (height - body) * (height - body));
    }
    return atan2f(height - above, distance) / DEG;
}

/* C-down puts the camera behind the player (camera_updateFollow). From the press, no look input counts until the button is
   up and the game's turn has ended, or a moving mouse would stop that turn. For many directions the game sees the end only
   after 3 seconds, because it compares angles without a full turn. So the end is read from the angle here. */
static int turnsBehind(const Camera *camera, FreeCamera *view) {
    if (camera->CameraButtons & D_CBUTTONS) {
        view->on = 0;
        view->behind = BEHIND_TICKS;
    } else if (view->behind > 0 && !(camera->PadPtr->button & D_CBUTTONS)) {
        view->behind -= gFrameTicks;
        if (camera->DoingAlignBehind == 0 ||
            fabsf(math_angleDiff(camera->CameraAngle, camera->CharPtr->theta - 180.0f)) <= 2.0f) {
            view->behind = 0;
        }
    }
    return view->behind > 0;
}

/* The look input of this frame, which goes to ANGLE, and the hold and the return. AUTOMATIC is the turn that the game made. */
static void turn(Camera *camera, FreeCamera *view, f32 angle[2]) {
    const f32 automatic = math_angleDiff(view->begin, camera->CameraAngle), time = between(gFrameTicks / 60.0f, 0.0f, 0.1f);
    f32 arm, pitch, turned;
    int i;
    angle[0] = angle[1] = 0.0f;
    if (turnsBehind(camera, view)) {
        return;
    }
    if (asks(camera, angle)) {
        if (!view->on) {
            view->on = 1;
            view->pitch = view->shown = eyePitch(camera, &view->arm);
            view->reach = view->arm * cosf(view->pitch * DEG);
            view->room = OPEN;
            view->aside = view->goal = view->again[0] = view->again[1] = 0.0f;
            view->rest = view->took = 0;
            wide_reserveSky(); /* a steep view */
        }
        view->quiet = 0;
        view->back = 0.0f;
        camera->DoingAlignBehind = 0; /* LockedBehind stays: with it, the game loads its own distance and height again */
    } else if (view->on) {
        view->quiet += gFrameTicks;
    }
    if (!view->on) {
        return;
    }
    for (i = 0; i < 2; i++) { /* the sum of an input ends with it, or a hand that shakes would add to an old turn */
        /* The game's own turn runs out slowly after the C button and is no input. */
        const int input = angle[i] != 0.0f || (i == 0 && (camera->PadPtr->button & (L_CBUTTONS | R_CBUTTONS)));
        view->idle[i] = input ? 0 : view->idle[i] + gFrameTicks;
        if (view->idle[i] >= REST) {
            view->again[i] = 0.0f;
        }
    }
    if (view->rest >= REST && view->took == 2) {
        view->took = 3;
    }
    if (angle[1] != 0.0f) {
        const f32 stopped = view->shown - view->pitch;
        f32 up = angle[1];
        view->again[1] = view->again[1] * up > 0.0f ? view->again[1] + up : up;
        if (stopped * up < 0.0f && fabsf(view->again[1]) > 2.0f) {
            view->pitch = view->shown; /* back from the stop: once from what the player sees */
        } else if (fabsf(stopped) > 2.0f) {
            up = 0.0f; /* Further into the stop is not kept, or the view would go there later without input. Less than 2 back
                          can be a hand that shakes. */
        }
        /* A camera that was already outside of the limits comes back to them only by look input. */
        view->pitch = between(view->pitch - up, fminf(PITCH_LOW, view->pitch), fmaxf(PITCH_HIGH, view->pitch));
    }
    if (view->quiet > FREE_TICKS && camera->CharMoved != 0) {
        view->back += gFrameTicks / RETURN_TICKS;
    } else {
        view->back -= gFrameTicks / 30.0f;
    }
    view->back = between(view->back, 0.0f, 1.0f);
    if (view->back > 0.0f) {
        view->yaw += view->aside; /* the return starts from what the player sees, and no wall turns it */
        view->aside = view->goal = 0.0f;
        view->rest = 0;
    }
    pitch = gameView(camera, &arm);
    view->arm += (arm - view->arm) * (fabsf(arm - view->arm) < 4.0f ? 1.0f : between(4.0f * time, 0.0f, 1.0f));
    view->pitch += (pitch - view->pitch) * view->back * between(3.0f * time, 0.0f, 1.0f);
    turned = view->turned - angle[0];
    view->rest += gFrameTicks;
    if (turned != 0.0f) { /* the smallest turn back ends the sum too */
        view->again[0] = view->again[0] * turned > 0.0f ? view->again[0] + turned : turned;
    }
    if (fabsf(turned) > 0.05f * gFrameTicks && fabsf(view->again[0]) > 2.0f) {
        view->yaw += view->aside; /* a turn goes on from what the player sees, also past a wall */
        view->aside = view->goal = 0.0f;
        view->rest = 0;
        view->took = view->took == 2 ? 2 : 1;
    }
    view->mine += turned;
    camera->CameraAngle = view->yaw + turned + automatic * view->back;
    math_normalizeDegrees(&camera->CameraAngle);
    view->yaw = camera->CameraAngle;
    camera->CameraAngleRad = camera->CameraAngle * DEG;
    if (view->back >= 1.0f && fabsf(view->pitch - pitch) < 1.0f) {
        view->on = 0;
    }
}

/* The room that the eye needs below a ceiling: camera_collide keeps this much free above it, more in a wide place. */
static f32 headroom(const Camera *camera) {
    return fmaxf(camera->wallProbeHeight, GROUND) + 1.0f;
}

/* The same to a wall at each side, and to a corner of the box. */
static f32 beside(const Camera *camera) {
    return fmaxf(camera->wallProbeWidth, 30.0f) + 2.0f;
}

/* The height of the water at a place, and of the floor below it. Each can be NONE. The game's search also takes a floor up to 50
   above the height that it gets, and any floor if there is none below. The top of a door frame is no floor for an eye below it,
   so the search then begins lower. */
static f32 waterAt(f32 x, f32 y, f32 z, f32 *floorY) {
    f32 waterY = NONE, from = y;
    int i;
    for (i = 0; i < 2; i++, from -= 45.0f) {
        *floorY = NONE;
        questions--;
        collision_findFloorInRange(NULL, NULL, floorY, &waterY, NULL, NULL, x, from, z, from, 0, NULL, NONE, y);
        if (*floorY <= y + 5.0f) {
            return waterY;
        }
    }
    *floorY = NONE;
    return waterY;
}

/* Whether nothing is in the way from a place in the direction X, Y, Z. Without questions left, something is. */
static int nothing(f32 x, f32 y, f32 z, const f32 way[3], f32 length) {
    f32 hitX, hitY, hitZ, distance;
    CollisionTri tri;
    return questions-- > 0 && collision_castRayWorld(x, y, z, way[0], way[1], way[2], NULL, &tri, &hitX, &hitY, &hitZ, &distance,
                                                     NULL, NULL, length) == 0;
}

/* Whether nothing stands between the target and a place. */
static int sees(const Camera *camera, const Vec3f *place) {
    const Vec3f *from = &camera->target;
    const f32 x = place->x - from->x, y = place->y - from->y, z = place->z - from->z, length = sqrtf(x * x + y * y + z * z);
    const f32 way[3] = {x / length, y / length, z / length};
    return length > 1.0f && nothing(from->x, from->y, from->z, way, length);
}

/* How level a surface is: 1 is a floor or a ceiling, and WALL or less is a wall. CROSS is how straight WAY meets it. */
static f32 levelOf(const CollisionTri *tri, const f32 way[3], f32 *cross) {
    const f32 ax = tri->v[1].x - tri->v[0].x, ay = tri->v[1].y - tri->v[0].y, az = tri->v[1].z - tri->v[0].z;
    const f32 bx = tri->v[2].x - tri->v[0].x, by = tri->v[2].y - tri->v[0].y, bz = tri->v[2].z - tri->v[0].z;
    const f32 nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
    const f32 size = sqrtf(nx * nx + ny * ny + nz * nz);
    *cross = size > 0.0f ? fabsf(nx * way[0] + ny * way[1] + nz * way[2]) / size : 1.0f;
    return size > 0.0f ? fabsf(ny) / size : 0.0f;
}

/* How long the arm can be in the direction WAY, up to LENGTH, before the eye comes too near to a wall or meets the ground or a
   ceiling. WALLED says that a wall ends it. How far the eye stays from the ground and from a ceiling, clear() decides. */
static f32 freeArm(const Camera *camera, const f32 way[3], f32 length, int *walled) {
    Vec3f from = camera->target, hit;
    CollisionTri tri;
    /* The gap to a wall is measured in x/z, so that it does not depend on the pitch. */
    const f32 gap = beside(camera), far = fmaxf(SLIDE, gap) / fmaxf(hypotf(way[0], way[2]), 0.1f);
    f32 distance, floorY, cross, done = 0.0f;
    int casts;
    *walled = 0;
    for (casts = 0; casts < 3; casts++) {
        if (questions-- <= 0) {
            return 0.0f;
        }
        if (collision_castRayWorld(from.x, from.y, from.z, way[0], way[1], way[2], NULL, &tri, &hit.x, &hit.y, &hit.z,
                                   &distance, NULL, NULL, length + far - done) == 0) {
            return length;
        }
        const f32 level = levelOf(&tri, way, &cross);
        if (level > 0.95f && fabsf(waterAt(hit.x, hit.y + 10.0f, hit.z, &floorY) - hit.y) < 2.0f) {
            /* The surface of water is no wall: a player who stands in it is seen from above. */
            done += distance + 2.0f;
            from.x = hit.x + 2.0f * way[0];
            from.y = hit.y + 2.0f * way[1];
            from.z = hit.z + 2.0f * way[2];
            if (done >= length + far) {
                return length;
            }
            continue;
        }
        *walled = level <= WALL;
        return fmaxf(fminf(length, done + distance - (*walled ? fminf(gap / fmaxf(cross, 0.01f), far) : 2.0f)), 0.0f);
    }
    return length;
}

/* The least pitch for a wall that leaves the eye ROOM in x/z. camera_collide moves the eye off the wall, which can leave it a
   few units from the player, so it goes up over the head. */
static f32 overHead(f32 room) {
    const f32 left = fmaxf(room - 5.0f, 5.0f), part = (room - REACH) / (CLEAR - REACH);
    if (room >= CLEAR) {
        return -90.0f;
    }
    return room < REACH ? fmaxf(50.0f, atan2f(sqrtf(OVER * OVER - left * left), REACH) / DEG)
                        : 50.0f - 85.0f * part * part * (3.0f - 2.0f * part);
}

/* The height that the eye needs at a place: 40 above the ground and above water that the player stands or swims in, or the game
   shows the view of a diver. */
static f32 leastHeight(const Camera *camera, f32 x, f32 y, f32 z) {
    f32 floorY;
    const f32 waterY = waterAt(x, y, z, &floorY);
    return GROUND + (camera->target.y > waterY - 60.0f ? fmaxf(waterY, floorY) : floorY);
}

/* The place on the line at DISTANCE. */
static f32 atX(const Camera *camera, f32 distance) {
    return camera->target.x + distance * sinf(camera->CameraAngleRad);
}
static f32 atZ(const Camera *camera, f32 distance) {
    return camera->target.z + distance * cosf(camera->CameraAngleRad);
}

/* Whether the camera's box has its room at a place on the line, which rises by RISE: nothing above the eye, along the top of the
   box, and above both of its ends. A beam or a thin roof can be there on the side to the player, or the wall above a door on
   the other side. */
static int roomAbove(const Camera *camera, f32 rise, f32 distance, f32 y) {
    static const f32 up[3] = {0.0f, 1.0f, 0.0f};
    const f32 out[3] = {sinf(camera->CameraAngleRad), 0.0f, cosf(camera->CameraAngleRad)}, back[3] = {-out[0], 0.0f, -out[2]};
    const f32 head = headroom(camera) - 0.5f, near_ = fminf(distance, 1.4f * beside(camera)), far = beside(camera) - 1.0f;
    const f32 x = atX(camera, distance), z = atZ(camera, distance), below = between(near_ * rise, 0.0f, GROUND - 1.0f);
    return nothing(x, y, z, up, head) && nothing(x, y + head, z, back, near_) && nothing(x, y + head, z, out, far) &&
           nothing(x + near_ * back[0], y - below, z + near_ * back[2], up, head + below) &&
           nothing(x + far * out[0], y, z + far * out[2], up, head);
}

/* Whether the eye is high enough at a place on the line that rises by RISE, and has its room there. */
static int clear(const Camera *camera, f32 rise, f32 distance) {
    const f32 y = camera->target.y + distance * rise;
    return y >= leastHeight(camera, atX(camera, distance), y, atZ(camera, distance)) - 0.1f &&
           roomAbove(camera, rise, distance, y);
}

/* The farthest clear distance up to FAR on that line, or 0. If it is not FINE, it is one of a few steps. */
static f32 farthest(const Camera *camera, f32 rise, f32 far, int fine) {
    const int steps = (int) between((far - REACH) / 12.0f + 1.0f, 1.0f, 8.0f);
    const f32 step = (far - REACH) / steps;
    f32 good, bad = far;
    int i;
    for (i = 0; i <= steps; i++, bad = good) {
        good = far - i * step;
        if (clear(camera, rise, good)) {
            break;
        }
    }
    if (i > steps) {
        return 0.0f;
    }
    for (i = i && fine ? 0 : 6; i < 6; i++) {
        const f32 middle = 0.5f * (good + bad);
        if (clear(camera, rise, middle)) {
            good = middle;
        } else {
            bad = middle;
        }
    }
    return good;
}

/* How good a pitch is. */
enum {
    FREE,          /* a wall leaves REACH */
    OVER_THE_HEAD, /* the eye is high enough above a player with a wall behind */
    PRESSED,       /* there is a place, but the wall makes the view flat or steep */
    BLOCKED,       /* ground or a ceiling is there */
    ANY
};

typedef struct {
    int rank;     /* one of these */
    f32 distance; /* the farthest place of the eye in x/z */
    f32 open;     /* how far nothing stands on the line */
} Place;

/* What the eye finds at this pitch. A wall has to leave LEAST for the first rank. A rank of WORST or more ends early. Only
   with ANY, the distance is fine. */
static int look(const Camera *camera, const FreeCamera *view, f32 pitch, f32 least, int worst, Place *place) {
    const f32 flat = cosf(pitch * DEG), up = sinf(pitch * DEG);
    const f32 side[2] = {sinf(camera->CameraAngleRad), cosf(camera->CameraAngleRad)};
    const f32 way[3] = {side[0] * flat, up, side[1] * flat}, across[3] = {side[0], 0.0f, side[1]};
    int walled, rank;
    f32 wall;
    place->rank = BLOCKED;
    place->open = freeArm(camera, way, view->arm, &walled) * flat;
    place->distance = REACH;
    wall = walled ? place->open : CLEAR;
    if (up < 0.0f) {
        /* What is lower than the target only cuts the line. A wall is what a level line meets. */
        wall = freeArm(camera, across, CLEAR, &walled);
        wall = walled ? wall : CLEAR;
    } else if (place->open < REACH && !walled) {
        return BLOCKED; /* a ceiling */
    }
    if (up > 0.0f) {
        place->open = fminf(place->open, view->room * flat / up);
    }
    rank = overHead(wall) > pitch ? PRESSED : wall < least ? OVER_THE_HEAD : FREE;
    if (rank >= worst) {
        return BLOCKED;
    }
    if (place->open < REACH) {
        /* The eye does not come nearer. A wall can be there, and then the game holds the eye off. But it must be higher than the
           eye, and ground must be lower. */
        const f32 y = camera->target.y + REACH * up / flat;
        if (y < leastHeight(camera, atX(camera, REACH), y, atZ(camera, REACH)) - 0.1f) {
            return BLOCKED;
        }
    } else {
        place->distance = farthest(camera, up / flat, place->open, worst == ANY);
        if (place->distance == 0.0f) {
            place->distance = REACH;
            return BLOCKED;
        }
    }
    return place->rank = rank;
}

/* The highest pitch below the ceiling over the player. A ceiling less than the headroom above the target keeps the eye below the
   target, at each distance. */
static f32 highest(const FreeCamera *view) {
    return atan2f(view->room, view->room > 0.0f ? REACH : view->arm) / DEG;
}

/* The pitch with the best rank that is nearest to the held one, first up and then down. It cannot rise if the held one falls. The
   steps are at multiples of STEP, so that the result does not depend on the held pitch. */
static f32 shownPitch(const Camera *camera, const FreeCamera *view, Place *place) {
    const f32 roof = highest(view), held = fminf(view->pitch, roof), top = fminf(roof, fmaxf(PITCH_HIGH, held));
    const f32 ends[2] = {top, fminf(PITCH_LOW, held)};
    f32 best = held, before = held;
    Place other;
    int way, i;
    look(camera, view, held, REACH, BLOCKED, place);
    for (way = 0; way < 2; way++) {
        f32 pitch = held, last;
        while (place->rank != FREE && pitch != ends[way] && questions > 0) {
            last = pitch;
            pitch = way == 0 ? fminf(STEP * floorf(pitch / STEP + 1.0f), top) : fmaxf(STEP * ceilf(pitch / STEP - 1.0f), ends[1]);
            if (look(camera, view, pitch, REACH, place->rank, &other) < place->rank) {
                *place = other;
                best = pitch;
                before = last;
            }
        }
    }
    if (best == held) {
        return held;
    }
    /* Back to where the places of this rank begin, and then a bit further, or the line touches the edge of what is in the way. */
    for (i = 0; i < 10; i++) {
        const f32 limit = best > held ? top : ends[1];
        const f32 middle = i < 9 ? 0.5f * (before + best) : best + between(limit - best, -EDGE, EDGE);
        if (look(camera, view, middle, REACH, place->rank + 1, &other) <= place->rank) {
            best = middle;
            *place = other;
        } else {
            before = middle;
        }
    }
    return best;
}

/* The direction of the view with this turn to the side. */
static void face(Camera *camera, const FreeCamera *view, f32 aside) {
    camera->CameraAngle = view->yaw + aside;
    math_normalizeDegrees(&camera->CameraAngle);
    camera->CameraAngleRad = camera->CameraAngle * DEG;
}

/* Whether the view has this ROOM with this turn to the side, at some pitch near the held one. */
static int fits(Camera *camera, const FreeCamera *view, f32 aside, f32 room) {
    const f32 held = fminf(view->pitch, highest(view)), top = fminf(highest(view), fmaxf(60.0f, held));
    const f32 pitches[5] = {held, 0.5f * (held + top), top, 0.5f * held, 0.0f};
    Place place;
    int i;
    face(camera, view, aside);
    for (i = 0; i < 5; i++) {
        if ((i < 3 || pitches[i] < held) && look(camera, view, pitches[i], room, OVER_THE_HEAD, &place) == FREE) {
            return 1;
        }
    }
    return 0;
}

/* The nearest side with room, for a view with a wall close behind the player: no pitch gives a distance, and the eye would hang
   right over his head. The view keeps its side while it can. Without a side with room, it is 0. */
static f32 besideWall(Camera *camera, const FreeCamera *view) {
    f32 side = view->goal < 0.0f ? -1.0f : 1.0f, good = 0.0f, bad;
    int step, i;
    for (step = 0; step < 8; step++) {
        /* On the side of the last picture first. Without one, the smaller turn first. */
        const int kept = view->goal != 0.0f;
        good = (kept ? (step & 3) + 1 : step / 2 + 1) * 0.25f * FURTHEST;
        if (step > 0 && (kept ? step == 4 : 1)) {
            side = -side;
        }
        if (fits(camera, view, side * good, ROOM)) {
            break;
        }
        if (kept && step == 3 && fits(camera, view, view->goal, REACH + 4.0f)) {
            return view->goal; /* less room is enough to stay, or the view would change its side with a hand that shakes */
        }
    }
    if (step == 8) {
        return questions > 0 ? 0.0f : view->goal;
    }
    bad = good - 0.25f * FURTHEST;
    for (i = 0; i < 6; i++) {
        const f32 middle = 0.5f * (good + bad);
        if (fits(camera, view, side * middle, ROOM)) {
            good = middle;
        } else {
            bad = middle;
        }
    }
    if (questions <= 0 && view->goal != 0.0f) {
        return view->goal;
    }
    /* A bit further, or the line touches the edge of the wall. */
    bad = fminf(good + 3.0f, FURTHEST);
    return side * (fits(camera, view, side * bad, ROOM) ? bad : good);
}

/* A value that goes to its goal in steps of at most MOST. */
static f32 toward(f32 value, f32 goal, f32 most) {
    return between(goal, value - most, value + most);
}

/* The height Y at the place of the eye, or less, so that the box fits below the ceiling of that place. The ceiling is the first
   surface above the farthest point that a line from the target to that height reaches. So a surface behind a wall is none, and
   none is a surface that ends lower than the line. A wall that leans over is no ceiling: camera_collide holds the eye off it. */
static f32 underRoof(const Camera *camera, f32 y) {
    static const f32 up[3] = {0.0f, 1.0f, 0.0f};
    const Vec3f *target = &camera->target;
    const f32 x = camera->eye.x - target->x, z = camera->eye.z - target->z, flat = hypotf(x, z);
    f32 floorY, hitX, hitY, hitZ, high, free;
    const f32 low = fmaxf(target->y, waterAt(camera->eye.x, y, camera->eye.z, &floorY) + 2.0f), line = hypotf(flat, y - low);
    CollisionTri tri;
    if (y <= low || flat < 1.0f) {
        return y;
    }
    const f32 way[3] = {x / line, (y - low) / line, z / line};
    free = line;
    questions--;
    if (collision_castRayWorld(target->x, low, target->z, way[0], way[1], way[2], NULL, &tri, &hitX, &hitY, &hitZ, &high, NULL, NULL,
                               line) != 0) {
        free = fmaxf(high - 2.0f, 0.0f);
    }
    const f32 at[3] = {target->x + free * way[0], low + free * way[1], target->z + free * way[2]};
    questions--;
    if (collision_castRayWorld(at[0], at[1], at[2], up[0], up[1], up[2], NULL, &tri, &hitX, &hitY, &hitZ, &high, NULL, NULL,
                               y + headroom(camera) - at[1]) == 0 || levelOf(&tri, up, &free) <= WALL) {
        return y;
    }
    return fmaxf(at[1] + high - headroom(camera), fminf(leastHeight(camera, at[0], low, at[2]), y));
}

/* How high above the target the eye can go below the ceiling over the player. */
static f32 roomOver(const Camera *camera) {
    const Actor *body = camera->CharPtr;
    return !(camera->AvailableModes & 0x10) && body->floorY < body->ceilingY && camera->target.y < body->ceilingY
               ? body->ceilingY - headroom(camera) - camera->target.y : OPEN;
}

/* Puts the eye on the arm: its x and z here, its height in the wrapper of camera_easeHeight. RIGHT and UP are the look input. */
static void place(Camera *camera, FreeCamera *view, f32 right, f32 up) {
    const f32 ticks = between(gFrameTicks, 1.0f, 6.0f), time = ticks / 60.0f;
    /* A fast turn brings a wall behind the player at once, so the view also gives way faster. */
    const f32 turned = fabsf(right);
    const f32 free = roomOver(camera), before = view->shown;
    Place found;
    f32 floorY, waterY, rise, distance, goal = view->pitch;
    int hurry;
    questions = QUESTIONS;
    /* A ceiling counts at once. The room above grows back after a while, and slowly: at the edge of a roof, the game finds it in
       one frame and not in the next. */
    if (free <= view->room) {
        view->room = free;
        view->roof = REST;
    } else if (view->roof > 0) {
        view->roof -= gFrameTicks;
    } else {
        view->room = fminf(free, view->room + gFrameTicks * (1.0f + 0.04f * fmaxf(view->room, 0.0f)));
    }
    if (view->goal != 0.0f) {
        view->goal = fits(camera, view, 0.0f, ROOM) ? 0.0f : besideWall(camera, view);
    }
    if (view->goal == 0.0f && view->aside == 0.0f) {
        face(camera, view, 0.0f);
        goal = shownPitch(camera, view, &found);
        if (found.rank != FREE && view->rest >= REST) {
            view->goal = besideWall(camera, view);
            face(camera, view, 0.0f); /* the search left the view at the side that it tried last */
        }
    }
    if (view->goal * view->aside < 0.0f) {
        view->aside = view->goal; /* to the other side in one picture: the way there goes through the wall and his head */
        port_sideCut(camera->CNumber); /* also if the two sides are near to each other */
    }
    if (view->goal != 0.0f || view->aside != 0.0f) {
        view->aside = toward(view->aside, view->goal, ASIDE * ticks + turned);
        face(camera, view, view->aside);
        questions = questions < QUESTIONS / 2 ? QUESTIONS / 2 : questions;
        goal = shownPitch(camera, view, &found);
    }
    if (questions <= 0 && found.rank != FREE) {
        goal = before; /* the search did not come to its end */
    }
    /* The place can change at once, for example where a door frame behind the player comes into the line. The view goes there in a
       few pictures. The goal does not depend on the way, so it cannot swing. Below a very low ceiling, the angles on the way have
       no place. */
    for (hurry = 1; hurry < 4; hurry += 2) {
        view->shown = view->room > 0.0f ? toward(before, goal, (f32)hurry * LIFT * ticks + fabsf(up) + turned) : goal;
        questions = QUESTIONS / 3;
        if (look(camera, view, view->shown, REACH, ANY, &found) != BLOCKED || view->shown == goal) {
            break; /* or faster past angles without a place, for example under a door */
        }
    }
    if (found.rank == BLOCKED && view->room <= 0.0f) {
        /* No place at all: less than about 100 between the ground and the ceiling. The game presses the eye to where it fits. */
        found.distance = fmaxf(found.open, REACH);
    }
    rise = tanf(view->shown * DEG);
    if (right != 0.0f || up != 0.0f) { /* such a turn is no cut for the pictures in between */
        port_sideTurned(camera->CNumber, right, between(before - view->shown, fminf(up, 0.0f), fmaxf(up, 0.0f)));
    }
    /* Out slowly. Where the way out goes over something too high, the eye waits in front of it and then passes it. */
    questions = QUESTIONS / 3;
    view->reach += (view->arm * cosf(view->shown * DEG) - view->reach) * between(4.0f * time, 0.0f, 1.0f) + gFrameTicks;
    view->reach = between(view->reach, REACH, found.distance);
    distance = view->reach < found.distance ? farthest(camera, rise, view->reach, 1) : found.distance;
    if (distance == 0.0f) {
        distance = view->reach = found.distance;
    }
    /* camera_collide moves the camera's box from here to the eye. From the last eye, a fast turn meets walls that are not
       between the player and the camera, and the box stays behind them. The line is free, so a short way is enough. With no
       free line, the way begins at the last eye, if the player still sees it (easeHeight). */
    view->from = between(found.open, 0.0f, distance - 10.0f);
    view->put = distance;
    view->y = camera->target.y + distance * rise;
    camera->eye.x = atX(camera, distance);
    camera->eye.z = atZ(camera, distance);
    if (rise > 0.0f && (found.rank == BLOCKED || found.open < REACH)) {
        view->y = underRoof(camera, view->y); /* on the way to another pitch, a ceiling can be lower than the line */
    }
    /* The game holds the eye above the floor that it found below the last eye. At the edge of a high place or of a block, that
       is one frame late and would turn the view. */
    waterY = waterAt(camera->eye.x, view->y, camera->eye.z, &floorY);
    camera->floorY = fminf(camera->floorY, fmaxf(floorY, waterY));
    view->ground = GROUND + (camera->target.y > waterY - 60.0f ? fmaxf(waterY, floorY) : floorY);
    camera->TripodMagnitude = distance;
    camera->XZVel = 0.0f;
    camera->blocked = 0;
}

/* The pitch at which the eye on an arm is HEIGHT above the target. */
static f32 pitchAt(f32 height, f32 arm) { return asinf(between(height / fmaxf(arm, 1.0f), -1.0f, 1.0f)) / DEG; }

void port_freeCameraLate(const Camera *camera, f32 view[3]) {
    const FreeCamera *own = &views[camera->CNumber & 3];
    const f32 room = own->on ? fminf(roomOver(camera), own->room) : roomOver(camera);
    /* At a ledge, the ground of the player counts too: the line from the player to the eye passes over it. */
    const f32 ground = fmaxf(own->on ? own->ground : GROUND + camera->floorY, GROUND + camera->CharPtr->floorY);
    f32 arm, steep;
    view[0] = eyePitch(camera, &arm); /* also where the game's rules held the eye */
    steep = acosf(fminf(REACH / fmaxf(arm, 1.0f), 1.0f)) / DEG; /* the eye does not come nearer than REACH */
    view[1] = fmaxf(fmaxf(PITCH_LOW, -steep), pitchAt(ground - camera->target.y, arm));
    view[2] = fminf(fminf(PITCH_HIGH, steep), pitchAt(room, arm));
    /* An eye that is farther has no late turn that way. */
    view[1] = fminf(view[1], view[0]);
    view[2] = fmaxf(view[2], view[0]);
    if (own->on && fabsf(own->shown - own->pitch) > 2.0f) { /* turn() keeps no look further into a stop */
        view[own->shown > own->pitch ? 1 : 2] = view[0];
    }
}

void port_freeCameraFrame(Camera *camera) {
    if (camera->CNumber < 4) {
        views[camera->CNumber].fresh = 0;
        if (!allowed(camera)) {
            views[camera->CNumber].push[0] = views[camera->CNumber].push[1] = 0.0f;
            views[camera->CNumber].on = 0;
            views[camera->CNumber].behind = 0;
        }
    }
}

void port_freeCameraFollow(Camera *camera) {
    FreeCamera *view = &views[camera->CNumber & 3];
    f32 angle[2];
    if (camera->CNumber >= 4) {
        return;
    }
    if (swingsBack(camera) && asks(camera, angle)) {
        /* End the swing as camera_updateAim does. camera_updateAimTrigger then leaves the mode in this frame. */
        camera->IdealTripodMagnitude = camera->aim.savedTargetDistance;
        camera->height = camera->aim.savedHeight;
        camera->mv->AimState = 0;
        camera->DoingAim = 0;
    }
    view->fresh = 1;
    view->begin = camera->CameraAngle;
    if (view->on) {
        /* The C buttons turned the camera after this file had moved it (camera_updateManualOrbit). A wall can have turned it too,
           but that is not what the player holds. */
        view->turned = camera->orbitSpeed * view->delta / 2.5f;
    } else {
        view->yaw = camera->CameraAngle;
        view->turned = 0.0f;
    }
    view->delta = 0.0f;
}

void __real_camera_updateFollow(Camera *camera);
void __wrap_camera_updateFollow(Camera *camera) {
    FreeCamera *view = &views[camera->CNumber & 3];
    const int mine = (port_lookFeatures() & PORT_LOOK_CAMERA) && allowed(camera);
    f32 angle[2] = {0.0f, 0.0f};
    if (mine && view->fresh) {
        view->fresh = 0;
        turn(camera, view, angle);
    }
    __real_camera_updateFollow(camera);
    if (mine && view->on) {
        place(camera, view, angle[0], angle[1]);
    }
}

void __real_camera_easeHeight(Camera *camera);
void __wrap_camera_easeHeight(Camera *camera) {
    FreeCamera *view = &views[camera->CNumber & 3];
    __real_camera_easeHeight(camera);
    if ((port_lookFeatures() & PORT_LOOK_CAMERA) && view->on && allowed(camera)) {
        camera->eye.y = view->y;
        camera->eyeHeight = view->y - camera->baseY;
        camera->YVel = 0.0f;
        view->delta = gFrameDelta;
        if (view->from > 2.0f || !sees(camera, &camera->prevEye)) {
            camera->prevEye.x = camera->target.x + view->from * sinf(camera->CameraAngleRad);
            camera->prevEye.y = camera->eye.y;
            camera->prevEye.z = camera->target.z + view->from * cosf(camera->CameraAngleRad);
        }
        /* The arm is free of the level and its objects, so the game need not look for something in front of the player
           (camera_checkOcclusion): it would turn the view against the player's hand. This counter is the game's own way
           to leave that check out. camera_clearZRow takes the 1 away in the same frame, so the check is back in the first
           frame of the return. A counter that is left makes camera_update drop R and the C buttons in some states. */
        if (view->back == 0.0f) {
            camera->SHitsOffLastFrame = 1;
        }
    }
}

/* A wall beside the line can move the eye nearer to the player, and an edge can move it away. The eye then goes on the line
   again, or the view would get steeper with each unit. Nothing of it goes into the next picture. */
void __real_camera_collide(Camera *camera);
void __wrap_camera_collide(Camera *camera) {
    FreeCamera *view = &views[camera->CNumber & 3];
    __real_camera_collide(camera);
    if ((port_lookFeatures() & PORT_LOOK_CAMERA) && view->on && allowed(camera)) {
        static const f32 down[3] = {0.0f, -1.0f, 0.0f};
        const f32 distance = hypotf(camera->eye.x - camera->target.x, camera->eye.z - camera->target.z), pressed = camera->eye.y;
        f32 hitX, hitY, hitZ, length;
        CollisionTri tri;
        if (fabsf(distance - view->put) > 0.5f) {
            const f32 rise = tanf(view->shown * DEG);
            const int lowered = view->y < camera->target.y + view->put * rise - 0.5f; /* a ceiling cuts the line */
            /* Pressed to less than 40 from the player, the eye stays above his head. */
            const f32 flat = view->shown > 0.0f ? fmaxf(distance, REACH - 0.2f * distance) : distance;
            /* Higher than the line, a ceiling can be in the way. The line itself is free, if none cut it before. */
            const f32 own = camera->target.y + distance * rise, high = camera->target.y + flat * rise;
            const f32 line = lowered ? underRoof(camera, high) : high > own ? fmaxf(underRoof(camera, high), own) : high;
            const f32 least = view->ground = leastHeight(camera, camera->eye.x, fmaxf(line, camera->target.y), camera->eye.z);
            camera->eye.y = fmaxf(line, view->shown > 0.0f ? least : fminf(least, view->y));
            /* Where the eye was moved to, a block can be higher than the line. The eye stays above it. */
            if (camera->eye.y < pressed &&
                collision_castRayWorld(camera->eye.x, pressed, camera->eye.z, down[0], down[1], down[2], NULL, &tri, &hitX, &hitY,
                                       &hitZ, &length, NULL, NULL, pressed - camera->eye.y) != 0) {
                camera->eye.y = fminf(pressed, pressed - length + GROUND);
            }
        } else {
            /* Below a ceiling too low for its box, the game presses the eye into the ground. */
            view->ground = leastHeight(camera, camera->eye.x, view->y, camera->eye.z);
            camera->eye.y = fmaxf(camera->eye.y, fminf(view->ground, view->y));
        }
        camera->eyeHeight = camera->eye.y - camera->baseY;
    }
}

/* The direction that the left stick counts from. It is the view's, as in the game. But while the player holds the stick, a view
   that a wall turns does not turn Conker's way: that would lead him into the next wall. Afterwards his way goes to the view evenly.
   A turn by the player sends it to the view at its start and at its end. It never follows a view that a wall turns, because the view follows him.
   This is asked once in each frame, and the answer goes only into gCameraYawAngle. The game's own field for such a direction
   (LockedCameraAngle) stays as it is, so no saved camera, no cutscene and no other mode can ever have this one. */
static int walks(const Camera *camera, FreeCamera *view) {
    const f32 x = camera->PadPtr->stick_x, y = camera->PadPtr->stick_y, size = hypotf(x, y), seen = camera->CameraAngle;
    const f32 mine = view->mine, pushed = hypotf(view->push[0], view->push[1]);
    const int free = !view->on || fabsf(math_angleDiff(view->yaw, seen)) <= 3.0f; /* no wall turns the view */
    const int above = hypotf(camera->eye.x - camera->target.x, camera->eye.z - camera->target.z) < 12.0f;
    int takes = view->took == 1; /* a turn by the player began in the last frame */
    view->mine = 0.0f;
    view->still = fabsf(math_angleDiff(view->last, seen)) < 0.1f ? view->still + gFrameTicks : 0;
    view->last = seen;
    if (takes) {
        view->took = 2;
    } else if (view->took == 3 && view->rest >= SETTLED && view->still >= SETTLED - REST && !above) {
        takes = 1; /* it ended, and the view stands where a wall let it go. From above him, it has no direction yet. */
        view->took = 0;
    }
    if (size < 8.0f || !allowed(camera) || camera->mv->transport != 0 || (camera->SpecialMove & 2) ||
        camera->LockedCameraAngle != 999.0f) {
        view->push[0] = view->push[1] = 0.0f;
        return 0;
    }
    if (pushed == 0.0f || view->place != level || x * view->push[0] + y * view->push[1] <= 0.866f * size * pushed) {
        /* A new direction of the stick, by more than 30 degrees, counts from what the player sees. */
        view->push[0] = x;
        view->push[1] = y;
        view->place = level;
        view->apart = 0;
        view->walk = view->to = seen;
        return 0;
    }
    if (!view->apart && free) {
        view->push[0] = x; /* a change of the stick counts from where a wall begins to turn the view */
        view->push[1] = y;
        view->walk = view->to = seen;
        return 0;
    }
    view->walk += mine; /* the player's own turn counts at once, also a small one */
    view->to += mine;
    if (free || takes) {
        view->to = seen; /* only at the start and the end of a turn: a wall can turn the view in each picture, because he walks */
    }
    view->walk = view->to - toward(math_angleDiff(view->walk, view->to), 0.0f, 2.0f * gFrameTicks);
    math_normalizeDegrees(&view->walk);
    view->apart = fabsf(math_angleDiff(view->walk, seen)) > 0.01f;
    return view->apart;
}

/* actor_updateAll sets gCameraYawAngle from the camera and then calls this for each player, before the player moves. */
void __real_zone_updateActor(Actor *actor);
void __wrap_zone_updateActor(Actor *actor) {
    const Camera *camera = actor->CameraPtr;
    if ((port_lookFeatures() & PORT_LOOK_CAMERA) && camera != NULL && camera->CNumber < 4 && camera->CharPtr == actor &&
        camera->PadPtr != NULL && /* not yet at the start of a level */
        views[camera->CNumber].walked != gActorFrameCount) { /* the start of a level and a cutscene call it too */
        views[camera->CNumber].walked = gActorFrameCount;
        if (walks(camera, &views[camera->CNumber])) {
            gCameraYawAngle = views[camera->CNumber].walk * (65536.0f / 360.0f);
        }
    }
    __real_zone_updateActor(actor);
}
