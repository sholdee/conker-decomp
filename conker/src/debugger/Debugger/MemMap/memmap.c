#include <ultra64.h>
#include "version.h"

#if VERSION == VERSION_DEBUG
/* This file's .bss (the heap walk's totals), defined before debugger.h declares them: IDO lays out .bss in the order
 * it first sees each name. */
s32 D_debug_1600FF70; /* free bytes */
s32 D_debug_1600FF74; /* all bytes */
s32 D_debug_1600FF78; /* the most bytes in use so far */
s32 D_debug_1600FF7C; /* the largest free block */
#endif

#include "structs.h"
#include "conker/debugger.h"
#include "conker/heap.h"

#if VERSION == VERSION_DEBUG
/*
 * Only the debug build has this file: the debugger's heap screen. It follows debugger/Debugger/DebuggerCont/debuggercont
 * (the struct dumpers), which the ROM pads to 16 bytes before func_debug_16008210, and the debug-only object
 * debugger/Debugger/HeapBlockStats/heapblockstats follows it.
 */

/* The heap map of the debugger's memory screen: a grid of cells, each for D_debug_1600B398 bytes of the heap.
 * func_debug_16008210 sets the layout each time it draws. */
u32 D_debug_1600B380 = 0; /* the heap's first address */
u32 D_debug_1600B384 = 0; /* the heap's size in bytes */
u8 D_debug_1600B388 = 0;  /* the height of a row in pixels */
u16 D_debug_1600B38C = 0; /* the map's left edge */
u16 D_debug_1600B390 = 0; /* the map's top edge */
u8 D_debug_1600B394 = 0;  /* the width of a cell in pixels */
u32 D_debug_1600B398 = 0; /* bytes per cell */
u32 D_debug_1600B39C = 0; /* cells per row */
u32 D_debug_1600B3A0 = 0; /* bytes per row */
u32 D_debug_1600B3A4 = 0; /* rows */
u16 D_debug_1600B3A8 = 0; /* the map's width in pixels */
u16 D_debug_1600B3AC = 0; /* the map's height in pixels */
/* the colour of each block type (AllocatorBlock tag; 0xFE is 5 and 0xFF is 6) */
u8 D_debug_1600B3B0[7][3] = {
    { 0, 0, 0 }, { 255, 255, 255 }, { 0, 255, 0 }, { 0, 0, 255 }, { 255, 0, 255 }, { 255, 255, 0 }, { 255, 0, 0 },
};
s32 D_debug_1600B3C8 = 0x10000000; /* the smallest largest free block seen */

void func_debug_160086C4(u32 start, u32 end, u8 red, u8 green, u8 blue, s32 half);

/* Debug: the debugger's heap screen. It checks the heap (func_debug_1600898C) and draws the heap map: the blocks in
 * the colour of their type, the heap's range and the grid lines. */
void func_debug_16008210(void) {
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

    if (func_debug_1600898C() != 0) {
        return;
    }
    D_debug_1600B380 = (u32)gHeapFirstBlock;
    D_debug_1600B384 = D_debug_1600FF74;
    D_debug_1600B38C = 15;
    D_debug_1600B390 = 15;
    D_debug_1600B394 = 4;
    D_debug_1600B39C = 64;
    if (gExpansionPak) {
        D_debug_1600B398 = 0x800;
        D_debug_1600B388 = 3;
    } else {
        D_debug_1600B398 = 0x400;
        D_debug_1600B388 = 4;
    }
    D_debug_1600B3A0 = D_debug_1600B39C * D_debug_1600B398;
    D_debug_1600B3A4 = D_debug_1600B384 / D_debug_1600B3A0;
    if (D_debug_1600B3A4 * D_debug_1600B3A0 < D_debug_1600B384) {
        D_debug_1600B3A4++;
    }
    D_debug_1600B3A8 = D_debug_1600B394 * D_debug_1600B39C;
    D_debug_1600B3AC = D_debug_1600B388 * D_debug_1600B3A4;
    debugger_setTextColor(0, 0, 0);
    debugger_fillRect(D_debug_1600B38C, D_debug_1600B390, D_debug_1600B38C + D_debug_1600B3A8,
                      D_debug_1600B390 + D_debug_1600B3AC - 1);
    func_debug_160086C4(D_debug_1600B380, D_debug_1600B380 + D_debug_1600B384, 40, 40, 40, FALSE);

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
            colour = D_debug_1600B3B0[tag];
            red = colour[0];
            green = colour[1];
            blue = colour[2];
            func_debug_160086C4((u32)block, (u32)block + size, red, green, blue, FALSE);
        }
        block = next;
        if ((u32)next < 0x80000000 || (u32)next > 0x90000000) {
            corrupt = TRUE;
            break;
        }
    } while (block != NULL);

    func_debug_160086C4(D_debug_1600B380 + D_debug_1600B384, D_debug_1600B3A4 * D_debug_1600B3A0 + D_debug_1600B380,
                        0, 0, 0, FALSE);
    debugger_setTextColor(0xFF, 0xFF, 0xFF);
    debugger_sprintf(buffer, "0x%x-0x%x %d byte blks", D_debug_1600B380, D_debug_1600B380 + D_debug_1600B384,
                     D_debug_1600B398);
    debugger_printText(0, buffer);
    debugger_setTextColor(0, 0, 0);
    for (i = 0, x = D_debug_1600B38C; i < D_debug_1600B39C + 1; i++) {
        debugger_fillRect(x, D_debug_1600B390, x, D_debug_1600B390 + D_debug_1600B3AC - 1);
        x += D_debug_1600B394;
    }
    for (i = 0, y = D_debug_1600B390; i < D_debug_1600B3A4 + 1; i++) {
        debugger_fillRect(D_debug_1600B38C, y, D_debug_1600B38C + D_debug_1600B3A8, y);
        y += D_debug_1600B388;
    }
    if (corrupt) {
        debugger_setTextColor(0xFF, 0xFF, 0xFF);
        debugger_printText(0x672, "Memory corrupted!");
    }
}

