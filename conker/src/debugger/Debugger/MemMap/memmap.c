#include <ultra64.h>
#include "version.h"

#if VERSION == VERSION_DEBUG
/* This file's .bss (the heap walk's totals), defined before debugger.h declares them: IDO lays out .bss in the order
 * it first sees each name. */
s32 gHeapStatsFreeBytes; /* free bytes */
s32 gHeapStatsTotalBytes; /* all bytes */
s32 gHeapStatsPeakUsed; /* the most bytes in use so far */
s32 gHeapStatsLargestFree; /* the largest free block */
#endif

#include "structs.h"
#include "conker/debugger.h"
#include "conker/heap.h"

#if VERSION == VERSION_DEBUG
/*
 * Only the debug build has this file: the debugger's heap screen. It follows debugger/Debugger/DebuggerCont/debuggercont
 * (the struct dumpers), which the ROM pads to 16 bytes before debugger_drawHeapMap, and the debug-only object
 * debugger/Debugger/HeapBlockStats/heapblockstats follows it.
 */

/* The heap map of the debugger's memory screen: a grid of cells, each for gHeapMapCellBytes bytes of the heap.
 * debugger_drawHeapMap sets the layout each time it draws. */
u32 gHeapMapStart = 0; /* the heap's first address */
u32 gHeapMapSize = 0; /* the heap's size in bytes */
u8 gHeapMapRowHeight = 0;  /* the height of a row in pixels */
u16 gHeapMapLeft = 0; /* the map's left edge */
u16 gHeapMapTop = 0; /* the map's top edge */
u8 gHeapMapCellWidth = 0;  /* the width of a cell in pixels */
u32 gHeapMapCellBytes = 0; /* bytes per cell */
u32 gHeapMapCellsPerRow = 0; /* cells per row */
u32 gHeapMapRowBytes = 0; /* bytes per row */
u32 gHeapMapRows = 0; /* rows */
u16 gHeapMapWidth = 0; /* the map's width in pixels */
u16 gHeapMapHeight = 0; /* the map's height in pixels */
/* the colour of each block type (AllocatorBlock tag; 0xFE is 5 and 0xFF is 6) */
u8 gHeapBlockColours[7][3] = {
    { 0, 0, 0 }, { 255, 255, 255 }, { 0, 255, 0 }, { 0, 0, 255 }, { 255, 0, 255 }, { 255, 255, 0 }, { 255, 0, 0 },
};
s32 gHeapStatsLowestLargestFree = 0x10000000; /* the smallest largest free block seen */

void debugger_fillHeapMap(u32 start, u32 end, u8 red, u8 green, u8 blue, s32 half);

/* Debug: the debugger's heap screen. It checks the heap (debugger_checkHeap) and draws the heap map: the blocks in
 * the colour of their type, the heap's range and the grid lines. */
