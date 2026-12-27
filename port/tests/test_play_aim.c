/* The modern aiming (port/src/play/play_aim.c) without the game: the start of an aim, the look angle in it, the limits,
   the waist, the walk with the left stick, and nothing at all without the feature. */
#include "../src/play/play_aim.h"
#include "../src/play/play_look.h"
#include "conker/actor.h"
#include "conker/cont.h"
#include "conker/game.h"
#include "conker/math.h"
#include "conker/save.h"
#include "conker/sight.h"
#include "conker/view.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Actor movement_obj[26];
static ActorCtl controls[2];
static Camera cameras[4];
static OSContPad pads[4];
static OSContPad *table[4] = {&pads[0], &pads[1], &pads[2], &pads[3]};
OSContPad **gPadTable = table;
s8 gPartnerSlots[2];
u16 gButtonsPressed[4];
Camera *camera_global_Cameras = cameras;
static RenderView views[4];
RenderView *gViews = views;
s32 gScreenLayout, gFrameTicks = 2;
u8 gIsMultiplayer, gPlayerChannels[4] = {0, 1, 4, 4};
static unsigned features, owner;
static f32 angles[2];
static int failures, reads;
static PortLookRecord record;

unsigned port_lookFeatures(void) { return features; }
const PortLookRecord *port_look(void) { return &record; }
static f32 turned[2]; /* what the pictures in between hear */
void port_sideTurned(int player, float right, float up) {
    if (player == 0) turned[0] += right, turned[1] += up;
}
static int cutscene;
static int drops; /* the free camera turns behind the player */
int port_freeCameraDrops(int player) { return player == 0 && drops; }
static int freeCamera; /* a place where the free camera takes the look input, if it is on */
int port_freeCameraTakes(const Camera *camera) { return camera == &cameras[0] && freeCamera && camera->DoingAim == 0; }
#define BY_RULE 99
unsigned port_lookOwner(const Camera *camera) { /* play_look.c */
    if (cutscene) return 0;
    if ((camera->DoingAim != 0 && camera->DoingAim != 3) || camera->mv->SniperState != 0) {
        return port_aimTakes(camera) ? PORT_LOOK_AIM : 0;
    }
    if (owner != BY_RULE) return owner;
    if ((features & PORT_LOOK_CAMERA) && port_freeCameraTakes(camera)) return PORT_LOOK_CAMERA;
    return (features & PORT_LOOK_AIM) && port_aimDrives(camera) ? PORT_LOOK_AIM : 0;
}
static int turns; /* the look input turns the body of a player who does not aim */
static int strangers; /* reads for another owner than the one of the look input */
static int lookPort; /* the controller of player 1. Another one has no look input here */
void port_lookAngle(int port, s32 ticks, unsigned who, f32 angle[2]) {
    if (port != lookPort) {
        angle[0] = angle[1] = 0.0f;
        return;
    }
    reads += ticks == gFrameTicks;
    strangers += who != (turns ? PORT_LOOK_TURN : port_lookOwner(&cameras[0]));
    angle[0] = angles[0];
    angle[1] = angles[1];
}
void math_normalizeDegrees(f32 *angle) {
    while (*angle < 0.0f) *angle += 360.0f;
    while (*angle >= 360.0f) *angle -= 360.0f;
}
void math_springTo(f32 *value, f32 target, f32 *velocity, f32 speed, f32 accel, f32 dt) {
    (void)velocity, (void)speed, (void)accel, (void)dt;
    *value = target;
}

/* The game's functions. */
static int calls[4], enters, stickSeen;
static f32 thetaSeen;
static s32 relax; /* the waist goes back by this in the actors' update */
void __wrap_actor_updateAll(void);
static u16 seen; /* the buttons that the actors see */
void __real_actor_updateAll(void) {
    calls[0]++;
    seen = pads[0].button;
    controls[0].pssd_waist_tilt += relax;
}
void __wrap_camera_enterAim(Camera *camera);
void __real_camera_enterAim(Camera *camera) {
    calls[1]++;
    camera->DoingAim = 1;
    camera->aim.targetYaw = 10.0f;
    camera->aim.useOverride = enters;
}
void __wrap_camera_updateAim(Camera *camera);
static int ends; /* R is up: the game ends the aim */
void __real_camera_updateAim(Camera *camera) {
    calls[2]++;
    if (ends) camera->DoingAim = 3;
    stickSeen = camera->PadPtr->stick_x | camera->PadPtr->stick_y;
}
void __wrap_sight_startPlayerEffects(Camera *camera, s32 zone);
void __real_sight_startPlayerEffects(Camera *camera, s32 zone) {
    (void)zone;
    calls[3]++;
    thetaSeen = camera->CharPtr->theta;
}

static int fovs;
void __wrap_view_recordFovChange(s32 view, f32 x, f32 y, f32 scale);
void __real_view_recordFovChange(s32 view, f32 x, f32 y, f32 scale) { fovs += view == 0 && x == -9.0f && y == -7.0f && scale == 1.0f; }

static void check(int good, const char *what) {
    if (!good) {
        fprintf(stderr, "play_aim: %s\n", what);
        failures++;
    }
}

static int same(f32 value, f32 want) { return fabsf(value - want) < 0.02f; }

/* One player, who stands in a zone with a drawn weapon. */
static void begin(s32 zone) {
    memset(controls, 0, sizeof(controls));
    memset(cameras, 0, sizeof(cameras));
    memset(movement_obj, 0, sizeof(movement_obj));
    memset(pads, 0, sizeof(pads));
    memset(calls, 0, sizeof(calls));
    memset(&record, 0, sizeof(record));
    angles[0] = angles[1] = 0.0f;
    enters = reads = relax = 0;
    turned[0] = turned[1] = 0.0f;
    gIsMultiplayer = 0;
    owner = 0;
    freeCamera = 0;
    features = PORT_LOOK_AIM;
    gViews[0].fovX = 45.0f;
    port_aimPads(pads); /* no player: nothing stays from the case before */
    movement_obj[0].mv = &controls[0];
    movement_obj[0].energy = 6;
    controls[0].rt_context_b = (u8)zone;
    controls[0].weapon_status = WEAPON_STATUS_READY;
    cameras[0].mv = &controls[0];
    cameras[0].CharPtr = &movement_obj[0];
    cameras[0].PadPtr = &pads[0];
    cameras[0].CharContext = zone;
    cameras[0].aim.distance = 100.0f;
}

/* What the game's shot reads without the wrapper. */
void __wrap_math_getActorAim(Actor *actor, Vec3f *target, Vec3f *dir, Vec3f *offsetDir, f32 pitchOffset);
void __real_math_getActorAim(Actor *actor, Vec3f *target, Vec3f *dir, Vec3f *offsetDir, f32 pitchOffset) {
    (void)actor, (void)pitchOffset;
    memset(target, 0, sizeof(*target));
    if (dir != NULL) memset(dir, 0, sizeof(*dir));
    if (offsetDir != NULL) memset(offsetDir, 0, sizeof(*offsetDir));
}
void actor_splitVelocity(u16 angle, f32 speed, f32 pitch, f32 *outX, f32 *outZ, f32 *outY) { /* actormotion.c */
    const f32 yaw = angle * 9.587380191e-05f, high = pitch * 0.01745329238f;
    *outY = sinf(high) * -speed;
    *outX = cosf(high) * speed * cosf(yaw);
    *outZ = -cosf(high) * speed * sinf(yaw);
}

