#include <ultra64.h>

/* This file's .bss, defined before the headers: IDO lays out .bss in the order it first sees each name. */
u32 gRdpOutputBuffer; // RDP output buffer address (u64 *); matching: stored as an integer like gHeapEnd/9C so IDO shares the constants
u32 gRdpOutputBufferEnd; // its end address (same as gRdpOutputBuffer)
u32 gHeapEnd;
u32 gDecompressWork;

#include "conker/heap.h"

void heap_initMemoryLayout(void) {
    if (gExpansionPak) {
        gRdpOutputBuffer = 0x807F5000;
        gRdpOutputBufferEnd = 0x807FE000;
        gDecompressWork = 0x807FE000;
        gHeapEnd = 0x807F5000;
    } else {
#ifdef NATIVE_PORT /* port: phase 6, heap (question 34): the wide heap blocks need more room; the end, the RDP output buffer and the decompress area move up by PORT_HEAP_SHIFT, 0 at 32 bits */
        gRdpOutputBuffer = 0x803F5000 + PORT_HEAP_SHIFT;
        gRdpOutputBufferEnd = 0x803FE000 + PORT_HEAP_SHIFT;
        gDecompressWork = 0x803FE000 + PORT_HEAP_SHIFT;
        gHeapEnd = 0x803F5000 + PORT_HEAP_SHIFT;
#else
        gRdpOutputBuffer = 0x803F5000;
        gRdpOutputBufferEnd = 0x803FE000;
        gDecompressWork = 0x803FE000;
        gHeapEnd = 0x803F5000;
#endif
    }
}
