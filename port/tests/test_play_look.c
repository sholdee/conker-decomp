/* The look record of the modern controls (port/src/play/play_look.c): nothing on the launcher's channel without
   PORT_LIVE_LOOK, the order of the record and the report with it, the angle of a record, and who owns the look input.
   This program is built two times: as a game has play_look.c, and with the script tool (PORT_LOOK_SCRIPT). */
#define _POSIX_C_SOURCE 200809L
#include "../src/play/play_look.h"
#include "../src/play/play_aim.h"
#include "../src/play/play_freecam.h"
#include "../src/play/play_side.h"
#include "../src/replay/oraclevalue.h"
#include "conker/actor.h"
#include "conker/cont.h"
#include "conker/cutscene.h"
#include "conker/game.h"
#include "conker/save.h"
#include "conker/view.h"
#include "port/host.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

Actor movement_obj[26];
static ActorCtl player;
static OSContPad pad, *padTable[4] = {&pad, &pad, &pad, &pad};
OSContPad **gPadTable = padTable; /* look_script.c prints the pads */
s32 level = LEVEL_W1_ROCK_SOLID;
u8 gFrontEndState, gPrevFrontEndState, gCutsceneStates[2], gPaused, gPauseRequested;
static int channel[2], moved[2], failures, plays;

void conker_gpu_mouse(int movement[2], int playing) {
    plays = playing;
    memcpy(movement, moved, sizeof(moved));
    moved[0] = moved[1] = 0;
}

/* cont.c: the state goes out and the four words come in. */
void __wrap_osContGetReadData(OSContPad *data);
void __real_osContGetReadData(OSContPad *data) {
    u32 words[4];
    if (write(channel[0], "S", 1) != 1 || read(channel[0], words, sizeof(words)) != (ssize_t)sizeof(words)) _exit(9);
    data[0].button = (u16)(words[0] >> 16);
}

/* The cameras of two players. The features are stubs here: a takes answers takes[], and the hooks count their calls. */
static Camera cameras[2];
Camera *camera_global_Cameras = cameras;
s32 gScreenLayout = 0;
u8 gPlayerChannels[4] = {0, 1, 4, 4};
static int takes[2], drives, calls[9], messages;

int port_freeCameraTakes(const Camera *camera) { (void)camera; return takes[0]; }
int port_aimTakes(const Camera *camera) { (void)camera; return takes[1]; }
int port_aimDrives(const Camera *camera) { (void)camera; return drives; }
/* The late look: the turns that the camera made (play_side.c), and what the renderer gets of the stick. */
double port_sideSum[2];
void port_lookSubmit(ConkerLook *look); /* play_side.c calls it */
static double lateSticks[2];
static f32 zoom = 1.0f;
void conker_gpu_stick(const double turned[2], int ticks, unsigned long long read) {
    (void)read;
    if (ticks == 2) memcpy(lateSticks, turned, sizeof(lateSticks));
}
s32 gFrameTicks = 2;
static int drops; /* C down: the camera goes behind the player, and no look input counts */
int port_freeCameraDrops(int player) { return player == 0 && drops; }
static LevelHeader header;
LevelHeader *gLevelHeader = &header;
static int stopped; /* the view has no room up and down */
void port_freeCameraLate(const Camera *camera, f32 view[3]) {
    (void)camera;
    view[0] = 7.0f;
    view[1] = stopped ? 7.0f : -10.0f;
    view[2] = stopped ? 7.0f : 50.0f;
}
void port_aimLate(const Camera *camera, f32 view[3], f32 factor[2]) {
    view[0] = 0.0f;
    view[2] = camera->DoingAim ? 60.0f : 0.0f; /* the walk without R turns only right and left */
    if (stopped) view[2] = 0.0f;
    view[1] = -view[2];
    factor[0] = zoom;
    factor[1] = camera->DoingAim ? zoom : 0.0f;
}
void port_freeCameraFrame(Camera *camera) { calls[0] += camera == &cameras[0] && messages == 1; }
void port_aimFrame(Camera *camera) { calls[1] += camera == &cameras[0] && messages == 1; }
void port_freeCameraFollow(Camera *camera) { calls[6] += camera == &cameras[0]; }
void port_aimFollow(Camera *camera) { calls[7] += camera == &cameras[0]; }
void port_aimFrameEnd(void) { calls[2]++; }
void port_aimPads(OSContPad *data) { calls[3] += data != NULL; }
void __wrap_level_runHook(void *camera, s32 levelId);
void __real_level_runHook(void *camera, s32 levelId) { calls[4] += camera == &cameras[0] && levelId == 7; }
void __wrap_camera_updateAll(void);
/* camera_update handles the messages of each camera, and level_runHook comes only if no special mode moves it. */
static int special;
void __wrap_camera_processMessages(Camera *camera);
void __real_camera_processMessages(Camera *camera) { calls[8] += camera == &cameras[0]; messages++; }
void __real_camera_updateAll(void) {
    calls[5]++;
    messages = 0;
    __wrap_camera_processMessages(&cameras[0]);
    if (!special) __wrap_level_runHook(&cameras[0], 7);
}

static void check(int good, const char *what) {
    if (!good) {
        fprintf(stderr, "play_look: %s\n", what);
        failures++;
    }
}

/* The switches of the launcher, with the revision of this program. */
static void features(const char *which) {
    char value[8];
    snprintf(value, sizeof(value), "%d:%s", PORT_LOOK_REVISION, which);
    setenv("PORT_LIVE_LOOK", value, 1);
}

static int near(f32 value, f32 want) {
    return fabsf(value - want) < 0.001f;
}

static size_t waits(u8 *bytes, size_t size) {
    ssize_t got = recv(channel[1], bytes, size, MSG_DONTWAIT);
    return got > 0 ? (size_t)got : 0;
}

/* Each case needs its own process, because the program reads the variable once. */
static void child(const char *name, void (*run)(void)) {
    int status;
    pid_t pid = fork();
    if (pid == 0) {
        char fd[16];
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, channel)) _exit(8);
        snprintf(fd, sizeof(fd), "%d", channel[0]);
        setenv("PORT_LIVE_PAD_FD", fd, 1);
        run();
        _exit(failures != 0);
    }
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status)) {
        fprintf(stderr, "play_look: %s failed\n", name);
        failures++;
    }
}

