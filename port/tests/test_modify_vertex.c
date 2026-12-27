/* G_MODIFYVTX in the native geometry decoder. The original microcode stores w1
   at the attribute's offset in the vertex cache entry and changes nothing else
   (port/tests/test_geometry.ts, case g1069-modify2, checks this on the RSP). */
#include "../src/picture/geometry.h"
#include <stdio.h>
#include <string.h>

static int fail(const char *what) {
    fprintf(stderr, "%s\n", what);
    return 1;
}

int main(void) {
    static PortGeometry g;
    port_geometryInit(&g, 0);
    for (unsigned i = 0; i < 32; i++) {
        PortGeomVertex *v = &g.vertex[i];
        for (unsigned k = 0; k < 4; k++) v->clip[k] = (int32_t)(0x01000000u * (k + 1) + i);
        v->invW = 0x52b06;
        v->z = 0x3e0da9a;
        v->xy[0] = 0x6ef;
        v->xy[1] = -87;
        v->st[0] = v->st[1] = 15;
        v->rgba = 0x3a272712;
        v->flags = 0xb000;
    }
    g.valid = 0xffff;
    PortGeometry before = g;
    /* The command that stopped RT64 free play: vertex 0, texture coordinates. */
    static const uint32_t commands[][2] = {
        {0x02140000, 0x24001000}, {0x02140018, 0xffff8000}, {0x0210001a, 0x11223344},
        {0x0218001c, 0x01000080}, {0x021c001e, 0x00123456},
    };
    for (unsigned i = 0; i < 5; i++) {
        const char *err = port_geometryCommand(&g, commands[i][0], commands[i][1], NULL, 0, NULL, NULL);
        if (err) {
            fprintf(stderr, "%08x %08x: %s\n", commands[i][0], commands[i][1], err);
            return 1;
        }
    }
    before.vertex[0].st[0] = 0x2400;
    before.vertex[0].st[1] = 0x1000;
    before.vertex[12].st[0] = -1;
    before.vertex[12].st[1] = -32768;
    before.vertex[13].rgba = 0x11223344;
    before.vertex[14].xy[0] = 0x100;
    before.vertex[14].xy[1] = 0x80;
    before.vertex[15].z = 0x123456;
    if (memcmp(&g, &before, sizeof(g))) return fail("modified state differs");
    /* No other offset and no odd or out-of-range index is a vertex attribute. */
    static const uint32_t rejected[] = {0x02000000, 0x02240000, 0x02140001, 0x02140040};
    for (unsigned i = 0; i < 4; i++) {
        if (!port_geometryCommand(&g, rejected[i], 0, NULL, 0, NULL, NULL)) return fail("accepted a bad G_MODIFYVTX");
    }
    if (memcmp(&g, &before, sizeof(g))) return fail("a rejected command changed the state");
    return 0;
}
