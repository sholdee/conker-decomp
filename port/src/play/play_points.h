#pragma once
#include <ultra64.h>
#include "play_side.h"

/* ADR 0023, smooth corner points. A rope or a small quad of an effect has no matrix that moves: the CPU places its
   corner points in world space for each picture, below the identity matrix. play_points.c records which object draws
   which vertex loads, finds the same object in the previous picture, and gives the renderer the previous place of each
   corner point. */
void port_pointsStart(void);
void port_pointsSent(int slot);
void port_pointsQuadFx(const void *fx, const Gfx *gfx, const Gfx *end, int view); /* picture_effect_assets.c */
void port_pointsVertex(int slot, uint32_t index, uint32_t pc, uint32_t w0, uint32_t operand, unsigned matrices);
/* views holds for each matrix the player plus 1 when it is the identity matrix of that player's world view, else 0.
   POINTS_CUT marks a view that does not continue the previous picture. now and before name the matcher's two pictures. */
enum { POINTS_CUT = 0x80 };
void port_pointsTask(ConkerSideList *side, const uint32_t *words, unsigned commands, const uint8_t *payload,
                     unsigned bytes, const uint8_t *views, int now, int before, int logging);