static void off(void) {
    const u32 words[4] = {0x80000000u, 0, 0, 0};
    OSContPad data[4];
    u8 bytes[64];
    f32 angle[2];
    unsetenv("PORT_LIVE_LOOK");
    setenv("PORT_LIVE_MOVIE", "1", 1);
    moved[0] = 5;
    check(write(channel[1], words, sizeof(words)) == sizeof(words), "write");
    __wrap_osContGetReadData(data);
    check(data[0].button == 0x8000, "the pad without the look record");
    check(waits(bytes, sizeof(bytes)) == 1 && bytes[0] == 'S', "no other byte without the look record");
    check(port_look() == NULL && moved[0] == 5, "no look record");
    port_lookAngle(0, 2, PORT_LOOK_CAMERA, angle);
    check(angle[0] == 0.0f && angle[1] == 0.0f, "no angle");
    takes[0] = takes[1] = 1;
    __wrap_camera_updateAll();
    check(calls[4] == 1 && calls[5] == 1 && calls[8] == 1, "the game's functions run");
    check(!calls[0] && !calls[1] && !calls[2] && !calls[3] && !calls[6] && !calls[7], "no hook without the look record");
}

static void on(void) {
    struct {
        u32 words[4];
        PortLookRecord look;
    } message = {{0x00010000u, 0, 0, 0}, {{{80, 0, 1, 0}, {0, -40, 0, 0}}, {0, 0}, {50, -100, 100, -200, 100}, 1}};
    PortLookReport first, second;
    OSContPad data[4];
    u8 bytes[1024];
    f32 angle[2];
    features("3");
    setenv("PORT_LIVE_MOVIE", "1", 1);
    check(port_lookFeatures() == (PORT_LOOK_CAMERA | PORT_LOOK_AIM), "features");
    player.aimEye.x = 1.5f;
    player.aimDir.z = NAN;
    movement_obj[0].mv = &player;
    moved[0] = 1000; /* before the first read: too old */
    check(write(channel[1], &message, sizeof(message)) == sizeof(message), "write 1");
    __wrap_osContGetReadData(data);
    check(waits(bytes, sizeof(bytes)) == sizeof(first) + 1 && bytes[sizeof(first)] == 'S', "the report, then the state");
    memcpy(&first, bytes, sizeof(first));
    check(first.mouse[0] == 0 && first.eye[0] == 1.5f && first.dir[2] == 0.0f, "the first report");
    check(port_look() != NULL && port_look()->pad[0].x == 80 && port_look()->pad[0].c == 1, "the record");
    check(port_look()->mouse[0] == 0, "old movement is dropped");
    moved[0] = 40;
    moved[1] = -100000;
    check(write(channel[1], &message, sizeof(message)) == sizeof(message), "write 2");
    __wrap_osContGetReadData(data);
    check(port_look()->mouse[0] == 40 && port_look()->mouse[1] == -32767, "the window's movement");
    port_lookAngle(0, 60, PORT_LOOK_AIM, angle);
    check(near(angle[0], 72.0f + 84.0f * 46.5f / 60.0f + 2.0f), "right: a second of full stick and 40 counts");
    check(near(angle[1], -2.0f * 32767 * 0.05f), "a negative speed turns the direction round");
    port_lookAngle(1, 60, PORT_LOOK_AIM, angle);
    check(near(angle[0], 0.0f) && near(angle[1], 72.0f * 0.5f * 0.675f), "port 2 has its own stick and no mouse");
    check(plays == 1, "a level is play");
    {
        u8 *const other[] = {&gCutsceneStates[0], &gPaused, &gPauseRequested};
        unsigned i;
        for (i = 0; i < 9; i++) {
            if (i < 3) *other[i] = 1;
            if (i == 3) gFrontEndState = 2;
            if (i == 4) gPrevFrontEndState = 2;
            if (i == 5) level = LEVEL_FRONTEND;
            if (i == 6) level = LEVEL_FRONTEND_CUTSCENE;
            if (i == 7) gFrontEndState = 11; /* the start of the game, in LEVEL_GENERIC_CUTSCENES */
            if (i == 8) gFrontEndState = 1;  /* the title */
            check(write(channel[1], &message, sizeof(message)) == sizeof(message), "write a state");
            __wrap_osContGetReadData(data);
            check(plays == 0, "a cutscene, the pause, the demo and the front end are not play");
            port_lookAngle(1, 60, PORT_LOOK_AIM, angle);
            check((port_look()->pad[0].x == 0 && port_look()->pad[0].c == 0 && angle[1] == 0.0f) == (i == 3 || i == 4),
                  "no stick in the demo, and only there");
            if (i < 3) *other[i] = 0;
            gFrontEndState = gPrevFrontEndState = 0;
            level = LEVEL_W1_ROCK_SOLID;
        }
        moved[0] = 40;
        moved[1] = -100000;
        check(write(channel[1], &message, sizeof(message)) == sizeof(message), "write 2 again");
        __wrap_osContGetReadData(data);
    }
    /* A replay: the recorded movement, and not the window's. */
    message.look.window = 0;
    message.look.mouse[0] = -7;
    moved[0] = 99;
    (void)waits(bytes, sizeof(bytes));
    check(write(channel[1], &message, sizeof(message)) == sizeof(message), "write 3");
    __wrap_osContGetReadData(data);
    check(waits(bytes, sizeof(bytes)) == sizeof(second) + 1, "the report of read 3");
    memcpy(&second, bytes, sizeof(second));
    check(second.mouse[0] == 40 && second.mouse[1] == -32767, "the report names the movement of the read before it");
    check(port_look()->mouse[0] == -7 && moved[0] == 99, "a replay takes the recorded movement");
    {
        /* Right with the stick alone and with the mouse alone, for both signs of the stick's speed (the camera inversion).
           The view turns to the right in the free camera too. */
        static const struct { unsigned owner; int stick, percent; f32 right; } cases[] = {
            {PORT_LOOK_CAMERA, 80, 50, 100.0f}, {PORT_LOOK_CAMERA, 80, -50, -100.0f}, {PORT_LOOK_CAMERA, 0, 50, 2.0f},
            {PORT_LOOK_CAMERA, 0, -50, 2.0f},    {PORT_LOOK_AIM, 70, 50, 0.875f * 0.91875f * 36.0f}, {PORT_LOOK_AIM, 70, -50, 0.875f * 0.91875f * 36.0f},
            {PORT_LOOK_TURN, 80, 50, 60.0f},     {PORT_LOOK_TURN, 80, -50, 60.0f},
            {PORT_LOOK_AIM, 0, 50, 2.0f},        {PORT_LOOK_AIM, 0, -50, 2.0f},       {0, 80, 50, 0.0f},
            {0, 0, 50, 0.0f},                    {3, 80, 50, 0.0f}};
        for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
            message.look.pad[0].x = (s8)cases[i].stick;
            message.look.mouse[0] = cases[i].stick ? 0 : 40;
            /* The other row must not count. */
            message.look.percent[0] = (s16)(cases[i].owner == PORT_LOOK_CAMERA ? cases[i].percent : 300);
            message.look.percent[1] = (s16)(cases[i].owner == PORT_LOOK_CAMERA ? 300 : cases[i].percent);
            check(write(channel[1], &message, sizeof(message)) == sizeof(message), "write an owner");
            __wrap_osContGetReadData(data);
            port_lookAngle(0, 60, cases[i].owner, angle);
            check(near(angle[0], cases[i].right) && angle[1] == 0.0f, "the direction for this owner");
        }
        /* Up with the stick alone and with the mouse alone, for both signs of the three rows. Up turns the
           view up in the free camera and in an aim. Each row turns only its own part round. */
        message.look.pad[0].x = 0;
        message.look.mouse[0] = 0;
        for (unsigned i = 0; i < 4 * 8; i++) {
            static const unsigned who[] = {PORT_LOOK_CAMERA, PORT_LOOK_AIM, PORT_LOOK_TURN, 0};
            const int aim = i >> 2 & 1 ? -50 : 50, mouse = i >> 3 & 1 ? -50 : 50, camera = i >> 4 & 1 ? -50 : 50;
            const f32 stick[] = {100.0f * camera / 50, 36.0f * aim / 50, 60.0f * aim / 50, 0.0f};
            message.look.percent[1] = (s16)aim;
            message.look.percent[3] = (s16)mouse;
            message.look.percent[4] = (s16)camera;
            message.look.pad[0].y = 80;
            message.look.mouse[1] = 0;
            check(write(channel[1], &message, sizeof(message)) == sizeof(message), "write a stick up");
            __wrap_osContGetReadData(data);
            port_lookAngle(0, 60, who[i & 3], angle);
            check(angle[0] == 0.0f && near(angle[1], stick[i & 3]), "the stick up");
            message.look.pad[0].y = 0;
            message.look.mouse[1] = -40;
            check(write(channel[1], &message, sizeof(message)) == sizeof(message), "write a mouse up");
            __wrap_osContGetReadData(data);
            port_lookAngle(0, 60, who[i & 3], angle);
            check(angle[0] == 0.0f && near(angle[1], (i & 3) == 3 ? 0.0f : 2.0f * mouse / 100), "the mouse up");
            (void)waits(bytes, sizeof(bytes)); /* else the channel gets full */
        }
        message.look.mouse[1] = 0;
        message.look.pad[0].x = 80;
        message.look.mouse[0] = -7;
    }
    gFrontEndState = 2;
    check(write(channel[1], &message, sizeof(message)) == sizeof(message), "write 4");
    __wrap_osContGetReadData(data);
    port_lookAngle(0, 60, PORT_LOOK_AIM, angle);
    check(angle[0] == 0.0f && angle[1] == 0.0f, "no movement of a replay in the demo");
}

