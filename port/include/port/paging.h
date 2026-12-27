/* The port's C equivalents of the game's paging setup (port/src/platform/paging.c). */
#ifndef PORT_PAGING_H
#define PORT_PAGING_H

#include "PR/ultratypes.h"

extern s32 gPagePool;
extern s32 gPageFreeBitmap;
extern s16 gPagePoolCount;
extern u8 *gPageFreeBitmapEnd;
void boot_initPaging(s32 pageCount);
void boot_allocPagePool(void);
void boot_resetPageBitmap(void);
void boot_invalidateTlbEntries(s32 firstEntry, s32 lastEntry);
/* The game's heap (conker/src/init/Heap/Allocator/allocator.c). */
void *heap_alloc(s32 size, s32 tag, s32 align, s32 fromEnd, s32 mode);
void *allocate_memory(s32 size, s32 tag, s32 align, s32 mode);

#endif
