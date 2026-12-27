/* 4 GB of host addresses, the first with 32 low bits of 0, for the copy of a task (src/picture/redraw.h). */
#ifndef PORT_PLAY_WINDOW_H
#define PORT_PLAY_WINDOW_H

/* Takes the addresses, without memory. NULL if there are not enough, as in each 32-bit program. */
void *play_reserveWindow(void);
/* Gives a window back, with its memory. */
void play_releaseWindow(void *window);
/* Gives the pages that hold these bytes zeroed memory. A second commit of a page changes nothing. Returns 0 if there is
   none. */
int play_commitWindow(void *at, unsigned bytes);

#endif