/* All counts that the late look tells. */
static long long total_(void) {
    ConkerLook look;
    port_lookSubmit(&look);
    return look.total[0];
}

/* The late look: the renderer gets the turn of the stick and the degrees of one count of the mouse. Together they are the angle
   of port_lookAngle, for each direction, each owner and each sign of the rows. The owners: the free camera, an aim, and the walk
   without R, whose camera takes only the angle to the right and to the left. */
static void late(void) {
    static const s8 ways[][4] = {{80, 0, 0, 0}, {-80, 0, 0, 0}, {0, 80, 0, 0}, {0, -80, 0, 0}, {0, 0, 40, 0}, {0, 0, -40, 0},
                                 {0, 0, 0, 40}, {0, 0, 0, -40}, {80, 0, -40, 0}, {-60, 30, 25, 15}};
    struct {
        u32 words[4];
        PortLookRecord look;
    } message = {.look = {.window = 1}};
    static Actor body;
    double before[2] = {0.0, 0.0};
    long long counted[2] = {0, 0};
    unsigned i, signs, kind;
    features("3");
    setenv("PORT_LIVE_MOVIE", "1", 1);
    cameras[0].mv = &player;
    cameras[0].CharPtr = &body;
    for (i = 0; i <= sizeof(ways) / sizeof(ways[0]) * 32 * 3; i++) {
        const unsigned n = i ? i - 1 : 0; /* the first read drops the movement before it */
        const s8 *way = ways[n / 96];
        OSContPad data[4];
        ConkerLook look;
        u8 bytes[256];
        f32 angle[2];
        int axis;
        signs = n / 3 % 32;
        kind = n % 3;
        for (axis = 0; axis < 5; axis++) message.look.percent[axis] = (s16)(signs >> axis & 1 ? -70 : 70);
        message.look.pad[0].x = way[0];
        message.look.pad[0].y = way[1];
        moved[0] = way[2];
        moved[1] = way[3];
        takes[0] = kind == 0;
        takes[1] = kind == 1;
        drives = kind == 2;
        cameras[0].DoingAim = kind == 1 ? 2 : 0;
        zoom = kind == 1 ? 0.5f : 1.0f;
        check(write(channel[1], &message, sizeof(message)) == sizeof(message), "write a late read");
        __wrap_osContGetReadData(data);
        (void)waits(bytes, sizeof(bytes));
        port_lookAngle(0, 2, kind == 0 ? PORT_LOOK_CAMERA : kind == 1 ? PORT_LOOK_AIM : PORT_LOOK_TURN, angle);
        if (kind == 2) angle[1] = 0.0f;
        for (axis = 0; axis < 2; axis++) port_sideSum[axis] += angle[axis] * zoom; /* the camera turns by it */
        __wrap_camera_updateAll();
        memset(&look, 0, sizeof(look));
        port_lookSubmit(&look);
        check(look.on == 1, "the late look is on");
        for (axis = 0; axis < 2 && i > 0; axis++) {
            const double stick = look.stick[axis] - before[axis];
            const double mouse = (double)(look.total[axis] - counted[axis]) * look.degrees[axis];
            check(fabs(stick + mouse - angle[axis] * zoom) < 1e-4, "the late turn goes the way of the game's turn");
            check(fabs(lateSticks[axis] - look.stick[axis]) < 1e-9, "the stick goes to the renderer at once");
            check((way[0] || way[1] || fabs(stick) < 1e-9) && (way[2 + axis] || fabs(mouse) < 1e-9), "each part has its own way");
            check((way[axis] == 0 && way[2 + axis] == 0) || (kind == 2 && axis == 1) || fabs(angle[axis]) > 0.01f,
                  "each case turns the view");
        }
        memcpy(before, look.stick, sizeof(before));
        counted[0] = look.total[0];
        counted[1] = look.total[1];
    }
    double perCount = 0.0;
    /* The pictures turn only where the game will turn too. */
    takes[0] = 1;
    takes[1] = drives = 0;
    cameras[0].DoingAim = 0;
    cameras[0].target = (Vec3f){10.0f, 20.0f, 30.0f};
    cameras[0].eye = (Vec3f){11.0f, 21.0f, 31.0f};
    for (i = 0; i < 10; i++) {
        static const char *const names[] = {"a late turn", "no late turn on a split screen", "no late turn below the stars",
            "no late turn while the camera goes behind the player", "no late turn in a replay", "a late turn", "no late turn in the pause",
            "no late turn for another controller", "a late turn in first person", "a late turn after a long wait"};
        const int turns = i == 0 || i == 5 || i > 7;
        const long long old = total_();
        OSContPad data[4];
        ConkerLook look, held;
        u8 bytes[256];
        double stick;
        gPaused = i == 6;
        gPlayerChannels[0] = i == 7;
        player.SniperState = i == 8 ? 2 : 0;
        takes[0] = i != 8;
        takes[1] = i == 8;
        cameras[0].DoingAim = i == 8 ? 2 : 0;
        moved[0] = i == 9 ? 40 : 0;
        moved[1] = 0;
        /* The game drops a movement of a long wait, and the pictures must not keep it for ever. */
        if (i == 9) nanosleep(&(struct timespec){0, 260000000}, NULL);
        message.look.pad[0].x = 80;
        message.look.window = i != 4;
        gScreenLayout = i == 1;
        header.skyMode = i == 2 ? 1 : 4;
        drops = i == 3;
        stick = lateSticks[0];
        check(write(channel[1], &message, sizeof(message)) == sizeof(message), "write a late read");
        __wrap_osContGetReadData(data);
        (void)waits(bytes, sizeof(bytes));
        port_sideSum[0] += 3.0;
        __wrap_camera_updateAll();
        memset(&look, 0, sizeof(look));
        port_lookSubmit(&look);
        check(look.on == turns, names[i]);
        check((fabs(lateSticks[0] - stick) > 0.1) == turns, "and the stick goes with it");
        if (turns) {
            const f32 at = i == 8 ? 11.0f : 10.0f; /* in first person the eye turns about itself */
            check(look.pivot[0] == at && look.pivot[1] == at + 10.0f && look.pivot[2] == at + 20.0f && look.eye[0] == 11.0f &&
                  look.eye[1] == 21.0f && look.eye[2] == 31.0f, "the place of the turn");
            check(i == 8 ? look.pitch == 0.0f && look.low == -60.0f && look.high == 60.0f
                         : look.pitch == 7.0f && look.low == -10.0f && look.high == 50.0f, "the limits of the turn");
            /* A stop without any room is not a view that turns only to the side: the counts keep their size, and the limits hold. */
            stopped = 1;
            port_lookSubmit(&held);
            stopped = 0;
            check(held.on && held.low == held.high && look.degrees[1] != 0.0f && held.degrees[0] == look.degrees[0] &&
                  held.degrees[1] == look.degrees[1], "the size of a count at a stop");
        }
        if (turns && i != 8) perCount = look.degrees[1];
        if (i == 9) check(total_() == old + 40 && look.total[0] == old + 40 && port_look()->mouse[0] == 0, "the counts of a long wait");
    }
    /* The game's own camera leads. After a rest, the stick turns it with C left: the button reaches the game, and
       the pictures do not turn. When the free camera leads again, it brings no turn of the time before. */
    for (i = 0; i < 3; i++) {
        const int pushed = i == 1;
        OSContPad data[4];
        ConkerLook look;
        u8 bytes[256];
        const double stick = lateSticks[0];
        takes[0] = i == 2;
        message.words[0] = pushed ? 0x00020000 : 0;
        message.look.pad[0].x = pushed ? 80 : 0;
        message.look.pad[0].c = pushed ? 2 : 0;
        moved[0] = 0;
        check(write(channel[1], &message, sizeof(message)) == sizeof(message), "write a read at the game's camera");
        __wrap_osContGetReadData(data);
        (void)waits(bytes, sizeof(bytes));
        if (pushed) port_sideSum[0] += 3.0;
        __wrap_camera_updateAll();
        port_lookSubmit(&look);
        check(data[0].button == (pushed ? 2 : 0), "the stick presses C left at the game's camera");
        check(look.on == (i == 2) && fabs(lateSticks[0] - stick) < 1e-9, "no late turn at the game's camera");
    }
    message.look.pad[0].x = 80;
    /* The part of the mouse comes off the turn up and down of the stick, also at a stop without room. */
    for (i = 0; i < 2; i++) {
        OSContPad data[4];
        u8 bytes[256];
        const double stick = lateSticks[1];
        stopped = (int)i;
        moved[0] = 0;
        moved[1] = 40;
        check(write(channel[1], &message, sizeof(message)) == sizeof(message), "write a read at a stop");
        __wrap_osContGetReadData(data);
        (void)waits(bytes, sizeof(bytes));
        port_sideSum[1] += 7.0;
        __wrap_camera_updateAll();
        check(fabs(lateSticks[1] - stick - (7.0 - 40 * perCount)) < 1e-3, "the mouse up and down is no turn of the stick");
    }
    stopped = 0;
    moved[1] = 0;
    gPlayerChannels[0] = 0;
    player.SniperState = 0;
    cameras[0].DoingAim = 0;
}

