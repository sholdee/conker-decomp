/* The look record of the modern controls (play_look.h). No strict program compiles this file. */
#include "play_look.h"
#include "play_aim.h"
#include "play_freecam.h"
#include "conker/game.h"
#include "conker/actor.h"
#include "conker/cont.h"
#include "conker/cutscene.h"
#include "conker/level.h"
#include "conker/save.h"
#include "conker/view.h"
#include "port/host.h"
#include "port/memory.h"
#include "../../rt64/inproc.h"
#include "play_side.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(sizeof(PortLookRecord) == 32, "the look record of the launcher (launcher/look.h)");
_Static_assert(sizeof(PortLookReport) == 28, "the look report to the launcher (launcher/look.h)");

/* At 100 percent, full stick turns the free camera 200 degrees in a second and an aim 72 degrees, because the player makes
   small corrections near a target. The turn of the player who has a gun out and does not aim is between them. Test play
   gave these speeds. 20 counts of the mouse turn each one degree. */
#define STICK_DEGREES (200.0f / 60.0f)
#define AIM_STICK_DEGREES (72.0f / 60.0f)
#define TURN_STICK_DEGREES (120.0f / 60.0f)
#define MOUSE_DEGREES 0.05f
/* The boost, for the turn to a far target: if the stick stays at its left or right edge while the player aims, the turn
   speed rises evenly to BOOST_DEGREES. When the stick leaves the edge or goes to the other side, the boost is gone at once,
   so the player can stop on a target. Up and down have no boost. All times are in 1/60 second of the game. */
#define BOOST_DEGREES (156.0f / 60.0f)
#define BOOST_DELAY 6.0f
#define BOOST_RAMP 15.0f
#define BOOST_EDGE 76 /* of 80, the length of the stick after its dead zone */
#define BOOST_SIDE 2  /* X is at least so many times Y */
/* The movement of a longer gap between two reads (a level that loads) is dropped, not stored for later. */
#define MOUSE_AGE 250000000ull
#define TEXT(value) TEXT_OF(value)
#define TEXT_OF(value) #value
#define REVISION_TEXT TEXT(PORT_LOOK_REVISION) ":" /* the start of PORT_LIVE_LOOK */

static PortLookRecord record;
static PortLookReport report;
static int taken; /* a record came */
static unsigned owners[4]; /* ownerInPlay of each player's camera, after the last update of the cameras */
static int updating;      /* in camera_updateAll */
/* The late look: all counts of the mouse from conker_gpu_mouse, all degrees of the stick, and the last read. */
static long long total[2];
static double sticks[2];
static unsigned long long readTime;
static struct {
    s32 ticks; /* how long the stick is at the edge */
    s8 side;   /* 1 right, -1 left, 0 not at the edge */
    u8 used;   /* an aim used the angle of the last read */
} boosts[MAXCONTROLLERS];

unsigned port_lookFeatures(void) {
    static int features = -1;
    if (features < 0) {
        const char *value = host_getenv("PORT_LIVE_LOOK");
        features = 0;
#ifdef PORT_LOOK_SCRIPT
        if ((features = (int)port_lookScript()) != 0) {
            return (unsigned)features;
        }
#endif
        if (value != NULL) {
            const size_t length = sizeof(REVISION_TEXT) - 1;
            const char *which = strncmp(value, REVISION_TEXT, length) == 0 ? value + length : "";
            if (which[0] < '1' || which[0] > '0' + (PORT_LOOK_CAMERA | PORT_LOOK_AIM) || which[1] != '\0') {
                port_fatal("PORT_LIVE_LOOK: this program does not know the look record %s", value);
            }
            features = which[0] - '0';
        }
    }
    return (unsigned)features;
}

const PortLookRecord *port_look(void) {
    return taken ? &record : NULL;
}

/* The time at full boost that gives the same turn as the boost of the first TICKS at the edge. */
static f32 boosted(s32 ticks) {
    const f32 ramp = ticks - BOOST_DELAY;
    return ramp <= 0.0f ? 0.0f : ramp < BOOST_RAMP ? ramp * ramp / (2.0f * BOOST_RAMP) : ramp - BOOST_RAMP / 2.0f;
}

