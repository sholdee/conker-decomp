/* Standalone differential probe. Commands and memory arrive from the ROM test in
   test_geometry.ts. Dump each new or modified cache entry or triangle before the next command. */
#include "../src/picture/geometry.h"
#include <stdio.h>
#include <stdlib.h>

static const char *triangle(void *context, const uint32_t *words, unsigned count) {
    (void)context;
    printf("triangle");
    for (unsigned i = 0; i < count; i++) printf(" %08x", (unsigned)words[i]);
    puts("");
    return NULL;
}

int main(void) {
    PortGeometry g;
    unsigned ucode, w0, w1, size;
    unsigned char data[4096];
    if (scanf("%u", &ucode) != 1) return 2;
    port_geometryInit(&g, ucode);
    while (scanf("%x %x %u", &w0, &w1, &size) == 3) {
        if (size > sizeof(data) || getchar() != '\n' || fread(data, 1, size, stdin) != size) return 2;
        if (w0 >> 24 == 0xdd) {
            /* w1 is the new build and the payload is the data that the command loads. */
            port_geometryLoadUcode(&g, w1, size ? data : NULL, size);
            continue;
        }
        const char *err = port_geometryCommand(&g, w0, w1, size ? data : NULL, 1, triangle, NULL);
        if (err) {
            fprintf(stderr, "%08x %08x: %s\n", w0, w1, err);
            return 1;
        }
        if (w0 >> 24 == 1 || w0 >> 24 == 2) {
            unsigned end = w0 >> 24 == 1 ? (w0 >> 1) & 127 : (w0 & 65535) / 2 + 1;
            unsigned count = w0 >> 24 == 1 ? (w0 >> 12) & 255 : 1;
            for (unsigned i = end - count; i < end; i++) {
                const PortGeomVertex *v = &g.vertex[i];
                printf("vertex %u", i);
                for (unsigned k = 0; k < 4; k++) printf(" %08x", (unsigned)v->clip[k]);
                printf(" %08x %04x %04x %04x %04x %08x %08x\n", (unsigned)v->rgba,
                       (uint16_t)v->st[0], (uint16_t)v->st[1], (uint16_t)v->xy[0], (uint16_t)v->xy[1],
                       (unsigned)v->z, (unsigned)v->invW);
            }
        }
    }
    return 0;
}