static void aim(f32 yaw, f32 pitch) {
    movement_obj[0].langle = movement_obj[0].angle = (s32)((yaw + 90.0f) * 65536.0f / 360.0f);
    cameras[0].DoingAim = 2;
    cameras[0].CameraAngle = cameras[0].aim.targetYaw = yaw;
    cameras[0].aim.pitch = cameras[0].aim.targetPitch = pitch;
}

/* The late look of player 1: the factor to the side. lateUp is the factor up and down. */
static f32 lateUp;
static f32 lateOf(f32 view[3]) {
    f32 factor[2];
    port_aimLate(&cameras[0], view, factor);
    lateUp = factor[1];
    return factor[0];
}

/* The pads and the actors of one frame, with a look angle to the right and up. */
static void turn(f32 right, f32 up) {
    angles[0] = right;
    angles[1] = up;
    record.pad[lookPort].x = right != 0.0f || up != 0.0f ? 80 : 0; /* the size does not matter here */
    port_aimPads(pads);
    __wrap_actor_updateAll();
}

static void off(void) {
    static Camera before[4];
    static Actor bodies[26];
    begin(9);
    features = PORT_LOOK_CAMERA;
    aim(100.0f, 0.0f);
    pads[0].stick_x = 80;
    memcpy(before, cameras, sizeof(before));
    memcpy(bodies, movement_obj, sizeof(bodies));
    angles[0] = 5.0f;
    check(!port_aimTakes(&cameras[0]), "no owner without the feature");
    __wrap_actor_updateAll();
    __wrap_camera_updateAim(&cameras[0]);
    __wrap_sight_startPlayerEffects(&cameras[0], 9);
    check(calls[0] == 1 && calls[2] == 1 && calls[3] == 1, "the game's functions run");
    check(!memcmp(before, cameras, sizeof(before)) && !memcmp(bodies, movement_obj, sizeof(bodies)) && pads[0].stick_x == 80,
          "without the feature nothing changes");
    cameras[0].DoingAim = 0;
    __wrap_camera_enterAim(&cameras[0]);
    check(cameras[0].DoingAim == 1 && cameras[0].aim.targetYaw == 10.0f, "the game's own start without the feature");
}

static void start(void) {
    static const struct {
        const char *what;
        s32 zone;
        int script, bot, modern;
    } cases[] = {{"no weapon", 0, 0, 0, 1}, {"a weapon", 9, 0, 0, 1}, {"a script turns it", 0, 1, 0, 0},
                 {"a vehicle", 0xF, 0, 0, 0}, {"a bot", 0, 0, 1, 0}};
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        begin(cases[i].zone);
        enters = cases[i].script;
        controls[0].bot = (u8)cases[i].bot;
        controls[0].pssd_waist_tilt = 1000;
        cameras[0].CameraAngle = 100.0f;
        __wrap_camera_enterAim(&cameras[0]);
        check(cameras[0].DoingAim == (cases[i].modern ? 2 : 1), cases[i].what);
        check(same(cameras[0].aim.targetYaw, cases[i].modern ? 100.0f : 10.0f), cases[i].what);
        if (cases[i].zone == 9) {
            /* The game reads the direction as langle - waist + 0xC000. */
            const f32 yaw = (u16)(movement_obj[0].langle - 1000 + 0xC000) * 360.0f / 65536.0f;
            check(same(yaw, 100.0f), "the body looks where the camera looks");
        }
    }
}

static void look(void) {
    static const struct {
        s32 zone;
        f32 up, down; /* the pitch after a large look angle up and down */
    } limits[] = {{0, -45, 80}, {9, -20, 80}, {0x34, -5, 15}, {0x12, -40, 15}, {2, -37, 30}, {0xA, -37, 30}, {0x13, -37, 30}};
    unsigned i;
    begin(0);
    aim(100.0f, 10.0f);
    turn(5.0f, 4.0f);
    check(same(cameras[0].aim.targetYaw, 95.0f) && same(cameras[0].CameraAngle, 95.0f), "right turns the view at once");
    check(same(cameras[0].aim.pitch, 6.0f) && same(cameras[0].aim.targetPitch, 6.0f), "up lowers the pitch of the game");
    check(same(controls[0].aimYaw, 95.0f) && same(controls[0].aimPitch, 6.0f), "the actors read the new angle");
    check(same(turned[0], 5.0f) && same(turned[1], 4.0f), "the pictures in between know the turn");
    __wrap_actor_updateAll();
    pads[0].stick_x = 80;
    __wrap_camera_updateAim(&cameras[0]);
    check(reads == 1 && same(cameras[0].aim.targetYaw, 95.0f), "an angle counts once");
    check(stickSeen == 0, "the game's aim does not see the left stick");
    turn(-190.0f, 0.0f);
    check(same(cameras[0].aim.targetYaw, 285.0f), "a large turn has no speed limit");
    for (i = 0; i < sizeof(limits) / sizeof(limits[0]); i++) {
        begin(limits[i].zone);
        aim(100.0f, 0.0f);
        turn(0.0f, 200.0f);
        check(same(cameras[0].aim.pitch, limits[i].up), "the limit up");
        check(same(turned[1], -limits[i].up), "and only the real turn");
        turn(0.0f, -200.0f);
        check(same(cameras[0].aim.pitch, limits[i].down), "the limit down");
    }
}

static void waist(void) {
    s32 before;
    int i;
    begin(9);
    aim(270.0f, 0.0f); /* langle 0 */
    turn(20.0f, 0.0f);
    check(controls[0].pssd_waist_tilt == 3640 && movement_obj[0].langle == 0, "the waist turns first");
    for (i = 0; i < 4; i++) turn(20.0f, 0.0f);
    check(controls[0].pssd_waist_tilt == 9000, "the waist stops at its limit");
    check(abs((s16)(movement_obj[0].langle - 9000) + 18204) < 8, "the body turns the rest");
    check(movement_obj[0].angle == movement_obj[0].langle, "the walk goes with the body");
    /* The end: the waist relaxes, and the legs turn under the body, so the direction stays. */
    before = (u16)(movement_obj[0].langle - controls[0].pssd_waist_tilt);
    __wrap_camera_updateAim(&cameras[0]);
    cameras[0].DoingAim = 0;
    relax = -900;
    port_aimFrameEnd();
    __wrap_actor_updateAll();
    check((u16)(movement_obj[0].langle - controls[0].pssd_waist_tilt) != before, "only the end of an aim settles the legs");
    for (i = 0; i < 2; i++) {
        begin(9);
        __wrap_camera_enterAim(&cameras[0]); /* the end of the aim before is over */
        aim(270.0f, 0.0f);
        turn(20.0f, 0.0f);
        ends = 1;
        __wrap_camera_updateAim(&cameras[0]);
        ends = 0;
        movement_obj[0].stunned = i ? 0xFE : 0;
        relax = -900;
        __wrap_actor_updateAll();
        check((u16)movement_obj[0].langle == (u16)-900, "the end of the aim keeps the direction of the view");
        check((u16)movement_obj[0].angle == (i ? 0 : (u16)-900), "and a hit keeps its own direction");
    }
}