/* The part of this frame's TICKS that the boost turns. A read whose angle no aim uses ends the boost (pads). */
static f32 boost(int port, s32 ticks) {
    const int x = record.pad[port].x, y = record.pad[port].y;
    const s32 before = boosts[port].ticks, longest = (s32)(BOOST_DELAY + BOOST_RAMP);
    const s8 side = x * x + y * y < BOOST_EDGE * BOOST_EDGE || abs(x) < BOOST_SIDE * abs(y) ? 0 : x > 0 ? 1 : -1;
    boosts[port].used = 1;
    if (side == 0 || side != boosts[port].side) {
        boosts[port].side = side;
        boosts[port].ticks = side != 0 ? ticks : 0;
        return side != 0 ? boosted(ticks) : 0.0f;
    }
    boosts[port].ticks = before + ticks < longest ? before + ticks : longest;
    return boosted(before + ticks) - boosted(before);
}

/* How far this many counts of player 1's mouse turn a view: degrees right (axis 0) or up (axis 1). The late look takes the
   direction from here too. */
static f32 mouseAngle(int axis, f32 counts) {
    const f32 angle = counts * MOUSE_DEGREES * record.percent[2 + axis] / 100.0f;
    return axis ? -angle : angle;
}

void port_lookAngle(int port, s32 ticks, unsigned owner, f32 angle[2]) {
    angle[0] = angle[1] = 0.0f;
    if (!taken || port < 0 || port >= MAXCONTROLLERS || 
        (owner != PORT_LOOK_CAMERA && owner != PORT_LOOK_AIM && owner != PORT_LOOK_TURN)) {
        return;
    }
    f32 x = record.pad[port].x / 80.0f, y = record.pad[port].y / 80.0f;
    f32 length = sqrtf(x * x + y * y);
    if (length > 1.0f) {
        x /= length;
        y /= length;
        length = 1.0f;
    }
    /* A soft start: half of the stick gives about a third of the speed. */
    f32 speed = (owner == PORT_LOOK_AIM ? AIM_STICK_DEGREES : owner == PORT_LOOK_TURN ? TURN_STICK_DEGREES : STICK_DEGREES) *
                ticks * (0.35f + 0.65f * length) / 100.0f;
    /* The view goes the way of the stick, in the free camera as in an aim. This is not the way of C-left and
       C-right, which turn the game's own camera. "Invert camera left/right" (a negative speed) turns the free camera round.
       Left and right, no row turns an aim round. It has its own speed row, whose size is in the speed of its stick Y. Up
       and down, each has its own row for the direction. */
    angle[0] = x * speed * (owner == PORT_LOOK_CAMERA ? record.percent[0] : fabsf((f32)record.percent[1]));
    angle[1] = y * speed * (owner == PORT_LOOK_CAMERA ? record.percent[4] : record.percent[1]);
    if (owner == PORT_LOOK_AIM) {
        angle[0] += x * (BOOST_DEGREES - AIM_STICK_DEGREES) * boost(port, ticks) * abs(record.percent[1]) / 100.0f;
    }
    if (port == 0) {
        angle[0] += mouseAngle(0, record.mouse[0]);
        angle[1] += mouseAngle(1, record.mouse[1]);
    }
}

static s16 count(int value) {
    return (s16)(value > 32767 ? 32767 : value < -32767 ? -32767 : value);
}

static void view(const Vec3f *from, f32 to[3]) {
    const f32 value[3] = {from->x, from->y, from->z};
    int i;
    for (i = 0; i < 3; i++) {
        to[i] = isfinite(value[i]) ? value[i] : 0.0f; /* the movie has no other numbers */
    }
}

/* The demo: os_playDemoInput replaces the pads here (padread.c), so the player's look input must not turn its view either. */
static int attract(void) {
    return gFrontEndState == 2 || gPrevFrontEndState == 2;
}

/* The mouse belongs to the game only here: not in the start of the game, the title and the file menus (the
   front end, where the game also has no rumble), a cutscene, the game's own pause or the demo. */
static int playing(void) {
    return gFrontEndState == 0 && level != LEVEL_FRONTEND && level != LEVEL_FRONTEND_CUTSCENE && !attract() &&
           gCutsceneStates[0] == 0 && !gPaused && !gPauseRequested;
}

int port_lookPlaying(void) { return playing(); }

/* port_lookOwner without the question if the player plays. */
static unsigned ownerInPlay(const Camera *camera) {
    const unsigned features = port_lookFeatures();
    if (!features || camera->CNumber >= 4 || camera->mv == NULL || camera->CharPtr == NULL || camera->mv->bot != 0) {
        return 0;
    }
    /* 3: the player released R, and the camera swings back for up to a second. */
    if ((camera->DoingAim != 0 && camera->DoingAim != 3) || camera->mv->SniperState != 0) {
        return (features & PORT_LOOK_AIM) && port_aimTakes(camera) ? PORT_LOOK_AIM : 0;
    }
    if ((features & PORT_LOOK_CAMERA) && port_freeCameraTakes(camera)) {
        return PORT_LOOK_CAMERA;
    }
    return (features & PORT_LOOK_AIM) && port_aimDrives(camera) ? PORT_LOOK_AIM : 0;
}

