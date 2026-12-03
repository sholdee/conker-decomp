#include <ultra64.h>
#include "version.h"
#include "structs.h"
#include "conker/debugger.h"

#if VERSION == VERSION_DEBUG
/*
 * Only the debug build has this file: it follows debugger/Debugger/MemMap/memmap, whose heap walk
 * debugger_checkHeap calls it for each block. No padding lies between the two. But memmap ends on a 16-byte
 * boundary (0x2510D0), where IDO adds no padding, so that does not show that they are one file.
 */

/* Adds a heap block's size (with its header) to gHeapStatsTotalBytes, and for a free block (tag 0) to
 * gHeapStatsFreeBytes and to gHeapStatsLargestFree if it is the largest so far. Returns 1 if the block's tag is
 * not a known type. */
s32 debugger_addHeapBlockStats(AllocatorBlock *block) {
    s32 size;
    s32 tag;
    s32 bad;

    bad = FALSE;
    tag = block->taggedSize >> 24;
    size = (block->taggedSize & 0xFFFFFF) + sizeof(AllocatorBlock);
    if (tag == 0xFE) {
        tag = 5;
    } else if (tag == 0xFF) {
        tag = 6;
    }
    if (tag < 0 || tag >= 7) {
        bad = TRUE;
    }
    if (tag == 0) {
        gHeapStatsFreeBytes += size;
        if (gHeapStatsLargestFree < size) {
            gHeapStatsLargestFree = size;
        }
    }
    gHeapStatsTotalBytes += size;
    return bad;
}
#endif
