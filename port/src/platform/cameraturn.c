/* Which cameras the C buttons turn (cameraturn.h). Only camera_updateManualOrbit turns a camera with C left and C right,
   and the game calls it only where they do that: not in an aim, a cutscene, the pause, the menus or after a death. The
   link wraps it, so the game source does not change. */
#include "cameraturn.h"
#include "conker/actor.h"
#include "conker/camera.h"
#include "conker/cont.h"
#include "conker/game.h"
#include "conker/save.h"

#define SIDEWAYS (L_CBUTTONS | R_CBUTTONS)
#define OLD_READS 30 /* reads without a camera frame: the game left the level */

static s32 turned[4] = {-2, -2, -2, -2}; /* by player: the last camera frame (gCameraFrames) in which they turned it */

void __real_camera_updateManualOrbit(Camera *camera);
void __wrap_camera_updateManualOrbit(Camera *camera) {
    const unsigned player = camera->CNumber;
    if (player < 4) {
        /* camera_filterButtons took the held button away, so something else can use it in this place. */
        const int taken = (gButtonsHeld[player] & SIDEWAYS) && !(camera->PadPtr->button & SIDEWAYS);
        turned[player] = (camera->AvailableModes & 0x200000) || camera->unk698 != 0 || taken ? -2 : gCameraFrames;
    }
    __real_camera_updateManualOrbit(camera);
}

/* The camera can turn in the same frame in which the two buttons do something else for the player. One word serves both
   uses, so these get the real button. They are the only two in play (the buttons 1 and 2 in the game source). */
static int busy(const Actor *actor) {
    const ActorCtl *mv = actor->mv;
    const int seat = actor->attach_char; /* 1 + the slot of the object that carries the player */
    if (mv == NULL) {
        return 0;
    }
    /* The gun of the tank (weapon_updateTank). */
    if (seat > 0 && seat <= 26 && movement_obj[seat - 1].type == ACTOR_TYPE_TANK) {
        return 1;
    }
    /* The walk to the side (movement.c, "dirMask"), without the conditions that end in a moment (a jump, a stun, the draw
       of the weapon): the camera must not turn back while the player holds the button through a jump. */
    return !(mv->transport & 0xF) && (gIsMultiplayer != 0 || (mv->rt_context_b == 9 && mv->matrix_physics == 0) ||
                                      mv->rt_context_b == 0x16 || mv->rt_context_b == 0x3B);
}

unsigned port_cameraTurns(void) {
    static s32 frame;
    static unsigned reads;
    unsigned player, ports = 0;
    if (gCameraFrames < frame) { /* a level started (camera_initViews): the old frame numbers mean nothing */
        for (player = 0; player < 4; player++) {
            if (turned[player] > gCameraFrames) {
                turned[player] = -2;
            }
        }
    }
    reads = frame == gCameraFrames ? reads + 1 : 0;
    frame = gCameraFrames;
    /* The front end reads the two buttons too, also over a level whose camera turns. */
    if (gFrontEndState != 0 || reads > OLD_READS) {
        return 0;
    }
    for (player = 0; player < 4; player++) {
        /* camera_updateAll counts the frame at its end, so the last whole frame has the number before this one. */
        if (gPlayerChannels[player] < MAXCONTROLLERS && (turned[player] == frame || turned[player] == frame - 1) &&
            !busy(&movement_obj[player])) {
            ports |= 1u << gPlayerChannels[player];
        }
    }
    return ports;
}