/* R goes up with a turned waist. The actors turn the waist back in this frame, before the camera ends the aim. */
static void release(void) {
    static const s32 zones[] = {9, 0x3B};
    int i;
    for (i = 0; i < 4; i++) {
        const int held = i >= 2; /* the waist goes back without a release too, for example in a hit */
        begin(zones[i & 1]);
        __wrap_camera_enterAim(&cameras[0]);
        aim(270.0f, 0.0f); /* langle 0 */
        turn(45.0f, 0.0f);
        check(same(cameras[0].CameraAngle, 225.0f), "a turned waist");
        pads[0].button = held ? R_TRIG : 0;
        relax = -2048;
        angles[0] = 0.0f;
        record.pad[0].x = 0;
        port_aimPads(pads);
        __wrap_actor_updateAll();
        relax = 0;
        ends = !held;
        __wrap_camera_updateAim(&cameras[0]);
        ends = 0;
        port_aimFrameEnd();
        check(same(cameras[0].CameraAngle, held ? 236.25f : 225.0f), held ? "with R, the view goes with the waist" : "the view stays");
        check((u16)movement_obj[0].langle == (held ? 0 : (u16)-2048) && movement_obj[0].angle == movement_obj[0].langle,
              "and the legs turn under it");
    }
}

/* What belongs to one player only. */
static void onePlayer(void) {
    static ActorCtl control;
    begin(9);
    gIsMultiplayer = 1;
    aim(100.0f, 0.0f);
    turn(0.0f, 200.0f);
    check(same(cameras[0].aim.pitch, -45.0f), "in multiplayer, a facing zone has the wide limit up");
    /* Two players in one tank: only the first one drives, and the second one has the gun in his own view. */
    begin(0);
    memset(&control, 0, sizeof(control));
    movement_obj[0].attach_char = 8;
    movement_obj[7].type = ACTOR_TYPE_TANK;
    movement_obj[7].mv = &control;
    gIsMultiplayer = 1;
    gPartnerSlots[0] = 1;
    check(!port_aimDrives(&cameras[0]), "a player with a partner");
    gPartnerSlots[0] = 0;
    check(port_aimDrives(&cameras[0]), "a player without one");
    movement_obj[7].type = 0;
    /* The mouse moved before (leftStick), and it is the mouse of player 1. */
    begin(0);
    gScreenLayout = 1;
    movement_obj[1].mv = &controls[1];
    movement_obj[1].energy = 6;
    cameras[1] = cameras[0];
    cameras[1].CNumber = 1;
    cameras[1].mv = &controls[1];
    cameras[1].CharPtr = &movement_obj[1];
    cameras[1].PadPtr = &pads[1];
    record.mouse[0] = 5;
    port_aimPads(pads);
    aim(100.0f, 0.0f);
    cameras[1].DoingAim = 2;
    pads[0].stick_x = pads[1].stick_x = 80;
    port_aimPads(pads);
    check(pads[0].stick_x == 0 && pads[1].stick_x == 80, "the mouse of player 1 does not take the stick of player 2");
    gScreenLayout = 0;
}

static void shot(void) {
    Vec3f to, up, more;
    begin(9);
    aim(270.0f, 0.0f); /* langle 0: the shot goes along x */
    turn(0.0f, 10.4f);
    check(movement_obj[0].aimPitch == -9, "the body bends at once"); /* 10.4 / 1.0986 = 9.47 */
    __wrap_math_getActorAim(&movement_obj[0], &to, &up, &more, 0.5f);
    check(same(atan2f(to.y, to.x) * 57.29578f, 10.4f) && fabsf(to.z) < 1.0f, "the shot goes exactly to the height of the view");
    check(same(atan2f(up.x, up.y) * 57.29578f, -10.4f) && same(atan2f(more.x, more.y) * 57.29578f, 18.248f), "its other directions");
    movement_obj[1] = movement_obj[0];
    cameras[1] = cameras[0];
    __wrap_math_getActorAim(&movement_obj[1], &to, NULL, NULL, 0.0f);
    check(to.x == 0.0f, "an actor without a view keeps the game's shot");
    cameras[0].DoingAim = 0;
    __wrap_math_getActorAim(&movement_obj[0], &to, NULL, NULL, 0.0f);
    check(to.x == 0.0f, "no aim: the game's shot");
    begin(0x38);
    controls[0].gunRecoil = 0x500;
    aim(270.0f, 0.0f);
    turn(0.0f, 10.4f);
    check(movement_obj[0].aimPitch == -14, "the recoil");
    begin(0);
    aim(270.0f, 0.0f);
    turn(0.0f, 10.4f);
    check(movement_obj[0].aimPitch == 0, "a zone without the bend");
    begin(9); /* a cutscene starts after the read */
    aim(270.0f, 0.0f);
    angles[0] = 5.0f;
    record.pad[0].x = 80;
    port_aimPads(pads);
    cutscene = 1;
    pads[0].stick_x = 7;
    __wrap_actor_updateAll();
    port_aimFrame(&cameras[0]);
    __wrap_camera_updateAim(&cameras[0]);
    check(reads == 0 && same(cameras[0].aim.targetYaw, 270.0f) && stickSeen == 7, "a cutscene has no look angle");
    cameras[0].DoingAim = 0;
    cameras[0].CharContext = 0x16;
    controls[0].SniperState = 2;
    pads[0].stick_x = 7;
    __wrap_sight_startPlayerEffects(&cameras[0], 0x16);
    __wrap_view_recordFovChange(0, -9.0f, -7.0f, 1.0f);
    port_aimFrameEnd();
    check(reads == 0 && controls[0].aimYaw == 0.0f && pads[0].stick_x == 7, "nor at the start of a first-person aim");
    cutscene = 0;
}

