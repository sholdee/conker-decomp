#ifndef PORT_PLAY_LOOK_H
#define PORT_PLAY_LOOK_H

#include <ultra64.h>
#include "conker/camera.h"

/*
 * The look record: the right stick of each port and the mouse of player 1, as the modern controls get
 * them. Only the RT64 play programs have it, and only while PORT_LIVE_LOOK is set. The launcher sets that variable only
 * if a modern control is on, and a strict replay hides it (host_getenv). Without it, the exchange with the launcher has
 * the same bytes as before.
 *
 * PORT_LIVE_LOOK is "REVISION:FEATURES". The revision names the rules that turn a record into a movement of the game.
 * A native movie of version 8 stores it, and the launcher replays only its own revision (launcher/look.h). So each change
 * of these rules, also in play_freecam.c and play_aim.c, takes a new revision. Revision 1 had no rule: nothing used
 * the record. In revision 2, a stick that an owner had could press another C button before it rested.
 * Revision 4 had the free camera, with the stick the other way round. Revision 5 was a test build of the modern aiming.
 * In revision 6, the stick turned the free camera as C-left and C-right do, but a view from below could jump over the
 * player's head. Revisions 7 and 8 were test builds with the aiming. Revision 9 keeps such a view below the player.
 * Revision 10 was a test build with the aiming. In revision 11, C-down wins over the look input (turnsBehind). Revisions 12
 * and 13 were test builds with the aiming: the stick turns an aim slower than the free camera, with a boost at its edge.
 * In revision 14, the place of the free camera depends only on the held angle and the room, and not on the last picture.
 * Revision 15 has all of it. In revision 16, stick up moves the free camera up, as stick right moves it to the right.
 * In revision 17, the camera and an aim have their own speed row. In revision 18, the free camera's view goes the way of
 * the stick, as an aim does. In revision 19, the first view of a first-person aim has the angle of its frame,
 * the sideways walk without R does not need the free camera, and the gun of a tank has no boost. In revision 20, no turn
 * changes the direction of a hit, and every start of an aim has the look angle of its frame one time. In revision 21, the view
 * stays where it is when the player releases R with a turned waist.
 */
#define PORT_LOOK_REVISION 21
#define PORT_LOOK_CAMERA 1 /* the free camera */
#define PORT_LOOK_AIM 2    /* the modern aiming */
#define PORT_LOOK_TURN 6   /* the modern aiming while the player does not aim: only for port_lookAngle */

/* The launcher sends one record after the pad words of each read. All values are little-endian integers. */
typedef struct {
    struct {
        s8 x, y;   /* the right stick after its dead zone, -80 to 80, right and up positive */
        u8 c;      /* the C buttons in the pad word that only this stick pressed (bit 0 right, 1 left, 2 down, 3 up) */
        u8 unused; /* 0 */
    } pad[MAXCONTROLLERS];
    s16 mouse[2];   /* the recorded movement in counts, right and down positive (a replay), else 0 */
    s16 percent[5]; /* the speed of stick X for the free camera, of the stick in an aim, of mouse X, of mouse Y, and of
                       stick Y for the free camera. A negative one turns the direction round, in an aim only up and down */
    u16 window;     /* 1: take the movement from the game's own window (live play), and report it */
} PortLookRecord;

/* With a native movie, the game sends this before the state of each read: the movement that the read before it used,
   and where player 1's camera is and looks. A replay compares the camera, so it stops at the first different read. */
typedef struct {
    s16 mouse[2];
    f32 eye[3], dir[3];
} PortLookReport;

unsigned port_lookFeatures(void);         /* PORT_LOOK_CAMERA and PORT_LOOK_AIM, or 0 */
const PortLookRecord *port_look(void);    /* the record of the last read, or NULL */
/* The turn that the last record asks for on this port, in degrees: [0] right, [1] up. OWNER is who uses it. For
   PORT_LOOK_CAMERA and for PORT_LOOK_AIM, the stick and the mouse turn the view to the right and up. The
   stick turns an aim slower, but faster and faster if it stays at its
   left or right edge (the boost), so ask at most once for each read. PORT_LOOK_TURN has the direction and the
   speed row of an aim, and its own speed at 100 percent. Another owner gets no turn. TICKS is the length of the game frame in
   1/60 second, for the stick. The mouse is a distance and needs no time. */
void port_lookAngle(int port, s32 ticks, unsigned owner, f32 angle[2]);
/* Who uses the right stick and the mouse of this camera's player now: PORT_LOOK_AIM while the player aims, else
   PORT_LOOK_CAMERA, else PORT_LOOK_AIM for the gun of a tank or a player with the sideways walk (port_aimDrives), or 0. The player aims in the R aim
   and in the first-person aim. When R is up again (DoingAim 3), the camera of the R aim still swings back for up to a
   second, but the player does not aim any more: the free camera can take the stick at once. It is 0 where the player
   does not play: a cutscene, the pause, the front end and the demo. With 0, the stick presses the C buttons as
   without a modern control. After an owner, the stick presses none of them until it rests. port_aimTakes and
   port_freeCameraTakes are asked at the end of each frame, also in a pause or a cutscene, and need not ask if the
   player plays. */
unsigned port_lookOwner(const Camera *camera);

/* Whether the player plays: no title, menu, demo, cutscene or pause. */
int port_lookPlaying(void);

#ifdef PORT_LOOK_SCRIPT
/* The scripted look input of tests/look_script.c. Only the test program test_side_replay has it. */
unsigned port_lookScript(void); /* the features of the script, or 0 without one */
void port_lookScriptRead(OSContPad *data, PortLookRecord *record);
void port_lookScriptFrame(const unsigned owners[4]);
void port_lookScriptRay(int after); /* before and after the ray of the dot: the ray leaves no trace */
void port_lookScriptDot(int view, const Vec3f *point, const f32 screen[2]); /* the aiming dot, when it is drawn */
#endif

#endif
