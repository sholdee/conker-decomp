#ifndef PORT_CAMERATURN_H
#define PORT_CAMERATURN_H

/* The ports whose C left and C right turn a camera now, bit i for port i + 1. "Invert camera left/right" is a setting of
   the launcher, which swaps the two buttons only there: they also walk sideways, turn a gun and work in the menus. With the
   free camera on, the launcher also gives the right stick's own C left and C right the other side only there.
   It is the answer of the last camera frame, so it is one read late when the camera changes. */
unsigned port_cameraTurns(void);

#endif