static void firstPerson(void) {
    f32 late[3];
    int i;
    begin(0x16);
    cameras[0].CameraAngle = 30.0f;
    movement_obj[0].theta = 300.0f;
    pads[0].button = R_TRIG;
    port_aimPads(pads);
    port_aimFrame(&cameras[0]);
    check(same(movement_obj[0].theta, 210.0f) && controls[0].aimReset == 1, "the game starts the aim where the camera looks");
    __wrap_sight_startPlayerEffects(&cameras[0], 0x16);
    check(same(thetaSeen, 300.0f) && same(movement_obj[0].theta, 300.0f), "Conker gets his direction back at the start");
    movement_obj[0].theta = 300.0f;
    port_aimFrame(&cameras[0]);
    port_aimFollow(&cameras[0]);
    check(same(movement_obj[0].theta, 300.0f), "and also if no aim starts");
    controls[0].weapon_status = WEAPON_STATUS_DRAWING;
    port_aimFrame(&cameras[0]);
    check(same(movement_obj[0].theta, 300.0f), "no start while he draws the weapon");
    begin(0x16);
    controls[0].SniperState = 2;
    controls[0].aimYaw = controls[0].aimYawTarget = 5.0f;
    check(port_aimTakes(&cameras[0]), "the first-person aim takes the look angle");
    turn(10.0f, 4.0f);
    check(same(controls[0].aimYaw, 355.0f) && same(controls[0].aimYawTarget, 355.0f) && same(controls[0].aimPitch, -4.0f),
          "the look angle turns the view");
    turn(0.0f, -500.0f);
    check(same(controls[0].aimPitch, 80.0f), "its limit");
    for (i = 0; i < 3; i++) { /* the turret and the tank: their own limits, and no turn limit */
        static const s32 zones[] = {0x1B, 0x1F, 0x29};
        cameras[0].CharContext = zones[i];
        controls[0].aimPitch = controls[0].aimPitchTarget = 0.0f;
        controls[0].aimYaw = controls[0].aimYawTarget = 100.0f;
        turn(50.0f, 500.0f);
        check(same(controls[0].aimYaw, 50.0f) && same(controls[0].aimPitch, i ? -80.0f : -60.0f), "the gun, up");
        turn(0.0f, -500.0f);
        check(same(controls[0].aimPitch, i ? 30.0f : 50.0f) && same(controls[0].aimPitchTarget, i ? 30.0f : 50.0f), "the gun, down");
        controls[0].savedCameraYaw = 7.0f;
        port_aimFrame(&cameras[0]);
        check(controls[0].savedCameraYaw == 7.0f, "the camera behind the tank comes back as before");
    }
    cameras[0].CharContext = 0x16;
    controls[0].aimYaw = controls[0].aimYawTarget = 355.0f;
    pads[0].stick_x = 80;
    port_aimPads(pads);
    port_aimFrame(&cameras[0]);
    check(pads[0].stick_x == 0 && same(controls[0].savedCameraYaw, 265.0f), "the camera stays there at the end");
    cameras[0].FOVX = -22.5f;
    turned[0] = turned[1] = 0.0f;
    turn(10.0f, 0.0f);
    check(same(turned[0], 5.0f) && same(turned[1], 0.0f), "the real turn with zoom");
    check(same(controls[0].aimYaw, 350.0f), "half the picture, half the turn");
    check(same(lateOf(late), 0.5f) && late[1] == -80.0f && late[2] == 80.0f, "the late turn too, with the limits of this view");
    check(same(lateUp, 0.5f), "and the late turn up and down");
    for (i = 0; i < 3; i++) { /* the turret and the tank */
        static const s32 guns[] = {0x1B, 0x1F, 0x29};
        cameras[0].CharContext = guns[i];
        check(lateOf(late) == 0.0f, "no late turn with a turret");
    }
    cameras[0].CharContext = 0x16;
    controls[0].SniperState = 0;
    cameras[0].DoingAim = 2;
    for (i = 0; i < 4; i++) { /* the aim behind the player: the limits that the turn itself has */
        static const struct { s32 zone; f32 low, high; } aims[] = {{0x34, -5, 15}, {0x12, -40, 15}, {2, -37, 30}, {0x16, -45, 80}};
        cameras[0].CharContext = aims[i].zone;
        cameras[0].aim.pitch = 12.0f;
        check(lateOf(late) == 1.0f && same(late[0], 12.0f) && late[1] == aims[i].low && late[2] == aims[i].high,
              "the limits of the aim");
        check(lateUp == 1.0f, "an aim turns up and down");
    }
    cameras[0].DoingAim = 1;
    check(lateOf(late) == 0.0f, "no late turn before the aim stands");
    cameras[0].DoingAim = 0;
}

/* What camera_updateFirstPersonAim does in the frame that starts the aim, up to the place where it reads the left stick and
   builds the view. */
static void startView(void) {
    port_aimFrame(&cameras[0]);
    controls[0].SniperState = 2;
    controls[0].aimYaw = controls[0].aimYawTarget = movement_obj[0].theta - 90.0f;
    controls[0].aimPitch = controls[0].aimPitchTarget = 0.0f;
    __wrap_sight_startPlayerEffects(&cameras[0], cameras[0].CharContext);
    controls[0].aimReset = 0;
    __wrap_view_recordFovChange(0, -9.0f, -7.0f, 1.0f);
}

/* The first view of a first-person aim has the look angle of its frame, and the left stick is out of it if it does not aim. */
static void firstView(void) {
    static const s32 zones[] = {0x16, 0x18, 0x1B};
    f32 late[3];
    unsigned i;
    int others;
    for (i = 0; i < 3; i++) {
        begin(zones[i]);
        cameras[0].CameraAngle = 200.0f;
        movement_obj[0].theta = 20.0f; /* the turret starts in its own direction */
        fovs = 0;
        pads[0].button = R_TRIG;
        pads[0].stick_y = 80;
        turn(35.0f, 10.0f);
        pads[0].stick_y = 80; /* the read of the camera, also where the walk took it */
        startView();
        check(fovs == 1 && same(controls[0].aimYaw, 255.0f) && same(controls[0].aimYawTarget, 255.0f) &&
              same(controls[0].aimPitch, -10.0f) && same(controls[0].aimPitchTarget, -10.0f), "the first view has the look angle");
        /* The late look counts from this view: its turn is in the sum, and the pitch is the one of the view. */
        check(same(turned[0], 35.0f) && same(turned[1], 10.0f), "the first view tells its turn");
        check(lateOf(late) == (i < 2 ? 1.0f : 0.0f) && (i == 2 || (same(late[0], -10.0f) && late[1] < late[2])),
              "a late turn from the first view on, and none in a turret");
        check(pads[0].stick_x == 0 && pads[0].stick_y == 0, "and the left stick does not move its target");
        pads[0].stick_y = 3;
        __wrap_view_recordFovChange(0, -9.0f, -7.0f, 1.0f);
        check(fovs == 2 && pads[0].stick_y == 3 && same(controls[0].aimYaw, 255.0f), "another change of the zoom does nothing");
        port_aimFrameEnd();
        check(same(controls[0].aimYaw, 255.0f), "one time");
    }
    for (i = 0; i < 2; i++) { /* the look input turned the player before the aim, and the aim starts in the frame of a turn */
        begin(0x16);
        owner = BY_RULE;
        freeCamera = 1;
        cameras[0].Mode = 8;
        cameras[0].AvailableModes = 2;
        cameras[0].CameraAngle = 200.0f;
        cameras[0].eye.z = 100.0f;
        movement_obj[0].langle = 0;
        pads[0].button = R_TRIG;
        controls[0].weapon_status = i ? WEAPON_STATUS_DRAWING : WEAPON_STATUS_READY;
        turns = 1;
        turn(35.0f, 10.0f);
        turns = 0;
        check(same((u16)movement_obj[0].langle / 182.0444f, 325.0f), "the body turns");
        if (i) {
            port_aimFrame(&cameras[0]);
            port_aimFollow(&cameras[0]);
            check(same(cameras[0].CameraAngle, 165.0f), "no aim starts, and the camera turns with the body");
        } else {
            startView();
            check(same(controls[0].aimYaw, 255.0f) && same(controls[0].aimPitch, -10.0f), "the angle is in the view, one time");
        }
        port_aimFrameEnd();
    }
    for (i = 0; i < 2; i++) { /* the gun of the tank turned before the aim, by the aiming and by the free camera */
        static ActorCtl control;
        begin(0x1B);
        memset(&control, 0, sizeof(control));
        movement_obj[0].attach_char = 8;
        movement_obj[7].type = ACTOR_TYPE_TANK;
        movement_obj[7].mv = &control;
        movement_obj[0].theta = 20.0f;
        pads[0].button = R_TRIG;
        owner = i ? PORT_LOOK_CAMERA : PORT_LOOK_AIM;
        turns = i == 0;
        turn(35.0f, 10.0f);
        turns = 0;
        check(!same(control.gunYaw, 0.0f), "the gun turns");
        owner = PORT_LOOK_AIM;
        startView();
        check(same(controls[0].aimYaw, 290.0f) && same(controls[0].aimPitch, -10.0f), "the view does not turn from the gun again");
        port_aimFrameEnd();
        movement_obj[7].type = 0;
    }
    begin(0x18);
    pads[0].button = R_TRIG;
    pads[0].stick_y = 80;
    turn(0.0f, 0.0f);
    startView();
    check(pads[0].stick_y == 80, "a player without look input starts the aim with the left stick");
    begin(0x18); /* player 2 */
    others = strangers;
    gScreenLayout = 1;
    gPlayerChannels[1] = lookPort;
    movement_obj[1] = movement_obj[0];
    controls[1] = controls[0];
    movement_obj[1].mv = &controls[1];
    cameras[1] = cameras[0];
    cameras[1].CNumber = 1;
    cameras[1].mv = &controls[1];
    cameras[1].CharPtr = &movement_obj[1];
    cameras[1].PadPtr = &pads[1];
    gViews[1].fovX = 45.0f;
    turn(35.0f, 10.0f);
    controls[1].SniperState = 2;
    controls[1].aimYaw = controls[1].aimYawTarget = 90.0f;
    __wrap_sight_startPlayerEffects(&cameras[1], 0x18);
    __wrap_view_recordFovChange(1, -9.0f, -7.0f, 1.0f);
    check(same(controls[1].aimYaw, 55.0f) && same(controls[1].aimPitch, -10.0f), "the first view of player 2");
    strangers = others; /* they ask for player 1 */
    gScreenLayout = 0;
    gPlayerChannels[1] = 1;
    begin(0x18);
    features = PORT_LOOK_CAMERA;
    pads[0].stick_y = 80;
    angles[0] = 35.0f;
    startView();
    check(pads[0].stick_y == 80 && same(controls[0].aimYaw, -90.0f) && reads == 0, "without the modern aiming, nothing");
}

