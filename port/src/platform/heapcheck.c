/*
 * A debugging aid: with PORT_HEAPCHECK=1, the platform walks the game's heap (conker/src/init/Heap) at each OS
 * call and stops at the first broken link, with the name of the call. It reads the heap as the game lays it
 * out: each block starts with {next, prev, taggedSize}, in address order, from gHeapFirstBlock. The 64-bit heap
 * ends PORT_HEAP_SHIFT bytes later (PR/ultratypes.h).
 */
#include "port/memory.h"
#include <ultra64.h>

#include "port/host.h"
#include "port/os.h"
#include <stdint.h>

typedef struct HeapBlock {
    struct HeapBlock *next;
    struct HeapBlock *prev;
    u32 taggedSize;
} HeapBlock;
extern HeapBlock *gHeapFirstBlock;
static int gHeapCheck = -1;

void port_heapCheck(const char *where) {
    HeapBlock *b, *prev = NULL;
    unsigned n = 0;
    if (gHeapCheck < 0) {
        const char *v = host_getenv("PORT_HEAPCHECK");
        gHeapCheck = v != NULL && v[0] == '1';
    }
    if (!gHeapCheck || gHeapFirstBlock == NULL) {
        return;
    }
    for (b = gHeapFirstBlock; b != NULL; prev = b, b = b->next, n++) {
        if ((uintptr_t)b - PORT_H < 0x800E9D10u || (uintptr_t)b - PORT_H >= 0x80400000u + PORT_HEAP_SHIFT ||
            b->prev != prev || (b->next != NULL && b->next <= b)) {
            port_fatal("heap check at %s: block %u at %p is broken: prev %p (size word 0x%08X); its next %p, prev %p, "
                       "size word 0x%08X", where, n, (void *)b, (void *)prev, prev != NULL ? (unsigned)prev->taggedSize : 0u,
                       (uintptr_t)b - PORT_H - 0x800E9D10u < 0x316300u + PORT_HEAP_SHIFT ? (void *)b->next : NULL,
                       (uintptr_t)b - PORT_H - 0x800E9D10u < 0x316300u + PORT_HEAP_SHIFT ? (void *)b->prev : NULL,
                       (uintptr_t)b - PORT_H - 0x800E9D10u < 0x316300u + PORT_HEAP_SHIFT ? (unsigned)b->taggedSize : 0u);
        }
    }
}