/* A read with the right sticks of two ports and the speed of an aim. The camera has another speed. */
static void sticks(int x, int y, int x2, int percent) {
    struct {
        u32 words[4];
        PortLookRecord look;
    } message = {{0, 0, 0, 0}, {{{(s8)x, (s8)y, 0, 0}, {(s8)x2, 0, 0, 0}}, {0, 0}, {300, (s16)percent, 100, 100, 100}, 0}};
    OSContPad data[4];
    u8 bytes[16];
    check(write(channel[1], &message, sizeof(message)) == sizeof(message), "write the sticks");
    __wrap_osContGetReadData(data);
    (void)waits(bytes, sizeof(bytes)); /* else the channel gets full */
}

/* The part of the turn of an aim that comes from the boost, in degrees. 1.4 degrees for each tick is the full one. */
#define FULL (84.0f / 60.0f)
static f32 extra(int port, s32 ticks) {
    const f32 x = port_look()->pad[port].x / 80.0f, y = port_look()->pad[port].y / 80.0f;
    const f32 raw = sqrtf(x * x + y * y), length = raw > 1.0f ? raw : 1.0f, scale = abs(port_look()->percent[1]) / 100.0f;
    f32 angle[2];
    port_lookAngle(port, ticks, PORT_LOOK_AIM, angle);
    check(near(angle[1], y / length * 1.2f * ticks * (0.35f + 0.65f * (raw / length))), "up and down have no boost");
    return angle[0] - x / length * 1.2f * ticks * (0.35f + 0.65f * (raw / length)) * scale;
}

static f32 hold(int x, int y, int reads, s32 ticks) {
    f32 sum = 0.0f;
    while (reads-- > 0) {
        sticks(x, y, 0, 100);
        sum += extra(0, ticks);
    }
    return sum;
}

static void full(void) { /* a boost at its end, from nothing */
    hold(0, 0, 1, 2);
    check(near(hold(80, 0, 15, 2), 16.5f * FULL) && near(hold(80, 0, 1, 2), 2.0f * FULL), "the full boost");
}