/* In multiplayer, the look input of a player is only his own: it brings his sideways walk and no other. */
static void ownHistory(void) {
    int i;
    begin(9);
    gIsMultiplayer = 1;
    gScreenLayout = 1;
    movement_obj[1].mv = &controls[1];
    movement_obj[1].energy = 6;
    controls[1].rt_context_b = 9;
    controls[1].weapon_status = WEAPON_STATUS_READY;
    for (i = 0; i < 2; i++) {
        cameras[i].CNumber = i;
        cameras[i].mv = &controls[i];
        cameras[i].CharPtr = &movement_obj[i];
        cameras[i].PadPtr = &pads[i];
        cameras[i].CharContext = 9;
        cameras[i].Mode = 8;
        cameras[i].AvailableModes = 0x200002;
    }
    gPlayerChannels[1] = 2; /* controllers 1 and 3 */
    owner = BY_RULE;
    turns = 1;
    record.pad[2].x = 5;
    port_aimPads(pads);
    record.pad[2].x = 0;
    pads[0].stick_x = pads[2].stick_x = 80;
    pads[0].button = pads[2].button = 0;
    port_aimPads(pads);
    check(pads[0].stick_x == 80 && pads[0].button == 0, "player 1 did not look yet");
    check(pads[2].stick_x == 0 && pads[2].button == R_CBUTTONS, "player 2 did");
    /* The game sorts the players again for the next match, here controllers 3 and 2. */
    gPlayerChannels[0] = 2;
    gPlayerChannels[1] = 1;
    pads[1].stick_x = pads[2].stick_x = 80;
    pads[1].button = pads[2].button = 0;
    port_aimPads(pads);
    check(pads[1].stick_x == 80 && pads[1].button == 0 && pads[2].stick_x == 0 && pads[2].button == R_CBUTTONS,
          "the history belongs to the controller");
    gPlayerChannels[0] = 0;
    gPlayerChannels[1] = 1;
    turns = 0;
    gScreenLayout = 0;
    gIsMultiplayer = 0;
}

/* A hit has the direction of the knock back in body->angle, and the game turns the body to it or against it. No turn here changes
   that direction before the animation of the hit ends. */
static void hit(void) {
    Actor *body = &movement_obj[0];
    int stunned;
    for (stunned = 0; stunned < 2; stunned++) {
        const u16 back = 0x1234;
        begin(9);
        body->stunned = stunned ? 0xFE : 0;
        body->angle = back;
        cameras[0].CameraAngle = 100.0f;
        __wrap_camera_enterAim(&cameras[0]);
        check(same((u16)body->langle / 182.0444f, 190.0f), "the start turns the body");
        check((u16)body->angle == (stunned ? back : (u16)body->langle), "the start of an aim in a hit");
        body->angle = back;
        turn(80.0f, 0.0f);
        check(controls[0].pssd_waist_tilt == 9000 && !same((u16)body->langle / 182.0444f, 190.0f), "the waist at its limit");
        check((u16)body->angle == (stunned ? back : (u16)body->langle), "the limit of the waist in a hit");
        begin(0x38); /* the look input takes over an aim of the left stick */
        gIsMultiplayer = 1;
        gPlayerChannels[0] = (u8)(1 + 2 * stunned); /* this controller did not look yet */
        body->stunned = stunned ? 0xFE : 0;
        port_aimPads(pads);
        aim(100.0f, 0.0f);
        port_aimPads(pads);
        cameras[0].CameraAngle = 97.0f;
        body->angle = back;
        lookPort = 1 + 2 * stunned;
        turn(0.0f, 1.0f);
        check(!same((u16)body->langle / 182.0444f, 190.0f), "the body comes to the view");
        check((u16)body->angle == (stunned ? back : (u16)body->langle), "the take over in a hit");
        lookPort = 0;
        gPlayerChannels[0] = 0;
        gIsMultiplayer = 0;
        begin(9); /* without R */
        owner = BY_RULE;
        turns = 1;
        cameras[0].Mode = 8;
        cameras[0].AvailableModes = 0x200002;
        body->stunned = stunned ? 0xFE : 0;
        body->angle = back;
        pads[0].stick_x = 80;
        turn(20.0f, 0.0f);
        check(stunned ? (u16)body->angle == back && pads[0].stick_x == 80 && seen == 0 : seen == R_CBUTTONS, "no walk sideways in a hit");
        turns = 0;
    }
}

/* Player 1 has controller 3. */
static void otherController(void) {
    static ActorCtl control;
    begin(9);
    gPlayerChannels[0] = lookPort = 2;
    aim(100.0f, 0.0f);
    turn(20.0f, 0.0f);
    check(same(cameras[0].CameraAngle, 80.0f), "an aim");
    begin(0x3B);
    owner = BY_RULE;
    turns = 1;
    cameras[0].Mode = 8;
    cameras[0].AvailableModes = 0x200002;
    turn(20.0f, 0.0f);
    check(same((u16)movement_obj[0].langle / 182.0444f, 340.0f), "his body without R");
    begin(0);
    memset(&control, 0, sizeof(control));
    owner = PORT_LOOK_AIM;
    movement_obj[0].attach_char = 8;
    movement_obj[7].type = ACTOR_TYPE_TANK;
    movement_obj[7].mv = &control;
    turn(20.0f, 0.0f);
    check(same(control.gunYaw, 20.0f), "the gun of his tank");
    movement_obj[7].type = 0;
    turns = 0;
    gPlayerChannels[0] = lookPort = 0;
}

