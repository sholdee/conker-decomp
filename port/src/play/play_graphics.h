#ifndef PORT_PLAY_GRAPHICS_H
#define PORT_PLAY_GRAPHICS_H

#include "../../rt64/inproc.h"

/* Resolve the launcher's private arguments once, before starting RT64. */
ConkerGraphics port_playGraphics(int argc, char **argv);

#endif