static void boost(void) {
    f32 angle[2], last = 0.0f;
    int i;
    features("3");
    player.SniperState = 0;
    movement_obj[0].mv = &player;
    cameras[0].mv = &player;
    cameras[0].CharPtr = &movement_obj[0];
    cameras[0].DoingAim = 2;
    takes[1] = 1;
    check(near(hold(80, 0, 3, 2), 0.0f), "no boost in the first tenth of a second");
    for (i = 0; i < 7; i++) {
        const f32 now = hold(80, 0, 1, 2);
        check(now > last && now < 2.0f * FULL, "the ramp rises");
        check(i == 0 || i > 6 || near(now - last, 4.0f / 15.0f * FULL), "evenly");
        last = now;
    }
    check(near(hold(80, 0, 1, 2), (2.0f - 1.0f / 30.0f) * FULL), "the end of the ramp"); /* ticks 20 to 22 */
    check(near(hold(80, 0, 50, 2), 100.0f * FULL), "then the speed stays");
    port_lookAngle(0, 0, PORT_LOOK_AIM, angle);
    check(angle[0] == 0.0f, "no time, no turn");
    /* The game's frame rate changes nothing. */
    hold(0, 0, 1, 2);
    check(near(hold(80, 0, 30, 1), 16.5f * FULL), "one tick in a frame");
    hold(0, 0, 1, 2);
    check(near(hold(80, 0, 10, 3), 16.5f * FULL), "three");
    hold(0, 0, 1, 2);
    check(near(hold(80, 0, 1, 30), 16.5f * FULL), "one long frame");
    /* The edge. */
    full();
    check(near(hold(75, 0, 1, 2), 0.0f) && near(hold(80, 0, 3, 2), 0.0f), "off the edge it is gone, and the delay is back");
    full();
    check(near(hold(76, 0, 1, 2), 0.95f * 2.0f * FULL), "the edge itself");
    check(near(hold(-80, 0, 3, 2), 0.0f) && near(hold(-80, 0, 12, 2), -16.5f * FULL), "the other side starts again");
    full();
    check(near(hold(60, 60, 1, 2), 0.0f) && near(hold(80, 0, 3, 2), 0.0f), "between right and up");
    full();
    check(near(hold(0, 80, 1, 2), 0.0f) && near(hold(0, -80, 20, 2), 0.0f), "up and down");
    hold(0, 0, 1, 2);
    check(hold(72, 36, 15, 2) > 0.85f * 16.5f * FULL, "mostly sideways");
    /* The speed of the row, also with the camera turned round. */
    for (i = 0; i < 2; i++) {
        full();
        sticks(80, 0, 0, i ? -50 : 50);
        check(near(extra(0, 2), FULL), "the row scales the boost");
    }
    /* The free camera and the turn without an aim have none, and they end it. */
    for (i = 0; i < 2; i++) {
        int reads;
        full();
        for (reads = 0; reads < 20; reads++) {
            sticks(80, 0, 0, 100);
            port_lookAngle(0, 2, i ? PORT_LOOK_TURN : PORT_LOOK_CAMERA, angle);
            check(near(angle[0], i ? 240.0f / 60.0f : 3 * 400.0f / 60.0f), "120 degrees without an aim, and 200 for the camera");
        }
        check(near(hold(80, 0, 3, 2), 0.0f), "an aim after it starts from nothing");
    }
    /* A pause, a cutscene, a death, a new level: no aim uses the read. */
    full();
    sticks(80, 0, 0, 100);
    check(near(hold(80, 0, 3, 2), 0.0f), "a read without an aim ends it");
    /* The end of an aim, also if the next one starts in the next frame. */
    __wrap_camera_updateAll();
    full();
    __wrap_camera_updateAll();
    check(near(hold(80, 0, 1, 2), 2.0f * FULL), "it stays while the player aims");
    for (i = 0; i < 4; i++) {
        full();
        if (i == 0) cameras[0].DoingAim = 3;
        if (i == 1) cameras[0].DoingAim = 2;
        if (i == 2) player.SniperState = 2;
        if (i == 3) player.SniperState = cameras[0].DoingAim = 0;
        __wrap_camera_updateAll();
        check(near(hold(80, 0, 3, 2), 0.0f), "it does not go into another aim");
    }
    /* Two players: each stick has its own time. */
    hold(0, 0, 1, 2);
    for (i = 0; i < 30; i++) {
        f32 first, second;
        sticks(80, 0, i < 15 ? 0 : -80, 100);
        first = extra(0, 2);
        second = extra(1, 2);
        check(near(first, i < 3 ? 0.0f : i > 10 ? 2.0f * FULL : first) && near(second, i < 18 ? 0.0f : i > 25 ? -2.0f * FULL : second),
              "two players");
    }
    sticks(0, 0, -80, 100);
    check(near(extra(0, 2), 0.0f) && near(extra(1, 2), -2.0f * FULL), "the end of one is not the end of the other");
}

/* A read of port 1: the buttons, and the C buttons of them that only the right stick presses. C-down is of port 2. */
static u32 stickRead(u32 button, u8 c) {
    struct {
        u32 words[4];
        PortLookRecord look;
    } message = {{button << 16, 0, 0, 0}, {{{80, 80, c, 0}, {0, -80, 4, 0}}, {0, 0}, {100, 100, 100, 100, 100}, 0}};
    OSContPad data[4];
    char sent;
    check(write(channel[1], &message, sizeof(message)) == sizeof(message), "write a read");
    __wrap_osContGetReadData(data);
    check(read(channel[1], &sent, 1) == 1, "the state of a read"); /* else the channel is full after some 200 reads */
    return data[0].button;
}

/* C-right and C-up from the right stick of port 1, C-left and A from something else. */
static u32 ownedRead(void) { return stickRead(0x800B, 9); }
/* The stick goes back to its middle, and the next read of ownedRead is a new press. */
static void stickRests(void) { check(stickRead(0x8002, 0) == 0x8002, "the stick rests"); }

