#ifndef PORT_PLAY_AIM_H
#define PORT_PLAY_AIM_H

/*
 * The modern aiming (play_look.h): the look input turns the aim, and without R the gun of a tank or a player in
 * a place with the sideways walk. play_look.c calls these functions only while PORT_LOOK_AIM is on. No strict program compiles this file.
 */
#include <ultra64.h>
#include "conker/camera.h"

/* Whether the look input turns the aim of this camera's player, who aims (port_lookOwner). */
int port_aimTakes(const Camera *camera);
/* Whether the look input turns the gun of a tank, or a player and the camera that stays behind him, without R.
   port_lookOwner asks this only if the free camera does not take the stick. */
int port_aimDrives(const Camera *camera);
/* Before the game moves this camera in a frame, in each mode of the camera: also in the first-person aim, with a fixed
   camera and in a script or a cutscene. The game took the camera's messages just before. In
   the pause, a call comes only while a cutscene or a camera command of a script runs. So ask port_lookOwner before you use
   the look angle: it is 0 where the player does not play. */
void port_aimFrame(Camera *camera);
/* After port_aimFrame, only if no special mode moved the camera: not in the first-person aim, not in the frame that
   starts it, and not with a fixed or scripted camera. It comes also while the camera moves from one mode to
   another (camera->transition). The R aim starts after this call. */
void port_aimFollow(Camera *camera);
/* After the game moved all cameras. */
void port_aimFrameEnd(void);
/* The late look: the pitch of the aim and its limits, and the factors of the turn to the side and of the turn up and down. A factor of
   0: this view never turns that way. */
void port_aimLate(const Camera *camera, f32 view[3], f32 factor[2]);
/* The pads just after a controller read, before the game sees them. The game is in the state of the last frame. The call
   comes only while the player plays: not in a cutscene, the pause, the front end or the demo. */
void port_aimPads(OSContPad *data);

#endif