unsigned port_lookOwner(const Camera *camera) { return playing() ? ownerInPlay(camera) : 0; }

/* camera_update calls this for each camera in each mode, before it knows which part moves the camera. A cutscene calls it
   too (sequence.c), outside of camera_updateAll. */
void __real_camera_processMessages(Camera *camera);
void __wrap_camera_processMessages(Camera *camera) {
    const unsigned features = updating ? port_lookFeatures() : 0;
    __real_camera_processMessages(camera);
    if (features & PORT_LOOK_CAMERA) {
        port_freeCameraFrame(camera);
    }
    if (features & PORT_LOOK_AIM) {
        port_aimFrame(camera);
    }
}

/* camera_update calls this only if no special mode moved the camera (camera_runSpecialModes). */
void __real_level_runHook(void *camera, s32 levelId);
void __wrap_level_runHook(void *camera, s32 levelId) {
    const unsigned features = port_lookFeatures();
    if (features & PORT_LOOK_CAMERA) {
        port_freeCameraFollow(camera);
    }
    if (features & PORT_LOOK_AIM) {
        port_aimFollow(camera);
    }
    __real_level_runHook(camera, levelId);
}

/* The late look: the pitch and its limits, and the factors of the turn to the side and of the turn up and down. The first one is 0 if
   player 1 has no late turn. Equal limits are no factor of 0: a camera at a stop has no room for the moment, but it still turns
   up and down. */
static void lateView(const Camera *camera, f32 view[3], f32 factor[2]) {
    factor[0] = factor[1] = 0.0f;
    if (!port_lookFeatures() || !taken || !record.window || camera == NULL || gScreenLayout != 0 || !playing() ||
        gPlayerChannels[0] != 0) {
        return;
    }
    /* The star sky comes from the processor as finished points (starsky.c), so the pictures cannot turn it with the world. */
    if (gLevelHeader == NULL || gLevelHeader->skyMode == 1) {
        return;
    }
    switch (port_lookOwner(camera)) {
    case PORT_LOOK_CAMERA:
        if (port_freeCameraDrops(camera->CNumber)) { /* the camera goes behind the player, and no look input counts */
            return;
        }
        port_freeCameraLate(camera, view);
        factor[0] = factor[1] = 1.0f;
        return;
    case PORT_LOOK_AIM:
        port_aimLate(camera, view, factor);
        return;
    default:
        return;
    }
}

/* The late look: the renderer gets the turn of the stick just after the game made it, without a wait for the picture. The mouse
   goes another way, so its part comes off. */
__attribute__((weak)) void conker_gpu_stick(const double turned[2], int ticks, unsigned long long read);
static void lateStick(void) {
    static double before[2];
    f32 view[3], factor[2];
    int i;
    lateView(camera_global_Cameras, view, factor);
    for (i = 0; i < 2; i++) {
        const double turned = port_sideSum[i] - before[i];
        before[i] = port_sideSum[i];
        if (factor[0] != 0.0f && (record.pad[0].x != 0 || record.pad[0].y != 0)) {
            sticks[i] += turned - mouseAngle(i, record.mouse[i]) * factor[i];
        }
    }
    if (conker_gpu_stick) conker_gpu_stick(sticks, gFrameTicks, readTime);
}

void __real_camera_updateAll(void);
void __wrap_camera_updateAll(void) {
    int i;
    updating = 1;
    __real_camera_updateAll();
    updating = 0;
    if (!port_lookFeatures()) {
        return;
    }
    if (port_lookFeatures() & PORT_LOOK_AIM) {
        port_aimFrameEnd();
    }
    /* The next read asks for the owner when these cameras can be gone (a new level), so it gets a copy. The
       copy does not ask if the player plays, because pads() asks that itself: a pause can end between the two. */
    for (i = 0; i < 4; i++) {
        static u8 aimed[4]; /* the kind of aim after the frame before */
        const Camera *camera = &camera_global_Cameras[i];
        const u8 aim = i > gScreenLayout || camera->mv == NULL ? 0
                       : camera->mv->SniperState != 0          ? 2
                                                               : camera->DoingAim != 0 && camera->DoingAim != 3;
        owners[i] = i <= gScreenLayout ? ownerInPlay(camera) : 0;
        if (aim != aimed[i] && gPlayerChannels[i] < MAXCONTROLLERS) {
            boosts[gPlayerChannels[i]].side = 0; /* no boost goes from one aim into the next */
        }
        aimed[i] = aim;
    }
    lateStick();
#ifdef PORT_LOOK_SCRIPT
    port_lookScriptFrame(owners);
#endif
}

