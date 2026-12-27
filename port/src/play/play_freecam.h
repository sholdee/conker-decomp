#ifndef PORT_PLAY_FREECAM_H
#define PORT_PLAY_FREECAM_H

/*
 * The free camera (play_look.h): the right stick and the mouse turn the game's own follow camera around the
 * player. It works only where the C buttons turn the camera today. play_look.c calls these functions only while
 * PORT_LOOK_CAMERA is on. No strict program compiles this file.
 *
 * Without look input nothing changes: the wrappers only call the game. The first look input takes the camera over, from
 * where it is. It then keeps its direction. After FREE_TICKS without look input, and only while the player walks, the
 * automatic camera comes back slowly. C-down gives the camera back at once, and so does each state in which the game
 * moves the camera itself.
 */
#include "conker/camera.h"

/* Whether the look input turns this camera. The player does not aim (port_lookOwner). */
int port_freeCameraTakes(const Camera *camera);
/* Whether this player's camera drops the look input, because it still turns behind the player after C-down. The modern
   aiming asks, so the body and the gun of the tank do not turn without the view. */
int port_freeCameraDrops(int player);
/* Before the game moves this camera in a frame, in each mode of the camera: also in the first-person aim, with a fixed
   camera and in a script or a cutscene. The game took the camera's messages just before. In
   the pause, a call comes only while a cutscene or a camera command of a script runs. So ask port_lookOwner before you use
   the look angle: it is 0 where the player does not play. */
void port_freeCameraFrame(Camera *camera);
/* After port_freeCameraFrame, only if no special mode moved the camera: just before the game moves a camera that follows the
   player. It comes also while the camera moves from one mode to another (camera->transition). A new camera runs its mode three times, but this once. */
void port_freeCameraFollow(Camera *camera);
/* The late look: the pitch of the camera, and the lowest and the highest pitch at which the eye stands free with the arm that it
   has. Ground and ceiling are those that the game asked for in this frame. So this asks the collision nothing. */
void port_freeCameraLate(const Camera *camera, f32 view[3]);

#endif