void debugger_drawHeapMap(void) {
    AllocatorBlock *block;
    AllocatorBlock *next;
    u32 size;
    u32 tag;
    s32 red;
    s32 green;
    s32 blue;
    u32 i;
    s32 x;
    s32 y;
    s32 corrupt;
    char buffer[80];
    u8 *colour;

    if (debugger_checkHeap() != 0) {
        return;
    }
    gHeapMapStart = (u32)gHeapFirstBlock;
    gHeapMapSize = gHeapStatsTotalBytes;
    gHeapMapLeft = 15;
    gHeapMapTop = 15;
    gHeapMapCellWidth = 4;
    gHeapMapCellsPerRow = 64;
    if (gExpansionPak) {
        gHeapMapCellBytes = 0x800;
        gHeapMapRowHeight = 3;
    } else {
        gHeapMapCellBytes = 0x400;
        gHeapMapRowHeight = 4;
    }
    gHeapMapRowBytes = gHeapMapCellsPerRow * gHeapMapCellBytes;
    gHeapMapRows = gHeapMapSize / gHeapMapRowBytes;
    if (gHeapMapRows * gHeapMapRowBytes < gHeapMapSize) {
        gHeapMapRows++;
    }
    gHeapMapWidth = gHeapMapCellWidth * gHeapMapCellsPerRow;
    gHeapMapHeight = gHeapMapRowHeight * gHeapMapRows;
    debugger_setTextColor(0, 0, 0);
    debugger_fillRect(gHeapMapLeft, gHeapMapTop, gHeapMapLeft + gHeapMapWidth,
                      gHeapMapTop + gHeapMapHeight - 1);
    debugger_fillHeapMap(gHeapMapStart, gHeapMapStart + gHeapMapSize, 40, 40, 40, FALSE);

    block = gHeapFirstBlock;
    corrupt = FALSE;
    do {
        if ((u32)block < 0x80000000 || (u32)block > 0x90000000) {
            corrupt = TRUE;
            break;
        }
        next = block->next;
        tag = block->taggedSize >> 24;
        size = (block->taggedSize & 0xFFFFFF) + sizeof(AllocatorBlock);
        if (tag == 0xFE) {
            tag = 5;
        } else if (tag == 0xFF) {
            tag = 6;
        }
        if (tag != 0) {
            colour = gHeapBlockColours[tag];
            red = colour[0];
            green = colour[1];
            blue = colour[2];
            debugger_fillHeapMap((u32)block, (u32)block + size, red, green, blue, FALSE);
        }
        block = next;
        if ((u32)next < 0x80000000 || (u32)next > 0x90000000) {
            corrupt = TRUE;
            break;
        }
    } while (block != NULL);

    debugger_fillHeapMap(gHeapMapStart + gHeapMapSize, gHeapMapRows * gHeapMapRowBytes + gHeapMapStart,
                        0, 0, 0, FALSE);
    debugger_setTextColor(0xFF, 0xFF, 0xFF);
    debugger_sprintf(buffer, "0x%x-0x%x %d byte blks", gHeapMapStart, gHeapMapStart + gHeapMapSize,
                     gHeapMapCellBytes);
    debugger_printText(0, buffer);
    debugger_setTextColor(0, 0, 0);
    for (i = 0, x = gHeapMapLeft; i < gHeapMapCellsPerRow + 1; i++) {
        debugger_fillRect(x, gHeapMapTop, x, gHeapMapTop + gHeapMapHeight - 1);
        x += gHeapMapCellWidth;
    }
    for (i = 0, y = gHeapMapTop; i < gHeapMapRows + 1; i++) {
        debugger_fillRect(gHeapMapLeft, y, gHeapMapLeft + gHeapMapWidth, y);
        y += gHeapMapRowHeight;
    }
    if (corrupt) {
        debugger_setTextColor(0xFF, 0xFF, 0xFF);
        debugger_printText(0x672, "Memory corrupted!");
    }
}

/* Debug: fills the cells of the heap map for the bytes from start to end (each rounded to a cell) with a colour,
 * row by row. If half is set, it fills the top half of the rows only. */
void debugger_fillHeapMap(u32 start, u32 end, u8 red, u8 green, u8 blue, s32 half) {
    u32 rowStart;
    u32 rowEnd;
    s32 y;
    s32 x;
    s32 width;
    s16 top;
    s16 bottom;
    s32 done;
    s32 height;
    u32 rem;

    done = FALSE;
    if (start == end) {
        return;
    }
    if (!half) {
        height = gHeapMapRowHeight - 1;
    } else {
        height = gHeapMapRowHeight / 2;
        if (!(gHeapMapRowHeight % 2)) {
            height--;
        }
    }
    rem = (start - gHeapMapStart) % gHeapMapCellBytes;
    start -= rem;
    rem = (end - gHeapMapStart) % gHeapMapCellBytes;
    if (rem != 0) {
        end = end + gHeapMapCellBytes - rem;
    }
    y = (start - gHeapMapStart) / gHeapMapRowBytes;
    rowStart = y * gHeapMapRowBytes + gHeapMapStart;
    rowEnd = rowStart + gHeapMapRowBytes;
    y *= gHeapMapRowHeight;
    y += gHeapMapTop;
    do {
        top = y;
        bottom = y + height;
        if (rowEnd < end) {
            width = rowEnd - start;
        } else {
            width = end - start;
        }
        width /= gHeapMapCellBytes;
        width *= gHeapMapCellWidth;
        x = (start - rowStart) / gHeapMapCellBytes;
        x *= gHeapMapCellWidth;
        x += gHeapMapLeft;
        debugger_setTextColor(red, green, blue);
        debugger_fillRect(x, top, x + width, bottom);
        if (rowEnd >= end) {
            done = TRUE;
        } else {
            rowStart += gHeapMapRowBytes;
            start = rowStart;
            rowEnd += gHeapMapRowBytes;
            y += gHeapMapRowHeight;
        }
    } while (!done);
}