/* The late look: what the renderer needs for the late look of the picture that the game submits now. */
void port_lookSubmit(ConkerLook *out) {
    const Camera *camera = camera_global_Cameras;
    f32 view[3], factor[2];
    lateView(camera, view, factor);
    *out = (ConkerLook){.total = {total[0], total[1]}, .stick = {sticks[0], sticks[1]}};
    if (factor[0] == 0.0f) {
        return;
    }
    out->on = 1;
    memcpy(out->eye, &camera->eye, sizeof(out->eye));
    memcpy(out->pivot, camera->mv->SniperState != 0 ? &camera->eye : &camera->target, sizeof(out->pivot));
    out->pitch = view[0];
    out->low = view[1];
    out->high = view[2];
    /* Both features take these angles off, as those of port_lookAngle. */
    out->degrees[0] = mouseAngle(0, 1.0f) * factor[0];
    out->degrees[1] = mouseAngle(1, 1.0f) * factor[1];
}

/* The pads after a read with a look record. Where the look input turns the view, the right stick must not press the C
   buttons too. A C button that something else holds stays. When the look input loses the view (a cutscene, the pause, the
   end of an aim), the stick can still be held. All its C buttons then stay away until the stick rests, because the game
   would see a new press, also from a stick that goes around: C-up changes the distance of the camera, and C-left turns it
   by a step. */
static void pads(OSContPad *data) {
    static u8 used[MAXCONTROLLERS]; /* an owner had this stick, and it did not rest since then */
    int player, port;
    if (playing()) {
        for (player = 0; player < 4; player++) {
            port = gPlayerChannels[player];
            if (owners[player] && port < MAXCONTROLLERS) {
                used[port] = 1;
            }
        }
    }
    for (port = 0; port < MAXCONTROLLERS; port++) {
        if (!boosts[port].used) {
            boosts[port].side = 0; /* no aim since the read before: a pause, a cutscene, a new level */
        }
        boosts[port].used = 0;
        if (record.pad[port].c == 0) {
            used[port] = 0;
        } else if (used[port]) {
            data[port].button &= (u16)~record.pad[port].c;
        }
    }
    if (attract()) {
        memset(record.pad, 0, sizeof(record.pad));
        record.mouse[0] = record.mouse[1] = 0;
    }
    if (playing() && (port_lookFeatures() & PORT_LOOK_AIM)) {
        port_aimPads(data);
    }
}

void __real_osContGetReadData(OSContPad *data);
void __wrap_osContGetReadData(OSContPad *data) {
    static unsigned long long last;
    int fd, movement[2];
    if (!port_lookFeatures()) {
        __real_osContGetReadData(data);
        return;
    }
#ifdef PORT_LOOK_SCRIPT
    if (port_lookScript()) {
        __real_osContGetReadData(data);
        port_lookScriptRead(data, &record);
        taken = 1;
        pads(data);
        return;
    }
#endif
    fd = (int)port_parseUnsigned(host_getenv("PORT_LIVE_PAD_FD"));
    if (host_getenv("PORT_LIVE_MOVIE")) {
        const ActorCtl *player = movement_obj[0].mv;
        if (player != NULL) {
            view(&player->aimEye, report.eye);
            view(&player->aimDir, report.dir);
        }
        if (host_fileWrite(fd, &report, sizeof(report)) != (int)sizeof(report)) {
            port_fatal("movie look report disconnected");
        }
    }
    __real_osContGetReadData(data);
    if (host_fileRead(fd, &record, sizeof(record)) != (int)sizeof(record)) {
        port_fatal("live look record disconnected");
    }
    taken = 1;
    if (record.window) {
        const unsigned long long now = host_nanoseconds();
        readTime = now;
        conker_gpu_mouse(movement, playing());
        total[0] += movement[0];
        total[1] += movement[1];
        if (now - last > MOUSE_AGE) {
            movement[0] = movement[1] = 0;
        }
        last = now;
        record.mouse[0] = count(movement[0]);
        record.mouse[1] = count(movement[1]);
    }
    memcpy(report.mouse, record.mouse, sizeof(report.mouse)); /* also in the demo: a replay compares it */
    pads(data);
}
