/* Vertex lighting of the native geometry decoder on microcode builds 0, 1, 4
   and 5 (docs/formats/gfx-ucode.md, rules 1 to 7). One draw of eight lit
   vertices runs on each build, with and without geometry mode bit 0x400000.
   The expected shades are the game's own microcodes on the viewer's RSP for
   the same commands. The rows of cases[] are the output of
       node port/tests/test_geometry_lights.ts WASM ROM --vertex-light
   which needs the ROM, so this test does not run it. Without the flag, that
   script runs the random form of this test against geometry_probe.c.
   - builds 4 and 5 give the same shades with and without bit 0x400000: they
     read no normal, and a point light has no N.L factor (rule 6);
   - builds 1 and 5 add the lights to colour times ambient (rule 7), build 1
     only without bit 0x400000;
   - vertex 2 has bit 15 of Vtx.flag: it keeps its colour (rule 3);
   - vertex 3 overflows the directional dot product (rule 1). With no blue
     ambient, its blue lane is negative, and the store keeps only its low
     byte (0xFF). Vertex 6 does the same on build 1 without the bit. */
#include "../src/picture/geometry.h"
#include <stdio.h>
#include <string.h>

static uint8_t *half(uint8_t *p, int value) {
    p[0] = (uint8_t)((unsigned)value >> 8);
    p[1] = (uint8_t)value;
    return p + 2;
}

/* An Mtx in the console's layout: integer halves, then fraction halves. */
static void matrix(uint8_t out[64], const int32_t m[16]) {
    for (unsigned i = 0; i < 16; i++) {
        half(out + 2*i, (int)((uint32_t)m[i] >> 16));
        half(out + 32 + 2*i, (int)(m[i] & 0xffff));
    }
}

static const char *run(PortGeometry *g, uint32_t w0, uint32_t w1, const void *payload) {
    const char *err = port_geometryCommand(g, w0, w1, payload, 1, NULL, NULL);
    if (err) fprintf(stderr, "%08x %08x: %s\n", (unsigned)w0, (unsigned)w1, err);
    return err;
}