/* Debug: 1 unless addr is word-aligned and from 0x80000000 to 0x80800000, both included (debugger_checkHeap's
 * heap walk). */
s32 debugger_isBadHeapAddress(u32 addr) {
    if ((addr & 3) || (addr < 0x80000000) || (addr > 0x80800000)) {
        return 1;
    }
    return 0;
}

/* Debug: walks the heap blocks, adding them up with debugger_addHeapBlockStats, and checks the links of the block list
 * and the free list. Returns -1 if a block address is bad (debugger_isBadHeapAddress), else a bit per failed check:
 * 1 next block's prev, 2 free list order, 4 next free block's prev, 8 free list tail, 0x10 block size, 0x20 heap end,
 * 0x80 a block of unknown type. Also keeps the most bytes in use (gHeapStatsPeakUsed) and the smallest largest free
 * block (gHeapStatsLowestLargestFree). */
s32 debugger_checkHeap(void) {
    AllocatorBlock *block;
    AllocatorFreeBlock *freeBlock;
    s32 errors;

    gHeapStatsFreeBytes = 0;
    gHeapStatsTotalBytes = 0;
    gHeapStatsLargestFree = 0;
    block = gHeapFirstBlock;
    errors = 0;
    freeBlock = gHeapFreeHead;
    do {
        if (debugger_isBadHeapAddress((u32)block)) {
            return -1;
        }
        errors |= debugger_addHeapBlockStats(block) << 7;
        if (block->next != NULL && debugger_isBadHeapAddress((u32)block->next)) {
            return -1;
        }
        if (block->next != NULL && block->next->prev != block) {
            errors |= 1;
        }
        if ((block->taggedSize >> 24) == 0) {
            if (debugger_isBadHeapAddress((u32)block)) {
                return -1;
            }
            if (&freeBlock->header != block) {
                errors |= 2;
            }
#ifdef NATIVE_PORT /* port: phase 6, cast (question 51): read heap addresses from four-byte free links */
            freeBlock = (AllocatorFreeBlock *)(size_t)((AllocatorFreeBlock *)block)->nextFree;
            if (((AllocatorFreeBlock *)block)->nextFree != 0
                && debugger_isBadHeapAddress((u32)(size_t)((AllocatorFreeBlock *)block)->nextFree)) {
                return -1;
            }
            if (((AllocatorFreeBlock *)block)->nextFree != 0
                && (AllocatorFreeBlock *)(size_t)
                       ((AllocatorFreeBlock *)(size_t)((AllocatorFreeBlock *)block)->nextFree)->prevFree
                    != (AllocatorFreeBlock *)block) {
#else
            freeBlock = ((AllocatorFreeBlock *)block)->nextFree;
            if (((AllocatorFreeBlock *)block)->nextFree != NULL
                && debugger_isBadHeapAddress((u32)((AllocatorFreeBlock *)block)->nextFree)) {
                return -1;
            }
            if (((AllocatorFreeBlock *)block)->nextFree != NULL
                && ((AllocatorFreeBlock *)block)->nextFree->prevFree != (AllocatorFreeBlock *)block) {
#endif
                errors |= 4;
            }
            /* the original repeats the test: the code tests it twice */
            if ((((AllocatorFreeBlock *)block)->nextFree == NULL && gHeapFreeTail != (AllocatorFreeBlock *)block)
                || (((AllocatorFreeBlock *)block)->nextFree == NULL && gHeapFreeTail != (AllocatorFreeBlock *)block)) {
                errors |= 8;
            }
        }
        if (block->next != NULL
            && (block->taggedSize & 0xFFFFFF) + sizeof(AllocatorBlock) != (u8 *)block->next - (u8 *)block) {
            errors |= 0x10;
        } else if (gHeapEnd < (u32)block + (block->taggedSize & 0xFFFFFF) + sizeof(AllocatorBlock)) {
            errors |= 0x20;
        }
        block = block->next;
    } while (block != NULL);
    if (gHeapStatsPeakUsed < gHeapStatsTotalBytes - gHeapStatsFreeBytes) {
        gHeapStatsPeakUsed = gHeapStatsTotalBytes - gHeapStatsFreeBytes;
    }
    if (gHeapStatsLargestFree < gHeapStatsLowestLargestFree) {
        gHeapStatsLowestLargestFree = gHeapStatsLargestFree;
    }
    return errors;
}
#endif