/* The real __real_osContGetReadData of this test fills port 1 only, so view 2 has port 1 in the last case. */
static void owner(void) {
    static const struct {
        const char *features;
        int free, aims, aiming, first;
        unsigned want;
        int drives;
    } cases[] = {
        {"3", 0, 0, 0, 0, 0, 0}, {"3", 1, 1, 0, 0, PORT_LOOK_CAMERA, 0}, {"3", 1, 1, 2, 0, PORT_LOOK_AIM, 0},
        {"3", 1, 1, 0, 1, PORT_LOOK_AIM, 0}, {"3", 1, 0, 2, 0, 0, 0}, {"3", 0, 1, 0, 0, 0, 0},
        /* The camera swings back after the aim: the player does not aim any more. */
        {"3", 1, 1, 3, 0, PORT_LOOK_CAMERA, 0}, {"3", 0, 1, 3, 0, 0, 0}, {"2", 1, 1, 3, 0, 0, 0},
        {"3", 1, 1, 3, 1, PORT_LOOK_AIM, 0},
        {"1", 1, 1, 0, 0, PORT_LOOK_CAMERA, 0}, {"1", 1, 1, 2, 0, 0, 0}, {"2", 1, 1, 0, 0, 0, 0},
        {"2", 1, 1, 1, 0, PORT_LOOK_AIM, 0},
        /* The gun of a vehicle: only without the free camera, and an aim does not ask for it. */
        {"3", 0, 0, 0, 0, PORT_LOOK_AIM, 1}, {"3", 1, 0, 0, 0, PORT_LOOK_CAMERA, 1},
        {"2", 1, 0, 0, 0, PORT_LOOK_AIM, 1},
        {"1", 0, 0, 0, 0, 0, 1}, {"3", 0, 0, 2, 0, 0, 1},
    };
    static ActorCtl players[2];
    static Actor bodies[2];
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        int status;
        pid_t pid = fork();
        if (pid == 0) {
            u32 pad;
            features(cases[i].features);
            unsetenv("PORT_LIVE_MOVIE");
            failures = 0;
            cameras[0].mv = &players[0];
            cameras[0].CharPtr = &bodies[0];
            cameras[0].DoingAim = (s16)cases[i].aiming;
            players[0].SniperState = (u8)cases[i].first;
            takes[0] = cases[i].free;
            takes[1] = cases[i].aims;
            drives = cases[i].drives;
            check(port_lookOwner(&cameras[0]) == cases[i].want, "the owner");
            check(ownedRead() == 0x800B, "no owner before the first update of the cameras");
            __wrap_camera_updateAll();
            check(calls[0] == (cases[i].features[0] != '2') && calls[1] == (cases[i].features[0] != '1') &&
                  calls[2] == calls[1] && calls[3] == calls[1] && calls[4] == 1 && calls[5] == 1 && calls[6] == calls[0] &&
                  calls[7] == calls[1] && calls[8] == 1, "the hooks of the features");
            special = 1; /* the first-person aim, a fixed camera or a scripted one */
            __wrap_camera_updateAll();
            special = 0;
            check(calls[0] == 2 * calls[6] && calls[1] == 2 * calls[7] && calls[4] == 1, "the first hooks run in each mode");
            messages = 0;
            __wrap_camera_processMessages(&cameras[0]);
            check(calls[0] == 2 * calls[6] && calls[1] == 2 * calls[7], "a cutscene moves no camera with its messages");
            /* The cameras of the last level can be gone at the read. */
            camera_global_Cameras = NULL;
            pad = ownedRead();
            check(pad == (cases[i].want ? 0x8002u : 0x800Bu), "only the C buttons of the right stick go, and only with an owner");
            camera_global_Cameras = cameras;
            for (int state = 0; state < 3; state++) {
                u8 *const other[] = {&gPaused, &gPauseRequested, &gCutsceneStates[0]};
                const int aimPads = calls[3];
                *other[state] = 1;
                check(port_lookOwner(&cameras[0]) == 0, "no owner in the pause or a cutscene");
                check(ownedRead() == pad, "the pause and a cutscene do not press a held stick");
                check(calls[3] == aimPads, "the aim gets the pads only while the player plays");
                stickRests();
                check(ownedRead() == 0x800B, "a new press of the stick counts there");
                *other[state] = 0;
                check(ownedRead() == pad, "play again: the owner has the stick");
            }
            /* A camera without a player, one of a bot, and a second view with the channel of port 1. */
            players[0].bot = 1;
            check(port_lookOwner(&cameras[0]) == 0, "a bot has no look input");
            __wrap_camera_updateAll();
            stickRests();
            check(ownedRead() == 0x800B, "a bot keeps its pad");
            players[0].bot = 0;
            cameras[0].mv = NULL;
            check(port_lookOwner(&cameras[0]) == 0, "no player");
            cameras[1] = cameras[0];
            cameras[1].CNumber = 1;
            cameras[1].mv = &players[1];
            players[1].SniperState = (u8)cases[i].first;
            gPlayerChannels[0] = 4;
            gPlayerChannels[1] = 0;
            __wrap_camera_updateAll();
            check(ownedRead() == 0x800B, "one player has no second view");
            gScreenLayout = 1;
            __wrap_camera_updateAll();
            check(ownedRead() == (cases[i].want ? 0x8002u : 0x800Bu), "the second player has the pad of its channel");
            if (failures) fprintf(stderr, "play_look: owner case %u\n", i);
            _exit(failures != 0);
        }
        check(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0, "an owner case");
    }
}

/* The owner goes and comes while the stick is held. A C button that the game did not see must not
   become a new press: C-up changes the distance of the camera, C-left and C-right turn it by a step. */
static void held(void) {
    static ActorCtl control;
    static Actor body;
    static const struct {
        const char *what;
        int free, aim, first, cutscene, pause;
        unsigned button;
        u8 c;
        u32 want;
    } steps[] = {
        {"no owner, stick up", 0, 0, 0, 0, 0, 8, 8, 8}, {"the camera takes a held stick", 1, 0, 0, 0, 0, 8, 8, 0},
        {"the camera gives it back", 0, 0, 0, 0, 0, 8, 8, 0}, {"still held", 0, 0, 0, 0, 0, 8, 8, 0},
        {"the camera again", 1, 0, 0, 0, 0, 8, 8, 0}, {"a cutscene", 1, 0, 0, 1, 0, 8, 8, 0},
        {"the pause", 1, 0, 0, 0, 1, 8, 8, 0}, {"the pause, stick up and right", 1, 0, 0, 0, 1, 9, 9, 0},
        {"the pause, stick right", 1, 0, 0, 0, 1, 1, 1, 0}, {"the pause, the stick rests", 1, 0, 0, 0, 1, 0, 0, 0},
        {"the pause, up again", 1, 0, 0, 0, 1, 9, 9, 9},
        {"play again", 1, 0, 0, 0, 0, 9, 9, 0}, {"the camera swings back", 1, 3, 0, 0, 0, 9, 9, 0},
        {"first-person aim", 1, 0, 2, 0, 0, 9, 9, 0}, {"its end, without the camera", 0, 0, 0, 0, 0, 9, 9, 0},
        {"the keyboard presses C-up too", 0, 0, 0, 0, 0, 9, 1, 8}, {"it stops", 0, 0, 0, 0, 0, 9, 9, 0},
        {"the stick rests", 0, 0, 0, 0, 0, 0, 0, 0}, {"a new press", 0, 0, 0, 0, 0, 9, 9, 9},
    };
    unsigned i;
    features("3");
    unsetenv("PORT_LIVE_MOVIE");
    cameras[0].mv = &control;
    cameras[0].CharPtr = &body;
    takes[1] = 1;
    for (i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        u32 got;
        takes[0] = steps[i].free;
        cameras[0].DoingAim = (s16)steps[i].aim;
        control.SniperState = (u8)steps[i].first;
        gCutsceneStates[0] = (u8)steps[i].cutscene;
        gPaused = (u8)steps[i].pause;
        __wrap_camera_updateAll();
        got = stickRead(steps[i].button, steps[i].c);
        if (got != steps[i].want) {
            fprintf(stderr, "play_look: %s: %x, not %x\n", steps[i].what, got, steps[i].want);
            failures++;
        }
    }
    /* The front end's screens ask for C left and C right, and the right stick gives them there. */
    takes[0] = 1;
    __wrap_camera_updateAll();
    check(stickRead(0, 0) == 0 && stickRead(1, 1) == 0 && stickRead(0, 0) == 0, "the camera has the stick in play");
    gFrontEndState = 1;
    check(stickRead(1, 1) == 1 && stickRead(0, 0) == 0 && stickRead(2, 2) == 2 && stickRead(0, 0) == 0, "C in the front end");
    gFrontEndState = 0;
    level = LEVEL_FRONTEND;
    check(stickRead(1, 1) == 1 && stickRead(0, 0) == 0 && stickRead(2, 2) == 2, "C in the title and its menus");
    level = LEVEL_W1_ROCK_SOLID;
}

