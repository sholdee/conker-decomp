#pragma once
#include "../../rt64/side_list.h"

/* ADR 0023. Work on the game thread, using only the frozen copies. */
void port_groupsStart(int enabled, int trace);
int port_groupsActive(void);
void port_groupsTask(ConkerSideList *side, const uint32_t *words, unsigned commands,
                     const uint8_t *payload, unsigned bytes, uint32_t target, int feedback);
void port_groupsShown(uint32_t target, int black, int changed, int cpu);
