#include <ultra64.h>

#include "version.h"

/* This file's .bss, defined before the headers: IDO lays out .bss in the order it first sees each name. */
u8 gExpansionPak; // an Expansion Pak is present (8MB of RDRAM)

#include "conker/heap.h"


void heap_clearExpansionPak(void) {
#if VERSION == VERSION_DEBUG
    if (osMemSize >= 0x800000) {
        gExpansionPak = 1;
    } else {
        gExpansionPak = 0;
    }
    if (gExpansionPak) {
        gExpansionPak = 0;
    }
#else
    gExpansionPak = 0;
#endif
}
