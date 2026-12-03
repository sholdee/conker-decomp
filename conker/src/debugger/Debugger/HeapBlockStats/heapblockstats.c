#include <ultra64.h>
#include "version.h"
#include "structs.h"
#include "conker/debugger.h"

#if VERSION == VERSION_DEBUG
/*
 * Only the debug build has this file: it follows debugger/Debugger/MemMap/memmap, whose heap walk
 * func_debug_1600898C calls it for each block. No padding lies between the two. But memmap ends on a 16-byte
 * boundary (0x2510D0), where IDO adds no padding, so that does not show that they are one file.
 */

/* Adds a heap block's size (with its header) to D_debug_1600FF74, and for a free block (tag 0) to D_debug_1600FF70
 * and to D_debug_1600FF7C if it is the largest so far. Returns 1 if the block's tag is not a known type. */
s32 func_debug_16008BC0(AllocatorBlock *block) {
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
        D_debug_1600FF70 += size;
        if (D_debug_1600FF7C < size) {
            D_debug_1600FF7C = size;
        }
    }
    D_debug_1600FF74 += size;
    return bad;
}
#endif
