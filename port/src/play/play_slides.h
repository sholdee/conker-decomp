#pragma once
#include <ultra64.h>
#include "play_side.h"

/* ADR 0023, sliding textures. The game moves the texture of a stream or a waterfall with the place of its tile
   (G_SETTILESIZE), once for each picture. play_slides.c finds the same draw in the previous picture and gives the
   renderer the step of the place, so that an in-between picture draws the texture between the two places. */
void port_slidesStart(void);
void port_slidesBegin(uint32_t begin, uint32_t end); /* a new task, with the dynamic list at begin to end */
void port_slideImage(uint32_t index, uint32_t image);
void port_slideTile(uint32_t index, uint32_t pc);
/* views, now and before: see port_pointsTask. */
void port_slidesTask(ConkerSideList *side, const uint32_t *words, unsigned commands, const uint8_t *payload,
                     unsigned bytes, const uint8_t *views, int now, int before, int logging);
