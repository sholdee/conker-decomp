/* G_LOAD_UCODE in the native geometry decoder (port_geometryLoadUcode). The
   load (ucode 0x1028-0x105C, the same in builds 0, 1, 4 and 5) copies the new
   build's data from offset 0x180 to DMEM 0x180, up to the command's length.
   Below 0x180 the state survives. Two parts:
   - the draw: the lit draw of test_vertex_light.c with G_TEXTURE scale 0xFFFF
     in slots 0-7, a load to the same build, then the geometry mode, the light
     records and G_MW_NUMLIGHT again, and the same vertices in slots 16-23. The
     normals, the G_TEXTURE scale and the light-space scale are not sent again,
     so slots 16-23 read the data's: zero normals, zero scale (s and t 0) and
     the light-space scale below. The expected shades, s and t are the game's
     own microcodes on the viewer's RSP for the same commands, with the same
     light-space scale in the data. The rows of cases[] are the output of
         node port/tests/test_geometry_lights.ts WASM ROM --ucode-load
     which needs the ROM, so this test does not run it.
   - the fields: a load of a made-up data block replaces only the bytes
     that it covers, even if it ends inside a field. */
#include "../src/picture/geometry.h"
#include <stdio.h>
#include <string.h>

static uint8_t *half(uint8_t *p, int value) {
    p[0] = (uint8_t)((unsigned)value >> 8);
    p[1] = (uint8_t)value;
    return p + 2;
}

static unsigned readHalf(const uint8_t *p) {
    return (unsigned)p[0] << 8 | p[1];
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

static int failures;

static void expect(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "%s\n", what);
        failures++;
    }
}

static int draw(void) {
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
    /* The shade, then s and t, of slots 16-23 after the load. */
    static const struct { unsigned ucode; uint32_t rgba[8], st[8]; } cases[] = {
        {0, {0x799300ff, 0x68190b80, 0x0c22384e, 0x5d6307ee, 0x3c4a00ff, 0x2d6b00c8, 0x79000001, 0x222812ff},
         {0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000}},
        {1, {0x7a9300ff, 0x713c1880, 0x0c22384e, 0x6a720dee, 0x495900ff, 0x447500c8, 0x791f0001, 0x414612ff},
         {0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000}},
        {4, {0x799300ff, 0x5a160080, 0x0c22384e, 0x565d00ee, 0x3c4a00ff, 0x2d6b00c8, 0x79000001, 0x1e2500ff},
         {0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000}},
        {5, {0x7a9300ff, 0x5f2c0080, 0x0c22384e, 0x606900ee, 0x495900ff, 0x447500c8, 0x791f0001, 0x333900ff},
         {0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000}},
    };
    uint8_t projBytes[64], modelBytes[64], table[6*48] = {0}, normals[64] = {0}, vtx[8*16] = {0};
    /* The data that the load copies: zero, as the four builds' data are in the
       fields that this state keeps, except for the guard-band ratios,
       the geometry mode (0x00800000) and a
       light-space scale of this test's own (integer 1, 1, -1, fraction 0x4000,
       z translation 30, in both lane groups). */
    static uint8_t data[0x800];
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
        half(v + 8, 100*(int)i - 300);
        half(v + 10, -50*(int)i + 200);
        for (unsigned k = 0; k < 4; k++) v[12+k] = vertices[i].colour[k];
        /* The same normals for slots 0-7 and 16-23. */
        for (unsigned slot = i; slot < 32; slot += 16) {
            normals[2*slot] = (uint8_t)vertices[i].normal[0];
            normals[2*slot+1] = (uint8_t)vertices[i].normal[1];
        }
    }
    for (unsigned i = 0; i < 4; i++) half(data + 0x186 + 8*i, i < 2 ? 2 : -2);
    data[0x255] = 0x80;
    for (unsigned lanes = 0; lanes <= 8; lanes += 8) {
        half(data + 0x1d0 + lanes, 1);
        half(data + 0x1d2 + lanes, 1);
        half(data + 0x1d4 + lanes, 0xffff);
        for (unsigned k = 0; k < 3; k++) half(data + 0x1e0 + lanes + 2*k, 0x4000);
        half(data + 0x1f4 + lanes, 30);
    }
    for (unsigned c = 0; c < sizeof(cases)/sizeof(cases[0]); c++) {
        static PortGeometry g;
        port_geometryInit(&g, cases[c].ucode);
        if (run(&g, 0xd9000000, 0x00a20005, NULL) ||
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
        port_geometryLoadUcode(&g, cases[c].ucode, data, 0x800);
        if (run(&g, 0xd9000000, 0x00a20005, NULL) || run(&g, 0xdc58000a, 0, table) ||
            run(&g, 0xdcb80c0a, 0, table + 96) || run(&g, 0xdb020000, 3*48, NULL) ||
            run(&g, 0x01008030, 0, vtx)) return 1;
        for (unsigned i = 0; i < 8; i++) {
            const PortGeomVertex *v = &g.vertex[16 + i];
            uint32_t st = (uint32_t)(uint16_t)v->st[0] << 16 | (uint16_t)v->st[1];
            if (v->rgba != cases[c].rgba[i] || st != cases[c].st[i]) {
                fprintf(stderr, "build %u slot %u: shade %08x, s and t %08x; the microcode %08x, %08x\n", cases[c].ucode,
                        16 + i, (unsigned)v->rgba, (unsigned)st, (unsigned)cases[c].rgba[i], (unsigned)cases[c].st[i]);
                failures++;
            }
        }
    }
    return 0;
}

