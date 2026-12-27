#ifndef PORT_PICTURE_H
#define PORT_PICTURE_H

#include <ultra64.h>

enum { PORT_LIST_DEPTH = 18 };
typedef struct { const Gfx *next; u32 remaining; } ListFrame;

/* Opt-in execution of the supported prefix of a graphics task. */
void port_pictureTask(const OSTask *task);

#endif
