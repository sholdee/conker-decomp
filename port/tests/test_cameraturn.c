/* Which cameras C left and C right turn (port/src/platform/cameraturn.c), with the game's own camera_updateManualOrbit
   (conker/src/game/Camera/ManualOrbit/manualorbit.c) and stubs for the rest. */
#include "../src/platform/cameraturn.c"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

s32 gCameraFrames;
u8 gFrontEndState;
Actor movement_obj[26];
u8 gIsMultiplayer;
u8 gPlayerChannels[4] = {0, 1, 2, 3};
u16 gButtonsHeld[4];
f32 gFrameDelta = 1.0f;
static int gRotated; /* the turns of the eye that the game asked for */
void math_rotateAroundY(Vec3f *point, Vec3f *pivot, f32 angle, Vec3f *out) {
    (void)point, (void)pivot, (void)out;
    gRotated += angle != 0.0f;
}

#define REQUIRE(x) do { \
    if (!(x)) { \
        fprintf(stderr, "test_cameraturn: line %d: %s\n", __LINE__, #x); \
        exit(1); \
    } \
} while (0)

static Camera cameras[4];
static ActorCtl controls[4];
static OSContPad pads[4];

static void clear(void) {
    int i;
    memset(cameras, 0, sizeof(cameras));
    memset(pads, 0, sizeof(pads));
    memset(controls, 0, sizeof(controls));
    memset(movement_obj, 0, sizeof(movement_obj));
    memset(gButtonsHeld, 0, sizeof(gButtonsHeld));
    for (i = 0; i < 4; i++) {
        cameras[i].CNumber = i;
        cameras[i].PadPtr = &pads[i];
        movement_obj[i].mv = &controls[i];
        cameras[i].AvailableModes = 2;
        gPlayerChannels[i] = i;
    }
}

static void press(int player, u16 buttons) {
    gButtonsHeld[player] = pads[player].button = buttons;
}

/* A camera frame, as camera_updateAll: players is a bit for each player whose camera reaches the turn. */
static void frame(unsigned players) {
    int i;
    for (i = 0; i < 4; i++) {
        if (players >> i & 1) {
            __wrap_camera_updateManualOrbit(&cameras[i]);
        }
    }
    gCameraFrames++;
}

int main(void) {
    int i;
    clear();
    REQUIRE(port_cameraTurns() == 0); /* before the first camera */
    frame(1);
    REQUIRE(port_cameraTurns() == 1 && port_cameraTurns() == 1); /* no button is down: the next press turns it */
    press(0, L_CBUTTONS);
    gRotated = 0;
    frame(1);
    REQUIRE(gRotated == 1 && cameras[0].orbitDir == -1 && port_cameraTurns() == 1); /* the game's function ran */
    press(0, R_CBUTTONS);
    frame(1);
    REQUIRE(cameras[0].orbitDir == 1 && port_cameraTurns() == 1);

    /* An aim, a cutscene, the pause and a death: the camera frame comes, but the game does not call the turn. */
    frame(0);
    REQUIRE(port_cameraTurns() == 0);
    frame(1);
    REQUIRE(port_cameraTurns() == 1);

    /* The camera that the game holds behind the player, and unk698: the function runs and the button does nothing. */
    cameras[0].AvailableModes = 0x200002;
    frame(1);
    REQUIRE(port_cameraTurns() == 0);
    cameras[0].AvailableModes = 2;
    cameras[0].unk698 = 1;
    frame(1);
    REQUIRE(port_cameraTurns() == 0);
    cameras[0].unk698 = 0;
    frame(1);
    REQUIRE(port_cameraTurns() == 1);

    /* camera_filterButtons took the button away. */
    pads[0].button = 0;
    frame(1);
    REQUIRE(port_cameraTurns() == 0);
    press(0, U_CBUTTONS);
    frame(1);
    REQUIRE(port_cameraTurns() == 1);

    /* The front end works over a level whose camera turns. */
    gFrontEndState = 3;
    REQUIRE(port_cameraTurns() == 0);
    frame(1);
    REQUIRE(port_cameraTurns() == 0);
    gFrontEndState = 0;
    REQUIRE(port_cameraTurns() == 1);

    /* The walk to the side uses the buttons in the same frame. */
    static const struct { u8 zone, physics, transport; int multi, turns; } places[] = {
        {9, 0, 0, 0, 0}, {9, 1, 0, 0, 1}, {0x16, 0, 0, 0, 0}, {0x3B, 0, 0, 0, 0}, {0x3B, 0, 3, 0, 1}, {0, 0, 0, 0, 1},
        {0x1F, 0, 0, 0, 1}, {0, 0, 0, 1, 0}, {0, 0, 2, 1, 1}, {9, 0, 0x10, 0, 0},
    };
    for (i = 0; i < (int)(sizeof(places) / sizeof(places[0])); i++) {
        controls[0].rt_context_b = places[i].zone;
        controls[0].matrix_physics = places[i].physics;
        controls[0].transport = places[i].transport;
        gIsMultiplayer = places[i].multi;
        REQUIRE(port_cameraTurns() == (unsigned)places[i].turns);
    }
    gIsMultiplayer = 0;
    controls[0].transport = 0;
    controls[0].rt_context_b = 9;
    movement_obj[0].shad = 50.0f; /* a jump: the held button keeps its meaning */
    REQUIRE(port_cameraTurns() == 0);
    controls[0].rt_context_b = 0;
    REQUIRE(port_cameraTurns() == 1);

    /* The gun of the tank, and another object that carries the player. */
    movement_obj[7].type = ACTOR_TYPE_TANK;
    movement_obj[0].attach_char = 8;
    REQUIRE(port_cameraTurns() == 0);
    movement_obj[0].attach_char = 9;
    REQUIRE(port_cameraTurns() == 1);
    movement_obj[0].attach_char = 0;
    movement_obj[0].mv = NULL; /* no player yet */
    REQUIRE(port_cameraTurns() == 1);

    /* A level starts: the camera frames count from 0 again and come to the number of the last turn. */
    clear();
    gCameraFrames = 848;
    frame(1);
    REQUIRE(port_cameraTurns() == 1);
    gCameraFrames = 0; /* camera_initViews */
    REQUIRE(port_cameraTurns() == 0);
    for (i = 0; i < 860; i++) { /* a cutscene */
        frame(0);
        REQUIRE(port_cameraTurns() == 0);
    }
    frame(1);
    REQUIRE(port_cameraTurns() == 1);

    /* The players and their controllers. */
    clear();
    frame(5);
    REQUIRE(port_cameraTurns() == 5);
    gPlayerChannels[0] = 3;
    gPlayerChannels[2] = 1;
    REQUIRE(port_cameraTurns() == 10);
    gPlayerChannels[2] = 4; /* no controller */
    REQUIRE(port_cameraTurns() == 8);
    clear();
    frame(15);
    REQUIRE(port_cameraTurns() == 15);
    frame(6);
    REQUIRE(port_cameraTurns() == 6);

    /* The level ended: reads come, but no camera frame. */
    for (i = 0; i < OLD_READS; i++) {
        REQUIRE(port_cameraTurns() == 6);
    }
    REQUIRE(port_cameraTurns() == 0 && port_cameraTurns() == 0);
    gCameraFrames = 0; /* camera_initViews */
    frame(0);
    REQUIRE(port_cameraTurns() == 0);
    frame(1);
    REQUIRE(port_cameraTurns() == 1);
    return 0;
}