int main(void) {
    static const int32_t proj[16] = {65536,0,0,0, 0,65536,0,0, 0,0,-65536,-65536, 0,0,-20*65536,0};
    static const int32_t model[16] = {52429,0,-39322,0, 0,65536,0,0, 39322,0,52429,0, 0,0,-500*65536,65536};
    /* Look-at x, look-at y, two point lights, the directional light, the ambient. */
    static const struct { uint8_t colour[3]; int8_t dir[3]; uint8_t radius; int16_t pos[3]; } lights[6] = {
        {{0,0,0}, {127,0,0}, 0, {0,0,0}},
        {{0,0,0}, {0,127,0}, 0, {0,0,0}},
        {{200,100,0}, {0,0,127}, 2, {150,-120,-380}},
        {{40,220,0}, {90,0,90}, 4, {-150,140,-620}},
        {{150,130,200}, {60,60,-80}, 0, {0,0,0}},
        {{96,120,0}, {0,0,0}, 0, {0,0,0}},
    };
    static const struct { int16_t ob[3]; uint16_t flag; int8_t normal[2]; uint8_t colour[4]; } vertices[8] = {
        {{10,20,30}, 0x0040, {40,50}, {255,255,255,255}},
        {{-40,0,10}, 0x00c0, {-70,20}, {200,40,120,128}},
        {{5,5,5}, 0x8030, {10,10}, {12,34,56,78}},
        {{15,-10,0}, 0x00dd, {120,75}, {175,159,147,238}},
        {{0,0,0}, 0x0000, {0,0}, {128,128,128,255}},
        {{25,-30,-15}, 0x0050, {-60,-60}, {90,180,30,200}},
        {{30,10,-20}, 0x007f, {127,127}, {255,0,128,1}},
        {{-20,-20,20}, 0x00ce, {30,-90}, {64,64,255,255}},
    };
    static const struct { unsigned ucode; uint32_t mode; uint32_t rgba[8]; } cases[] = {
        {0, 0x20000, {0xa8c742ff, 0x5b180080, 0x0c22384e, 0x5062ffee, 0x3a4f00ff, 0x296e00c8, 0x73000001, 0x1e2600ff}},
        {0, 0x420000, {0x97b342ff, 0x4b120080, 0x0c22384e, 0x414affee, 0x303c00ff, 0x276300c8, 0x68000001, 0x181e00ff}},
        {1, 0x20000, {0xa8c742ff, 0x5f390080, 0x0c22384e, 0x5870ffee, 0x456300ff, 0x377900c8, 0x732aff01, 0x304100ff}},
        {1, 0x420000, {0x97b342ff, 0x4b120080, 0x0c22384e, 0x414affee, 0x303c00ff, 0x276300c8, 0x68000001, 0x181e00ff}},
        {4, 0x20000, {0x769c00ff, 0x5b180080, 0x0c22384e, 0x506200ee, 0x3a4f00ff, 0x296e00c8, 0x73000001, 0x1e2600ff}},
        {4, 0x420000, {0x769c00ff, 0x5b180080, 0x0c22384e, 0x506200ee, 0x3a4f00ff, 0x296e00c8, 0x73000001, 0x1e2600ff}},
        {5, 0x20000, {0x769c00ff, 0x5f390080, 0x0c22384e, 0x587000ee, 0x456300ff, 0x377900c8, 0x732a0001, 0x304100ff}},
        {5, 0x420000, {0x769c00ff, 0x5f390080, 0x0c22384e, 0x587000ee, 0x456300ff, 0x377900c8, 0x732a0001, 0x304100ff}},
    };
    uint8_t projBytes[64], modelBytes[64], table[6*48] = {0}, normals[64] = {0}, vtx[8*16] = {0};
    matrix(projBytes, proj);
    matrix(modelBytes, model);
    for (unsigned r = 0; r < 6; r++) {
        uint8_t *rec = table + 48*r;
        for (unsigned k = 0; k < 3; k++) {
            rec[k] = rec[4+k] = lights[r].colour[k];
            rec[8+k] = (uint8_t)lights[r].dir[k];
            half(rec + 32 + 2*k, lights[r].pos[k]);
            half(rec + 40 + 2*k, lights[r].pos[k]);
        }
        rec[12] = lights[r].radius;
    }
    for (unsigned i = 0; i < 8; i++) {
        uint8_t *v = vtx + 16*i;
        for (unsigned k = 0; k < 3; k++) half(v + 2*k, vertices[i].ob[k]);
        half(v + 6, vertices[i].flag);
        for (unsigned k = 0; k < 4; k++) v[12+k] = vertices[i].colour[k];
        normals[2*i] = (uint8_t)vertices[i].normal[0];
        normals[2*i+1] = (uint8_t)vertices[i].normal[1];
    }
    int failures = 0;
    for (unsigned c = 0; c < sizeof(cases)/sizeof(cases[0]); c++) {
        static PortGeometry g;
        port_geometryInit(&g, cases[c].ucode);
        if (run(&g, 0xd9000000, 0x00a00005 | cases[c].mode, NULL) ||
            run(&g, 0xda380007, 0, projBytes) || run(&g, 0xda380003, 0, modelBytes)) return 1;
        /* light_beginView: the light-space scale of this projection, in both lane groups. */
        static const uint32_t scale[6][2] = {{0, 0x00010001}, {4, 0xffff0000}, {0x10, 0}, {0x14, 0},
                                             {0x20, 0}, {0x24, 0x00140000}};
        for (unsigned lanes = 0; lanes <= 8; lanes += 8)
            for (unsigned i = 0; i < 6; i++)
                if (run(&g, 0xdb100000 | (scale[i][0] + lanes), scale[i][1], NULL)) return 1;
        if (run(&g, 0xdc58000a, 0, table) || run(&g, 0xdcb80c0a, 0, table + 96) ||
            run(&g, 0xdb020000, 3*48, NULL) || run(&g, 0xdc38000e, 0, normals) ||
            run(&g, 0xd7000002, 0xffffffff, NULL) || run(&g, 0x01008010, 0, vtx)) return 1;
        for (unsigned i = 0; i < 8; i++) {
            if (g.vertex[i].rgba != cases[c].rgba[i]) {
                fprintf(stderr, "build %u mode %06x vertex %u: shade %08x, the microcode %08x\n", cases[c].ucode,
                        (unsigned)cases[c].mode, i, (unsigned)g.vertex[i].rgba, (unsigned)cases[c].rgba[i]);
                failures++;
            }
        }
    }
    /* A light move from a short source (port_geometryLightPart): the ambient
       record 5 moved again from 8 readable bytes, as light_reemitLights does from gViewAmbients[3][1], over other
       values. A lit load reads only its bytes 0 to 2, so the shades stay those of build 0. A point light record (2) moved the same
       way stops the next lit load by name, and a full move of it clears the marks. Other commands stop. */
    {
        static PortGeometry g;
        static const uint32_t scale[6][2] = {{0, 0x00010001}, {4, 0xffff0000}, {0x10, 0}, {0x14, 0},
                                             {0x20, 0}, {0x24, 0x00140000}};
        const char *err;
        port_geometryInit(&g, 0);
        if (run(&g, 0xd9000000, 0x00a00005 | 0x20000, NULL) ||
            run(&g, 0xda380007, 0, projBytes) || run(&g, 0xda380003, 0, modelBytes)) return 1;
        for (unsigned lanes = 0; lanes <= 8; lanes += 8)
            for (unsigned i = 0; i < 6; i++)
                if (run(&g, 0xdb100000 | (scale[i][0] + lanes), scale[i][1], NULL)) return 1;
        if (run(&g, 0xdc58000a, 0, table) || run(&g, 0xdcb80c0a, 0, table + 96) ||
            run(&g, 0xdb020000, 3*48, NULL) || run(&g, 0xdc38000e, 0, normals) ||
            run(&g, 0xd7000002, 0xffffffff, NULL)) return 1;
        /* Record 5 first gets other values in all 48 bytes, so that a read of its bytes 8 to 47 after the short
           move would show in the shades. */
        uint8_t other[48], shortAmbient[8];
        for (unsigned k = 0; k < 48; k++) other[k] = (uint8_t)(0x5a + 37*k);
        if (run(&g, 0xdc281e0a, 0, other)) return 1;
        for (unsigned k = 0; k < 8; k++) shortAmbient[k] = table[5*48 + k];
        if ((err = port_geometryLightPart(&g, 0xdc281e0a, shortAmbient, 1, 8)) != NULL) {
            fprintf(stderr, "short ambient move: %s\n", err);
            failures++;
        }
        if (g.lightUnknown[5] != (((uint64_t)1 << 48) - 1) - 255) {
            fprintf(stderr, "short ambient move: marks %012llx\n", (unsigned long long)g.lightUnknown[5]);
            failures++;
        }
        if (run(&g, 0x01008010, 0, vtx)) return 1;
        for (unsigned i = 0; i < 8; i++) {
            if (g.vertex[i].rgba != cases[0].rgba[i]) {
                fprintf(stderr, "short ambient move, vertex %u: shade %08x, the microcode %08x\n", i,
                        (unsigned)g.vertex[i].rgba, (unsigned)cases[0].rgba[i]);
                failures++;
            }
        }
        if (port_geometryLightPart(&g, 0xdc280c0a, table + 96, 1, 8) != NULL) failures++;
        err = port_geometryCommand(&g, 0x01008010, 0, vtx, 1, NULL, NULL);
        if (!err || strcmp(err, "light byte past the source") != 0) {
            fprintf(stderr, "short point light move: %s\n", err ? err : "no stop");
            failures++;
        }
        if (run(&g, 0xdc280c0a, 0, table + 96) || g.lightUnknown[2] != 0 || run(&g, 0x01008010, 0, vtx)) failures++;
        for (unsigned i = 0; i < 8; i++)
            if (g.vertex[i].rgba != cases[0].rgba[i]) failures++;
        /* The other rows of the bytes that a lit load reads, each with marks on only the bytes of its row: the
           load stops in the state that reads them and draws in the state that does not. */
        static const struct {
            unsigned ucode, record;
            uint32_t mode;
            uint64_t marks;
            int stops;
            const char *name;
        } rows[] = {
            {0, 0, 0x60000, 0x700, 1, "record 0 bytes 8 to 10 with texture generation"},
            {0, 1, 0x60000, 0x700, 1, "record 1 bytes 8 to 10 with texture generation"},
            {0, 0, 0x20000, 0x700, 0, "record 0 bytes 8 to 10 without texture generation"},
            {0, 4, 0x20000, 0x707, 1, "directional bytes 0 to 2 and 8 to 10 in an actor build"},
            {0, 4, 0x20000, 0x700, 1, "directional bytes 8 to 10 in an actor build"},
            {4, 4, 0x20000, 0x707, 0, "directional bytes 0 to 2 and 8 to 10 in a non-actor build"},
            {0, 2, 0x420000, 0x700, 1, "point light bytes 8 to 10 in an actor build with mode 0x400000"},
            {0, 2, 0x20000, 0x700, 0, "point light bytes 8 to 10 in an actor build without mode 0x400000"},
            {4, 2, 0x420000, 0x700, 0, "point light bytes 8 to 10 in a non-actor build with mode 0x400000"},
        };
        for (unsigned i = 0; i < sizeof(rows)/sizeof(rows[0]); i++) {
            static PortGeometry h;
            port_geometryInit(&h, rows[i].ucode);
            if (run(&h, 0xd9000000, 0x00a00005 | rows[i].mode, NULL) ||
                run(&h, 0xda380007, 0, projBytes) || run(&h, 0xda380003, 0, modelBytes)) return 1;
            for (unsigned lanes = 0; lanes <= 8; lanes += 8)
                for (unsigned k = 0; k < 6; k++)
                    if (run(&h, 0xdb100000 | (scale[k][0] + lanes), scale[k][1], NULL)) return 1;
            if (run(&h, 0xdc58000a, 0, table) || run(&h, 0xdcb80c0a, 0, table + 96) ||
                run(&h, 0xdb020000, 3*48, NULL) || run(&h, 0xdc38000e, 0, normals) ||
                run(&h, 0xd7000002, 0xffffffff, NULL)) return 1;
            h.lightUnknown[rows[i].record] = rows[i].marks;
            err = port_geometryCommand(&h, 0x01008010, 0, vtx, 1, NULL, NULL);
            int stopped = err && strcmp(err, "light byte past the source") == 0;
            if (stopped != rows[i].stops || (!rows[i].stops && err)) {
                fprintf(stderr, "%s: %s\n", rows[i].name, err ? err : "no stop");
                failures++;
            }
        }
        static const struct { uint32_t w0; unsigned readable; } refused[] = {
            {0xdc281e0a, 0}, {0xdc281e0a, 48}, {0xdc281e0a, 7}, {0xdc08000e, 8}, {0x01008010, 8}, {0xdc0f0008, 8},
        };
        for (unsigned i = 0; i < sizeof(refused)/sizeof(refused[0]); i++) {
            err = port_geometryLightPart(&g, refused[i].w0, table, 1, refused[i].readable);
            if (!err || strcmp(err, "light move part") != 0) {
                fprintf(stderr, "light move part %08x %u: %s\n", (unsigned)refused[i].w0, refused[i].readable,
                        err ? err : "accepted");
                failures++;
            }
        }
    }
    return failures != 0;
}
