#pragma once
#include "../../rt64/side_list.h"
#include "picture.h"

/* Called only by the in-process play walker. Depth zero is the submitted
   list. A branch replaces the current list but keeps the call entry. */
void port_sideCall(unsigned depth, uint32_t address, int branch);
void port_sideViewport(uint32_t address);
void port_sideMatrix(uint32_t index, uint32_t pc, uint32_t operand, uint32_t address,
                     uint32_t vertices, uint32_t bones, unsigned depth);
void port_sideVertex(uint32_t index, uint32_t pc, uint32_t w0, uint32_t operand);
void port_sideDraw(uint32_t index, uint32_t pc, uint32_t w0, uint32_t operand, unsigned ucode,
                   const ListFrame *stack, unsigned depth);
/* The degrees right and up that the look input turned this player's view in this game frame (ConkerSubmission.turned). */
void port_sideTurned(int player, float right, float up);
/* This player's view jumps in this game frame, however small the step is: no picture in between (ConkerSubmission.cut). */
void port_sideCut(int player);
extern double port_sideSum[2]; /* The late look: all of them for player 1 */
ConkerSideList *port_sideFreeze(uint32_t task, const uint32_t *commands, unsigned count);