static unsigned rnd(unsigned below) {
    static u32 x = 2463534242u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return x % below;
}

/* Random reads with rules that must hold at each of them. Only the stick's buttons go away. While the player
   plays with an owner, the stick presses nothing. After an owner it presses nothing until it rests. */
static void randomReads(void) {
    static ActorCtl control;
    static Actor body;
    unsigned stick = 0, keys = 0, i, pressed = 0, away = 0;
    int owned = 0, rested = 1;
    features("3");
    unsetenv("PORT_LIVE_MOVIE");
    cameras[0].mv = &control;
    cameras[0].CharPtr = &body;
    for (i = 0; i < 20000 && !failures; i++) {
        static const u8 ways[] = {0, 1, 2, 4, 8, 9, 10, 5, 6};
        unsigned c, got;
        if (!rnd(4)) stick = ways[rnd(sizeof(ways))];
        if (!rnd(9)) keys = rnd(3) ? 0 : 1u << rnd(4);
        if (!rnd(6)) takes[0] = (int)rnd(2);
        if (!rnd(6)) takes[1] = (int)rnd(2);
        if (!rnd(8)) cameras[0].DoingAim = (s16)rnd(4);
        if (!rnd(15)) control.SniperState = rnd(2) ? 2 : 0;
        if (rnd(3)) { /* not before each read, as while a level loads */
            const int aims = (cameras[0].DoingAim && cameras[0].DoingAim != 3) || control.SniperState;
            __wrap_camera_updateAll();
            owned = takes[aims];
        }
        if (!rnd(12)) gPaused = (u8)rnd(2);
        if (!rnd(12)) gCutsceneStates[0] = (u8)rnd(2);
        c = stick & ~keys;
        got = stickRead(stick | keys, (u8)c);
        if (c == 0) rested = 1;
        else if (owned && !gPaused && !gCutsceneStates[0]) rested = 0;
        check(got == (rested ? stick | keys : keys), "a random read");
        pressed += rested && c;
        away += !rested;
        if (failures) fprintf(stderr, "play_look: random read %u: stick %x, keys %x, got %x\n", i, stick, keys, got);
    }
    check(pressed > 1000 && away > 1000, "random reads of both kinds");
}

#ifdef PORT_LOOK_SCRIPT
static unsigned turning;
unsigned port_cameraTurns(void) { return turning; }

/* The strict compare: each function reports a difference. */
int __wrap_ovalue_read(OracleValues *v, unsigned source, unsigned value, char *why, unsigned size);
int __wrap_ovalue_endFrame(OracleValues *v, char *why, unsigned size);
int __wrap_ostale_read(OracleStale *s, unsigned site, unsigned char *bytes, unsigned size, char *why, unsigned whySize);
int __wrap_ostale_endFrame(OracleStale *s, char *why, unsigned size);
int __real_ovalue_read(OracleValues *v, unsigned source, unsigned value, char *why, unsigned size) {
    (void)v; (void)source; (void)why; (void)size;
    return (int)value;
}
int __real_ovalue_endFrame(OracleValues *v, char *why, unsigned size) { (void)v; (void)why; return (int)size; }
int __real_ostale_read(OracleStale *s, unsigned site, unsigned char *bytes, unsigned size, char *why, unsigned whySize) {
    (void)s; (void)site; (void)bytes; (void)why; (void)whySize;
    return (int)size;
}
int __real_ostale_endFrame(OracleStale *s, char *why, unsigned size) { (void)s; (void)why; return (int)size; }

static unsigned char staleBytes[8]; /* of site 6, the wall probe of the camera */
static int differs(unsigned any) {
    memset(staleBytes, 0xEE, sizeof(staleBytes));
    return __wrap_ovalue_read(NULL, 0, any, NULL, 0) + __wrap_ovalue_endFrame(NULL, NULL, any) +
           __wrap_ostale_read(NULL, 6, staleBytes, any ? 7 : 0, NULL, 0) + __wrap_ostale_endFrame(NULL, NULL, any);
}

static void scripted(const char *text, const char *mode) {
    FILE *file = fopen("play_look_script.txt", mode);
    if (file == NULL || fputs(text, file) < 0 || fclose(file)) _exit(7);
    setenv("LOOK_SCRIPT", "play_look_script.txt", 1);
}

static OSContPad scriptRead(void) {
    const u32 words[4] = {0x80020000u, 0, 0, 0};
    OSContPad data[4] = {{0}};
    check(write(channel[1], words, sizeof(words)) == sizeof(words), "write a script read");
    __wrap_osContGetReadData(data);
    return data[0];
}