/* Debug: fills the cells of the heap map for the bytes from start to end (each rounded to a cell) with a colour,
 * row by row. If half is set, it fills the top half of the rows only. */
void func_debug_160086C4(u32 start, u32 end, u8 red, u8 green, u8 blue, s32 half) {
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
        height = D_debug_1600B388 - 1;
    } else {
        height = D_debug_1600B388 / 2;
        if (!(D_debug_1600B388 % 2)) {
            height--;
        }
    }
    rem = (start - D_debug_1600B380) % D_debug_1600B398;
    start -= rem;
    rem = (end - D_debug_1600B380) % D_debug_1600B398;
    if (rem != 0) {
        end = end + D_debug_1600B398 - rem;
    }
    y = (start - D_debug_1600B380) / D_debug_1600B3A0;
    rowStart = y * D_debug_1600B3A0 + D_debug_1600B380;
    rowEnd = rowStart + D_debug_1600B3A0;
    y *= D_debug_1600B388;
    y += D_debug_1600B390;
    do {
        top = y;
        bottom = y + height;
        if (rowEnd < end) {
            width = rowEnd - start;
        } else {
            width = end - start;
        }
        width /= D_debug_1600B398;
        width *= D_debug_1600B394;
        x = (start - rowStart) / D_debug_1600B398;
        x *= D_debug_1600B394;
        x += D_debug_1600B38C;
        debugger_setTextColor(red, green, blue);
        debugger_fillRect(x, top, x + width, bottom);
        if (rowEnd >= end) {
            done = TRUE;
        } else {
            rowStart += D_debug_1600B3A0;
            start = rowStart;
            rowEnd += D_debug_1600B3A0;
            y += D_debug_1600B388;
        }
    } while (!done);
}

/* Debug: 1 unless addr is a word-aligned address in the first 8 MB of KSEG0 (func_debug_1600898C's heap walk). */
s32 func_debug_16008954(u32 addr) {
    if ((addr & 3) || (addr < 0x80000000) || (addr > 0x80800000)) {
        return 1;
    }
    return 0;
}

/* Debug: walks the heap blocks, adding them up with func_debug_16008BC0, and checks the links of the block list
 * and the free list. Returns -1 if a block address is bad (func_debug_16008954), else a bit per failed check:
 * 1 next block's prev, 2 free list order, 4 next free block's prev, 8 free list tail, 0x10 block size, 0x20 heap end,
 * 0x80 a block of unknown type. Also keeps the most bytes in use (D_debug_1600FF78) and the smallest largest free
 * block (D_debug_1600B3C8). */
s32 func_debug_1600898C(void) {
    AllocatorBlock *block;
    AllocatorFreeBlock *freeBlock;
    s32 errors;

    D_debug_1600FF70 = 0;
    D_debug_1600FF74 = 0;
    D_debug_1600FF7C = 0;
    block = gHeapFirstBlock;
    errors = 0;
    freeBlock = gHeapFreeHead;
    do {
        if (func_debug_16008954((u32)block)) {
            return -1;
        }
        errors |= func_debug_16008BC0(block) << 7;
        if (block->next != NULL && func_debug_16008954((u32)block->next)) {
            return -1;
        }
        if (block->next != NULL && block->next->prev != block) {
            errors |= 1;
        }
        if ((block->taggedSize >> 24) == 0) {
            if (func_debug_16008954((u32)block)) {
                return -1;
            }
            if (&freeBlock->header != block) {
                errors |= 2;
            }
            freeBlock = ((AllocatorFreeBlock *)block)->nextFree;
            if (((AllocatorFreeBlock *)block)->nextFree != NULL
                && func_debug_16008954((u32)((AllocatorFreeBlock *)block)->nextFree)) {
                return -1;
            }
            if (((AllocatorFreeBlock *)block)->nextFree != NULL
                && ((AllocatorFreeBlock *)block)->nextFree->prevFree != (AllocatorFreeBlock *)block) {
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
    if (D_debug_1600FF78 < D_debug_1600FF74 - D_debug_1600FF70) {
        D_debug_1600FF78 = D_debug_1600FF74 - D_debug_1600FF70;
    }
    if (D_debug_1600FF7C < D_debug_1600B3C8) {
        D_debug_1600B3C8 = D_debug_1600FF7C;
    }
    return errors;
}
#endif