/* The frame that starts an R aim: the look input turns the view one time, whoever had it before. */
static void startOnce(void) {
    int i;
    for (i = 0; i < 3; i++) { /* the free camera, the camera that turns with the player, and none */
        begin(i == 1 ? 0x3B : 9);
        features |= i == 0 ? PORT_LOOK_CAMERA : 0;
        freeCamera = i == 0;
        owner = BY_RULE;
        turns = i == 1;
        cameras[0].Mode = i == 2 ? 0x40 : 8;
        cameras[0].AvailableModes = i == 1 ? 0x200002 : 2;
        cameras[0].CameraAngle = 200.0f;
        cameras[0].eye.z = 100.0f;
        pads[0].button = R_TRIG;
        turn(35.0f, 10.0f);
        turns = 0;
        port_aimFrame(&cameras[0]);
        port_aimFollow(&cameras[0]); /* the game starts the aim after it */
        __wrap_camera_enterAim(&cameras[0]);
        cameras[0].aim.pitch = cameras[0].aim.targetPitch = 0.0f;
        __wrap_camera_updateAim(&cameras[0]);
        check(same(cameras[0].CameraAngle, 165.0f) && same(cameras[0].aim.pitch, -10.0f), "the first frame of an R aim");
        port_aimFrameEnd();
        turn(0.0f, 0.0f);
        __wrap_camera_updateAim(&cameras[0]);
        check(same(cameras[0].CameraAngle, 165.0f) && same(cameras[0].aim.pitch, -10.0f), "and no turn after it");
    }
}

static void drive(void) {
    static ActorCtl control;
    Actor *body = &movement_obj[7];
    begin(0);
    memset(&control, 0, sizeof(control));
    check(!port_aimDrives(&cameras[0]), "no tank");
    movement_obj[0].attach_char = 8;
    check(!port_aimDrives(&cameras[0]), "something else than a tank");
    body->type = ACTOR_TYPE_TANK;
    body->mv = &control;
    body->theta = 90.0f;
    control.gunYaw = 30.0f;
    cameras[0].CameraAngle = 200.0f;
    check(port_aimDrives(&cameras[0]), "the tank");
    turn(20.0f, 0.0f);
    check(control.gunYaw == 30.0f, "no owner, no turn");
    owner = PORT_LOOK_AIM;
    turns = 1; /* the speed without the boost of an aim */
    turn(20.0f, 0.0f);
    check(same(control.gunYaw, 50.0f), "the look input turns the gun");
    turn(-90.0f, 0.0f);
    check(same(control.gunYaw, 320.0f), "without a speed limit");
    turns = 0;
    owner = PORT_LOOK_CAMERA;
    turn(0.0f, 0.0f);
    check(same(control.gunYaw, 320.0f), "the gun does not move before look input");
    turn(10.0f, 0.0f);
    check(same(control.gunYaw, 80.0f), "the gun points where the free camera looks");
    cameras[0].CameraAngle = 190.0f; /* the free camera used the angle */
    body->theta = 100.0f;
    turn(0.0f, 0.0f);
    check(same(control.gunYaw, 90.0f), "and stays there while the tank turns");
    for (int i = 0; i < 60; i++) turn(0.0f, 0.0f);
    cameras[0].CameraAngle = 0.0f;
    turn(0.0f, 0.0f);
    check(same(control.gunYaw, 90.0f), "the automatic camera does not turn the gun");
    turn(1.0f, 0.0f);
    pads[0].button = D_CBUTTONS;
    turn(0.0f, 0.0f);
    cameras[0].CameraAngle = 50.0f;
    pads[0].button = 0;
    turn(0.0f, 0.0f);
    check(same(control.gunYaw, 281.0f), "C-down ends the free view and the gun stays");
    pads[0].button = D_CBUTTONS;
    turn(10.0f, 0.0f);
    check(same(control.gunYaw, 281.0f), "C-down wins over the look input");
    pads[0].button = 0;
    drops = 1;
    turn(10.0f, 0.0f);
    check(same(control.gunYaw, 281.0f), "until the camera is behind the player");
    drops = 0;
    turn(0.0f, 0.0f);
    check(same(control.gunYaw, 281.0f), "nothing of it comes later");
    turn(10.0f, 0.0f);
    check(!same(control.gunYaw, 281.0f), "then the gun turns again");
    movement_obj[7].type = 0;
}

/* The walk sideways without R is there from the first moment with a gun, also before the first look input of the session. In
   multiplayer it waits for that input, as the aim does. Must run before the first look input of the other tests. */
static void sideAtOnce(void) {
    static const s32 zones[] = {9, 0x16, 0x3B};
    int i, multiplayer;
    for (i = 0; i < 5; i++) { /* the last two are the first two with the free camera on */
        for (multiplayer = 0; multiplayer < 2; multiplayer++) {
            const int free = zones[i % 3] != 0x3B && !multiplayer;
            begin(zones[i % 3]);
            features |= i >= 3 ? PORT_LOOK_CAMERA : 0;
            freeCamera = free;
            gIsMultiplayer = (u8)multiplayer;
            cameras[0].Mode = 8;
            cameras[0].AvailableModes = free ? 2 : 0x200002;
            cameras[0].CameraAngle = 10.0f;
            owner = BY_RULE;
            turns = !free || i < 3;
            check(port_lookOwner(&cameras[0]) == (turns ? PORT_LOOK_AIM : PORT_LOOK_CAMERA), "who turns him");
            pads[0].stick_x = 20;
            pads[0].stick_y = 70;
            turn(0.0f, 0.0f);
            check(pads[0].stick_x == 20 && pads[0].stick_y == 70 && seen == 0, "a run that is a little to the side stays");
            pads[0].stick_x = 80;
            pads[0].stick_y = 0;
            turn(0.0f, 0.0f);
            check(pads[0].stick_x == (multiplayer ? 80 : 0) && (seen == R_CBUTTONS) == !multiplayer, "a walk sideways without look input");
            if (!multiplayer) {
                check(same((u16)movement_obj[0].langle / 182.0444f, 100.0f), "he looks where the camera looks");
            }
            gIsMultiplayer = 0;
            turns = 0;
        }
    }
}

/* Without the free camera, the look input turns the player and his camera also where the C buttons turn it. */
static void turnsAlone(void) {
    f32 late[3];
    begin(9);
    freeCamera = 1;
    owner = BY_RULE;
    turns = 1;
    cameras[0].Mode = 8;
    cameras[0].AvailableModes = 2;
    cameras[0].CameraAngle = 10.0f;
    cameras[0].speed = 3.0f;
    cameras[0].eye.z = 100.0f;
    pads[0].stick_x = -80;
    turn(20.0f, 0.0f);
    check(same((u16)movement_obj[0].langle / 182.0444f, 80.0f), "his walk turns");
    port_aimFollow(&cameras[0]);
    check(same(cameras[0].CameraAngle, 350.0f) && same(cameras[0].eye.x, -34.2f), "and the camera with him");
    check(cameras[0].speed == 3.0f, "the spring of the other camera stays out of it");
    check(same(turned[0], 20.0f) && turned[1] == 0.0f, "the late look hears of this turn");
    check(lateOf(late) == 1.0f && lateUp == 0.0f, "a late turn, only right and left");
    pads[0].button = R_CBUTTONS | L_CBUTTONS;
    pads[0].stick_x = -80;
    turn(0.0f, 0.0f);
    check(pads[0].button == (R_CBUTTONS | L_CBUTTONS), "the camera sees C buttons that the player holds");
    freeCamera = 0; /* a fixed camera */
    pads[0].button = 0;
    pads[0].stick_x = 80;
    turn(0.0f, 0.0f);
    check(pads[0].stick_x == 80 && seen == 0 && port_lookOwner(&cameras[0]) == 0, "a fixed camera has no such walk");
    check(lateOf(late) == 0.0f, "and no late turn");
    turns = 0;
}