static void script(void) {
    static ActorCtl player1;
    static Actor body;
    OSContPad pad;
    f32 angle[2];
    unsetenv("PORT_LIVE_LOOK");
    setenv("PORT_LIVE_MOVIE", "1", 1);
    /* The last read of a line belongs to it, and a later line goes over an earlier one. */
    scripted("features 1\n1 2 0 80 -80 40 -20 10 8000 0 -70\n2 2 0 0 0 0 0 0 0 0 0\n0 9 1 0 80 0 0 0 0 0 0\n"
             "4 4 0 80 0 0 0 1 0 0 0\n6 6 0 80 0 0 0 0 2 0 0\n7 7 0 -80 -80 0 0 0 2 0 0\n8 8 0 80 0 0 0 1 2 0 0\n"
             "9 9 0 80 0 0 0 0 2 0 0\n9 9 1 80 0 0 0 0 0 0 0\n", "w");
    check(port_lookFeatures() == PORT_LOOK_CAMERA, "the features of the script");
    check(differs(0) == 0 && differs(1) == 0, "a script leaves the recording");
    check(staleBytes[0] == 0x80 && staleBytes[1] == 0x0C && staleBytes[2] == 0 && staleBytes[6] == 0, "an unset local gets the bytes of free play");
    pad = scriptRead();
    check(pad.button == 0x8002 && port_look() != NULL && port_look()->pad[0].x == 0, "read 0 has no input");
    check(port_look()->pad[1].y == 80 && port_look()->pad[1].c == 8, "port 2 has its own stick");
    cameras[0].mv = &player1;
    cameras[0].CharPtr = &body;
    pad = scriptRead();
    check(pad.button == 0x0017 && pad.stick_x == 0 && pad.stick_y == -70, "the buttons, the C buttons and the left stick");
    check(port_look()->pad[0].c == 5, "the C buttons that only the right stick pressed");
    port_lookAngle(0, 60, PORT_LOOK_AIM, angle);
    check(near(angle[0], 72.0f / sqrtf(2.0f) + 2.0f) && near(angle[1], -72.0f / sqrtf(2.0f) + 1.0f), "the angle");
    takes[0] = 1;
    if (freopen("play_look_script.log", "w", stderr) == NULL) _exit(7);
    __wrap_camera_updateAll();
    fflush(stderr);
    {
        char line[64] = "";
        FILE *file = fopen("play_look_script.log", "r");
        if (file == NULL || fgets(line, sizeof(line), file) == NULL || strncmp(line, "look n=1 view=0 ", 16)) _exit(6);
        fclose(file);
    }
    pad = scriptRead();
    check(pad.button == 0x0012 && pad.stick_y == -70, "read 2 is the last one, without the right stick");
    pad = scriptRead();
    check(pad.button == 0x8002 && pad.stick_y == 0, "read 3 is after the line");
    pad = scriptRead();
    check(pad.button == 0x8003 && port_look()->pad[0].c == 0, "a real C button of the script stays, also with an owner");
    takes[0] = 0;
    __wrap_camera_updateAll();
    scriptRead();
    turning = 1;
    pad = scriptRead();
    check(pad.button == 0x8002 && port_look()->pad[0].c == 2, "the stick to the right turns the game's camera with C left");
    pad = scriptRead();
    check(pad.button == 0x8005 && port_look()->pad[0].c == 5, "the stick to the left does it with C right, and C down stays");
    pad = scriptRead();
    check(pad.button == 0x8003 && port_look()->pad[0].c == 2, "a real C right keeps its side beside the stick");
    turning = 2;
    pad = scriptRead();
    check(pad.button == 0x8001 && port_look()->pad[0].c == 1, "only the camera of the port turns");
    check(port_look()->pad[1].c == 2, "and port 2 has its own answer");
    remove("play_look_script.txt");
    remove("play_look_script.log");
}

/* The modern aiming alone: the stick has the sides of its C buttons, also where the game's camera turns. */
static void scriptAim(void) {
    OSContPad pad;
    unsetenv("PORT_LIVE_LOOK");
    setenv("PORT_LIVE_MOVIE", "1", 1);
    scripted("features 2\n0 0 0 80 0 0 0 0 2 0 0\n", "w");
    turning = 15;
    pad = scriptRead();
    check(pad.button == 0x8001 && port_look()->pad[0].c == 1, "the modern aiming alone keeps the sides");
    remove("play_look_script.txt");
}

static void noScript(void) {
    unsetenv("LOOK_SCRIPT");
    unsetenv("PORT_LIVE_LOOK");
    check(port_lookFeatures() == 0 && differs(1) == 4 && differs(0) == 0, "no script, no change of the compare");
}

static void badScripts(void) {
    static const char *const texts[] = {
        "", "1 2 0 0 0 0 0 0 0 0 0\n", "features 0\n", "features 4\n", "features 3\n1 2 0 0 0 0 0 0 0 0\n",
        "features 3\n2 1 0 0 0 0 0 0 0 0 0\n", "features 3\n1 2 4 0 0 0 0 0 0 0 0\n", "features 3\n1 2 0 81 0 0 0 0 0 0 0\n",
        "features 3\n1 2 1 0 0 5 0 0 0 0 0\n", "features 3\n1 2 0 0 0 0 0 10000 0 0 0\n", "features 3\n1 2 0 0 0 0 0 0 0 0 0 0\n",
    };
    unsigned i;
    for (i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
        int status;
        pid_t pid;
        scripted(texts[i], "w");
        fflush(NULL);
        pid = fork();
        if (pid == 0) {
            if (freopen("/dev/null", "w", stderr) == NULL) _exit(0);
            port_lookScript();
            _exit(0);
        }
        if (waitpid(pid, &status, 0) != pid || (WIFEXITED(status) && WEXITSTATUS(status) == 0)) {
            fprintf(stderr, "play_look: script %u was taken\n", i);
            failures++;
        }
    }
    remove("play_look_script.txt");
}
#endif

static void bad(int revision, const char *rest) {
    int status;
    char value[16];
    pid_t pid;
    snprintf(value, sizeof(value), "%d%s", revision, rest);
    setenv("PORT_LIVE_LOOK", value, 1);
    fflush(NULL);
    pid = fork();
    if (pid == 0) {
        if (freopen("/dev/null", "w", stderr) == NULL) _exit(0);
        port_lookFeatures();
        _exit(0);
    }
    check(waitpid(pid, &status, 0) == pid && !(WIFEXITED(status) && WEXITSTATUS(status) == 0),
          "an unknown look record ends the game");
}

static void older(void) { bad(PORT_LOOK_REVISION - 1, ":1"); }
static void newer(void) { bad(PORT_LOOK_REVISION + 1, ":1"); }
static void others(void) { /* the first digit alone, one digit more, and wrong features */
    static const char *const rests[] = {"0:1", ":", ":0", ":4", ":11", "", ":1 "};
    unsigned i;
    if (PORT_LOOK_REVISION > 9) bad(PORT_LOOK_REVISION / 10, ":1");
    for (i = 0; i < sizeof(rests) / sizeof(rests[0]); i++) bad(PORT_LOOK_REVISION, rests[i]);
}

int main(void) {
    child("off", off);
    child("on", on);
    child("boost", boost);
    child("older", older);
    child("newer", newer);
    child("others", others);
    child("owner", owner);
    child("late", late);
    child("held", held);
    child("randomReads", randomReads);
#ifdef PORT_LOOK_SCRIPT
    child("script", script);
    child("scriptAim", scriptAim);
    child("noScript", noScript);
    child("badScripts", badScripts);
#endif
    if (failures == 0) puts("play_look: OK");
    return failures != 0;
}
