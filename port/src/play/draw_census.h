#ifndef PORT_DRAW_CENSUS_H
#define PORT_DRAW_CENSUS_H

#include "picture.h"
#include "../../rt64/side_list.h"

void drawCensusBegin(void);
void drawCensusCalls(unsigned draw, const ListFrame *stack, unsigned depth);
void drawCensusFinish(u32 task, ConkerSideList *side, ConkerDraw *draws, const u32 *commands);

#endif