/* Beside a wall, the free camera goes to a side by itself. That must not turn the walk sideways, or he would go along the wall
   to the next one. An aim starts where the player looks, and the walk after it too. */
static void sideAtWall(void) {
    Actor *body = &movement_obj[0];
    int i;
    begin(0x16);
    cameras[0].Mode = 8;
    cameras[0].AvailableModes = 2;
    cameras[0].CameraAngle = 10.0f;
    owner = PORT_LOOK_CAMERA;
    pads[0].stick_x = 80;
    turn(0.0f, 0.0f);
    check(same((u16)body->langle / 182.0444f, 100.0f), "the start of the walk");
    pads[0].button = 0;
    pads[0].stick_x = 80;
    cameras[0].CameraAngle = 60.0f;
    turn(0.0f, 0.0f);
    check(seen == R_CBUTTONS && same((u16)body->langle / 182.0444f, 100.0f), "the view turns by itself and the walk stays");
    pads[0].button = 0;
    pads[0].stick_x = -80;
    turn(0.0f, 0.0f);
    check(seen == L_CBUTTONS && same((u16)body->langle / 182.0444f, 150.0f), "the other side counts from the view");
    pads[0].button = 0;
    pads[0].stick_x = -80;
    cameras[0].CameraAngle = 90.0f; /* the view is 30 degrees more than his way */
    turn(5.0f, 0.0f);
    check(same((u16)body->langle / 182.0444f, 149.0f) && body->angle == body->langle,
          "a turn by the player turns his way as much, and his way goes to the view by 2 degrees for each tick");
    for (i = 0; i < 20; i++) {
        pads[0].button = 0;
        pads[0].stick_x = -80;
        cameras[0].CameraAngle -= 5.0f; /* the free camera, after the actors */
        turn(5.0f, 0.0f);
    }
    check(same((u16)body->langle / 182.0444f, (f32)(90 - 5 * 21 + 90)), "until he looks where the camera looks");
    begin(0x3B); /* the camera that stays behind the player comes after him */
    cameras[0].Mode = 8;
    cameras[0].AvailableModes = 0x200002;
    owner = PORT_LOOK_AIM;
    turns = 1;
    turn(0.0f, 0.0f); /* the stick rests, or the walk of the case before goes on */
    pads[0].stick_x = 80;
    turn(0.0f, 0.0f);
    pads[0].button = 0;
    pads[0].stick_x = 80;
    cameras[0].CameraAngle = 4.0f;
    turn(0.0f, 0.0f);
    check(same((u16)body->langle / 182.0444f, 90.0f), "the lag of the camera does not turn the walk");
    turns = 0;
}

/* A walk sideways without R. */
static void side(void) {
    Actor *body = &movement_obj[0];
    int i;
    for (i = 0; i < 2; i++) { /* the camera that stays behind the player, and the free camera */
        begin(i ? 0x16 : 0x3B);
        cameras[0].Mode = 8;
        cameras[0].AvailableModes = i ? 2 : 0x200002;
        cameras[0].CameraAngle = 10.0f;
        body->angle = body->langle = (s16)(100 * 65536 / 360); /* 90 degrees more than the camera, as in bodyYaw */
        owner = i ? PORT_LOOK_CAMERA : PORT_LOOK_AIM;
        turns = !i;
        check(port_aimDrives(&cameras[0]) == !i, "the owner of the look input");
        if (!i) {
            cameras[0].SHitsOffLastFrame = 2; /* the start of a level */
            port_aimFrame(&cameras[0]);
            check(cameras[0].SHitsOffLastFrame == 2, "the counter of the camera stays without an aim");
        }
        pads[0].stick_x = 0;
        pads[0].stick_y = 80;
        turn(20.0f, 0.0f);
        check(pads[0].stick_y == 80 && pads[0].button == 0, "a run forward");
        check(same((u16)body->langle / 182.0444f, 80.0f) && body->angle == body->langle, "the body turns");
        cameras[0].eye.x = 100.0f * sinf(10.0f * 0.0174533f); /* the direction of the camera, from the target */
        cameras[0].eye.z = 100.0f * cosf(10.0f * 0.0174533f);
        port_aimFollow(&cameras[0]);
        port_aimFollow(&cameras[0]);
        check(same(atan2f(cameras[0].eye.x, cameras[0].eye.z) * 57.29578f, i ? 10.0f : -10.0f), "the eye turns with it");
        check(same(cameras[0].CameraAngle, i ? 10.0f : 350.0f) && same(turned[0], i ? 0.0f : 20.0f), "the camera turns one time");
        if (i) cameras[0].CameraAngle = 350.0f; /* the free camera, after the actors */
        body->angle = body->langle = 0; /* he ran to the camera */
        pads[0].stick_x = -80;
        pads[0].stick_y = -60;
        cameras[0].AutoBehindAngleVel = 5.0f;
        turn(0.0f, 0.0f);
        check(cameras[0].AutoBehindAngleVel == (i ? 5.0f : 0.0f), "the spring of the camera stops");
        check(pads[0].stick_x == 0 && pads[0].stick_y == -60 && seen == L_CBUTTONS, "to the left and back");
        check(same((u16)body->langle / 182.0444f, 80.0f) && body->angle == body->langle, "he looks where the camera looks");
        pads[0].button = 0;
        pads[0].stick_x = 80;
        turn(-30.0f, 0.0f);
        check(seen == R_CBUTTONS && same((u16)body->langle / 182.0444f, 110.0f), "a turn while he walks");
        port_aimFollow(&cameras[0]);
        check(same(cameras[0].CameraAngle, i ? 350.0f : 20.0f), "the camera again");
        cameras[0].CameraAngle = 20.0f;
        if (i) {
            const s16 before = body->langle;
            drops = 1;
            turn(30.0f, 0.0f);
            drops = 0;
            pads[0].button = D_CBUTTONS;
            turn(30.0f, 0.0f);
            check(body->langle == before && body->angle == before, "no turn of the body while the camera goes behind him");
            pads[0].button = 0;
            pads[0].stick_x = 80;
            turn(0.0f, 0.0f);
        }
        angles[0] = 0.0f;
        pads[0].button = B_BUTTON | R_CBUTTONS;
        gButtonsPressed[0] = B_BUTTON | L_CBUTTONS | R_CBUTTONS;
        __wrap_actor_updateAll();
        check(gButtonsPressed[0] == (B_BUTTON | L_CBUTTONS) && pads[0].button == B_BUTTON, "the camera does not see the button of the walk");
        pads[0].button = 0;
        pads[0].stick_x = 80;
        controls[0].weapon_status = WEAPON_STATUS_DRAWING;
        turn(0.0f, 0.0f);
        check(pads[0].stick_x == 80 && pads[0].button == 0, "no walk while he draws the weapon");
        controls[0].weapon_status = WEAPON_STATUS_READY;
        controls[0].transport = 1;
        turn(0.0f, 0.0f);
        check(pads[0].stick_x == 80 && pads[0].button == 0 && !port_aimDrives(&cameras[0]), "a vehicle");
        controls[0].transport = 0;
        controls[0].rt_context_b = 0;
        turn(0.0f, 0.0f);
        check(pads[0].stick_x == 80 && pads[0].button == 0 && !port_aimDrives(&cameras[0]), "a place without the walk");
        controls[0].rt_context_b = 0x16;
        cameras[0].Mode = 0x40; /* a fixed camera: the right stick still presses the C buttons */
        owner = 0;
        turn(40.0f, 0.0f);
        check(pads[0].stick_x == 80 && pads[0].button == 0 && !port_aimDrives(&cameras[0]) &&
              same((u16)body->langle / 182.0444f, 110.0f), "a fixed camera");
    }
    turns = 0;
}

