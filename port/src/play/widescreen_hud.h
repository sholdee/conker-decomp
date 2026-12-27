#pragma once
#include <ultra64.h>
#include "../../rt64/side_list.h"

void wide_hudBegin(void);
void wide_hudOverlay(Gfx *first, Gfx *end);
void wide_hudCards(Gfx *first, Gfx *end);
void wide_effectRange(Gfx *first, Gfx *end, const char *role);
/* The commands that the side bars add to a list. */
enum { wideBarCommands = 8 };
Gfx *wide_drawSideBars(Gfx *end);
Gfx *wide_iris(Gfx *gfx, Gfx *end, int view);
void wide_hudSquare(Gfx *first, Gfx *end, int player);
void wide_hudDot(Gfx *first, Gfx *end, int view, float x); /* the aiming dot, with its center at X */
void wide_viewFill(Gfx *first, Gfx *end, int view); /* the fade or the flash of one player's view */
void wide_hudAllocation(void *ptr, int size);
void wide_hudFree(void *ptr);
void wide_hudSubmit(const ConkerSubmission *s);
void wide_hudResolve(ConkerSideList *side, ConkerDraw *draws, const u32 *commands);
