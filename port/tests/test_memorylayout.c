/*
 * The memory layout of the game (heap_initMemoryLayout, conker/src/init/Heap/MemoryLayout/memorylayout.c), built as
 * the game build builds it. Without the Expansion Pak, the heap's end, the RDP output buffer and the decompress area
 * are the N64's addresses plus PORT_HEAP_SHIFT (PR/ultratypes.h): 0 in the 32-bit build and
 * 0x20000 in the 64-bit build. The moved ranges stay in the port's map (port/include/port/memory.h). The Expansion
 * Pak branch keeps its addresses. The test defines gExpansionPak, the file's only other symbol.
 */
#include "PR/ultratypes.h"
#include "port/memory.h"

#include <stdio.h>

static int gFailures;
#define CHECK(c) ((c) ? (void)0 : (void)(fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c), gFailures++))

u8 gExpansionPak;
extern u32 gRdpOutputBuffer, gRdpOutputBufferEnd, gHeapEnd, gDecompressWork;
void heap_initMemoryLayout(void);

int main(void) {
#ifdef PORT_64BIT
    CHECK(PORT_HEAP_SHIFT == 0x20000u);
#else
    CHECK(PORT_HEAP_SHIFT == 0u);
#endif
    gExpansionPak = 0;
    heap_initMemoryLayout();
    CHECK(gHeapEnd == 0x803F5000u + PORT_HEAP_SHIFT);
    CHECK(gRdpOutputBuffer == gHeapEnd);
    CHECK(gRdpOutputBufferEnd == 0x803FE000u + PORT_HEAP_SHIFT);
    CHECK(gDecompressWork == gRdpOutputBufferEnd);
    /* the buffers keep their sizes: 0x9000 bytes of RDP output, then the decompress area up to the old 4 MB end */
    CHECK(gRdpOutputBufferEnd - gRdpOutputBuffer == 0x9000u);
    CHECK(gDecompressWork + 0x2000u == 0x80400000u + PORT_HEAP_SHIFT);
    CHECK(gDecompressWork + 0x2000u <= PORT_RAM_BASE + PORT_RAM_SIZE);
    gExpansionPak = 1;
    heap_initMemoryLayout();
    CHECK(gRdpOutputBuffer == 0x807F5000u && gRdpOutputBufferEnd == 0x807FE000u);
    CHECK(gDecompressWork == 0x807FE000u && gHeapEnd == 0x807F5000u);
    if (gFailures != 0) {
        fprintf(stderr, "%d failures\n", gFailures);
        return 1;
    }
    printf("memory layout: heap end 0x%08X, decompress area 0x%08X (shift 0x%X): all checks passed\n",
           0x803F5000u + PORT_HEAP_SHIFT, 0x803FE000u + PORT_HEAP_SHIFT, PORT_HEAP_SHIFT);
    return 0;
}
