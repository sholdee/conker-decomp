/*
 * C equivalents of the game's hand-written paging setup (conker/src/init/Boot/Paging/pagesetup.s,
 * pagebitmap.s, and boot_invalidateTlbEntries of pagefault.s; ADR 0008), less the hardware. On the N64 the
 * game code is paged in from the ROM through the TLB. The host links the game code directly, so nothing is
 * paged, and the TLB writes have no host equivalent. What stays is what other code can see: the page pool and
 * the free-page bitmap that boot_initPaging takes from the heap (they change the heap's layout and free space),
 * and the bitmap's contents. port/tests/test_equivalents.c checks them.
 */
#include "port/memory.h"
#include "port/paging.h"
#include <stdint.h>

s32 gPagePool;        /* the page pool's address, without its segment bits (pagesetup.s: & 0x0FFFFFFF) */
s32 gPageFreeBitmap;  /* the free-page bitmap: one bit per page of the pool, 1 = free */
s16 gPagePoolCount;   /* pages in the pool */
u8 *gPageFreeBitmapEnd; /* the bitmap's last byte */
s16 D_8003BE80;       /* 0x1FC: the page fault handler's first slot of the game segment */
s16 D_8003BE82;       /* 0x3FF */

/* Takes the pool from the end of the heap; if the heap cannot give `count` pages, the pool keeps `fallback`
   pages (pagesetup.s jumps back to boot_allocPagePool with the old count). */
static void allocPool(s32 count, s32 fallback) {
    void *pool;
    s32 bytes;
    for (;;) {
        gPagePoolCount = (s16)count;
        pool = heap_alloc(count << 12, 0xFF, 4, 1, 2);
        if (pool != 0) {
            break;
        }
        count = fallback;
    }
    gPagePool = (s32)((u32)(uintptr_t)pool & 0x0FFFFFFF);
    bytes = (gPagePoolCount + 7) >> 3;
    gPageFreeBitmap = (s32)(uintptr_t)allocate_memory(bytes, 0xFF, 0, 0);
    gPageFreeBitmapEnd = (u8 *)port_hostPtr((uint32_t)gPageFreeBitmap) + bytes - 1;
}

void boot_initPaging(s32 pageCount) {
    D_8003BE80 = 0x1FC;
    D_8003BE82 = 0x3FF;
    allocPool(pageCount, gPagePoolCount);
}

void boot_allocPagePool(void) {
    allocPool(gPagePoolCount, gPagePoolCount);
}

/* Marks every page free: 0xFF in each byte, and in the last byte only the bits of pages that exist. */
void boot_resetPageBitmap(void) {
    u8 *p = (u8 *)port_hostPtr((uint32_t)gPageFreeBitmap);
    s32 rest;
    for (;;) {
        *p = 0xFF;
        if (p == gPageFreeBitmapEnd) {
            break;
        }
        p++;
    }
    rest = gPagePoolCount & 7;
    if (rest != 0) {
        *gPageFreeBitmapEnd = (u8)((2 << (rest - 1)) - 1);
    }
}

void boot_invalidateTlbEntries(s32 firstEntry, s32 lastEntry) {
    (void)firstEntry;
    (void)lastEntry;
}
