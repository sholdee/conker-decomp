#pragma once
#include "play_side.h"

/* Game-thread storage. A part number comes from the model table, even
   when earlier parts were hidden. Only the chosen part goes to RT64. */
typedef struct {
    uint32_t range, list, number;
} SidePart;

typedef struct {
    ConkerSideList side;
    ConkerRange *ranges;
    SidePart *parts;
    unsigned rangeCapacity, partCount, partCapacity;
    uint8_t *poses;
    unsigned poseCount, poseCapacity;
    uint32_t quad[4]; /* surviving root command at the first matrix of the mixed quad */
    int pending;
} SideSlot;

void port_sideSnapshot(SideSlot *slot);
void port_sidePrivate(uint32_t *identity, uint32_t *hud);

/* While this is set, allocate_memory takes the host's memory from it (the ray of the aiming dot, play_reticle.c). */
extern void *(*port_borrowed)(s32 size);