/* A made-up state and data block: every field differs between the two. */
static void fields(void) {
    static uint8_t data[0x800];
    for (unsigned i = 0; i < sizeof(data); i++) data[i] = (uint8_t)(i * 7 + 3) | 1;
    for (unsigned i = 0; i < 4; i++) half(data + 0x186 + 8*i, i < 2 ? 2 : -2);
    half(data + 0x23e, 5*48);
    static PortGeometry before;
    port_geometryInit(&before, 0);
    before.ratio[0] = before.ratio[1] = 3;
    before.ratio[2] = before.ratio[3] = -3;
    memset(before.light, 0x11, sizeof(before.light));
    memset(before.normals, 0x22, sizeof(before.normals));
    for (unsigned i = 0; i < 3; i++) for (unsigned k = 0; k < 8; k++) before.lightScale[i][k] = 0x3333;
    before.mode = 0x00a20405;
    before.texture = 0x0002;
    before.texScale[0] = before.texScale[1] = 0x4444;
    before.lights = 3;
    before.persp = 0x1234;
    before.depth = 2;
    for (unsigned i = 0; i < 8; i++) before.viewport[i] = (int16_t)(100 + i);
    for (unsigned i = 0; i < 16; i++) {
        before.proj[i] = (int32_t)(i * 0x10001);
        before.model[2][i] = (int32_t)(i * 0x20003);
    }

    static PortGeometry g;
    g = before;
    port_geometryLoadUcode(&g, 4, data, 0x800);
    expect(g.ucode == 4, "the build");
    expect(g.mode == ((uint32_t)readHalf(data + 0x254) << 16 | readHalf(data + 0x256)), "the geometry mode (DMEM 0x254)");
    expect(g.texture == readHalf(data + 0x24e), "the G_TEXTURE word (DMEM 0x24C)");
    expect(g.texScale[0] == readHalf(data + 0x250) && g.texScale[1] == readHalf(data + 0x252), "the G_TEXTURE scale (DMEM 0x250)");
    expect(g.lights == 5, "G_MW_NUMLIGHT (DMEM 0x23E)");
    expect(!memcmp(g.light, data + 0x260, 14*48), "the light records 0-13 (DMEM 0x260)");
    expect(!memcmp(g.light[14], before.light[14], 2*48), "light records 14 and 15 are not this state's");
    expect(!memcmp(g.normals, data + 0x510, sizeof(g.normals)), "the normals (DMEM 0x510)");
    int scaleOk = 1;
    for (unsigned i = 0; i < 3; i++)
        for (unsigned k = 0; k < 8; k++) scaleOk &= g.lightScale[i][k] == readHalf(data + 0x1d0 + 16*i + 2*k);
    expect(scaleOk, "the light-space scale (DMEM 0x1D0)");
    expect(g.ratio[0] == 2 && g.ratio[1] == 2 && g.ratio[2] == -2 && g.ratio[3] == -2, "the guard-band ratios");
    expect(g.persp == before.persp, "the perspective normalisation survives (DMEM 0x0DC)");
    expect(!memcmp(g.viewport, before.viewport, sizeof(g.viewport)), "the viewport survives (DMEM 0x0E0)");
    expect(g.depth == before.depth && !memcmp(g.model, before.model, sizeof(g.model)) &&
           !memcmp(g.proj, before.proj, sizeof(g.proj)), "the matrices and the stack survive (DMEM 0x000, 0x0F4)");

    g = before;
    port_geometryLoadUcode(&g, 0, data, 0x190);
    expect(g.ratio[0] == 2 && g.ratio[1] == 2 && g.ratio[2] == -3 && g.ratio[3] == -3,
           "0x190 replaces only the first two guard-band ratios");
    g = before;
    port_geometryLoadUcode(&g, 0, data, 0x1d3);
    expect(g.lightScale[0][0] == readHalf(data + 0x1d0) &&
           g.lightScale[0][1] == (data[0x1d2] << 8 | 0x33) && g.lightScale[0][2] == 0x3333,
           "0x1D3 replaces three bytes of the light-space scale");
    g = before;
    port_geometryLoadUcode(&g, 0, data, 0x252);
    expect(g.texScale[0] == readHalf(data + 0x250) && g.texScale[1] == before.texScale[1],
           "0x252 replaces only the first texture scale");
    g = before;
    port_geometryLoadUcode(&g, 0, data, 0x256);
    expect(g.mode == ((uint32_t)readHalf(data + 0x254) << 16 | (before.mode & 0xffff)),
           "0x256 replaces only the high half of the geometry mode");
    g = before;
    port_geometryLoadUcode(&g, 0, data, 0x290);
    expect(!memcmp(g.light[0], data + 0x260, 48) && !memcmp(g.light[1], before.light[1], 15*48),
           "0x290 replaces only light record 0");
    /* A load of 0x500 bytes ends before the normals and covers the rest. */
    g = before;
    port_geometryLoadUcode(&g, 0, data, 0x500);
    expect(!memcmp(g.normals, before.normals, sizeof(g.normals)), "a short load keeps the normals");
    expect(g.lights == 5 && g.texScale[0] == readHalf(data + 0x250), "a short load sets the fields that it covers");
    g = before;
    port_geometryLoadUcode(&g, 0, data, 0x530);
    expect(!memcmp(g.normals, data + 0x510, 32) && !memcmp(g.normals + 32, before.normals + 32, 32),
           "0x530 replaces only the first 32 normal bytes");
    /* Without data only the build changes. */
    g = before;
    port_geometryLoadUcode(&g, 1, NULL, 0);
    expect(g.ucode == 1 && g.mode == before.mode && g.lights == before.lights &&
           !memcmp(g.ratio, before.ratio, sizeof(g.ratio)) &&
           !memcmp(g.normals, before.normals, sizeof(g.normals)), "a load without data");
}

int main(void) {
    if (draw()) return 1;
    fields();
    return failures != 0;
}