static void fixedCamera(void) {
    begin(9);
    cameras[0].SHitsOffLastFrame = 2;
    port_aimFrame(&cameras[0]);
    check(cameras[0].SHitsOffLastFrame == 2, "without an aim it stays");
    aim(0.0f, 0.0f);
    port_aimFrame(&cameras[0]);
    check(cameras[0].SHitsOffLastFrame == 0, "a walk does not end an aim after a fixed camera");
}

static void walk(void) {
    static const struct {
        s32 zone, first;
        int x, y;
        u16 want;
    } cases[] = {
        {0x16, 2, 80, 0, R_CBUTTONS}, {0x16, 2, -80, 0, L_CBUTTONS}, {0x16, 2, 0, 80, U_CBUTTONS}, {0x16, 2, 0, -80, D_CBUTTONS},
        {0x16, 2, 60, 60, R_CBUTTONS | U_CBUTTONS}, {0x16, 2, 80, 20, R_CBUTTONS}, {0x16, 2, 20, 20, 0},
        {9, 0, 0, 80, U_CBUTTONS}, {9, 0, -60, -60, L_CBUTTONS | D_CBUTTONS},     };
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        begin(cases[i].zone);
        controls[0].SniperState = (u8)cases[i].first;
        if (!cases[i].first) aim(0.0f, 0.0f);
        pads[0].stick_x = (s8)cases[i].x;
        pads[0].stick_y = (s8)cases[i].y;
        pads[0].button = R_TRIG;
        port_aimPads(pads);
        check(pads[0].button == (R_TRIG | cases[i].want) && !pads[0].stick_x && !pads[0].stick_y, "the walk in an aim");
        if (pads[0].button != (R_TRIG | cases[i].want)) fprintf(stderr, "play_aim: walk case %u: %04x\n", i, pads[0].button);
    }
    begin(0x16);
    pads[0].stick_x = 80;
    port_aimPads(pads);
    check(pads[0].stick_x == 80 && pads[0].button == 0, "without an aim, the stick stays");
}

/* Where the game has no walk in an aim, the left stick aims as today until the first look input of the aim, and gives 0
   from then on. After the first mouse movement of the session it gives 0 from the start of each aim. */
static int stickOf(int mouse, int look) { /* the left stick that the game sees */
    pads[0].stick_x = 80;
    pads[0].stick_y = -80;
    record.mouse[1] = (s16)mouse;
    record.pad[0].y = (s8)look;
    port_aimPads(pads);
    __wrap_actor_updateAll();
    port_aimFrame(&cameras[0]);
    if (cameras[0].DoingAim) __wrap_camera_updateAim(&cameras[0]);
    port_aimFrameEnd();
    check((pads[0].stick_x == 0) == (pads[0].stick_y == 0) && pads[0].button == 0, "both directions, and no button");
    return pads[0].stick_x;
}

/* A player who did not use the look input in this session yet has the controls of the game, also where the walk is.
   Must run first. */
static void untouched(void) {
    int i;
    for (i = 0; i < 5; i++) {
        static const s32 zones[] = {9, 0x3B, 0, 0x16, 0x1B}; /* the last three in multiplayer, and the turret */
        begin(zones[i]);
        gIsMultiplayer = i >= 2;
        check(stickOf(0, 0) == 80, "no aim");
        if (i >= 3) controls[0].SniperState = 2;
        else aim(100.0f, 0.0f);
        check(stickOf(0, 0) == 80 && stickOf(0, 0) == 80, "the left stick aims before the first look input of the session");
    }
}

/* Nobody walks at the turret, so there the left stick has the rule of the places without the walk. */
static void turretStick(void) {
    begin(0x1B);
    gIsMultiplayer = 1;
    check(stickOf(0, 0) == 80, "no aim");
    controls[0].SniperState = 2;
    check(stickOf(0, 0) == 80, "the left stick aims the turret without look input");
    check(stickOf(0, 5) == 0 && stickOf(0, 0) == 0, "and the first look input takes over");
}

static void leftStick(void) {
    static const s32 zones[] = {0, 2, 0x38, 0x18};
    unsigned i;
    begin(9);
    check(stickOf(0, 0) == 80, "no aim");
    /* the walk also while he draws the weapon: the stick does not turn the view for that time */
    aim(100.0f, 0.0f);
    controls[0].weapon_status = WEAPON_STATUS_DRAWING;
    check(stickOf(0, 0) == 0, "a place with the walk");
    for (i = 0; i < 4 * 2; i++) {
        const s32 zone = zones[i & 3];
        const int mouse = i >= 4; /* the last cases: mouseMoved stays */
        begin(zone);
        check(stickOf(0, 0) == 80, "no aim");
        if (mouse) check(stickOf(-3, 0) == 80 && stickOf(0, 0) == 80, "a mouse without an aim");
        if (zone == 0x18) controls[0].SniperState = 2;
        else aim(100.0f, 0.0f);
        if (mouse) {
            check(stickOf(0, 0) == 0, "after a mouse movement of the session the left stick never aims");
            continue;
        }
        check(stickOf(0, 0) == 80 && stickOf(0, 0) == 80, "the left stick aims without look input");
        if (zone != 0x18) {
            cameras[0].CameraAngle = 97.0f; /* the game's spring is behind the target of the stick */
            check(stickOf(0, 0) == 80 && same(cameras[0].CameraAngle, 97.0f), "and the game's spring moves the view");
        }
        check(stickOf(0, 5) == 0, "the first look input takes over");
        if (zone != 0x18) check(same(cameras[0].CameraAngle, 97.0f), "from the place of the view");
        check(stickOf(0, 0) == 0, "until the aim ends");
        cameras[0].DoingAim = 0;
        controls[0].SniperState = 0;
        check(stickOf(0, 0) == 80, "the end of the aim");
        if (zone == 0x18) controls[0].SniperState = 2;
        else aim(100.0f, 0.0f);
        check(stickOf(0, 0) == 80, "the next aim starts with the left stick again");
        cameras[0].DoingAim = 0;
        controls[0].SniperState = 0;
        check(stickOf(0, 5) == 80, "look input in the read before the start");
        aim(100.0f, 0.0f);
        controls[0].SniperState = 0;
        cameras[0].CameraAngle = 100.0f;
        if (zone != 0x18) check(stickOf(0, 0) == 0, "counts to the aim");
    }
}

int main(void) {
    untouched();
    sideAtOnce();
    ownHistory();
    turnsAlone();
    sideAtWall();
    side();
    off();
    start();
    look();
    waist();
    release();
    shot();
    firstPerson();
    firstView();
    startOnce();
    hit();
    otherController();
    fixedCamera();
    drive();
    walk();
    turretStick();
    leftStick();
    onePlayer();
    check(strangers == 0, "each read of the angle names the owner of the look input");
    if (failures) return 1;
    puts("play_aim: OK");
    return 0;
}
