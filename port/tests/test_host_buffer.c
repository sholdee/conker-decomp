/* Host-only buffers (host_bufAlloc, host_bufResize). The oracle's output buffer of a long replay grows by doubling
   to more than 32M words. In the 64-bit build the host memory below 4 GB (host_alloc) is a fixed range that is never
   freed, so such a buffer must not come from it. This test fills that range almost to the end, then grows a buffer
   as the oracle does, past the size of the whole range, and checks the contents and that the range did not grow.
   The 32-bit build checks the same contents with a smaller buffer. */
#include "port/host.h"
#include "port/memory.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef PORT_64BIT
#define LAST_BYTES (PORT_HOST_LOW_SIZE + 0x1000u) /* larger than the whole low range */
#else
#define LAST_BYTES 0x1000000u
#endif

static int fail(const char *what) {
    printf("host buffer: %s\n", what);
    return 1;
}

int main(void) {
    unsigned *buffer = NULL, capacity = 0, i, k;
    unsigned char *zeroed = host_bufAlloc(4096);
    for (i = 0; i < 4096; i++) {
        if (zeroed[i] != 0) return fail("host_bufAlloc did not clear its memory");
    }
    free(zeroed); /* host-only blocks come from the C library at both widths */
#ifdef PORT_64BIT
    /* The low range as the seg11 replay left it, nearly full. A low block stays in the 4 GB window
       (port/memory.h): below 4 GB, or at PORT_H in the macOS layout. */
    unsigned char *low = host_alloc(PORT_HOST_LOW_SIZE - 0x100000u);
    unsigned used = host_lowUsed();
    if (!port_inWindow(low)) return fail("host_alloc gave an address outside the 4 GB window");
#endif
    /* Double as oracle.c's put does, from 4096 words. Mark the first and the last word of each size, so that only a
       few pages are touched. */
    for (k = 0; capacity * 4u < LAST_BYTES; k++) {
        capacity = capacity ? 2 * capacity : 4096;
        if (capacity > LAST_BYTES / 4u) capacity = LAST_BYTES / 4u;
        buffer = host_bufResize(buffer, capacity * 4u);
        for (i = 0; i < k; i++) {
            unsigned end = (4096u << i) - 1;
            if (buffer[0] != 0xC0DE0000u || buffer[end] != (0xC0DE0000u | i)) return fail("a resize lost a word");
        }
        buffer[0] = 0xC0DE0000u;
        buffer[capacity - 1] = 0xC0DE0000u | k;
    }
#ifdef PORT_64BIT
    if (host_lowUsed() != used) return fail("a host-only buffer took host memory below 4 GB");
    low[0] = low[PORT_HOST_LOW_SIZE - 0x100001u] = 1;
#endif
    printf("host buffer: grew to 0x%X bytes in %u resizes\n", capacity * 4u, k);
    free(buffer);
    return 0;
}
