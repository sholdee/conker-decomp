/* The synthetic mode table of the triangle rasterizer.

   This program generates small triangle cases. Each case sets the modes,
   the colour registers and the memory under one triangle. The cases sweep the
   combiner inputs, the blender inputs, the coverage and Z modes, alpha
   coverage, alpha compare and dither. raster_table.py --reference draws each
   case on the reference RDP and writes the reference hash of the result into
   raster_table.tsv.

   test_raster_table --emit            print the cases for raster_table.py
   test_raster_table FILE              draw each case natively and compare
   test_raster_table FILE --write      print FILE with the native status
   test_raster_table --dump NAME       print the native pixels of one case

   The status of a case is "exact" (the native output equals the reference),
   "pending" (the native rasterizer rejects the modes) or "differs". The last
   column keeps the error that rejects a pending case, or "-". A change of the
   status or the error of any case fails the test, so each change of the
   rasterizer must update the file and name the cases that it changes. */
#include "../src/picture/raster.h"
#include "../src/picture/raster_threads.h"
#include "../src/picture/picture_texture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH = 32, HEIGHT = 16, PIXELS = WIDTH*HEIGHT, MAX_CASES = 18944, MAX_WORDS = 128 };

/* Combiner selectors, in the order of the SDK's G_CCMUX and G_ACMUX values. */
enum { C_COMBINED = 0, C_TEXEL0 = 1, C_TEXEL1 = 2, C_PRIMITIVE = 3, C_SHADE = 4, C_ENVIRONMENT = 5,
       C_ONE = 6, C_ZERO_A = 15, C_ZERO_C = 31, C_ZERO_D = 7, C_PRIMITIVE_ALPHA = 10 };
enum { A_COMBINED = 0, A_TEXEL0 = 1, A_PRIMITIVE = 3, A_SHADE = 4, A_ENVIRONMENT = 5, A_ONE = 6, A_ZERO = 7 };

typedef struct {
    unsigned a, b, c, d, aa, ab, ac, ad;
} Cycle;

typedef struct {
    char name[48];
    uint32_t modeHigh, modeLow, combineHigh, combineLow;
    uint32_t primitive, primitiveLevel, environment, fog, blend, k4, k5, primitiveDepth;
    uint16_t color, depth;
    uint8_t coverage, delta;
    uint32_t seed;
    /* RGBA16 texels for tiles 0 to 7. Only a case with eightTiles set has
       tiles 4 to 7; the others read tile & 3. */
    uint16_t texels[8];
    int eightTiles;
    /* 0: the triangle of packet(). 1: right-major, the major edge at x = 24 and the minor edge from x = 8
       moving right. 2: the triangle of packet() moved right by 16, across the right scissor. 3: moved left
       by 10, across the left scissor. 4 and 5: see packet(). 6 to 18: rows that a vertex cuts (rowGeometries).
       19: down to YL 20.0, across the bottom scissor. 20: from YH -2.0, across the top scissor. 21 to 27: two,
       three or four of these scissor edges (packet()). 28 to 33: geometry 1 across scissor edges (packet()).
       34 on: sliver subrows and rows (rowGeometries, after the first 13). 100 and 101: geometry 32 across the left or
       the right scissor too (packet()). 102: the triangle of packet() moved right by 40, wholly right of the scissor.
       103: geometry 101 from YH -2.0 too. 104: geometry 1 moved right by 36, wholly right of the scissor.
       105 and 106: geometry 0 and geometry 1 wholly left of the scissor. 107 and 108: geometry 0 and geometry 1
       wholly above the image (packet()). */
    unsigned geometry;
    unsigned levels; /* the mip level field of the triangle command */
    uint32_t shade, z;
    uint32_t dzdx, dzdy; /* the depth gradient words of the packet, 0 for a flat triangle */
    /* A case of layoutCases: 1 + the index of its texture layout, or 0. Its
       texels come from the texture memory commands of the layout, and its S
       and T have a base and a gradient (in texels times 2^20). Other cases
       can have the gradient too. */
    unsigned layout;
    int32_t s, t, dsdx, dtdy;
    int32_t dtdx, dsdy; /* the cross-axis steps, T along x and S along y; 0 in most cases */
    int32_t w; /* the texture W lane of the packet; 0 gives W 0x4000 (0x40000000) */
    /* Added to the shade lane of each channel (16.16), and its step along x: shade values past 0 to 255. */
    int32_t shadeOffset, shadeDx;
    int shadeDxColor; /* 1: shadeDx steps red, green and blue, and alpha stays flat */
    int32_t shadeAdd[4]; /* added to the integer shade of red, green, blue and alpha: a game shade past 0 to 255 */
    /* 1: the shade alpha of the packet is alpha16[0] (16.16), with the step alpha16[1] along x, alpha16[2] along the
       major edge and alpha16[3] along y: the alpha plane of a game triangle. Red, green and blue keep shade. */
    int gameAlpha;
    int32_t alpha16[4];
    int untextured; /* a shade and depth packet (0xcd, 28 words) without texture words */
    int noDepth; /* a shade and texture packet (0xce, 40 words) without depth words */
    int shadeOnly; /* a shade packet (0xcc, 24 words) without texture and depth words */
    /* The colour image is 8-bit (CI8, 32 pixels wide), as the shadow image of
       picture_shadow.c. Its bytes start as the bytes of color, high byte on
       even pixels. */
    int target8;
    /* 1: the case draws through the development gate (PortRaster.development), and only "exact" passes.
       Not an input of the reference. */
    int development;
    /* The carried memory colour (raster.h). hasCarry: the case starts with the carried value
       carry. raster_table.py sets it with the primer: a one-cycle triangle with image read into a scratch image of
       carry (primerWords). pattern: the colour image starts with patternColor() rather than color. priorHigh: a
       triangle in the othermode high word priorHigh (and the case's other words) at priorGeometry comes first.
       keepMajor: a packet without depth words keeps the right-major flag of geometry 1. */
    int hasCarry, pattern, keepMajor;
    uint16_t carry;
    uint32_t priorHigh;
    unsigned priorGeometry;
    /* The steps of texture W along x and along y (and along the vertical major edge), s15.16; 0 in most cases. */
    int32_t dwdx, dwdy;
    /* 1: the four depth words of the packet are depthWords (Z, DzDx, DzDe, DzDy as a game triangle has them), in place
       of z, dzdx and dzdy. */
    int gameDepth;
    uint32_t depthWords[4];
    /* Not NULL: the 16 shade words (packet words 8 to 23) or the 16 texture words (24 to 39) of a game triangle, as
       its packet holds them, in place of the shade and texture lanes built from the fields above. */
    const uint32_t *shadeWords, *textureWords;
} Case;

static Case cases[MAX_CASES];
static unsigned caseCount;

static uint32_t combine(Cycle c0, Cycle c1, uint32_t *low) {
    *low = (c0.b << 28) | (c1.b << 24) | (c1.aa << 21) | (c1.ac << 18) | (c0.d << 15) | (c0.ab << 12) |
           (c0.ad << 9) | (c1.d << 6) | (c1.ab << 3) | c1.ad;
    return (c0.a << 20) | (c0.c << 15) | (c0.aa << 12) | (c0.ac << 9) | (c1.a << 5) | c1.c;
}

static uint32_t blender(unsigned p, unsigned a, unsigned m, unsigned b, unsigned p2, unsigned a2, unsigned m2, unsigned b2) {
    return (p << 30) | (a << 26) | (m << 22) | (b << 18) | (p2 << 28) | (a2 << 24) | (m2 << 20) | (b2 << 16);
}

/* Blender inputs, as in the SDK: P and M are IN, MEM, BL, FOG; A is IN_A,
   FOG_A, SHADE_A, 0; B is 1MA, MEM_A, 1, 0. */
enum { IN = 0, MEM = 1, BL = 2, FOG = 3, IN_A = 0, FOG_A = 1, SHADE_A = 2, ZERO = 3, ONE_MA = 0, MEM_A = 1, ONE = 2 };

/* One cycle, perspective, RGBA16 lookup, bilinear, filter, magic-square
   RGB dither, no alpha dither. Two cycles sets bit 20. */
enum { ONE_CYCLE = 0x08ac3f, TWO_CYCLE = 0x18ac3f };

static const Cycle passColor = {C_ZERO_A, C_ZERO_A, C_ZERO_C, C_PRIMITIVE, A_ZERO, A_ZERO, A_ZERO, A_SHADE};
static const Cycle passCombined = {C_ZERO_A, C_ZERO_A, C_ZERO_C, C_COMBINED, A_ZERO, A_ZERO, A_ZERO, A_COMBINED};

static Case *add(const char *name, uint32_t modeHigh, uint32_t modeLow, Cycle c0, Cycle c1) {
    if (caseCount == MAX_CASES) {
        fprintf(stderr, "too many cases\n");
        exit(2);
    }
    Case *k = &cases[caseCount++];
    memset(k, 0, sizeof *k);
    snprintf(k->name, sizeof k->name, "%s", name);
    k->modeHigh = modeHigh;
    k->modeLow = modeLow;
    k->combineHigh = combine(c0, c1, &k->combineLow);
    k->primitive = 0xc8641eff;
    k->primitiveLevel = 0x80;
    k->environment = 0x24b46a5f;
    k->fog = 0x5a28d290;
    k->blend = 0x9cc83c80;
    k->k4 = 0x55;
    k->k5 = 0x6c;
    k->primitiveDepth = 0x40000000;
    k->color = 0x4210 | 1;
    k->coverage = 3;
    k->depth = 0xfffc;
    k->delta = 0;
    k->seed = 3;
    /* RGBA16 texels for tiles 0 to 3: each channel and alpha differs. */
    k->texels[0] = 0xf84b;
    k->texels[1] = 0x3e8f;
    k->texels[2] = 0x8a54;
    k->texels[3] = 0x07c1;
    k->shade = 0x315a879c;
    k->z = 0x20000;
    return k;
}

static Case *addRaw(const char *name, uint32_t modeHigh, uint32_t modeLow, uint32_t combineHigh, uint32_t combineLow) {
    Case *k = add(name, modeHigh, modeLow, passColor, passColor);
    k->combineHigh = combineHigh;
    k->combineLow = combineLow;
    return k;
}

/* A combiner cycle that isolates one input slot. RGB slot 0 to 3 is A, B,
   C, D; alpha slot 4 to 7 is A, B, C, D. The other inputs make the slot's
   value visible in the output. */
static Cycle isolate(unsigned slot, unsigned value) {
    Cycle c = {C_ZERO_A, C_ZERO_A, C_ZERO_C, C_ZERO_D, A_ZERO, A_ZERO, A_ZERO, A_ZERO};
    switch (slot) {
    case 0: c.a = value; c.c = C_PRIMITIVE_ALPHA; break;
    case 1: c.a = C_ONE; c.b = value; c.c = C_PRIMITIVE_ALPHA; break;
    case 2: c.a = C_TEXEL0; c.c = value; break;
    case 3: c.d = value; break;
    case 4: c.aa = value; c.ac = A_PRIMITIVE; break;
    case 5: c.aa = A_ONE; c.ab = value; c.ac = A_PRIMITIVE; break;
    case 6: c.aa = A_ONE; c.ac = value; break;
    default: c.ad = value; break;
    }
    /* Keep the colour visible in slots that only test alpha, and the reverse. */
    if (slot >= 4) c.d = C_SHADE;
    else c.ad = A_SHADE;
    return c;
}

static const unsigned slotValues[8] = {16, 16, 32, 8, 8, 8, 8, 8};
static const char *const slotNames[8] = {"a", "b", "c", "d", "aa", "ab", "ac", "ad"};

/* The low word for the combiner sweeps: both blender cycles pass IN, the
   blender is forced, no Z, coverage clamps. */
enum { PASS_LOW = 0x0f0a4000 };

static void combinerCases(void) {
    char name[48];
    for (unsigned slot = 0; slot < 8; slot++) {
        for (unsigned value = 0; value < slotValues[slot]; value++) {
            Cycle c = isolate(slot, value);
            snprintf(name, sizeof name, "comb1-%s%u", slotNames[slot], value);
            add(name, ONE_CYCLE, PASS_LOW, c, c);
            snprintf(name, sizeof name, "comb2c0-%s%u", slotNames[slot], value);
            add(name, TWO_CYCLE, PASS_LOW, c, passCombined);
            snprintf(name, sizeof name, "comb2c1-%s%u", slotNames[slot], value);
            add(name, TWO_CYCLE, PASS_LOW, passColor, c);
        }
    }
    /* One cycle with different halves: which half applies. */
    Cycle prim = {C_ZERO_A, C_ZERO_A, C_ZERO_C, C_PRIMITIVE, A_ZERO, A_ZERO, A_ZERO, A_PRIMITIVE};
    Cycle env = {C_ZERO_A, C_ZERO_A, C_ZERO_C, C_ENVIRONMENT, A_ZERO, A_ZERO, A_ZERO, A_ENVIRONMENT};
    add("comb1-halves-prim-env", ONE_CYCLE, PASS_LOW, prim, env);
    add("comb1-halves-env-prim", ONE_CYCLE, PASS_LOW, env, prim);
    /* TEXEL0 and TEXEL1 in the second cycle, with and without LOD. */
    Cycle t0 = {C_ZERO_A, C_ZERO_A, C_ZERO_C, C_TEXEL0, A_ZERO, A_ZERO, A_ZERO, A_TEXEL0};
    Cycle t1 = {C_ZERO_A, C_ZERO_A, C_ZERO_C, 2, A_ZERO, A_ZERO, A_ZERO, 2};
    const Cycle *firsts[3] = {&passColor, &t0, &t1};
    const char *firstNames[3] = {"prim", "t0", "t1"};
    for (unsigned lod = 0; lod < 2; lod++)
        for (unsigned f = 0; f < 3; f++)
            for (unsigned s = 0; s < 2; s++) {
                snprintf(name, sizeof name, "texel2-%s-%s-%s", lod ? "lod" : "tile", firstNames[f], s ? "t1" : "t0");
                add(name, TWO_CYCLE | (lod << 16), PASS_LOW, *firsts[f], s ? t1 : t0);
            }
}

/* Cycle 0 is (PRIMITIVE - ENVIRONMENT) * SHADE + TEXEL0. The register values
   put its result below 0, inside 0 to 255, or above 255. Cycle 1 then reads
   COMBINED as its A, C or D input. */
/* Primitive, environment and shade for the overflow cases. */
static const uint32_t overflowValues[8][3] = {
    {0x000000ff, 0xffffffff, 0xffffffff}, {0x101010ff, 0xf0f0f0ff, 0x808080ff},
    {0x404040ff, 0xc0c0c0ff, 0x404040ff}, {0x808080ff, 0x808080ff, 0xffffffff},
    {0xc0c0c0ff, 0x404040ff, 0x404040ff}, {0xf0f0f0ff, 0x101010ff, 0x808080ff},
    {0xffffffff, 0x000000ff, 0xffffffff}, {0xff0080ff, 0x00ff80ff, 0xc0c0c0ff},
};

static void overflowCases(void) {
    const uint32_t (*values)[3] = overflowValues;
    Cycle c0 = {C_PRIMITIVE, C_ENVIRONMENT, C_SHADE, C_TEXEL0, A_PRIMITIVE, A_ENVIRONMENT, A_SHADE, A_TEXEL0};
    Cycle uses[3] = {
        {C_COMBINED, C_ZERO_A, C_PRIMITIVE_ALPHA, C_ZERO_D, A_COMBINED, A_ZERO, A_PRIMITIVE, A_ZERO},
        {C_TEXEL0, C_ZERO_A, C_COMBINED, C_ZERO_D, A_ONE, A_ZERO, A_COMBINED, A_ZERO},
        passCombined,
    };
    const char *useNames[3] = {"a", "c", "d"};
    char name[48];
    for (unsigned u = 0; u < 3; u++)
        for (unsigned v = 0; v < 8; v++) {
            snprintf(name, sizeof name, "overflow-%s%u", useNames[u], v);
            Case *k = add(name, TWO_CYCLE, PASS_LOW, c0, uses[u]);
            k->primitive = values[v][0];
            k->environment = values[v][1];
            k->shade = values[v][2];
        }
}

/* The blender. Combined colour is PRIMITIVE, combined alpha is SHADE. */
static void blenderCases(void) {
    char name[48];
    Cycle c = passColor;
    /* One cycle, forced blend, memory read, full coverage: every P, A, M, B. */
    for (unsigned i = 0; i < 256; i++) {
        unsigned p = i >> 6, a = (i >> 4) & 3, m = (i >> 2) & 3, b = i & 3;
        snprintf(name, sizeof name, "blend1-%u%u%u%u", p, a, m, b);
        add(name, ONE_CYCLE, blender(p, a, m, b, p, a, m, b) | 0x4000 | 0x40 | 0x200, c, c);
    }
    /* The memory blend over every alpha. */
    for (unsigned alpha = 0; alpha < 256; alpha++) {
        snprintf(name, sizeof name, "alpha1-%u", alpha);
        Case *k = add(name, ONE_CYCLE, blender(IN, IN_A, MEM, ONE_MA, IN, IN_A, MEM, ONE_MA) | 0x4000 | 0x40 | 0x200, c, c);
        k->shade = (k->shade & ~255u) | alpha;
    }
    /* The fog blend in the first cycle over fog alpha. */
    for (unsigned alpha = 0; alpha < 264; alpha += 8) {
        unsigned value = alpha > 255 ? 255 : alpha;
        snprintf(name, sizeof name, "fog2-%u", value);
        Case *k = add(name, TWO_CYCLE, blender(FOG, FOG_A, IN, ONE_MA, IN, ZERO, IN, ONE) | 0x4000 | 0x40 | 0x200,
                      c, passCombined);
        k->fog = (k->fog & ~255u) | value;
    }
    /* Two cycles: the first cycle with each P and A, then each M and B; the
       second cycle with each P and A, then each M and B. */
    for (unsigned i = 0; i < 16; i++) {
        unsigned x = i >> 2, y = i & 3;
        snprintf(name, sizeof name, "blend2c0-pa%u%u", x, y);
        add(name, TWO_CYCLE, blender(x, y, MEM, ONE_MA, IN, ZERO, IN, ONE) | 0x4000 | 0x40 | 0x200, c, passCombined);
        snprintf(name, sizeof name, "blend2c0-mb%u%u", x, y);
        add(name, TWO_CYCLE, blender(IN, IN_A, x, y, IN, ZERO, IN, ONE) | 0x4000 | 0x40 | 0x200, c, passCombined);
        snprintf(name, sizeof name, "blend2c1-pa%u%u", x, y);
        add(name, TWO_CYCLE, blender(FOG, FOG_A, IN, ONE_MA, x, y, MEM, ONE_MA) | 0x4000 | 0x40 | 0x200, c, passCombined);
        snprintf(name, sizeof name, "blend2c1-mb%u%u", x, y);
        add(name, TWO_CYCLE, blender(FOG, FOG_A, IN, ONE_MA, IN, IN_A, x, y) | 0x4000 | 0x40 | 0x200, c, passCombined);
    }
}

/* The antialiasing blender over memory coverage 0 to 7, for each coverage
   destination, with and without antialiasing, memory read, colour on
   coverage and forced blend. */
static void coverageCases(void) {
    char name[48];
    Cycle c = passColor;
    uint32_t aa = blender(IN, IN_A, MEM, MEM_A, IN, IN_A, MEM, MEM_A) | 0x2000;
    for (unsigned i = 0; i < 4*2*2*2*2; i++) {
        unsigned dest = i & 3, antialias = (i >> 2) & 1, read = (i >> 3) & 1, onCoverage = (i >> 4) & 1;
        unsigned force = (i >> 5) & 1;
        for (unsigned memory = 0; memory < 8; memory++) {
            snprintf(name, sizeof name, "cvg-d%u-aa%u-rd%u-oc%u-fb%u-m%u", dest, antialias, read, onCoverage, force, memory);
            Case *k = add(name, ONE_CYCLE, aa | (dest << 8) | (antialias << 3) | (read << 6) | (onCoverage << 7) |
                                           (force << 14), c, c);
            k->color = (uint16_t)((0x4210 & ~1u) | (memory >> 2));
            k->coverage = (uint8_t)(memory & 3);
        }
    }
}

/* Packed depth words whose expanded depth is nearest to the value. */
static uint16_t packed(unsigned depth) {
    unsigned best = 0, bestDistance = ~0u;
    for (unsigned word = 0; word < 65536; word += 4) {
        unsigned value = port_rasterExpandZ(word);
        unsigned distance = value > depth ? value - depth : depth - value;
        if (distance < bestDistance) {
            best = word;
            bestDistance = distance;
        }
    }
    return (uint16_t)best;
}

static void depthCases(void) {
    char name[48];
    Cycle c = passColor;
    static const int offsets[] = {-4096, -2, 0, 2, 4096};
    uint32_t aa = blender(IN, IN_A, MEM, MEM_A, IN, IN_A, MEM, MEM_A) | 0x2000;
    for (unsigned i = 0; i < 4*2*2*2; i++) {
        unsigned zmode = i & 3, compare = (i >> 2) & 1, update = (i >> 3) & 1, antialias = (i >> 4) & 1;
        for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "z-m%u-c%u-u%u-aa%u-%s%d", zmode, compare, update, antialias,
                     far ? "far" : "o", far ? 0 : offsets[o]);
            Case *k = add(name, ONE_CYCLE, aa | (zmode << 10) | (compare << 4) | (update << 5) |
                                           (antialias ? 0x48 : 0), c, c);
            k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    /* Primitive depth instead of the triangle's depth. */
    for (unsigned o = 0; o < 2; o++) {
        snprintf(name, sizeof name, "zprim-%s", o ? "near" : "far");
        Case *k = add(name, ONE_CYCLE, aa | 0x10 | 0x20 | 0x48 | 4, c, c);
        k->primitiveDepth = o ? 0x00100000 : 0x7f000000;
        k->depth = packed(k->z);
    }
}

/* Coverage times alpha, alpha as coverage, alpha compare and dither. */
static void alphaCases(void) {
    char name[48];
    Cycle c = passColor;
    static const unsigned alphas[] = {0, 0x20, 0x7f, 0x80, 0x81, 0xff};
    uint32_t aa = blender(IN, IN_A, MEM, MEM_A, IN, IN_A, MEM, MEM_A);
    for (unsigned i = 0; i < 8; i++) {
        unsigned times = i & 1, select = (i >> 1) & 1, antialias = (i >> 2) & 1;
        for (unsigned j = 0; j < sizeof alphas / sizeof alphas[0]; j++) {
            snprintf(name, sizeof name, "cvga-x%u-s%u-aa%u-a%u", times, select, antialias, alphas[j]);
            Case *k = add(name, ONE_CYCLE, aa | (times << 12) | (select << 13) | (antialias ? 0x48 : 0) | 0x200, c, c);
            k->shade = (k->shade & ~255u) | alphas[j];
        }
    }
    for (unsigned mode = 1; mode < 4; mode += 2)
        for (unsigned j = 0; j < sizeof alphas / sizeof alphas[0]; j++) {
            snprintf(name, sizeof name, "acmp-%s-a%u", mode == 1 ? "threshold" : "dither", alphas[j]);
            Case *k = add(name, ONE_CYCLE, PASS_LOW | mode, c, c);
            k->shade = (k->shade & ~255u) | alphas[j];
            k->blend = (k->blend & ~255u) | 0x80;
        }
    /* RGB dither and alpha dither: every pair of modes, with a memory blend. */
    for (unsigned rgb = 0; rgb < 4; rgb++)
        for (unsigned alpha = 0; alpha < 4; alpha++) {
            snprintf(name, sizeof name, "dither-rgb%u-a%u", rgb, alpha);
            Case *k = add(name, (ONE_CYCLE & ~0xf0u) | (rgb << 6) | (alpha << 4),
                          blender(IN, IN_A, MEM, ONE_MA, IN, IN_A, MEM, ONE_MA) | 0x4000 | 0x40 | 0x200, c, c);
            k->primitive = 0xc3657bff;
            k->shade = (k->shade & ~255u) | 0x93;
            k->seed = 0x1234567;
        }
}

/* The recorded game modes over the same synthetic triangle, once over empty
   memory and once over partly covered, nearer memory. */
static void gameCases(const char *path) {
    FILE *file = fopen(path, "r");
    if (!file) {
        perror(path);
        exit(2);
    }
    char line[512], name[48];
    while (fgets(line, sizeof line, file)) {
        unsigned opcode, count, bits;
        uint32_t mh, ml, ch, cl;
        char source[128];
        if (line[0] == '#' || sscanf(line, "%x %u %u %x %x %x %x %127s", &opcode, &count, &bits, &mh, &ml, &ch, &cl, source) != 8)
            continue;
        /* A "stop" line pins an error of the native code, not a game mode. */
        if (opcode != 0xcf || bits != 16 || !strcmp(source, "stop")) continue;
        for (unsigned v = 0; v < 2; v++) {
            snprintf(name, sizeof name, "game-%06x-%08x-%06x-%08x-%u", mh, ml, ch, cl, v);
            Case *k = addRaw(name, mh, ml, ch, cl);
            if (v) {
                k->coverage = 1;
                k->color &= ~1u;
                k->depth = packed(k->z + 64);
            }
        }
    }
    fclose(file);
}

/* The modes that the gate opens one at a time, each over the memory depth
   offsets of depthCases, over empty memory and over partly covered memory.
   A decal mode also gets the edges of its depth window: the last offset
   inside it and the first outside it on each side, with the stored dz bits
   0 and 3. The triangle's depth 0x20000 is the first value of packed
   exponent 1, so memory below it has exponent 0 and a wider tolerance.
   A mode with coverage times alpha also gets texel alpha 0 in tile 0, in
   tile 1 and in both, over empty and partly covered memory at the far
   plane. A mode with antialiasing and colour on coverage also gets memory
   coverage 0 to 7 inside its depth window, and shade alpha 0, 0x80 and 0xff
   over partly covered memory. A mode whose first combiner cycle can leave
   0 to 255 also gets the primitive, environment and shade values of
   overflowCases at the far plane. */
typedef struct {
    uint32_t mh, ml, ch, cl;
    const char *name;
    int edges, alphas, coverage, overflow, detail, farAlphas;
} OpenedMode;

static void openedMode(const OpenedMode *mode);

static void openedCases(void) {
    static const OpenedMode modes[] = {
        {0x19ac3f, 0x0c184a50, 0x26a004, 0x151092ff, "xlu2", 0, 0, 0, 0, 0, 0}, /* translucent depth, two-cycle mip */
        {0x19ac3f, 0x0c192e10, 0x26a004, 0x151092ff, "decal2", 1, 0, 0, 0, 0, 0}, /* decal depth, two-cycle mip */
        {0x19ac3f, 0x0f0a3238, 0x26a004, 0x1ffc93f8, "cut2", 0, 1, 0, 0, 0, 0}, /* mip cutout, COMBINED * SHADE in cycle 1 */
        /* Antialiased decal depth, wrap coverage, colour on coverage, two-cycle mip */
        {0x19ac3f, 0x0c184dd8, 0x26a004, 0x151092ff, "aadecal2", 1, 0, 1, 0, 0, 0},
        /* (TEXEL0 - ENVIRONMENT) * SHADE + PRIMITIVE in cycle 0, COMBINED in
           cycle 1: opaque depth and translucent depth */
        {0x18ac3f, 0x0c192078, 0x1219ff, 0x5f15fe3f, "ovf2", 0, 0, 0, 1, 0, 0},
        {0x18ac3f, 0x0c1849d8, 0x1219ff, 0x5f15fe3f, "ovfxlu2", 0, 0, 0, 1, 0, 0},
        /* One cycle: PRIMITIVE colour, alpha TEXEL0 * PRIMITIVE. Antialiased
           decal depth, wrap coverage, colour on coverage, FORCE_BL alpha blend */
        {0x082c3f, 0x00504dd8, 0xff97ff, 0xff2dfeff, "aadecal1", 1, 0, 1, 0, 0, 0},
        /* The detail forms of aadecal2 and of the decal depth with full
           coverage, and the mip combiner with COMBINED * SHADE in cycle 1 */
        {0x1dac3f, 0x0c184dd8, 0x26a004, 0x151092ff, "aadecaldet2", 1, 0, 1, 0, 1, 0},
        {0x1dac3f, 0x0c184e50, 0x26a004, 0x151092ff, "decaldet2", 1, 0, 0, 0, 1, 0},
        {0x19ac3f, 0x0c192230, 0x26a004, 0x1f1093ff, "opa2shade", 0, 0, 0, 0, 0, 0},
        /* One cycle, translucent depth, full coverage, FORCE_BL alpha blend:
           TEXEL0 * SHADE without the TLUT, and (TEXEL0 - ENVIRONMENT) *
           SHADE with alpha TEXEL0 * ENVIRONMENT and noise dither */
        {0x082c3f, 0x00504a50, 0x121824, 0x5531feff, "xlu1", 0, 0, 0, 0, 0, 0},
        {0x082caf, 0x00504a50, 0x121a24, 0x5537ffff, "xlu1noise", 0, 0, 0, 0, 0, 0},
        /* One cycle, opaque depth compare without update, coverage save:
           (TEXEL0 - ENVIRONMENT) * SHADE + ENVIRONMENT, noise dither */
        {0x082caf, 0x00504350, 0x129a25, 0xff37ffff, "save1noise", 0, 0, 0, 0, 0, 0},
        /* Two cycles, noise dither, coverage times alpha, the coverage blend:
           TEXEL0 * SHADE, then alpha COMBINED * ENVIRONMENT */
        {0x18acaf, 0x0c193078, 0x127fff, 0xff17f23f, "cvga2noise", 0, 0, 0, 0, 0, 0},
        /* The first cycle of ovf2 with alpha COMBINED * ENVIRONMENT in the
           second cycle, translucent depth, no TLUT */
        {0x182c3f, 0x0c184a50, 0x1219ff, 0xff17fe3f, "ovfxlu2env", 0, 0, 0, 1, 0, 0},
        /* One cycle, TEXEL0 * SHADE with alpha TEXEL0 * SHADE (Cog Land):
           decal depth with full coverage, translucent depth without the TLUT,
           and the antialiased opaque mode with pattern alpha dither */
        {0x08ac3f, 0x00504e50, 0x121824, 0xff33ffff, "decal1alpha", 1, 0, 0, 0, 0, 0},
        {0x082c3f, 0x00504a50, 0x121824, 0xff33ffff, "xlu1alpha", 0, 0, 0, 0, 0, 0},
        {0x08ac0f, 0x00552078, 0x121824, 0xff33ffff, "opa1adither", 0, 0, 0, 0, 0, 0},
        /* Windy: translucent depth with COMBINED * SHADE in the second cycle
           of the mip combiner, and the coverage save with noise dither and
           alpha TEXEL0 * ENVIRONMENT, colour TEXEL0 or ENVIRONMENT */
        {0x19ac3f, 0x0c184a50, 0x26a004, 0x1f1093ff, "xlu2shade", 0, 0, 0, 0, 0, 0},
        {0x082caf, 0x00504350, 0xff9bff, 0xff34fe7f, "save1tex", 0, 0, 0, 0, 0, 0},
        {0x082caf, 0x00504350, 0xff9bff, 0xff36ff7f, "save1env", 0, 0, 0, 0, 0, 0},
        /* Antialiased translucent depth with wrap coverage and colour on
           coverage: one cycle with noise dither, colour TEXEL0 and alpha
           TEXEL0 * SHADE (Cog Land), and the fog mip mode of fogMips with and
           without the TLUT (Cog Land and Windy) */
        {0x082caf, 0x005049d8, 0xff99ff, 0xff30fe7f, "aaxlu1noise", 0, 0, 1, 0, 0, 0},
        /* The same othermode with colour and alpha TEXEL0 (G_CC_DECALRGBA,
           the spin debris of Cog Land; these cases keep the default tile, and
           spinDebrisCases draws the game's tile), and the fog mode of k5 with
           (SHADE - ENVIRONMENT) *
           COMBINED + PRIMITIVE in the second cycle, where the first cycle
           gives TEXEL0 (Windy) */
        {0x082caf, 0x005049d8, 0xffffff, 0xfffcf279, "aaxlu1shade", 0, 0, 1, 0, 0, 1},
        {0x182c3f, 0x04d12078, 0xfffe80, 0xf514f8ff, "fog2tex", 0, 0, 1, 1, 0, 1},
        {0x192c3f, 0x04d049d8, 0x26a080, 0x151492ff, "aaxlu2fog", 0, 0, 1, 0, 0, 0},
        {0x19ac3f, 0x04d049d8, 0x26a080, 0x151492ff, "aaxlu2fogtlut", 0, 0, 1, 0, 0, 0},
        /* The othermode of aaxlu1noise with the TLUT bit, TEXEL0 * SHADE and
           alpha TEXEL0 * PRIMITIVE (Cog Land); antialiased decal depth with
           noise dither and the IN blend in the second blender cycle, TEXEL0 *
           SHADE and alpha TEXEL0 * ENVIRONMENT (Windy and Cog Land) */
        {0x08acaf, 0x005049d8, 0x121624, 0xff2fffff, "aaxlu1tlut", 0, 0, 1, 0, 0, 1},
        {0x082caf, 0x00404dd8, 0x121a24, 0xff37ffff, "aadecal1noise", 1, 0, 1, 0, 0, 0},
        /* The othermode of aaxlu1noise with TEXEL0 * ENVIRONMENT and alpha
           TEXEL0 * SHADE (Cog Land task 1,684) */
        {0x082caf, 0x005049d8, 0x129825, 0xff33ffff, "aaxlu1envshade", 0, 0, 1, 0, 0, 1},
        /* The detail form of the antialiased opaque depth of ovf2 with the
           two-cycle mip combiner (Windy to Barn Boys task 1,639) */
        {0x1dac3f, 0x0c192078, 0x26a004, 0x151092ff, "opadet2", 0, 0, 1, 0, 1, 0},
        /* The othermode of aaxlu1noise with TEXEL0 * ENVIRONMENT + PRIMITIVE
           for colour and alpha, which can pass 255 (Cog Land task 1,705) */
        {0x082caf, 0x005049d8, 0x129a25, 0xff35f6fb, "aaxlu1envprim", 0, 0, 1, 1, 0, 0},
        /* The combiner of the accepted particle (PRIMITIVE, alpha TEXEL0 *
           SHADE) in the othermode of aaxlu1noise (Windy task 3,356), and the
           combiner of aaxlu1noise in the othermode of the particle (Cog Land
           task 3,286) */
        {0x082caf, 0x005049d8, 0xff99ff, 0xff31feff, "aaxlu1prim", 0, 0, 1, 0, 0, 1},
        {0x082caf, 0x00504350, 0xff99ff, 0xff30fe7f, "save1shadetex", 0, 0, 0, 0, 0, 1},
        /* Two cycles with the TLUT bit: the fog blend in the first blender
           cycle and the alpha blend in the second, antialiased decal depth
           with wrap coverage and colour on coverage. The mip combiner with
           alpha TEXEL0 * SHADE, then (SHADE - ENVIRONMENT) * COMBINED +
           PRIMITIVE and alpha COMBINED * ENVIRONMENT (Windy to Barn Boys
           task 2,866) */
        {0x19ac3f, 0x04d04dd8, 0x269880, 0x1514feff, "aadecal2fog", 1, 0, 1, 0, 0, 0},
        /* The othermode of tintedBlend (antialiased translucent depth, magic
           square dither) with alpha TEXEL0 * SHADE (Barn checkpoint task
           1,484) */
        {0x082c3f, 0x005049d8, 0x121824, 0xff33ffff, "aaxlu1dither", 0, 0, 1, 0, 0, 1},
        /* Its two-cycle form with LOD: TEXEL0 * SHADE and alpha TEXEL0 *
           SHADE in both combiner cycles, the alpha blend in both blender
           cycles (Barn checkpoint task 1,484, after aaxlu1dither) */
        {0x192c3f, 0x0c1849d8, 0x121824, 0xff33ffff, "aaxlu2tex", 0, 1, 1, 0, 0, 1},
        /* The othermode of aaxlu2tex with the TLUT bit and noise dither and
           without LOD, and the combiner of aadecal2fog without the mip:
           TEXEL0, alpha TEXEL0 * SHADE, then (SHADE - ENVIRONMENT) *
           COMBINED + PRIMITIVE, alpha COMBINED * ENVIRONMENT (Barn to Cog
           Land task 16,498) */
        {0x18acaf, 0x0c1849d8, 0xff9880, 0xf514feff, "aaxlu2tlut", 0, 1, 1, 1, 0, 1},
        /* The same combiner in the othermode of cvga2noise (coverage times
           alpha, the coverage blend, opaque depth: Barn to Cog Land task
           16,486), and the combiner of xlu2shade with decal depth and full
           coverage in two-cycle mip (Windy task 8,294) */
        {0x18acaf, 0x0c193078, 0xff9880, 0xf514feff, "cvga2tlut", 0, 1, 0, 1, 0, 1},
        {0x19ac3f, 0x0c184e50, 0x26a004, 0x1f1093ff, "decal2shade", 1, 0, 0, 0, 0, 0},
        /* The coverage save with noise, TEXEL0 *
           SHADE and alpha TEXEL0 * ENVIRONMENT (Windy, Cog Land and Barn to
           Cog Land); the first cycle of ovf2 with alpha COMBINED *
           ENVIRONMENT in the othermodes of ovf2, of ovf2 with noise and of
           ovfxlu2 with noise (Barn to Cog Land); and the othermode of
           aaxlu1noise with the combiner ffcbff ff967f3f (Barn to Cog Land) */
        {0x082caf, 0x00504350, 0x121a24, 0xff37ffff, "save1texenv", 0, 0, 0, 0, 0, 1},
        {0x18ac3f, 0x0c192078, 0x1219ff, 0xff17fe3f, "ovf2env", 0, 0, 0, 1, 0, 0},
        {0x18acaf, 0x0c192078, 0x1219ff, 0xff17fe3f, "ovf2envnoise", 0, 0, 0, 1, 0, 0},
        {0x18acaf, 0x0c1849d8, 0x1219ff, 0xff17fe3f, "ovfxlu2envnoise", 0, 0, 1, 1, 0, 1},
        {0x082caf, 0x005049d8, 0xffcbff, 0xff967f3f, "aaxlu1cb", 0, 0, 1, 1, 0, 1},
        /* Opaque depth with alpha from coverage, (TEXEL0 - ENVIRONMENT) * SHADE + PRIMITIVE,
           alpha SHADE (Windy task 9,603, flare_sampleGlowDepths) */
        {0x082c3f, 0x00552230, 0x127e24, 0x55fdf8fc, "opa1glow", 0, 0, 0, 1, 0, 1},
    };
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) openedMode(&modes[i]);
}

/* The sweep of one opened mode (openedCases). */
static void openedMode(const OpenedMode *mode) {
    static const int offsets[] = {-4096, -2, 0, 2, 4096};
    static const int edges[] = {-192, -128, 64, 96, 128, 160};
    char name[48];
    for (unsigned covered = 0; covered < 2; covered++) {
        for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "open-%s-m%u-%s%d", mode->name, covered, far ? "far" : "o",
                     far ? 0 : offsets[o]);
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    }
    for (unsigned delta = 0; mode->edges && delta < 4; delta += 3) {
        for (unsigned e = 0; e < sizeof edges / sizeof edges[0]; e++) {
            snprintf(name, sizeof name, "open-%s-d%u-o%d", mode->name, delta, edges[e]);
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            k->depth = packed((unsigned)((int)k->z + edges[e]));
            k->delta = (uint8_t)delta;
        }
    }
    for (unsigned tiles = 1; mode->alphas && tiles < 4; tiles++) {
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-%s-alpha%u-m%u", mode->name, tiles, covered);
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            for (unsigned t = 0; t < 2; t++)
                if (tiles >> t & 1) k->texels[t] &= (uint16_t)~1u;
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    }
    /* With a level field of 1 or more, TEXEL1 reads the next tile. The
       game draws this mode with the level field 4. */
    static const unsigned levelFields[] = {1, 4};
    for (unsigned l = 0; mode->alphas && l < 2; l++) {
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-%s-lv%u-alpha2-m%u", mode->name, levelFields[l], covered);
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            k->levels = levelFields[l];
            k->texels[1] &= (uint16_t)~1u;
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    }
    /* Memory coverage 0 to 7 at the triangle's own depth: the wrap sum
       of the edge pixels and colour on coverage decide each write. */
    for (unsigned memory = 0; mode->coverage && memory < 8; memory++) {
        snprintf(name, sizeof name, "open-%s-cvg%u", mode->name, memory);
        Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
        k->depth = packed(k->z);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    static const unsigned alphas[] = {0, 0x80, 0xff};
    for (unsigned a = 0; mode->coverage && a < 3; a++) {
        snprintf(name, sizeof name, "open-%s-a%u", mode->name, alphas[a]);
        Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
        k->depth = packed(k->z);
        k->shade = (k->shade & ~255u) | alphas[a];
        k->coverage = 1;
        k->color &= ~1u;
    }
    /* Shade alpha 0 to 255 over the far plane, on empty and on partly
       covered memory, so that the depth test passes on every pixel. */
    static const unsigned farAlphas[] = {0, 0x40, 0x80, 0xc0, 0xff};
    for (unsigned a = 0; mode->farAlphas && a < 5; a++) {
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-%s-far-a%u-m%u", mode->name, farAlphas[a], covered);
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            k->depth = 0xfffc;
            k->shade = (k->shade & ~255u) | farAlphas[a];
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    }
    /* Detail: the game's minimum level 18 with the level field 2, flat
       (the detail tile and tile 1 at fraction 144), and with S and T
       steps of 0.75, 1.25 and 2.5 texels for each pixel, which select
       the detail blend, level 0 and level 1. At the triangle's depth
       over partly covered memory, and at the far plane. */
    static const int32_t steps[] = {0, 0xc0000, 0x140000, 0x280000};
    for (unsigned g = 0; mode->detail && g < 4; g++) {
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-%s-min18-g%u-m%u", mode->name, g, covered);
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            k->primitiveLevel = (18u << 8) | 0x80;
            k->levels = 2;
            k->dsdx = k->dtdy = steps[g];
            if (covered) {
                k->depth = packed(k->z);
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    }
    for (unsigned v = 0; mode->overflow && v < 8; v++) {
        snprintf(name, sizeof name, "open-%s-v%u", mode->name, v);
        Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
        k->primitive = overflowValues[v][0];
        k->environment = overflowValues[v][1];
        k->shade = overflowValues[v][2];
    }
}

/* The first cycle's alpha below 0 and above 255. The alpha of cycle 0 is
   (PRIMITIVE - ENVIRONMENT) * SHADE + TEXEL0, with the values of
   overflowCases in the alpha byte and grey colour. The second cycle passes
   COMBINED (d) or multiplies it by SHADE (a). The blender mixes the pixel
   with memory by its alpha, so the alpha shows in the colour. */
static void overflowAlphaCases(void) {
    Cycle c0 = {C_ZERO_A, C_ZERO_A, C_ZERO_C, C_PRIMITIVE, A_PRIMITIVE, A_ENVIRONMENT, A_SHADE, A_TEXEL0};
    Cycle uses[2] = {
        {C_ZERO_A, C_ZERO_A, C_ZERO_C, C_COMBINED, A_COMBINED, A_ZERO, A_SHADE, A_ZERO},
        passCombined,
    };
    uint32_t low = blender(IN, ZERO, IN, ONE, IN, IN_A, MEM, ONE_MA) | 0x4000 | 0x40 | 0x200;
    char name[48];
    for (unsigned u = 0; u < 2; u++)
        for (unsigned v = 0; v < 8; v++) {
            snprintf(name, sizeof name, "ovfalpha-%s%u", u ? "d" : "a", v);
            Case *k = add(name, TWO_CYCLE, low, c0, uses[u]);
            k->primitive = 0x80808000 | (overflowValues[v][0] >> 24);
            k->environment = 0x80808000 | (overflowValues[v][1] >> 24);
            k->shade = 0x80808000 | (overflowValues[v][2] >> 24);
        }
}

/* Each 16-bit game mode of the corpus that compares or updates depth, with a
   depth gradient. The flat cases above have one depth value and a dz of 0.
   These cases have a depth for each pixel, so they compare the depth
   interpolation, the compression across exponents, the dz bits and the depth
   test (with the decal window) with the reference. Three
   cases: rising depth over far memory, falling depth from exponent 1 into
   exponent 0 over far memory, and rising depth over memory that hides half
   of the triangle. */
static void depthGradientCases(const char *path) {
    FILE *file = fopen(path, "r");
    if (!file) {
        perror(path);
        exit(2);
    }
    char line[512], name[48];
    while (fgets(line, sizeof line, file)) {
        unsigned opcode, count, bits;
        uint32_t mh, ml, ch, cl;
        char source[128];
        if (line[0] == '#' || sscanf(line, "%x %u %u %x %x %x %x %127s", &opcode, &count, &bits, &mh, &ml, &ch, &cl, source) != 8)
            continue;
        if (opcode != 0xcf || bits != 16 || !strcmp(source, "stop") || !(ml & 0x30)) continue;
        for (unsigned v = 0; v < 3; v++) {
            snprintf(name, sizeof name, "zgrad-%06x-%08x-%06x-%08x-%u", mh, ml, ch, cl, v);
            Case *k = addRaw(name, mh, ml, ch, cl);
            if (v == 1) {
                k->dzdx = 0xffedcbaa;
                k->dzdy = 0xfdcba988;
            } else {
                k->z = 0x2c000;
                k->dzdx = 0x00123456;
                k->dzdy = 0x02345678;
            }
            if (v == 2) {
                k->depth = packed(0x2c000 + 4 * 0x11a2);
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    }
    fclose(file);
}

/* Texture layouts that the game uses, loaded from generated texels. The
   reference reads the texels at TEXEL_ADDRESS (raster_table.py). Each
   layout first loads all 4 KiB of texture memory, so a read outside the
   tile's own texels finds known values on both sides. */
enum { TEXEL_ADDRESS = 0x620000, TEXEL_BYTES = 8192 };
static const struct {
    const char *name;
    unsigned count;
    uint32_t words[40];
    double originS, originT; /* the tile's origin in texels: the starts of a case are relative to it */
} layouts[] = {
    /* The I8 64 x 64 tile of the combiner ff97ff ff2dfeff in Windy (task
       1,331 of Windy to Barn Boys): line 64 bytes, all of texture memory,
       mask 0, no clamp, no mirror, shift 0. Loaded as I16 with one block. */
    {"i8w64", 10, {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x077ff100,
                   0xf5881000, 0x00000000, 0xf2000000, 0x000fc0fc}, 0, 0},
    /* The same kind of tile, 32 x 32 with line 32 bytes over the first 1 KiB,
       after the 4 KiB load of i8w64. Texels outside it are other texels. */
    {"i8w32", 14, {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x077ff100,
                   0xfd900000, TEXEL_ADDRESS + 4096, 0xf3000000, 0x071ff200,
                   0xf5880800, 0x00000000, 0xf2000000, 0x0007c07c}, 0, 0},
    /* The CI tiles that Windy and Cog Land read with the TLUT off (the
       combiner fffe8f f517f8ff), each after a 4 KiB load with the swap of its
       line. CI8 line 32: clamp on both axes with mask 5 and 6, a mirror on S,
       and mask 5 on both axes; CI8 line 16 with a clamp on S; CI4 line 32 with
       mask 6, and with a mirror on T; CI4 line 16. */
    {"ci8c", 10, {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x077ff200,
                  0xf5480800, 0x00098250, 0xf2400400, 0x0047c4fc}, 256, 256},
    {"ci8ms", 10, {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x077ff200,
                   0xf5480800, 0x00018150, 0xf2402402, 0x0047e4fe}, 256.5, 256.5},
    {"ci8w", 10, {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x077ff200,
                  0xf5480800, 0x00014050, 0xf2402402, 0x0047e47e}, 256.5, 256.5},
    {"ci8l16", 10, {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x077ff400,
                    0xf5480400, 0x00014240, 0xf2402402, 0x0043e47e}, 256.5, 256.5},
    {"ci4", 10, {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x077ff200,
                 0xf5400800, 0x00018060, 0xf2402000, 0x004fe4fe}, 256.5, 0},
    {"ci4mt", 10, {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x077ff200,
                   0xf5400800, 0x00058060, 0xf2402402, 0x004fe4fe}, 256.5, 256.5},
    {"ci4l16", 10, {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x077ff400,
                    0xf5400400, 0x00018050, 0xf2402402, 0x0047e4fe}, 256.5, 256.5},
    /* LOADTILE of an RGBA16 image into texture memory, as Windy task 1,516
       loads a 128 x 16 strip of a 292-pixel framebuffer (here an image 128
       wide): from (0,0), and 64 x 16 from (8,1) with line 128 bytes, so the
       first row of the load is an odd row of the image. Tile 0 reads the
       loaded texels with a clamp. */
    {"lt128", 10, {0xfd10007f, TEXEL_ADDRESS, 0xf5104000, 0x07000000, 0xf4000000, 0x071fc03c,
                   0xf5104000, 0x00080200, 0xf2000000, 0x001fc03c}, 0, 0},
    {"lt64", 10, {0xfd10007f, TEXEL_ADDRESS, 0xf5102000, 0x07000000, 0xf4020004, 0x0711c040,
                  0xf5102000, 0x00080200, 0xf2000000, 0x000fc03c}, 0, 0},
    /* The glow tile of Cog Land task 11,564: after the 4 KiB load, a block
       of 1,056 16-bit texels (2,112 bytes, no line step) from other texels,
       then a TLUT of 256 entries at texture memory 2,048, which overwrites
       the last 64 bytes of the block. Tile 0 reads it as RGBA8 (an index
       with the TLUT on) with line 48 bytes, clamp and mask 6 on both axes
       and the extent 0.5 to 43.5, so its last rows reach past 2,048. */
    {"cogglow", 20, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                     0xfd100000, TEXEL_ADDRESS + 4096, 0xf3000000, 0x0741f000,
                     0xf5000100, 0x06000000, 0xfd100000, TEXEL_ADDRESS + 6400, 0xf0000000, 0x063fc000,
                     0xf5080c00, 0x00098260, 0xf2002002, 0x000ae0ae}, 0.5, 0.5},
    /* The glow tile of Windy task 9,581 (flare_sampleGlowDepths): after the
       4 KiB load, a block of 1,008 16-bit texels (2,016 bytes, no line step,
       loaded as CI), then a TLUT of 256 entries at texture memory 2,048.
       Tile 0 reads it as CI8 with line 48 bytes, mask 6 on both axes without
       clamp or mirror, and the extent 256.5 to 303.5 along S and 256.5 to
       297.5 along T: a row of 64 texels passes the line, and rows past 42
       reach past 2,048. */
    {"windyglow", 20, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                       0xfd500000, TEXEL_ADDRESS + 4096, 0xf3000000, 0x073ef000,
                       0xf5000100, 0x06000000, 0xfd100000, TEXEL_ADDRESS + 6400, 0xf0000000, 0x063fc000,
                       0xf5480c00, 0x00018060, 0xf2402402, 0x004be4a6}, 256.5, 256.5},
    /* The tile of Cog Land task 12,966 (and 1,078 later tasks of Cog Land and Barn to Cog Land): after the
       4 KiB load, a block of 256 16-bit texels (512 bytes) without a line step, then a TLUT of 16 entries
       at texture memory 2,048. Tile 0 reads it as 4-bit RGBA (an index with the TLUT on) at base 0, line
       16 bytes, palette 0, clamp and mask 5 on both axes, the extent 0.5 to 31.5 on both axes. */
    {"cogci4", 22, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                    0xfd100000, TEXEL_ADDRESS + 4096, 0xf5100000, 0x07000000, 0xf3000000, 0x070ff000,
                    0xfd100000, TEXEL_ADDRESS + 6400, 0xf5000100, 0x06000000, 0xf0000000, 0x0603c000,
                    0xf5000400, 0x00094250, 0xf2002002, 0x0007e07e}, 0.5, 0.5},
    /* The tile of Barn to Cog Land task 26,034 (and 766 later tasks): after the 4 KiB load, a block of 256
       RGBA32 texels without a line step, then tile 0 reads it as RGBA32 16 x 16 at base 0 (line 32 bytes in
       each half of texture memory), mask 4 without clamp or mirror on both axes, the extent 256.0 to
       271.0. */
    {"rgba32w16", 16, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                       0xfd180000, TEXEL_ADDRESS + 4096, 0xf5180000, 0x07000000, 0xf3000000, 0x070ff000,
                       0xf5180800, 0x00010040, 0xf2400400, 0x0043c43c}, 256, 256},
    /* The same tile at the extent 0 to 15.0: Cog Land task 24,918 (and 141 later tasks). */
    {"rgba32w16z", 16, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                        0xfd180000, TEXEL_ADDRESS + 4096, 0xf5180000, 0x07000000, 0xf3000000, 0x070ff000,
                        0xf5180800, 0x00010040, 0xf2000000, 0x0003c03c}, 0, 0},
    /* The tile of Windy task 29,974 (and 41 later tasks): RGBA32 32 x 32 loaded with one block of 4 KiB
       without a line step, clamp and mask 5 on both axes, the extent 256.0 to 287.0 (the tile of the
       rectangles alphatex-* of test_rect_table.c). */
    {"rgba32c", 10, {0xfd180000, TEXEL_ADDRESS, 0xf5180000, 0x07000000, 0xf3000000, 0x073ff000,
                     0xf5181000, 0x00094250, 0xf2400400, 0x0047c47c}, 256, 256},
    /* The tiles of the two-cycle draw of Cog Land task 12,966 (and the later tasks of Cog Land and Barn to
       Cog Land): after the 4 KiB load, a block of 688 16-bit texels without a line step and a TLUT of 256
       entries at texture memory 2,048. Tile 0 reads CI8 32 x 32 at 0 (line 32 bytes), tile 1 CI8 16 x 16 at
       1,024 with shift 1, tile 2 8 x 8 at 1,280 with shift 2, tile 3 4 x 4 at 1,344 with shift 3, each with
       a clamp and its mask on both axes and the extent from 0.5 (the game's words, in its order). */
    {"cogmip", 32, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                    0xfd100000, TEXEL_ADDRESS + 4096, 0xf3000000, 0x072af000,
                    0xf5000100, 0x06000000, 0xfd100000, TEXEL_ADDRESS + 6400, 0xf0000000, 0x063fc000,
                    0xf5080800, 0x00094250, 0xf2002002, 0x0007e07e, 0xf5080480, 0x01090641, 0xf2002002, 0x0103e03e,
                    0xf50802a0, 0x0208ca32, 0xf2002002, 0x0201e01e, 0xf50802a8, 0x03088e23, 0xf2002002, 0x0300e00e},
     0.5, 0.5},
    /* The mip chain of Windy task 29,466 (and 255 later Windy tasks, 46 of Barn to Cog Land): after the 4 KiB
       load, a block of 752 16-bit texels without a line step, then tiles 0 to 4 read 4-bit CI (an index with
       the TLUT on, palette 0): 32 x 64 at 0 with line 16 bytes, then 16 x 32, 8 x 16, 4 x 8 and 2 x 4 at
       512, 672, 688 and 696 bytes with shifts 1 to 4, each with masks and no clamp or mirror, and the extent
       of the task (tile 0 from 257.0 and 224.5). A TLUT of 16 entries at texture memory 2,048 (the game's
       words, in its order). */
    {"ci4mip", 38, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                    0xfd500000, TEXEL_ADDRESS + 4096, 0xf5500000, 0x07000000, 0xf3000000, 0x072ef000,
                    0xf5400400, 0x00018050, 0xf2404382, 0x0047e4fe, 0xf5400280, 0x01014441, 0xf22021c1, 0x0123e27e,
                    0xf54002a0, 0x02010832, 0xf21010e0, 0x0211e13e, 0xf54002b0, 0x0300cc23, 0xf2080070, 0x0308e09e,
                    0xf54002b8, 0x04009014, 0xf2040038, 0x0404604e,
                    0xfd100000, TEXEL_ADDRESS + 6400, 0xf5600100, 0x06000000, 0xf0000000, 0x0603c000}, 257, 224.5},
    /* The tile of Barn to Cog Land task 26,105 (and 965 later tasks): RGBA16 32 x 64 loaded with one block of
       4 KiB, line 64 bytes, mask 5 on S and 6 on T without clamp or mirror, the extent 0 to 31.0 and 63.0
       (the game's words). */
    {"rgba16w", 10, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                     0xf5101000, 0x00018050, 0xf2000000, 0x0007c0fc}, 0, 0},
    /* The actor quad's tile of Windy to Barn Boys task 8,057 (model_drawActorQuad): after the 4 KiB load, a
       block of 512 RGBA16 texels without a line step, then tile 0 reads it as RGBA16 32 x 16 at base 0 with
       line 64 bytes, clamp with mask 5 on S and 4 on T, the extent 256.0 to 287.0 and 271.0 (the game's
       words). */
    {"rgba16quad", 16, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                        0xfd100000, TEXEL_ADDRESS + 4096, 0xf5100000, 0x07000000, 0xf3000000, 0x071ff000,
                        0xf5101000, 0x00090250, 0xf2400400, 0x0047c43c}, 256, 256},
    /* The tile of Windy task 23,668 (and 137 later Windy tasks): RGBA32 32 x 32 loaded with one block of 4 KiB
       without a line step, mask 5 on both axes without clamp or mirror, the extent 256.5 to 287.5 (the game's
       words). */
    {"rgba32w", 10, {0xfd180000, TEXEL_ADDRESS, 0xf5180000, 0x07000000, 0xf3000000, 0x073ff000,
                     0xf5181000, 0x00014050, 0xf2402402, 0x0047e47e}, 256.5, 256.5},
    /* The tile of Windy task 24,852 (and 111 later Windy tasks): a block of 2,048 16-bit texels loaded as I, then
       tile 0 reads I8 32 x 64 at 0 (line 32 bytes), clamp with mask 5 on S and 6 on T, the extent 256.5 to 287.5
       and 319.5 (the game's words). */
    {"i8c", 10, {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x073ff000,
                 0xf5880800, 0x00098250, 0xf2402402, 0x0047e4fe}, 256.5, 256.5},
    /* The second draw's tile of Barn Boys task 1,525 (logic frame 1,529): after the 4 KiB load, a TLUT of 256
       entries at texture memory 2,048, then tile 0 reads CI8 64 x 32 at base 0 (an index with the TLUT on),
       line 64 bytes, mask 6 on S without clamp or mirror, mask 5 on T with a mirror, the extent 256.0 to
       319.0 and 287.0 (the game's tile words). */
    {"barnci8", 16, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                     0xf5000100, 0x06000000, 0xfd100000, TEXEL_ADDRESS + 6400, 0xf0000000, 0x063fc000,
                     0xf5481000, 0x00054060, 0xf2400400, 0x004fc47c}, 256, 256},
    /* The tiles of the two-cycle draw without the TLUT of Barn checkpoint task 2,260 (and the later tasks of the
       Barn and Cog Land segments that drew target 2): after the 4 KiB load, a block of 336 RGBA32 texels without a
       line step, then tile 0 reads RGBA32 16 x 16 at 0 (line 32 bytes in each half), tile 1 8 x 8 at 512 with
       shift 1, tile 2 4 x 4 at 640 with shift 2, each with a clamp and its mask on both axes and the extent from
       0.5 (the game's words, in its order). */
    {"rgba32mip", 24, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                       0xfd180000, TEXEL_ADDRESS + 4096, 0xf5180000, 0x07000000, 0xf3000000, 0x0714f000,
                       0xf5180800, 0x00090240, 0xf2002002, 0x0003e03e, 0xf5180440, 0x0108c631, 0xf2002002, 0x0101e01e,
                       0xf5180250, 0x02088a22, 0xf2002002, 0x0200e00e}, 0.5, 0.5},
    /* The glow tile of Cog Land to Bronto task 52,659 (full length): after the 4 KiB load, the game's tiles
       6 and 7, then tile 0 as CI8 at base 0 with line 48 bytes, palette 0, mask 6 without clamp or mirror on
       both axes and the extent 256.0 to 299.0 on both axes, a block of 1,056 16-bit texels (2,112 bytes, no
       line step, loaded as CI) and a TLUT of 256 entries at texture memory 2,048, which overwrites the last
       64 bytes of the block (the game's words, in its order). A row of 64 texels passes the line, and rows
       past 42 reach past 2,048. */
    {"cogci8glow", 22, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                        0xf5600100, 0x06000000, 0xf5500000, 0x07000000,
                        0xfd500000, TEXEL_ADDRESS + 4096, 0xf5480c00, 0x00018060, 0xf2400400, 0x004ac4ac,
                        0xf3000000, 0x0741f000, 0xfd100000, TEXEL_ADDRESS + 6400, 0xf0000000, 0x063fc000}, 256, 256},
    /* The mip chain of the full-length Windy to Barn Boys task 63,391: after the 4 KiB load, tiles 0
       to 3 read 4-bit IA without the TLUT: 16 x 32 at 0 with line 8 bytes, then 8 x 16, 4 x 8 and 2 x 4 at 256,
       384 and 448 bytes with shifts 1 to 3, each with masks and no clamp or mirror, and the extent of the task
       (tile 0 from 256.5). Then one block of 240 16-bit texels (IA16) without a line step (the game's words, in
       its order). */
    {"ia4mip", 28, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                    0xfd700000, TEXEL_ADDRESS + 4096, 0xf5600200, 0x00014040, 0xf2402402, 0x0043e47e,
                    0xf5600220, 0x01010431, 0xf2202202, 0x0121e23e, 0xf5600230, 0x0200c822, 0xf2102102, 0x0210e11e,
                    0xf5600238, 0x03008c13, 0xf2082082, 0x0308608e, 0xf5700000, 0x07000000, 0xf3000000, 0x070ef000},
     256.5, 256.5},
    /* The glow tile of Windy to Barn Boys task 43,017 (and 1,303 later tasks): after the 4 KiB load,
       a block of 384 16-bit texels (768 bytes, no line step, loaded as CI) into tile 7, then tile 0 as CI8 at
       base 0 with line 48 bytes, palette 0, mask 6 along S and 4 along T without clamp or mirror and the extent
       256.5 to 303.5 along S and 256.5 to 271.5 along T, then a TLUT of 256 entries at texture memory 2,048 (the
       game's words, in its order). A row of 64 texels passes the line; the 16 rows stay inside 2,048 bytes. */
    {"glow16", 22, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                    0xfd500000, TEXEL_ADDRESS + 4096, 0xf5500000, 0x07000000, 0xf3000000, 0x0717f000,
                    0xf5480c00, 0x00010060, 0xf2402402, 0x004be43e,
                    0xfd100000, TEXEL_ADDRESS + 6400, 0xf5600100, 0x06000000, 0xf0000000, 0x063fc000}, 256.5, 256.5},
    /* The LOADTILE of Windy to Barn Boys task 48,155 (and 193 later tasks): 256 x 8 texels of an RGBA16
       image 292 wide from S 2, into tile 7 with line 512 bytes and a clamp (the game's words), so each row starts 4
       bytes past a 64-bit word. Tile 0 reads the loaded texels with the load's extent and a clamp. The same load
       from S 1 and S 3 (2 and 6 bytes past a word), and from S 2 of an image 291 wide (rows off a word). */
    {"lt292s2", 10, {0xfd100123, TEXEL_ADDRESS, 0xf5108000, 0x07080200, 0xf4008000, 0x0740401c,
                     0xf5108000, 0x00080200, 0xf2008000, 0x0040401c}, 2, 0},
    {"lt292s1", 10, {0xfd100123, TEXEL_ADDRESS, 0xf5108000, 0x07080200, 0xf4004000, 0x0740001c,
                     0xf5108000, 0x00080200, 0xf2004000, 0x0040001c}, 1, 0},
    {"lt292s3", 10, {0xfd100123, TEXEL_ADDRESS, 0xf5108000, 0x07080200, 0xf400c000, 0x0740801c,
                     0xf5108000, 0x00080200, 0xf200c000, 0x0040801c}, 3, 0},
    {"lt291s2", 10, {0xfd100122, TEXEL_ADDRESS, 0xf5108000, 0x07080200, 0xf4008000, 0x0740401c,
                     0xf5108000, 0x00080200, 0xf2008000, 0x0040401c}, 2, 0},
    /* The glow tile of Cog Land task 67,525 (and 787 later tasks to 72,742): after the 4 KiB load, the
       game's tiles 6 and 7, then a block of 1,056 16-bit texels (2,112 bytes, no line step, loaded as CI) into tile 7,
       tile 0 as CI8 at base 0 with line 48 bytes, palette 0, clamp and mask 6 without mirror on both axes and the
       extent 256.5 to 299.5 on both axes, and a TLUT of 256 entries at texture memory 2,048, which overwrites the last
       64 bytes of the block (the game's words, in its order). Rows 42 and 43 reach past 2,048. */
    {"cogci8clamp", 22, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                         0xf5600100, 0x06000000, 0xf5500000, 0x07000000,
                         0xfd500000, TEXEL_ADDRESS + 4096, 0xf3000000, 0x0741f000, 0xf5480c00, 0x00098260,
                         0xf2402402, 0x004ae4ae, 0xfd100000, TEXEL_ADDRESS + 6400, 0xf0000000, 0x063fc000}, 256.5, 256.5},
    /* The tile of Barn tasks 96,462 to 101,356: after the 4 KiB load, the game's tiles 6 and
       7, the extent 256.0 to 319.0 on both axes (which the game sets for an earlier tile 0 of the task and keeps),
       then tile 0 as CI8 at base 0 with line 64 bytes, palette 0, mask 6 without clamp or mirror on both axes, a block
       of 2,048 16-bit texels (4,096 bytes, no line step, loaded as CI) into tile 7, and a TLUT of 256 entries at
       texture memory 2,048, which overwrites the upper half of the block (the game's words, in its order). Rows 32 to
       63 reach past 2,048. */
    {"barnci8wrap", 22, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                         0xf5600100, 0x06000000, 0xf5500000, 0x07000000, 0xf2400400, 0x004fc4fc,
                         0xfd500000, TEXEL_ADDRESS + 4096, 0xf5481000, 0x00018060, 0xf3000000, 0x077ff000,
                         0xfd100000, TEXEL_ADDRESS + 6400, 0xf0000000, 0x063fc000}, 256, 256},
    /* The two tiles of Barn task 96,179 (the mode open-xlu2texshade-*, 1,861 tasks to 101,287):
       after the 4 KiB load, the game's sizes of tiles 0 and 1 (tile 0 from S 386.5 and T 371.25, tile 1 from 371.5
       and 0.25, both to 287.5), a block of 1,024 16-bit texels (2,048 bytes, no line step, loaded as CI) into tile 7,
       tile 0 as CI4 at base 0 with line 4 words (32 bytes), palette 0, mask 6 on S and 5 on T without clamp or mirror
       (64 x 32), tile 1 the same at TMEM word 0x80 (1,024 bytes), and a TLUT of 16 entries at texture memory 2,048 (the
       game's words, in its order). The starts of a case are relative to tile 0's origin. */
    {"barnci4pair", 26, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                         0xf260a5cd, 0x0047e47e, 0xf25ce001, 0x0147e47e,
                         0xfd500000, TEXEL_ADDRESS + 4096, 0xf5500000, 0x07000000, 0xf3000000, 0x073ff000,
                         0xf5400800, 0x00014060, 0xf5400880, 0x01014060,
                         0xfd100000, TEXEL_ADDRESS + 6400, 0xf5600100, 0x06000000, 0xf0000000, 0x0603c000}, 386.5, 371.25},
    /* The tile of effect_drawModelFx in Bronto segment 8 (task 2,371 and 1,489 later tasks):
       after the 4 KiB load, a block of 1,024 16-bit texels (2,048 bytes, no line step, loaded as CI) into tile 7,
       tile 0 as CI4 at base 0 with line 32 bytes, palette 0, mask 6 on both axes, a clamp along T, no mirror, and
       the extent 256.0 to 319.0 on both axes, then a TLUT of 16 entries at texture memory 2,048 through tile 6 (the
       game's words, in its order). */
    {"brontoci4", 22, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                       0xfd500000, TEXEL_ADDRESS + 4096, 0xf5500000, 0x07000000, 0xf3000000, 0x073ff000,
                       0xf5400800, 0x00098060, 0xf2400400, 0x004fc4fc, 0xfd100000, TEXEL_ADDRESS + 6400,
                       0xf5600100, 0x06000000, 0xf0000000, 0x0603c000}, 256, 256},
    /* The tile of Bronto segment 8 task 3,344 (and 33 later tasks to 21,214), the game's
       words in its order: tile 0 as I8 at base 0 with line 64 bytes, a clamp and mask 6 without mirror on both axes
       and the extent 0.5 to 63.5 on both axes, then one block of 2,048 16-bit texels (4,096 bytes, no line step)
       from an I16 image into tile 7. */
    {"brontoi8", 10, {0xf5881000, 0x00098260, 0xf2002002, 0x000fe0fe,
                      0xfd900000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000}, 0.5, 0.5},
    /* The four tiles of the decal mode of segment 9 (tasks 1,122 to 1,270): one block of
       2,048 16-bit texels (4,096 bytes, no line step) from an I16 image into tile 7, then tile 0 at base 0 with the
       extent 256.0 to 319.0 on S. The two I8 layouts are the game's words in its order, with the tile size that the
       draw before them in the same display list sets. The two I4 layouts give the same state as the game's words: the
       game keeps tile 7 from earlier in the display list, and the layouts send it again. clubi8m (task 1,122): I8,
       line 64 bytes, a mirror and mask 6 on both axes, the extent 256.0 to 319.0 on T. clubi8w (task 1,265): the same
       without the mirrors. clubi4 (task 1,250): I4, line 32 bytes, mask 6 on S, a mirror and mask 7 on T, the extent
       256.0 to 383.0 on T. clubi4m (task 1,245): the same with a mirror on S. */
    {"clubi8m", 10, {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x077ff000,
                     0xf5881000, 0x00058160, 0xf2400400, 0x004fc4fc}, 256, 256},
    {"clubi8w", 10, {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x077ff000,
                     0xf5881000, 0x00018060, 0xf2400400, 0x004fc4fc}, 256, 256},
    {"clubi4", 10, {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x077ff000,
                    0xf5800800, 0x0005c060, 0xf2400400, 0x004fc5fc}, 256, 256},
    {"clubi4m", 10, {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x077ff000,
                     0xf5800800, 0x0005c160, 0xf2400400, 0x004fc5fc}, 256, 256},
    /* The tile of the blend mode of segment 9 (tasks 3,408 to 8,951), the same state as the game's words of task 3,408:
       one block of 1,024 16-bit texels (2,048 bytes, no line step) from an I16 image into tile 7 (the game keeps the
       tile 7 words from earlier in the display list), then tile 0 as I8 at base 0 with line 64 bytes, a mirror on
       both axes, mask 6 on S and mask 5 on T, and the extent 256.5 to 319.5 on S and 256.5 to 287.5 on T. */
    {"clubi8b", 10, {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x073ff000,
                     0xf5881000, 0x00054160, 0xf2402402, 0x004fe47e}, 256.5, 256.5},
    /* Two tiles of segment 9 from 25,418 on, the game's words in its order. clubi8c (tasks 25,418 and 28,306): one
       block of 2,048 16-bit texels (4,096 bytes) from an I16 image into tile 7, then tile 0 as I8 at base 0 with line
       64 bytes, a clamp and mask 6 on both axes, and the extent 0.0 to 63.0. clubstrip (task 25,419): one block of
       128 16-bit texels (256 bytes), then tile 0 as I8 at base 0 with line 256 bytes, mask 8 on S, mask 1 on T, no
       clamp or mirror, and the extent 0.0 to 255.0 on S and 0.0 on T (one row of 256 texels). Mask 1 on T also reads
       the second row, bytes 256 to 511, which the game's load does not write: in the game they hold an earlier load
       of the same display list. So clubstrip first loads 4 KiB, then sends the game's words in its order. */
    {"clubi8c", 10, {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x077ff000,
                     0xf5881000, 0x00098260, 0xf2000000, 0x000fc0fc}, 0, 0},
    {"clubstrip", 16, {0xfd100000, TEXEL_ADDRESS + 4096, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                       0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x07000000, 0xf3000000, 0x0707f000,
                       0xf5884000, 0x00004080, 0xf2000000, 0x003fc000}, 0, 0},
    /* A tile of the shape of the second tile of the hoverboard mode 18acaf 0c192078 / ff9880 f514feff
       (a hoverboard recording, task 5,025 and later), from this file's own parameters: after the 4 KiB load,
       tile 0 as 8-bit RGBA (an index with the TLUT on) at base 0, line 64 bytes, palette 0, a clamp on both axes,
       mask 6 on S and 5 on T (64 x 32 texels), the extent 384.5 to 447.5 on S and 384.5 to 415.5 on T, a TLUT of 256
       entries at texture memory 2,048 through tile 6, and a block of 1,024 16-bit texels (2,048 bytes, no line
       step). */
    {"hoverci8", 20, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                      0xf5081000, 0x00094260, 0xf2602602, 0x006fe67e,
                      0xf5000100, 0x06000000, 0xfd100000, TEXEL_ADDRESS + 6400, 0xf0000000, 0x063fc000,
                      0xfd100000, TEXEL_ADDRESS + 4096, 0xf3000000, 0x073ff000}, 384.5, 384.5},
    /* A CI4 tile with a mirror along T for the tile that the hoverboard mode 08ac3f 00552278 / 121824 5531feff draws
       over in task 38,826 (the game's tile is brontoci4, CI4 64 x 64, with a mirror in
       place of the clamp): the game's format and mirror axis, but not its size. From values
       of the port's own (not the game's words): after the 4 KiB load, a block of 512 16-bit
       texels into tile 7, tile 0 as CI4 64 x 32 at base 0 with line 32 bytes, palette 0,
       mask 6 along S, a mirror and mask 5 along T, the extent 192.0 to 255.0 on S and 192.0
       to 223.0 on T, then a TLUT of 16 entries at texture memory 2,048 through tile 6. */
    {"hoverci4m", 20, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                       0xfd500000, TEXEL_ADDRESS + 4096, 0xf3000000, 0x071ff000,
                       0xf5400800, 0x00054060, 0xf2300300, 0x003fc37c, 0xfd100000, TEXEL_ADDRESS + 6400,
                       0xf5000100, 0x06000000, 0xf0000000, 0x0603c000}, 192, 192},
    /* An RGBA16 tile with a mirror along T for the tile of the hoverboard mode 082c3f 00553078 / 127e24 55fdf2f9 (task
       18,056 and later; the game's tile is RGBA16 64 x 32): the game's format and mirror axis, but not its size. From
       values of the port's own (not the game's words): one block of 2,048
       16-bit texels (4,096 bytes, no line step) into tile 7, then tile 0 as RGBA16 16 x 128 at base 0 with line 32
       bytes, mask 4 along S, a mirror and mask 7 along T, and the extent 128.0 to 143.0 on S and 128.0 to 255.0 on
       T. */
    {"hoverrgba16m", 10, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                          0xf5100800, 0x0005c040, 0xf2200200, 0x0023c3fc}, 128, 128},
    /* A CI8 mip chain of five tiles for the chain that the hoverboard mode 19ac3f 0c193078 / 26a004 15fc92f8 draws
       over from task 18,056 (the game's chain is CI8 32 x 32 to 2 x 2): the game's format, level sizes, masks and
       shifts, but not its texture memory, palette or extents. From values of the port's own: after the 4 KiB load, a block of 360 16-bit texels into tile 7, tiles 0 to 4 as CI8 32 x 32 to 2 x 2 at
       texture memory 46, 14, 6, 2 and 0 (the smallest first), masks 5 to 1, shifts 0 to 4, palette 3 (which CI8
       does not read), the extents from 100.0, 50.0, 25.0, 12.5 and 6.25, then a TLUT of 256 entries through
       tile 6. */
    {"hovermip8", 36, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                       0xfd500000, TEXEL_ADDRESS + 4096, 0xf3000000, 0x07167000,
                       0xf548082e, 0x00314050, 0xf2190190, 0x0020c20c, 0xf548040e, 0x01310441, 0xf20c80c8, 0x01104104,
                       0xf5480206, 0x0230c832, 0xf2064064, 0x02080080, 0xf5480202, 0x03308c23, 0xf2032032, 0x0303e03e,
                       0xf5480200, 0x04305014, 0xf2019019, 0x0401d01d,
                       0xfd100000, TEXEL_ADDRESS + 6400, 0xf5000100, 0x06000000, 0xf0000000, 0x063fc000}, 100, 100},
    /* A detail tile and a CI4 mip chain of five tiles for the tiles that the hoverboard mode 1dacaf 0c1849f8 / 26a080
       1f1093ff draws over from task 36,815 (the game's: an IA4 32 x 32 detail tile 0 with shift 15 and a CI4 chain
       32 x 64 to 2 x 4 in tiles 1 to 5): the game's formats, but not its sizes, masks or detail shift. From values
       of the port's own: after the 4 KiB load, a block of
       448 16-bit texels into tile 7, the detail tile 0 as IA4 16 x 16 at texture memory 96 with mask 4 and shift 14
       on both axes (the extent 514.0 to 529.0), tiles 1 to 5 as CI4 32 x 32 to 2 x 2 at 0, 64, 80, 88 and 92 (masks
       5 to 1, shifts 0 to 4, the extents from 128.5, 64.5, 32.5, 16.5 and 8.5), then a TLUT of 16 entries through
       tile 6. */
    {"hoverdet4", 40, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                       0xfd500000, TEXEL_ADDRESS + 4096, 0xf3000000, 0x071bf000,
                       0xf5600260, 0x0001384e, 0xf2808808, 0x00844844, 0xf5400400, 0x01014050, 0xf2202202, 0x0127e27e,
                       0xf5400240, 0x02010441, 0xf2102102, 0x0213e13e, 0xf5400250, 0x0300c832, 0xf2082082, 0x0309e09e,
                       0xf5400258, 0x04008c23, 0xf2042042, 0x0404e04e, 0xf540025c, 0x05005014, 0xf2022022, 0x05026026,
                       0xfd100000, TEXEL_ADDRESS + 6400, 0xf5000100, 0x06000000, 0xf0000000, 0x0603c000}, 128.5, 128.5},
    /* The game's tile sizes of xlu1shadenoise and xlu1saveshadenoise (decalSizeCases), from values of the port's own:
       the game's format, size, line, clamp and masks, with other loads and extents. decal64x16: RGBA32 64 x 16 from
       one block of 1,024 texels without a line step, line 128 bytes, clamp with masks 6 and 4, the extent 128.0 to
       191.0 and 64.0 to 79.0 (the game's tile is at 256.0). decal32x16: after the 4 KiB load, RGBA32 32 x 16 from a
       block of 512 texels, line 64 bytes, clamp with masks 5 and 4, the extent 96.0 to 127.0 and 32.0 to 47.0.
       decali8x64: after the 4 KiB load, I8 64 x 32 from a block of 1,024 16-bit texels, line 64 bytes, clamp with
       masks 6 and 5, the extent 16.0 to 79.0 and 48.0 to 79.0. The two RGBA32 layouts load their block through tile
       6. The number of the tile that a load uses does not change the bytes in texture memory. */
    {"decal64x16", 10, {0xfd180000, TEXEL_ADDRESS, 0xf5180000, 0x06000000, 0xf3000000, 0x063ff000,
                        0xf5182000, 0x00090260, 0xf2200100, 0x002fc13c}, 128, 64},
    {"decal32x16", 16, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                        0xfd180000, TEXEL_ADDRESS + 4096, 0xf5180000, 0x06000000, 0xf3000000, 0x061ff000,
                        0xf5181000, 0x00090250, 0xf2180080, 0x001fc0bc}, 96, 32},
    {"decali8x64", 16, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                        0xfd900000, TEXEL_ADDRESS + 4096, 0xf5900000, 0x07000000, 0xf3000000, 0x073ff000,
                        0xf5881000, 0x00094260, 0xf20400c0, 0x0013c13c}, 16, 48},
    /* The game's tile shapes of the textureOnly row (texOnlyCases), from values of the port's own. texonlyci8 (for
       08ac0f, the TLUT on): after the 4 KiB load, a block of 1,024 16-bit texels (loaded as CI, through tile 6), a
       TLUT of 256 entries at texture memory 2,048, then tile 0 as CI8 with line 64 bytes, palette 0, a clamp and mask
       0 on both axes, and the extent 4.0 to 65.0 and 8.0 to 39.0 (62 x 32 texels; the game's tile is at 0.0).
       texonlyrgba32 (for 082c0f, the TLUT off): RGBA32 4 x 256 from one block of 1,024 texels without a line step
       (through tile 6, as decal64x16), line 8 bytes, a clamp with masks 2 and 8, and the extent 32.0 to 35.0 and 16.0
       to 271.0 (the game's tile is at 256.0). */
    {"texonlyci8", 22, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                        0xfd500000, TEXEL_ADDRESS + 4096, 0xf5500000, 0x06000000, 0xf3000000, 0x063ff000,
                        0xfd100000, TEXEL_ADDRESS + 6400, 0xf5000100, 0x06000000, 0xf0000000, 0x063fc000,
                        0xf5481000, 0x00080200, 0xf2010020, 0x0010409c}, 4, 8},
    {"texonlyrgba32", 10, {0xfd180000, TEXEL_ADDRESS, 0xf5180000, 0x06000000, 0xf3000000, 0x063ff000,
                           0xf5180200, 0x000a0220, 0xf2080040, 0x0008c43c}, 32, 16},
    /* The game's tiles of the decal row 082c3f 00504e50 / 121824 ff33ffff (cogDecalCases), Cog tasks 99,831 to
       100,390. cogdecal32: RGBA32 32 x 32 from one block of 1,024 texels without a line step, line 128 bytes, clamp
       with mask 5 on both axes (the game's set-tile words), the extent 384.5 to 415.5 (the game's is 256.5 to 287.5).
       cogdecal16: RGBA32 16 x 16 from one block of 256 texels, line 64 bytes, clamp with mask 4, the extent 384.5 to
       399.5 (the game's is 256.5 to 271.5). Both load their block through tile 6 (the game loads through tile 7). */
    {"cogdecal32", 10, {0xfd180000, TEXEL_ADDRESS, 0xf5180000, 0x06000000, 0xf3000000, 0x063ff000,
                        0xf5181000, 0x00094250, 0xf2602602, 0x0067e67e}, 384.5, 384.5},
    {"cogdecal16", 10, {0xfd180000, TEXEL_ADDRESS, 0xf5180000, 0x06000000, 0xf3000000, 0x060ff000,
                        0xf5180800, 0x00090240, 0xf2602602, 0x0063e63e}, 384.5, 384.5},
    /* The CI4 tile of the row 08ac0f 0f0a4004 / 129a25 ff37ffff (texOnlyEnvCases), segment 12 from task 1,149. The
       game's tile 1 is CI4 62 x 32 with line 32 bytes at base 0, palette 0, a clamp and mask 0 on both axes, the
       extent 0.0 to 61.0 and 31.0, with a TLUT of 16 entries at texture memory 2,048. texonlyci4: as texonlyci8, after
       the 4 KiB load, a block of 512 16-bit texels (loaded as CI, through tile 6), the TLUT of 16 entries, then tile 0
       with the game's format, line, clamp and masks, and the extent 8.0 to 69.0 and 4.0 to 35.0. */
    {"texonlyci4", 22, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                        0xfd500000, TEXEL_ADDRESS + 4096, 0xf5500000, 0x06000000, 0xf3000000, 0x061ff000,
                        0xfd100000, TEXEL_ADDRESS + 6400, 0xf5000100, 0x06000000, 0xf0000000, 0x0603c000,
                        0xf5400800, 0x00080200, 0xf2020010, 0x0011408c}, 8, 4},
    /* The IA8 tile of the row 182c3f 04d049f8 / ff9880 f514feff (fogXlu2UpdateCases), segment 12 from task 20,583. The
       game's tile 0 is IA8 32 x 32 with line 32 bytes at base 0, a clamp and mask 5 on both axes, and the extent 0.5 to
       31.5, loaded as one block of 512 16-bit texels. fogia8: after the 4 KiB load, a block of 512 16-bit texels from
       other texels (through tile 6), then tile 0 with the game's format, line, clamp and masks, and the extent 4.5 to
       35.5 on both axes. */
    {"fogia8", 16, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                    0xfd100000, TEXEL_ADDRESS + 4096, 0xf5100000, 0x06000000, 0xf3000000, 0x061ff000,
                    0xf5680800, 0x00094250, 0xf2012012, 0x0008e08e}, 4.5, 4.5},
    /* The I8 tile of the row 082caf 005049d8 / ff9bff ff36ff7f (envXlu1Cases), segment 11 from task 4,151. The game's
       tile 0 is I8 64 x 64 with line 64 bytes at base 0, a clamp and mask 6 on both axes, and the extent 0.0 to 63.0
       (the set-tile words of clubi8c). envi8c: one block of 2,048 16-bit texels (4 KiB) through tile 6, then tile 0
       with the game's format, line, clamp and masks, and the extent 4.0 to 67.0 on both axes. */
    {"envi8c", 10, {0xfd900000, TEXEL_ADDRESS, 0xf5900000, 0x06000000, 0xf3000000, 0x067ff000,
                    0xf5881000, 0x00098260, 0xf2010010, 0x0010c10c}, 4, 4},
    /* The IA8 mip chain of the row 192c3f 0c184a50 / 26a004 1f1093ff (mipIa8Cases), segment 12 from task 20,583. The
       game's chain is five IA8 tiles in tiles 0 to 4: 32 x 32 to 2 x 2, line 32, 16, 8, 8 and 8 bytes, masks 5 to 1,
       shifts 0 to 4, wrap on both axes, at texture memory 0, 1,024, 1,280, 1,344 and 1,376, with the extents from
       256.0, 128.0, 64.0, 32.0 and 16.0. mipia8: the game's format, line, masks, shifts and wrap, with the port's own
       addresses and extents (those of hovermip8): after the 4 KiB load, a block of 696 16-bit texels from other
       texels (through tile 6), then tiles 0 to 4 at texture memory 368, 112, 48, 16 and 0 (the smallest first), with
       the extents from 100.0, 50.0, 25.0, 12.5 and 6.25. */
    {"mipia8", 32, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                    0xfd100000, TEXEL_ADDRESS + 4096, 0xf5100000, 0x06000000, 0xf3000000, 0x062b7000,
                    0xf568082e, 0x00014050, 0xf2190190, 0x0020c20c, 0xf568040e, 0x01010441, 0xf20c80c8, 0x01104104,
                    0xf5680206, 0x0200c832, 0xf2064064, 0x02080080, 0xf5680202, 0x03008c23, 0xf2032032, 0x0303e03e,
                    0xf5680200, 0x04005014, 0xf2019019, 0x0401d01d}, 100, 100},
    /* The two tiles of the row 182c3f 0c184e50 / 1219ff ff17fe3f (decalEnv12Cases), segment 12 from task 20,795. The
       game's tile 0 is IA8 64 x 64 (line 64 bytes) or RGBA32 32 x 32 (line 64 bytes), at base 0, with wrap on both
       axes, mask 6 or 5, and the extent from 256.5. dcl12ia8: one block of 2,048 16-bit texels (4 KiB) through tile
       6, then tile 0 with the game's format, line, masks and wrap, and the extent 6.5 to 69.5 on both axes.
       dcl12rgba32: one block of 1,024 32-bit texels through tile 6, then tile 0 with the game's format, line, masks
       and wrap, and the extent 10.5 to 41.5 on both axes. */
    {"dcl12ia8", 10, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x06000000, 0xf3000000, 0x067ff000,
                      0xf5681000, 0x00018060, 0xf201a01a, 0x00116116}, 6.5, 6.5},
    {"dcl12rgba32", 10, {0xfd180000, TEXEL_ADDRESS, 0xf5180000, 0x06000000, 0xf3000000, 0x063ff000,
                         0xf5181000, 0x00014050, 0xf202a02a, 0x000a60a6}, 10.5, 10.5},
    /* The tile of the row 082caf 005049f8 / 129a25 ff37ffff (envz11Cases), segment 11 from task 25,157. The game's
       tile 0 is I8 64 x 64 with line 64 bytes at base 0, wrap and mask 6 on both axes, and the extent 0.0 to 63.0.
       envz11i8: one block of 2,048 16-bit texels (4 KiB) through tile 6, then tile 0 with the game's format, line,
       masks and wrap, and the extent 4.0 to 67.0 on both axes (the extent of envi8c). */
    {"envz11i8", 10, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x06000000, 0xf3000000, 0x067ff000,
                      0xf5881000, 0x00018060, 0xf2010010, 0x0010c10c}, 4, 4},
    /* The mip chain of the row 19ac3f 04d12278 / 26a080 151492ff (fogMip11Cases), segment 11 from task 23,426. The
       game's chain is four RGBA8 tiles, read through the TLUT (RGBA16, 256 entries at texture memory 2,048), in
       tiles 0 to 3: 32 x 32 to 4 x 4, line 32, 16, 8 and 8 bytes, masks 5 to 2, shifts 0 to 3, wrap on both axes, at
       texture memory 0, 1,024, 1,280 and 1,344, each with the extent from 0.5. fogmip8: the game's format, line,
       masks, shifts and wrap, with the port's own addresses and extents: after the 4 KiB load, a block of 600 16-bit
       texels from other texels (through tile 7), then tiles 0 to 3 at texture memory 352, 96, 32 and 0 (the smallest
       first), with the extents from 40.5, 20.5, 10.5 and 5.5 (the game's half texel), then a TLUT of 256 entries
       through tile 6. */
    {"fogmip8", 32, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                     0xfd100000, TEXEL_ADDRESS + 4096, 0xf3000000, 0x07257000,
                     0xf508082c, 0x00014050, 0xf20a20a2, 0x0011e11e, 0xf508040c, 0x01010441, 0xf2052052, 0x0108e08e,
                     0xf5080204, 0x0200c832, 0xf202a02a, 0x02046046, 0xf5080200, 0x03008c23, 0xf2016016, 0x03022022,
                     0xfd100000, TEXEL_ADDRESS + 6400, 0xf5000100, 0x06000000, 0xf0000000, 0x063fc000}, 40.5, 40.5},
    /* The RGBA16 mip chain of the row 192c3f 0c184e50 / 26a004 151092ff (decalMip13Cases), segment 13. The game's
       chain is five RGBA16 tiles in tiles 0 to 4: 32 x 32 to 2 x 2, line 64, 32, 16, 8 and 8 bytes, masks 5 to 1,
       shifts 0 to 4, clamp on both axes, at texture memory 0, 2,048, 2,560, 2,688 and 2,720, with the extents 256.0 to
       287.0, 128.0 to 143.0, 64.0 to 71.0, 32.0 to 35.0 and 16.0 to 17.0. mip13rgba16: the game's format, lines,
       masks, shifts, clamp and extent sizes, with the port's own addresses and extent origins (those of mipia8):
       after the 4 KiB load, a block of 1,368 16-bit texels from other texels (through tile 6), then tiles 0 to 4 at
       texture memory 688, 176, 48, 16 and 0 (the smallest first), with the extents from 100.0, 50.0, 25.0, 12.5 and
       6.25. */
    {"mip13rgba16", 32, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                         0xfd100000, TEXEL_ADDRESS + 4096, 0xf5100000, 0x06000000, 0xf3000000, 0x06557000,
                         0xf5101056, 0x00094250, 0xf2190190, 0x0020c20c, 0xf5100816, 0x01090641, 0xf20c80c8, 0x01104104,
                         0xf5100406, 0x0208ca32, 0xf2064064, 0x02080080, 0xf5100202, 0x03088e23, 0xf2032032, 0x0303e03e,
                         0xf5100200, 0x04085214, 0xf2019019, 0x0401d01d}, 100, 100},
    /* The particle tile of segment 13 task 22,045 (also segment 12 tasks 16,565 to 80,574): after the
       4 KiB load, a block of 768 16-bit texels (1,536 bytes, 32 rows of 48, no line step, loaded as CI) into tile 7,
       a TLUT of 256 entries at texture memory 2,048, then tile 0 as CI8 at base 0 with line 48 bytes, palette 0, mask
       6 along S and 5 along T without clamp or mirror and the extent 256.5 to 299.5 along S and 256.5 to 287.5 along
       T. The values of the block, the TLUT load and tile 0 are the game's. The first 4 KiB load and the addresses are
       the port's own. Here the TLUT load comes before tile 0, and in the game after it. The order changes no byte of
       texture memory and no tile field. A row of 64 texels passes the line; the 32 rows stay inside 2,048 bytes. Row
       31 past the line reads bytes 1,536 to 1,551: the block does not reach them, so they keep the 4 KiB load. */
    {"glow32", 22, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                    0xfd500000, TEXEL_ADDRESS + 4096, 0xf5500000, 0x07000000, 0xf3000000, 0x072ff000,
                    0xfd100000, TEXEL_ADDRESS + 6400, 0xf5600100, 0x06000000, 0xf0000000, 0x063fc000,
                    0xf5480c00, 0x00014060, 0xf2402402, 0x004ae47e}, 256.5, 256.5},
    /* The tile pairs of the row 182cbf 0c184dd8 / 30b5ff fffffe38 (seg12TriCases), segment 12 from task 23,195. The
       game loads one block without a line step (1,280 or 320 16-bit texels: the RGBA16 image, then the I4 image) and
       sets tile 0 RGBA16 and tile 1 I4, both clamped with mask 5 (32 x 32, 5,210 game triangles) or mask 4 (16 x 16,
       1,424): tile 0 line 64 or 32 bytes at texture memory 0, extent 256.0 to 287.0 or 271.0; tile 1 line 16 or 8 bytes
       at 2,048 or 512, extent S 256.0, T 64.0, to the same end. Tile 1 is the combiner's TEXEL1 (alpha only).
       s12tri32 and s12tri16: the game's tile words (formats, lines, texture memory, masks and clamp), with the port's
       own extent origins, from 200.0 (tile 1: T from 8.0, 192 rows before tile 0's, as the game's), and the port's own
       load (2,048 or 1,024 texels) after the tiles. */
    {"s12tri32", 14, {0xfd100000, TEXEL_ADDRESS, 0xf5101000, 0x00094250, 0xf2320320, 0x0039c39c, 0xf5800500, 0x01094250,
                      0xf2320020, 0x0139c39c, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000},
     200, 200},
    {"s12tri16", 14, {0xfd100000, TEXEL_ADDRESS, 0xf5100800, 0x00090240, 0xf2320320, 0x0035c35c, 0xf5800240, 0x01090240,
                      0xf2320020, 0x0135c35c, 0xf5100000, 0x07000000, 0xf3000000, 0x073ff000},
     200, 200},
    /* The tile pair of the row 182c0f 0c184b50 / 1235ff fffffe38 (seg12m3Cases), segment 12 from task 23,199: tile 0
       RGBA16 16 x 32 (line 32 bytes, texture memory 0, mask 4 along S and 5 along T), tile 1 I4 16 x 32 (line 8 bytes,
       at 1,024), both clamped. The game's extents: tile 0 from 256.0 to 271.0 along S and 287.0 along T; tile 1 the
       same, but T from 64.0. Every one of the 255 game triangles has this pair. s12m3: the game's tile words, with the
       port's own extent origins, from 200.0 (tile 1: T from 8.0, 192 rows before tile 0's, as the game's), and the
       port's own load after the tiles. */
    {"s12m3", 14, {0xfd100000, TEXEL_ADDRESS, 0xf5100800, 0x00094240, 0xf2320320, 0x0035c39c, 0xf5800280, 0x01094240,
                   0xf2320020, 0x0135c39c, 0xf5100000, 0x07000000, 0xf3000000, 0x073ff000},
     200, 200},
    /* The tiles of the rows 08ac3f 0f0a4000 and 082c3f 00504240 / 121824 ff33ffff in the full packet
       (depthWords13Cases), segment 13 from task 44,650. The first row reads one of two CI8 tiles through a TLUT of
       256 RGBA16 entries at texture memory 2,048 (the game loads four palettes): 32 x 64 with line 32 bytes, clamp
       and mask 5 along S, clamp and mask 6 along T (743,508 game triangles), or 16 x 16 with line 16 bytes, mask 4
       on both axes without clamp (330,448). The second reads an IA4 tile, 16 x 32 with line 8 bytes, mask 4 along S
       and 5 along T, clamped on both axes (123,918) or not (41,306). Each is at texture memory 0, palette 0, with the
       extent from 256.5 on both axes to the end of its size. hud13ci8c, hud13ci8w, hud13ia4c and hud13ia4w: the
       game's tile and extent words. The IA4 layouts load 4 KiB first. The CI8 layouts load the port's own TLUT of
       256 entries (through tile 6) into the high 2 KiB first, then 2 KiB of texels (through tile 5), which leaves the
       TLUT whole (the CI8 tiles are at most 2 KiB). With the TLUT loaded first and the 4 KiB load after it, which
       overwrites the TLUT, the port and the reference differ. With the TLUT after the tile,
       the game's tile words would be next to the game's image word. */
    {"hud13ci8c", 16, {0xfd100000, TEXEL_ADDRESS + 6400, 0xf5000100, 0x06000000, 0xf0000000, 0x063fc000,
                       0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x05000000, 0xf3000000, 0x053ff000,
                       0xf5480800, 0x00098250, 0xf2402402, 0x0047e4fe}, 256.5, 256.5},
    {"hud13ci8w", 16, {0xfd100000, TEXEL_ADDRESS + 6400, 0xf5000100, 0x06000000, 0xf0000000, 0x063fc000,
                       0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x05000000, 0xf3000000, 0x053ff000,
                       0xf5480400, 0x00010040, 0xf2402402, 0x0043e43e}, 256.5, 256.5},
    {"hud13ia4c", 10, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                       0xf5600200, 0x00094240, 0xf2402402, 0x0043e47e}, 256.5, 256.5},
    {"hud13ia4w", 10, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                       0xf5600200, 0x00014040, 0xf2402402, 0x0043e47e}, 256.5, 256.5},
    /* The tile of the row 182c3f 04d04a50 / ff9880 f514feff (fogXlu13Cases), segment 13 from task 39,505. The game's
       tile 0 is IA8 64 x 64 with line 64 bytes at base 0, a clamp and mask 6 on both axes, and the extent 0.5 to 63.5.
       fog13ia8: one block of 2,048 16-bit texels (4 KiB) through tile 6 (the load of dcl12ia8), then tile 0 with the
       game's format, line, clamp and masks, and the extent 4.5 to 67.5 on both axes. */
    {"fog13ia8", 10, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x06000000, 0xf3000000, 0x067ff000,
                      0xf5681000, 0x00098260, 0xf2012012, 0x0010e10e}, 4.5, 4.5},
    /* The tiles of the row 1dac3f 0c184a50 / 26a004 151092ff (det14Cases), segment 14 from task 7,084. The game's tile
       0 is an IA4 32 x 32 detail tile (line 16 bytes, mask 5 and shift 15 on both axes, wrap) at texture memory 1,504.
       Tiles 1 to 5 are a CI4 mip chain from 32 x 64 to 2 x 4 (line 16 bytes, then 8; masks 5 and 6 down to 1 and 2;
       shifts 0 to 4; wrap) at 0, 1,024, 1,280, 1,408 and 1,472. All tiles read palette 0 of the RGBA16 TLUT at 2,048,
       where the game loads 16 entries.
       Their extents start at 512.0 (tile 0) and at 256.0 (tile 1), each next tile at half. det14: after the 4 KiB
       load, each tile with the game's format, size, line, palette, masks and shifts (the game's SETTILE low words), at
       the port's own texture memory (the detail tile at 0, then the chain from 512) and with the port's own extents
       from 384.0 and 192.0. These extents keep the game's texel phase, because each mask divides the difference (128
       and 64 texels, halved at each level). Then the port's own TLUT of 256 entries through tile 6. */
    {"det14", 36, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                   0xf5600400, 0x00017c5f, 0xf2600600, 0x0067c67c, 0xf5400440, 0x01018050, 0xf2300300, 0x0137c3fc,
                   0xf54002c0, 0x02014441, 0xf2180180, 0x021bc1fc, 0xf54002e0, 0x03010832, 0xf20c00c0, 0x030dc0fc,
                   0xf54002f0, 0x0400cc23, 0xf2060060, 0x0406c07c, 0xf54002f8, 0x05009014, 0xf2030030, 0x0503403c,
                   0xfd100000, TEXEL_ADDRESS + 6400, 0xf5000100, 0x06000000, 0xf0000000, 0x063fc000}, 192, 192},
    /* The tile of the row 082caf 00504358 / 129a25 ff37ffff (aaSave14Cases), segment 14 from task 14,222. The game's
       tile 0 is I8 32 x 32 with line 32 bytes at base 0, a clamp and mask 5 on both axes, and the extent 0.0 to 31.0.
       save14i8: one block of 2,048 16-bit texels (4 KiB) through tile 6 (the load of envz11i8), then tile 0 with the
       game's format, line, clamp and masks, and the extent 4.0 to 35.0 on both axes. */
    {"save14i8", 10, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x06000000, 0xf3000000, 0x067ff000,
                      0xf5880800, 0x00094250, 0xf2010010, 0x0008c08c}, 4, 4},
    /* The third I8 tile of the mode T5 (arenaRows2Cases), segment 14 from task 20,693: I8 56 x 64 with line 56 bytes at
       base 0, a clamp and mask 6 on both axes (the game's extent is 256.5 to 311.5 by 256.5 to 319.5). i8x56: the load of
       save14i8, then tile 0 with the game's format, line, clamp and masks, and the extent 4.0 to 59.0 by 4.0 to 67.0. */
    {"i8x56", 10, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x06000000, 0xf3000000, 0x067ff000,
                   0xf5880e00, 0x00098260, 0xf2010010, 0x000ec10c}, 4, 4},
    /* The three tiles of the first multiplayer recording's rows 18ac3f 0c193078 and 0c1849d8 / 127fff ff17f23f
       (mpCvgaCases), from task 1,476. The game's tiles, each read through the TLUT (RGBA16 entries) at palette 0: CI4
       64 x 64 with line 32 bytes, a clamp and mask 6 on both axes; CI8 32 x 32 with line 32 bytes, mask 5 and no
       clamp on both axes; CI8 16 x 32 with line 16 bytes, a clamp on both axes, mask 4 on S and 5 on T. Their extents
       start at 256.5. mpci4c, mpci8w and mpci8c: after the 4 KiB load, tile 0 with the game's format, size, line,
       clamps and masks, the port's own extent from 384.5 (the mask divides the difference, so the texel phase is the
       game's), then the port's own TLUT through tile 6: 16 entries for the CI4 tile, 256 for the CI8 tiles. */
    {"mpci4c", 16, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                    0xf5400800, 0x00098260, 0xf2602602, 0x006fe6fe,
                    0xf5000100, 0x06000000, 0xfd100000, TEXEL_ADDRESS + 6400, 0xf0000000, 0x0603c000}, 384.5, 384.5},
    {"mpci8w", 16, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                    0xf5480800, 0x00014050, 0xf2602602, 0x0067e67e,
                    0xf5000100, 0x06000000, 0xfd100000, TEXEL_ADDRESS + 6400, 0xf0000000, 0x063fc000}, 384.5, 384.5},
    {"mpci8c", 16, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                    0xf5480400, 0x00094240, 0xf2602602, 0x0063e67e,
                    0xf5000100, 0x06000000, 0xfd100000, TEXEL_ADDRESS + 6400, 0xf0000000, 0x063fc000}, 384.5, 384.5},
    /* The tile of the multiplayer Tank match (the second multiplayer recording, picture tasks 13,744 to 13,747):
       after the 4 KiB load, a block of 1,056 16-bit texels (2,112 bytes, 33 rows of 64, no line step, loaded as
       CI) into tile 7, a TLUT of 256 entries at texture memory 2,048, which overwrites the last 64 bytes of the
       block, then tile 0 as CI8 at base 0 with line 64 bytes, palette 0, clamp and mask 6 without mirror on both
       axes and the extent 256.5 to 319.5 by 256.5 to 288.5. The values of the block, the TLUT load and tile 0 are the
       game's. The first 4 KiB load and the addresses are the port's own. Here the words of tiles 7 and 6 stand next to
       their loads and tile 0 is last, and the game sets tile 0 before the block. The order changes no byte of texture
       memory and no tile field. The clamped row 32 is the bytes 2,048 to 2,111, past 2 KiB. */
    {"tankci8clamp", 22, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                          0xfd500000, TEXEL_ADDRESS + 4096, 0xf5500000, 0x07000000, 0xf3000000, 0x0741f000,
                          0xfd100000, TEXEL_ADDRESS + 6400, 0xf5600100, 0x06000000, 0xf0000000, 0x063fc000,
                          0xf5481000, 0x00098260, 0xf2402402, 0x004fe482}, 256.5, 256.5},
    /* The RGBA32 mip chain of the second multiplayer recording's row 192c3f 0c184a50 / 26a1ff 1f14923f
       (mipEnv7Cases, matches 1 and 2 from task 4,523). The game's chain is four RGBA32 tiles in tiles 0 to 3: 32 x
       16, 16 x 8, 8 x 4 and 4 x 2, line 64, 32, 16 and 8 bytes in each half, masks 5 and 4 to 2 and 1, shifts 0 to
       3, a clamp on both axes, at texture memory 0, 1,024, 1,280 and 1,344, with the extents from 256.5, 128.5,
       64.5 and 32.5. rgba32mip4: the game's format, line, masks, shifts and clamps, with the port's own addresses
       and extents: after the 4 KiB load, a block of 680 RGBA32 texels from other texels, then tiles 3 to 0 at
       texture memory 0, 16, 80 and 336 (the smallest first), with the extents from 12.5, 24.5, 48.5 and 96.5. */
    {"rgba32mip4", 28, {0xfd100000, TEXEL_ADDRESS, 0xf5100000, 0x07000000, 0xf3000000, 0x077ff000,
                        0xfd180000, TEXEL_ADDRESS + 4096, 0xf5180000, 0x07000000, 0xf3000000, 0x072a7000,
                        0xf5180200, 0x03084e23, 0xf2032032, 0x0303e036, 0xf5180402, 0x02088a32, 0xf2062062, 0x0207e06e,
                        0xf518080a, 0x0108c641, 0xf20c20c2, 0x010fe0de, 0xf518102a, 0x00090250, 0xf2182182, 0x001fe1be},
     96.5, 96.5},
    /* The RGBA16 tile of the second multiplayer recording's match 4 (heistCutCases, from task 21,152). The
       game's tile is RGBA16 32 x 64 in tile 0 at texture memory 0, line 64 bytes, masks 5 and 6, no shift, a
       clamp on both axes, after one block of 2,048 texels (4 KiB, no line step), with the extent from 256.5.
       rgba16c64: the game's format, line, masks and clamps, with the port's own extents and order: tile 0 and
       its extent first (from 96.5 to 127.5 on S and 159.5 on T), then the texel address and the 4 KiB load. */
    {"rgba16c64", 10, {0xf5101000, 0x00098250, 0xf2182182, 0x001fe27e, 0xfd100000, TEXEL_ADDRESS,
                       0xf5100000, 0x07000000, 0xf3000000, 0x077ff000}, 96.5, 96.5},
    /* The I8 tile of the second multiplayer recording's beam (beam46Cases, tasks 37,810 to 37,837). The game's tile
       is I8 128 x 32 in tile 0 at texture memory 0, line 128 bytes, masks 7 and 5, no shift, no clamp or mirror, with
       the extent from 0.0. i8w128: the game's format, line and masks, with the port's own extents and order: tile 0
       and its extent first (from 96.5 to 223.5 on S and 127.5 on T), then the texel address and a 4 KiB load. */
    {"i8w128", 10, {0xf5882000, 0x00014070, 0xf2182182, 0x0037e1fe, 0xfd100000, TEXEL_ADDRESS,
                    0xf5100000, 0x07000000, 0xf3000000, 0x077ff000}, 96.5, 96.5},
    /* The tile of the player menu's row (menuPrimCases, a scripted four-player start, task 1,570).
       The game's tile 0 is RGBA32 16 x 64 at base 0, line 32 bytes in each half, masks 4 and 6, a
       clamp on both axes, after one block of 1,024 texels (4 KiB) without a line step, with the
       extent 256.0 to 271.0 by 256.0 to 319.0. menu16x64: the game's format, line, masks and clamps,
       with the block through tile 6 and the port's own extent, 384.5 to 399.5 by 384.5 to 447.5. */
    {"menu16x64", 10, {0xfd180000, TEXEL_ADDRESS, 0xf5180000, 0x06000000, 0xf3000000, 0x063ff000,
                       0xf5180800, 0x00098240, 0xf2602602, 0x0063e6fe}, 384.5, 384.5},
    /* The tile of the seg11 packet without texture words (overflowTexelCases, tasks 132,706 to 132,866). The game's
       tile 0 is RGBA32 64 x 16 at base 0, line 128 bytes in each half, masks 6 and 4, a clamp on both axes, after one
       block of 1,024 texels (4 KiB) without a line step, with the extent 256.0 to 319.0 by 256.0 to 271.0. seg11w64:
       the same with the port's own extent, 384.5 to 447.5 by 384.5 to 399.5, and its own order: tile 0 comes first. */
    {"seg11w64", 10, {0xf5182000, 0x00090260, 0xf2602602, 0x006fe63e, 0xfd180000, TEXEL_ADDRESS,
                      0xf5180000, 0x07000000, 0xf3000000, 0x073ff000}, 384.5, 384.5},
};
enum { FIRST_CI_LAYOUT = 2, FIRST_LOAD_TILE_LAYOUT = 9, LAYOUT_COUNT = 11, COG_GLOW_LAYOUT = 11, WINDY_GLOW_LAYOUT = 12,
       COG_CI4_LAYOUT = 13, RGBA32_WRAP_LAYOUT = 14,
       RGBA32_WRAP0_LAYOUT = 15, RGBA32_CLAMP_LAYOUT = 16, COG_MIP_LAYOUT = 17, CI4_MIP_LAYOUT = 18,
       RGBA16_WRAP_LAYOUT = 19, RGBA16_QUAD_LAYOUT = 20, RGBA32_NOISE_LAYOUT = 21,
       I8_CLAMP_LAYOUT = 22, BARN_CI8_LAYOUT = 23, RGBA32_MIP_LAYOUT = 24,
       COG_CI8_GLOW_LAYOUT = 25, IA4_MIP_LAYOUT = 26,
       GLOW16_LAYOUT = 27, LT292_LAYOUT = 28, LT_OFFSET_LAYOUTS = 4,
       COG_CI8_CLAMP_LAYOUT = LT292_LAYOUT + LT_OFFSET_LAYOUTS, BARN_CI8_WRAP_LAYOUT = COG_CI8_CLAMP_LAYOUT + 1,
       BARN_CI4_PAIR_LAYOUT = BARN_CI8_WRAP_LAYOUT + 1,
       BRONTO_CI4_LAYOUT = BARN_CI4_PAIR_LAYOUT + 1, BRONTO_I8_LAYOUT = BRONTO_CI4_LAYOUT + 1,
       CLUB_I8_MIRROR_LAYOUT = BRONTO_I8_LAYOUT + 1, CLUB_I8_BLEND_LAYOUT = CLUB_I8_MIRROR_LAYOUT + 4,
       CLUB_I8_CLAMP_LAYOUT = CLUB_I8_BLEND_LAYOUT + 1, CLUB_STRIP_LAYOUT = CLUB_I8_BLEND_LAYOUT + 2,
       HOVER_CI8_LAYOUT = CLUB_STRIP_LAYOUT + 1, HOVER_CI4_MIRROR_LAYOUT = HOVER_CI8_LAYOUT + 1,
       HOVER_RGBA16_MIRROR_LAYOUT = HOVER_CI4_MIRROR_LAYOUT + 1, HOVER_MIP8_LAYOUT = HOVER_RGBA16_MIRROR_LAYOUT + 1,
       HOVER_DETAIL_LAYOUT = HOVER_MIP8_LAYOUT + 1, DECAL_64X16_LAYOUT = HOVER_DETAIL_LAYOUT + 1,
       DECAL_32X16_LAYOUT = DECAL_64X16_LAYOUT + 1, DECAL_I8_64X32_LAYOUT = DECAL_32X16_LAYOUT + 1,
       TEXONLY_CI8_LAYOUT = DECAL_I8_64X32_LAYOUT + 1, TEXONLY_RGBA32_LAYOUT = TEXONLY_CI8_LAYOUT + 1,
       COG_DECAL32_LAYOUT = TEXONLY_RGBA32_LAYOUT + 1, COG_DECAL16_LAYOUT = COG_DECAL32_LAYOUT + 1,
       TEXONLY_CI4_LAYOUT = COG_DECAL16_LAYOUT + 1, FOG_IA8_LAYOUT = TEXONLY_CI4_LAYOUT + 1,
       ENV_I8_LAYOUT = FOG_IA8_LAYOUT + 1, MIP_IA8_LAYOUT = ENV_I8_LAYOUT + 1,
       DECAL12_IA8_LAYOUT = MIP_IA8_LAYOUT + 1, DECAL12_RGBA32_LAYOUT = DECAL12_IA8_LAYOUT + 1,
       ENVZ11_I8_LAYOUT = DECAL12_RGBA32_LAYOUT + 1, FOG_MIP8_LAYOUT = ENVZ11_I8_LAYOUT + 1,
       MIP13_RGBA16_LAYOUT = FOG_MIP8_LAYOUT + 1, GLOW32_LAYOUT = MIP13_RGBA16_LAYOUT + 1,
       S12TRI32_LAYOUT = GLOW32_LAYOUT + 1, S12TRI16_LAYOUT = S12TRI32_LAYOUT + 1, S12M3_LAYOUT = S12TRI16_LAYOUT + 1,
       HUD13_CI8C_LAYOUT = S12M3_LAYOUT + 1, HUD13_CI8W_LAYOUT = HUD13_CI8C_LAYOUT + 1,
       HUD13_IA4C_LAYOUT = HUD13_CI8W_LAYOUT + 1, HUD13_IA4W_LAYOUT = HUD13_IA4C_LAYOUT + 1,
       FOG13_IA8_LAYOUT = HUD13_IA4W_LAYOUT + 1, DET14_LAYOUT = FOG13_IA8_LAYOUT + 1,
       SAVE14_I8_LAYOUT = DET14_LAYOUT + 1, I8X56_LAYOUT = SAVE14_I8_LAYOUT + 1, MP_CI4C_LAYOUT = I8X56_LAYOUT + 1,
       MP_CI8W_LAYOUT = MP_CI4C_LAYOUT + 1, MP_CI8C_LAYOUT = MP_CI8W_LAYOUT + 1,
       TANK_CI8_CLAMP_LAYOUT = MP_CI8C_LAYOUT + 1, RGBA32_MIP4_LAYOUT = TANK_CI8_CLAMP_LAYOUT + 1,
       RGBA16_C64_LAYOUT = RGBA32_MIP4_LAYOUT + 1, I8_W128_LAYOUT = RGBA16_C64_LAYOUT + 1,
       MENU_RGBA32_LAYOUT = I8_W128_LAYOUT + 1, SEG11_LAYOUT = MENU_RGBA32_LAYOUT + 1 };

/* The generated texels: a linear congruential sequence, as raster_table.py. */
static const uint8_t *layoutTexels(void) {
    static uint8_t data[TEXEL_BYTES];
    uint32_t x = 1;
    for (unsigned i = 0; i < TEXEL_BYTES; i++) {
        x = x * 1103515245u + 12345u;
        data[i] = (uint8_t)(x >> 16);
    }
    return data;
}

/* Each layout, read along S and then along T, from texel starts that put
   the pixels before, at and after each edge of the tile, and far outside
   it. A texel is 2^20 in the packet with W 0x4000. Along S the 16 columns
   step 1.25 texels and T stays near 20; along T the 8 rows step 2.5 texels
   and S stays near 20. Two modes: TEXEL0 times SHADE (shade white), which
   shows the texel in the colour, and the game's mode, whose alpha is
   TEXEL0 times PRIMITIVE alpha over memory at the triangle's depth. */
static void layoutCases(void) {
    static const struct { uint32_t mh, ml, ch, cl; const char *name; } modes[] = {
        {0x082c3f, 0x00552078, 0x121824, 0xff33ffff, "tex"},
        {0x082c3f, 0x00504dd8, 0xff97ff, 0xff2dfeff, "game"},
    };
    static const double starts[] = {-6.3, -1.1, 23.6, 55.3, 60.6, 119.7, 1000.4, -1000.6};
    char name[48];
    for (unsigned l = 0; l < FIRST_CI_LAYOUT; l++)
        for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++)
            for (unsigned axis = 0; axis < 2; axis++)
                for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
                    snprintf(name, sizeof name, "layout-%s-%s-%c%d", layouts[l].name, modes[m].name, axis ? 't' : 's',
                             (int)(starts[i] * 10));
                    Case *k = addRaw(name, modes[m].mh, modes[m].ml, modes[m].ch, modes[m].cl);
                    k->layout = l + 1;
                    k->shade = 0xffffffff;
                    if (m == 1) k->depth = packed(k->z);
                    int32_t start = (int32_t)(starts[i] * 1048576.0), middle = 20 * 1048576 + 0x48000;
                    k->s = axis ? middle : start;
                    k->t = axis ? start : middle;
                    k->dsdx = axis ? 0x40000 : 0x140000;
                    k->dtdy = axis ? 0x280000 : 0x80000;
                }
}

/* The two detail modes with the game's minimum level 18 and the game's
   level field 4, so the chain has the detail tile and tiles 1 to 5. The
   texels of tiles 4 to 7 differ from those of tiles 0 to 3. Flat, and with
   S and T steps for each pixel of 0.75, 1.25, 2.5, 5, 10, 20 and 40 texels:
   the detail blend, levels 0 to 3, the maximum level 4, and one level past
   it. At the triangle's depth over partly covered memory, and at the far
   plane. These cases come last: the reference keeps tiles 4 to 7 set after
   them. */
static void detailLevelCases(void) {
    static const struct { uint32_t mh, ml, ch, cl; const char *name; } modes[] = {
        {0x1dac3f, 0x0c184dd8, 0x26a004, 0x151092ff, "aadecaldet2"},
        {0x1dac3f, 0x0c184e50, 0x26a004, 0x151092ff, "decaldet2"},
        {0x1dac3f, 0x0c192078, 0x26a004, 0x151092ff, "opadet2"},
    };
    static const int32_t steps[] = {0, 0xc0000, 0x140000, 0x280000, 0x500000, 0xa00000, 0x1400000, 0x2800000};
    char name[48];
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++)
        for (unsigned g = 0; g < sizeof steps / sizeof steps[0]; g++)
            for (unsigned covered = 0; covered < 2; covered++) {
                snprintf(name, sizeof name, "open-%s-lv4-g%u-m%u", modes[i].name, g, covered);
                Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
                k->eightTiles = 1;
                k->texels[4] = 0x6b1d;
                k->texels[5] = 0xb4e3;
                k->texels[6] = 0x2a77;
                k->texels[7] = 0xe1a9;
                k->primitiveLevel = (18u << 8) | 0x80;
                k->levels = 4;
                k->dsdx = k->dtdy = steps[g];
                if (covered) {
                    k->depth = packed(k->z);
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
}

/* Untextured modes that the gate opens: the shade and depth packet 0xcd.
   Each mode gets the memory depth offsets of openedCases over empty and
   partly covered memory, and the three depth gradients of
   depthGradientCases. */
static void untexturedCases(void) {
    static const struct { uint32_t mh, ml, ch, cl; const char *name; } modes[] = {
        /* One cycle, translucent depth, full coverage, FORCE_BL alpha blend,
           the shade combiner of the accepted 082c3f 0055xxxx packets */
        {0x08ac3f, 0x00504a50, 0x457e8a, 0x55fdf8fc, "xlu1shade"},
    };
    static const int offsets[] = {-4096, -2, 0, 2, 4096};
    char name[48];
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        for (unsigned covered = 0; covered < 2; covered++) {
            for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
                int far = o == sizeof offsets / sizeof offsets[0];
                snprintf(name, sizeof name, "open-%s-m%u-%s%d", modes[i].name, covered, far ? "far" : "o",
                         far ? 0 : offsets[o]);
                Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
                k->untextured = 1;
                k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
                if (covered) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
        }
        for (unsigned v = 0; v < 3; v++) {
            snprintf(name, sizeof name, "open-%s-zgrad%u", modes[i].name, v);
            Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
            k->untextured = 1;
            if (v == 1) {
                k->dzdx = 0xffedcbaa;
                k->dzdy = 0xfdcba988;
            } else {
                k->z = 0x2c000;
                k->dzdx = 0x00123456;
                k->dzdy = 0x02345678;
            }
            if (v == 2) {
                k->depth = packed(0x2c000 + 4 * 0x11a2);
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    }
}

/* The glow tile of Cog Land task 11,564 (layout cogglow) in the game's
   mode (fog, TLUT on) and in TEXEL0 * SHADE with the TLUT on: along S at T
   20, 42 and 43 (the rows past 2,048 bytes), and along T up to and past
   the last row. */
static void glowTileCases(void) {
    static const struct { uint32_t mh, ml, ch, cl; const char *name; } modes[] = {
        {0x18ac3f, 0x04d12078, 0xff9880, 0xf514feff, "game"},
        {0x08ac3f, 0x00552078, 0x121824, 0xff33ffff, "tex"},
    };
    static const double sStarts[] = {-1.1, 12.4, 27.6}, sRows[] = {20.3, 42.3, 43.2};
    static const double tStarts[] = {-1.1, 24.3, 30.6, 38.2};
    char name[48];
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++)
        for (unsigned i = 0; i < 13; i++) {
            int axis = i >= 9;
            double start = axis ? tStarts[i - 9] : sStarts[i % 3], across = axis ? 20.3 : sRows[i / 3];
            snprintf(name, sizeof name, "layout-cogglow-%s-%c%d-%d", modes[m].name, axis ? 't' : 's',
                     (int)(start * 10), (int)(across * 10));
            Case *k = addRaw(name, modes[m].mh, modes[m].ml, modes[m].ch, modes[m].cl);
            k->layout = COG_GLOW_LAYOUT + 1;
            k->shade = 0xffffffff;
            if (m == 0) k->shade = 0x9c5a31c0;
            int32_t first = (int32_t)((start + 0.5) * 1048576.0), other = (int32_t)((across + 0.5) * 1048576.0);
            k->s = axis ? other : first;
            k->t = axis ? first : other;
            k->dsdx = axis ? 0x40000 : 0x140000;
            k->dtdy = axis ? 0x280000 : 0x40000;
        }
}

/* Modes without depth that the gate opens with the shade and texture packet
   0xce (40 words, no depth words): the forms of Barn checkpoint task 1,772
   and Windy task 1,556. Each mode gets memory coverage 0 to 7, shade alpha
   0 to 255 over empty and partly covered memory, texels without alpha, five
   memory colours and the three depth words of depthGradientCases' memory,
   which the draw must keep. */
static void noDepthCases(void) {
    static const struct { uint32_t mh, ml, ch, cl; const char *name; } modes[] = {
        /* The antialiased opaque surface without depth (clamp coverage,
           alpha from coverage), TEXEL0 * SHADE, alpha TEXEL0 * SHADE */
        {0x08ac3f, 0x00552048, 0x121824, 0xff33ffff, "aaopa1nz"},
        /* The antialiased translucent surface without depth (wrap coverage,
           colour on coverage, FORCE_BL alpha blend) */
        {0x08ac3f, 0x005041c8, 0x12d225, 0xffa7ffff, "aaxlu1nz"},
        /* The blender passes IN in both cycles, clamp coverage without
           antialiasing, TEXEL0 * SHADE (Cog Land task 9,126) */
        {0x082c3f, 0x0f0a4000, 0x121824, 0xff33ffff, "pass1nz"},
        /* The FORCE_BL alpha blend, full coverage without antialiasing,
           TEXEL0 * SHADE (Cog Land task 9,126, after the 0xcc packet) */
        {0x082c3f, 0x00504240, 0x121824, 0xff33ffff, "xlu1fullnz"},
        /* Two cycles with the TLUT bit and noise dither, the antialiased
           opaque surface without depth (clamp coverage, alpha from
           coverage), the combiner of aaxlu2tlut (Cog Land task 5,292) */
        {0x18acaf, 0x0c192048, 0xff9880, 0xf514feff, "aaopa2tlutnz"},
    };
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const unsigned alphas[] = {0, 0x40, 0x80, 0xc0, 0xff};
    char name[48];
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        for (unsigned memory = 0; memory < 8; memory++) {
            snprintf(name, sizeof name, "open-%s-cvg%u", modes[i].name, memory);
            Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
            k->noDepth = 1;
            k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
            k->coverage = (uint8_t)(memory & 3);
        }
        for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++)
            for (unsigned covered = 0; covered < 2; covered++) {
                snprintf(name, sizeof name, "open-%s-a%u-m%u", modes[i].name, alphas[a], covered);
                Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
                k->noDepth = 1;
                k->shade = (k->shade & ~255u) | alphas[a];
                if (covered) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
        for (unsigned tiles = 1; tiles < 4; tiles++)
            for (unsigned covered = 0; covered < 2; covered++) {
                snprintf(name, sizeof name, "open-%s-alpha%u-m%u", modes[i].name, tiles, covered);
                Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
                k->noDepth = 1;
                for (unsigned t = 0; t < 2; t++)
                    if (tiles >> t & 1) k->texels[t] &= (uint16_t)~1u;
                if (covered) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
        for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
            snprintf(name, sizeof name, "open-%s-mem%u", modes[i].name, c);
            Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
            k->noDepth = 1;
            k->color = colors[c];
            k->coverage = (uint8_t)(c & 3);
            k->depth = (uint16_t)(0x1234 * (c + 1)) & ~3u;
            k->delta = (uint8_t)(c & 3);
        }
    }
}

/* The shade and texture packet 0xce (40 words, no depth
   words) in the fog modes of Cog Land task 5,292 and of Barn to Cog Land.
   aaxlu2fognz compares depth (antialiased translucent depth, wrap coverage,
   colour on coverage, no depth update): the packet gives no depth, so each
   compare reads depth memory with the depth and dz of a flat triangle at 0.
   The other two modes do not compare or update depth. Each mode gets the
   cases of noDepthCases, and the level fields 1 and 4 with TEXEL1 alpha 0.
   aaxlu2fognz also gets memory depths near 0, with the stored dz bits 0
   and 3, over empty and partly covered memory. */
typedef struct {
    uint32_t mh, ml, ch, cl;
    const char *name;
    int compare;
} NoDepthMode;

static void noDepthFogMode(const NoDepthMode *mode);

static void noDepthFogCases(void) {
    static const NoDepthMode modes[] = {
        /* Two cycles with LOD: the fog blend, then the alpha blend; the fog
           mip combiner of aaxlu2fog (Cog Land task 5,292, Barn to Cog Land) */
        {0x192c3f, 0x04d049d8, 0x26a080, 0x151492ff, "aaxlu2fognz", 1},
        /* The fog mode of k5 with clamp coverage and image read, no depth
           (Cog Land task 1,166) */
        {0x182c3f, 0x04d12048, 0xfffe8f, 0xf517f8ff, "k5opanz", 0},
        /* The same othermode with the TLUT bit, LOD and the fog mip combiner
           (Cog Land task 1,151) */
        {0x19ac3f, 0x04d12048, 0x26a080, 0x151492ff, "fogmipnz", 0},
    };
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) noDepthFogMode(&modes[i]);
}

/* The sweep of one mode of noDepthFogCases. */
static void noDepthFogMode(const NoDepthMode *mode) {
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const unsigned alphas[] = {0, 0x40, 0x80, 0xc0, 0xff};
    static const uint16_t depths[] = {0x0000, 0x0001, 0x0003, 0x0004, 0x0008, 0x0020, 0x4000};
    char name[48];
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "open-%s-cvg%u", mode->name, memory);
        Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
        k->noDepth = 1;
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-%s-a%u-m%u", mode->name, alphas[a], covered);
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            k->noDepth = 1;
            k->shade = (k->shade & ~255u) | alphas[a];
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned tiles = 1; tiles < 4; tiles++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-%s-alpha%u-m%u", mode->name, tiles, covered);
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            k->noDepth = 1;
            for (unsigned t = 0; t < 2; t++)
                if (tiles >> t & 1) k->texels[t] &= (uint16_t)~1u;
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    static const unsigned levelFields[] = {1, 4};
    for (unsigned l = 0; l < 2; l++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-%s-lv%u-alpha2-m%u", mode->name, levelFields[l], covered);
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            k->noDepth = 1;
            k->levels = levelFields[l];
            k->texels[1] &= (uint16_t)~1u;
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-%s-mem%u", mode->name, c);
        Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
        k->noDepth = 1;
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(0x1234 * (c + 1)) & ~3u;
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned d = 0; mode->compare && d < sizeof depths / sizeof depths[0]; d++)
        for (unsigned delta = 0; delta < 4; delta += 3)
            for (unsigned covered = 0; covered < 2; covered++) {
                snprintf(name, sizeof name, "open-%s-z%04x-d%u-m%u", mode->name, depths[d], delta, covered);
                Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
                k->noDepth = 1;
                k->depth = depths[d];
                k->delta = (uint8_t)delta;
                if (covered) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
}

/* The shade and depth packet (0xcd, 28 words) in one cycle with noise
   dither, PRIMITIVE * SHADE for colour and alpha, translucent depth, full
   coverage, the FORCE_BL alpha blend (Barn to Cog Land task 1,121, where
   the primitive colour is white with alpha 0xc8 to 0xd6). The depth window
   over empty and partly covered memory, three depth gradients, shade alpha
   0 to 255 with five primitive colours, memory coverage 0 to 7, five
   memory colours and depths, and three noise seeds. */
static void untexturedPrimCases(void) {
    static const struct { uint32_t mh, ml, ch, cl; const char *name; } modes[] = {
        {0x082caf, 0x00504a50, 0x323864, 0xff73ffff, "xlu1primshade"},
        /* SHADE, alpha SHADE, opaque depth, full coverage, alpha from coverage (Windy task
           11,569, where the shade is black with alpha 255) */
        {0x082c3f, 0x00552230, 0xffffff, 0xfffe793c, "opa1shadecd"},
        /* The shade combiner of xlu1shade without the TLUT bit (Barn to Cog Land task 26,080) */
        {0x082c3f, 0x00504a50, 0x457e8a, 0x55fdf8fc, "xlu1shadecd"},
    };
    static const uint32_t shades[] = {0x000000ff, 0x00000080, 0xff8040c0, 0x10e0a0ff};
    static const int offsets[] = {-4096, -2, 0, 2, 4096};
    static const unsigned alphas[] = {0, 0x40, 0x80, 0xc0, 0xff};
    static const uint32_t primitives[] = {0xffffffc8, 0xffffffd6, 0xffffffff, 0xc8641eff, 0x40a0e080};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const uint32_t seeds[] = {0x1234567, 0x9e3779b9, 0xfffffffe};
    char name[48];
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        for (unsigned covered = 0; covered < 2; covered++) {
            for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
                int far = o == sizeof offsets / sizeof offsets[0];
                snprintf(name, sizeof name, "open-%s-m%u-%s%d", modes[i].name, covered, far ? "far" : "o",
                         far ? 0 : offsets[o]);
                Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
                k->untextured = 1;
                k->primitive = primitives[0];
                k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
                if (covered) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
        }
        for (unsigned v = 0; v < 3; v++) {
            snprintf(name, sizeof name, "open-%s-zgrad%u", modes[i].name, v);
            Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
            k->untextured = 1;
            k->primitive = primitives[1];
            if (v == 1) {
                k->dzdx = 0xffedcbaa;
                k->dzdy = 0xfdcba988;
            } else {
                k->z = 0x2c000;
                k->dzdx = 0x00123456;
                k->dzdy = 0x02345678;
            }
            if (v == 2) {
                k->depth = packed(0x2c000 + 4 * 0x11a2);
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
        for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++)
            for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++) {
                snprintf(name, sizeof name, "open-%s-a%u-p%u", modes[i].name, alphas[a], p);
                Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
                k->untextured = 1;
                k->shade = (k->shade & ~255u) | alphas[a];
                k->primitive = primitives[p];
            }
        for (unsigned memory = 0; memory < 8; memory++) {
            snprintf(name, sizeof name, "open-%s-cvg%u", modes[i].name, memory);
            Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
            k->untextured = 1;
            k->primitive = primitives[0];
            k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
            k->coverage = (uint8_t)(memory & 3);
        }
        for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
            snprintf(name, sizeof name, "open-%s-mem%u", modes[i].name, c);
            Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
            k->untextured = 1;
            k->primitive = primitives[c % 3];
            k->color = colors[c];
            k->coverage = (uint8_t)(c & 3);
            k->depth = (uint16_t)(0x1234 * (c + 1)) & ~3u;
            k->delta = (uint8_t)(c & 3);
        }
        for (unsigned n = 0; n < sizeof seeds / sizeof seeds[0]; n++) {
            snprintf(name, sizeof name, "open-%s-seed%u", modes[i].name, n);
            Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
            k->untextured = 1;
            k->primitive = primitives[n];
            k->seed = seeds[n];
        }
        /* The modes: shade colours, the game's black first, over two memories. */
        for (unsigned c = 0; i > 0 && c < sizeof shades / sizeof shades[0]; c++)
            for (unsigned covered = 0; covered < 2; covered++) {
                snprintf(name, sizeof name, "open-%s-shade%u-m%u", modes[i].name, c, covered);
                Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
                k->untextured = 1;
                k->primitive = primitives[c];
                k->shade = shades[c];
                k->color = colors[c];
                if (covered) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
    }
}

/* The glow tile of Windy task 9,581 (layout windyglow) in the game's mode
   (08ac3f 0f0a3238 / 127e24 55fdf2f9: the TLUT on, coverage times alpha,
   alpha from coverage) and in TEXEL0 * SHADE with the TLUT on: along S
   across the line at 48 texels and the mask at 64, at T 20, 41 and 42 and
   past the 2,048 bytes; along T across row 42 and the mask at 64. The
   starts are relative to the tile's origin. */
static void windyGlowCases(void) {
    static const struct { uint32_t mh, ml, ch, cl; const char *name; } modes[] = {
        {0x08ac3f, 0x0f0a3238, 0x127e24, 0x55fdf2f9, "game"},
        {0x08ac3f, 0x00552078, 0x121824, 0xff33ffff, "tex"},
    };
    static const double sStarts[] = {-1.1, 30.6, 50.4}, sRows[] = {20.3, 41.3, 42.6, 55.2};
    static const double tStarts[] = {-1.1, 30.4, 38.2, 50.6};
    static const double tColumns[] = {20.3, 47.4};
    char name[48];
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++) {
        for (unsigned i = 0; i < 12 + 8; i++) {
            int axis = i >= 12;
            double start = axis ? tStarts[(i - 12) % 4] : sStarts[i % 3];
            double across = axis ? tColumns[(i - 12) / 4] : sRows[i / 3];
            snprintf(name, sizeof name, "layout-windyglow-%s-%c%d-%d", modes[m].name, axis ? 't' : 's',
                     (int)(start * 10), (int)(across * 10));
            Case *k = addRaw(name, modes[m].mh, modes[m].ml, modes[m].ch, modes[m].cl);
            k->layout = WINDY_GLOW_LAYOUT + 1;
            k->shade = 0xffffffff;
            if (m == 0) k->shade = 0x9c5a31c0;
            int32_t first = (int32_t)((start + 256.5) * 1048576.0), other = (int32_t)((across + 256.5) * 1048576.0);
            k->s = axis ? other : first;
            k->t = axis ? first : other;
            k->dsdx = axis ? 0x40000 : 0x140000;
            k->dtdy = axis ? 0x280000 : 0x40000;
        }
    }
}

/* The shade and texture packet 0xce (40 words, no depth
   words) in 08ac3f 005041c8 / 12fe25 fffffbfd (TEXEL0 * ENVIRONMENT, alpha
   ENVIRONMENT, the antialiased translucent surface without depth: wrap
   coverage, colour on coverage, FORCE_BL alpha blend), with the game's CI4
   tile and TLUT of Cog Land task 12,966, where the environment is ffffff20.
   S and T across the tile and past its clamped edges, five environment
   colours, memory coverage 0 to 7 and five memories. */
static void cogCi4Cases(void) {
    static const uint32_t environments[] = {0xffffff20, 0xffffff80, 0xffffffff, 0x80c0ff40, 0xffffff00};
    static const double starts[] = {-3.3, 0.2, 9.6, 20.4, 28.7};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    char name[48];
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
            snprintf(name, sizeof name, "layout-cogci4-%c%d", axis ? 't' : 's', (int)(starts[i] * 10));
            Case *k = addRaw(name, 0x08ac3f, 0x005041c8, 0x12fe25, 0xfffffbfd);
            k->layout = COG_CI4_LAYOUT + 1;
            k->noDepth = 1;
            k->environment = environments[i % 4];
            int32_t first = (int32_t)((starts[i] + 0.5) * 1048576.0), other = (int32_t)(12.3 * 1048576.0);
            k->s = axis ? other : first;
            k->t = axis ? first : other;
            k->dsdx = axis ? 0x40000 : 0x100000;
            k->dtdy = axis ? 0x200000 : 0x40000;
        }
    for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++)
        for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
            snprintf(name, sizeof name, "layout-cogci4-e%u-mem%u", e, c);
            Case *k = addRaw(name, 0x08ac3f, 0x005041c8, 0x12fe25, 0xfffffbfd);
            k->layout = COG_CI4_LAYOUT + 1;
            k->noDepth = 1;
            k->environment = environments[e];
            k->color = colors[c];
            k->coverage = (uint8_t)((c + e) & 3);
            k->s = (int32_t)(3.7 * 1048576.0);
            k->t = (int32_t)(5.2 * 1048576.0);
            k->dsdx = 0x90000;
            k->dtdy = 0x130000;
        }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "layout-cogci4-cvg%u", memory);
        Case *k = addRaw(name, 0x08ac3f, 0x005041c8, 0x12fe25, 0xfffffbfd);
        k->layout = COG_CI4_LAYOUT + 1;
        k->noDepth = 1;
        k->environment = environments[memory % 4];
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
        k->s = (int32_t)(1.2 * 1048576.0);
        k->t = (int32_t)(2.9 * 1048576.0);
        k->dsdx = 0xc0000;
        k->dtdy = 0x180000;
    }
}

/* 082c0f 00552078 / 121824 ff33ffff (TEXEL0 * SHADE,
   alpha TEXEL0 * SHADE, the antialiased opaque surface with depth, magic
   square and pattern alpha dither) in the packet with depth words (0xcf),
   with the game's RGBA32 16 x 16 wrapped tile of Barn to Cog Land task
   26,034. S and T across the wrap, the depth window over empty and partly
   covered memory, shade alpha 0 to 255, and memory coverage 0 to 7. */
static void rgba32WrapCases(void) {
    static const double starts[] = {-6.3, -1.1, 7.6, 15.3, 23.6, 40.4};
    static const int offsets[] = {-4096, -2, 0, 2, 4096};
    static const unsigned alphas[] = {0, 0x40, 0x80, 0xc0, 0xff};
    const uint32_t mh = 0x082c0f, ml = 0x00552078, ch = 0x121824, cl = 0xff33ffff;
    char name[48];
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
            snprintf(name, sizeof name, "layout-rgba32w16-%c%d", axis ? 't' : 's', (int)(starts[i] * 10));
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = RGBA32_WRAP_LAYOUT + 1;
            k->shade = 0xffffffff;
            int32_t first = (int32_t)((starts[i] + 256) * 1048576.0), other = (int32_t)(261.3 * 1048576.0);
            k->s = axis ? other : first;
            k->t = axis ? first : other;
            k->dsdx = axis ? 0x40000 : 0x140000;
            k->dtdy = axis ? 0x280000 : 0x40000;
        }
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "layout-rgba32w16-m%u-%s%d", covered, far ? "far" : "o", far ? 0 : offsets[o]);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = RGBA32_WRAP_LAYOUT + 1;
            k->s = (int32_t)(258.7 * 1048576.0);
            k->t = (int32_t)(253.1 * 1048576.0);
            k->dsdx = 0xa0000;
            k->dtdy = 0x150000;
            k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++) {
        snprintf(name, sizeof name, "layout-rgba32w16-a%u", alphas[a]);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = RGBA32_WRAP_LAYOUT + 1;
        k->shade = (k->shade & ~255u) | alphas[a];
        k->s = (int32_t)(250.2 * 1048576.0);
        k->t = (int32_t)(262.6 * 1048576.0);
        k->dsdx = 0x80000;
        k->dtdy = 0x110000;
    }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "layout-rgba32w16-cvg%u", memory);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = RGBA32_WRAP_LAYOUT + 1;
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
        k->depth = packed(k->z + 2);
        k->s = (int32_t)(256.4 * 1048576.0);
        k->t = (int32_t)(259.9 * 1048576.0);
        k->dsdx = 0x60000;
        k->dtdy = 0xc0000;
    }
}

/* 082caf 005049d8 / 17b22f 5565feff ((TEXEL0 -
   ENVIRONMENT) * K5 + PRIMITIVE, alpha PRIMITIVE * TEXEL0, noise dither,
   the antialiased translucent surface with depth compare) in the packet
   with depth words, with the game's RGBA32 16 x 16 wrapped tile of Cog Land
   task 24,918, where K5 is 255, the environment 000000ff and the primitive
   010101ff. S and T across the wrap, K5 0 to 255 with five environment and
   primitive colours, the depth window, memory coverage 0 to 7, three noise
   seeds. */
static void k5TextureCases(void) {
    static const double starts[] = {-6.3, -1.1, 7.6, 15.3, 23.6};
    static const unsigned k5s[] = {0xff, 0x80, 0x6c, 0x00, 0x01};
    static const uint32_t environments[] = {0x000000ff, 0x40404080, 0xffffffff, 0x80c0ff40, 0x102030ff};
    static const uint32_t primitives[] = {0x010101ff, 0x00000080, 0x80ff40c0, 0x3060a0ff, 0xffffff40};
    static const int offsets[] = {-4096, -2, 0, 2, 4096};
    const uint32_t mh = 0x082caf, ml = 0x005049d8, ch = 0x17b22f, cl = 0x5565feff;
    char name[48];
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
            snprintf(name, sizeof name, "layout-k5tex-%c%d", axis ? 't' : 's', (int)(starts[i] * 10));
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = RGBA32_WRAP0_LAYOUT + 1;
            k->k5 = 0xff;
            k->environment = environments[0];
            k->primitive = primitives[0];
            int32_t first = (int32_t)(starts[i] * 1048576.0), other = (int32_t)(5.3 * 1048576.0);
            k->s = axis ? other : first;
            k->t = axis ? first : other;
            k->dsdx = axis ? 0x40000 : 0x140000;
            k->dtdy = axis ? 0x280000 : 0x40000;
        }
    for (unsigned v = 0; v < sizeof k5s / sizeof k5s[0]; v++)
        for (unsigned c = 0; c < 5; c++) {
            snprintf(name, sizeof name, "layout-k5tex-k%u-c%u", k5s[v], c);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = RGBA32_WRAP0_LAYOUT + 1;
            k->k5 = k5s[v];
            k->environment = environments[c];
            k->primitive = primitives[(c + v) % 5];
            k->s = (int32_t)(2.7 * 1048576.0);
            k->t = (int32_t)(-3.1 * 1048576.0);
            k->dsdx = 0xa0000;
            k->dtdy = 0x150000;
        }
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned o = 0; o < sizeof offsets / sizeof offsets[0]; o++) {
            snprintf(name, sizeof name, "layout-k5tex-m%u-o%d", covered, offsets[o]);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = RGBA32_WRAP0_LAYOUT + 1;
            k->k5 = 0xff;
            k->environment = environments[0];
            k->primitive = primitives[covered ? 3 : 0];
            k->depth = packed((unsigned)((int)k->z + offsets[o]));
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "layout-k5tex-cvg%u", memory);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = RGBA32_WRAP0_LAYOUT + 1;
        k->k5 = 0xff;
        k->environment = environments[memory % 5];
        k->primitive = primitives[(memory + 2) % 5];
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
        k->seed = 0x2491 + memory;
        k->s = (int32_t)(0.4 * 1048576.0);
        k->t = (int32_t)(3.9 * 1048576.0);
        k->dsdx = 0x60000;
        k->dtdy = 0xc0000;
    }
}

/* 082cbf 00504dd8 / ffb3ff ff64fe7f (TEXEL0, alpha PRIMITIVE * TEXEL0, noise RGB dither
   with alpha dither off, antialiased decal depth: wrap coverage, colour on coverage, FORCE_BL alpha blend),
   with the game's RGBA32 32 x 32 clamped tile of Windy task 29,974. The memory depth is the triangle's, so
   the decal test passes. S and T across the tile and its clamped edges, sixteen noise seeds over the same
   triangle, primitive alpha 0 to 255, the depth window over empty and partly covered memory, memory
   coverage 0 to 7, and five memories. The hash holds the noise state after the draw. */
static void rgbNoiseCases(void) {
    static const double starts[] = {-3.3, 0.6, 14.2, 30.7, 35.1};
    static const uint32_t seeds[] = {3, 0, 1, 2, 0x7fffffff, 0x80000000, 0xffffffff, 0x12345678,
                                     0x0001b5e3, 0x9e3779b9, 0x00010000, 0x0000ffff, 0xdeadbeef, 0x31415926,
                                     0x5a5a5a5a, 0xa5a5a5a5};
    static const unsigned alphas[] = {0, 0x08, 0x40, 0x80, 0xc0, 0xf8, 0xff};
    static const int offsets[] = {-4096, -2, 0, 2, 4096};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    const uint32_t mh = 0x082cbf, ml = 0x00504dd8, ch = 0xffb3ff, cl = 0xff64fe7f;
    char name[48];
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
            snprintf(name, sizeof name, "layout-rgbnoise-%c%d", axis ? 't' : 's', (int)(starts[i] * 10));
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = RGBA32_CLAMP_LAYOUT + 1;
            k->primitive = 0xffffffc0;
            k->depth = packed(k->z);
            k->seed = 0x2997 + 2 * i + axis;
            int32_t first = (int32_t)((starts[i] + 256) * 1048576.0), other = (int32_t)(268.3 * 1048576.0);
            k->s = axis ? other : first;
            k->t = axis ? first : other;
            k->dsdx = axis ? 0x40000 : 0x100000;
            k->dtdy = axis ? 0x200000 : 0x40000;
        }
    for (unsigned i = 0; i < sizeof seeds / sizeof seeds[0]; i++) {
        snprintf(name, sizeof name, "layout-rgbnoise-seed%u", i);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = RGBA32_CLAMP_LAYOUT + 1;
        k->primitive = 0xffffff80;
        k->depth = packed(k->z);
        k->seed = seeds[i];
        k->s = (int32_t)(259.7 * 1048576.0);
        k->t = (int32_t)(262.2 * 1048576.0);
        k->dsdx = 0x90000;
        k->dtdy = 0x130000;
    }
    for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++) {
        snprintf(name, sizeof name, "layout-rgbnoise-a%u", alphas[a]);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = RGBA32_CLAMP_LAYOUT + 1;
        k->primitive = 0x80ff4000 | alphas[a];
        k->depth = packed(k->z);
        k->seed = 0x29a0 + a;
        k->s = (int32_t)(257.2 * 1048576.0);
        k->t = (int32_t)(271.9 * 1048576.0);
        k->dsdx = 0x80000;
        k->dtdy = 0x110000;
    }
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "layout-rgbnoise-m%u-%s%d", covered, far ? "far" : "o", far ? 0 : offsets[o]);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = RGBA32_CLAMP_LAYOUT + 1;
            k->primitive = 0xffffffa0;
            k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
            k->seed = 0x29b0 + 8 * covered + o;
            k->s = (int32_t)(263.1 * 1048576.0);
            k->t = (int32_t)(258.4 * 1048576.0);
            k->dsdx = 0xa0000;
            k->dtdy = 0x150000;
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "layout-rgbnoise-cvg%u", memory);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = RGBA32_CLAMP_LAYOUT + 1;
        k->primitive = 0xffffff60 + 0x10 * memory;
        k->depth = packed(k->z);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
        k->seed = 0x29c0 + memory;
        k->s = (int32_t)(256.4 * 1048576.0);
        k->t = (int32_t)(259.9 * 1048576.0);
        k->dsdx = 0x60000;
        k->dtdy = 0xc0000;
    }
    /* The span order and the scissor: right-major, across the right scissor and across the left scissor,
       each with two seeds and over partly covered memory. */
    for (unsigned g = 1; g <= 3; g++)
        for (unsigned i = 0; i < 3; i++) {
            snprintf(name, sizeof name, "layout-rgbnoise-geo%u-%u", g, i);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = RGBA32_CLAMP_LAYOUT + 1;
            k->geometry = g;
            k->primitive = 0xffffffb0;
            k->depth = packed(k->z);
            k->seed = seeds[4 + i];
            if (i == 2) {
                k->coverage = 1;
                k->color &= ~1u;
            }
            k->s = (int32_t)(262.6 * 1048576.0);
            k->t = (int32_t)(259.3 * 1048576.0);
            k->dsdx = 0x70000;
            k->dtdy = 0xd0000;
        }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "layout-rgbnoise-mem%u", c);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = RGBA32_CLAMP_LAYOUT + 1;
        k->primitive = 0xffffffd0 - 0x20 * c;
        k->depth = packed(k->z);
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->seed = 0x29d0 + c;
        k->s = (int32_t)(265.5 * 1048576.0);
        k->t = (int32_t)(260.1 * 1048576.0);
        k->dsdx = 0x70000;
        k->dtdy = 0xe0000;
    }
}

/* The two-cycle form 18ac3f 005041c8 / 12fe25 fffffbfd of the cogci4 mode in the packet 0xce
   (no depth words): TEXEL0 * ENVIRONMENT, alpha ENVIRONMENT in both combiner cycles, and the alpha blend with
   FORCE_BL in both blender cycles (the antialiased translucent surface: wrap coverage, colour on coverage),
   with the game's CI8 tiles 0 to 3 and TLUT of Cog Land task 12,966, the mip level field 3 and no LOD. The
   game's environment is ffffff20. S and T across the tile and past its clamped edges, five environment
   colours over five memories, and memory coverage 0 to 7. Without a primer, 22 of the 43 hashes change when
   the cases run in reverse order: the first blender cycle reads the memory colour that the draw before left
   (the carried value, raster.h). Each case now sets that value with its primer (hasCarry), so the rows are
   exact and the same in either order. */
/* The carried values of the cases below: before, each case's first pixel read the value
   that the case before it left on the reference. */
static const uint16_t carries[] = {0x0001, 0xfffe, 0xf801, 0x07c1, 0x003f, 0x7bdf, 0x4211};

static void cogTwoCycleCases(void) {
    static const uint32_t environments[] = {0xffffff20, 0xffffff80, 0xffffffff, 0x80c0ff40, 0xffffff00};
    static const double starts[] = {-3.3, 0.2, 9.6, 20.4, 28.7};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    const uint32_t mh = 0x18ac3f, ml = 0x005041c8, ch = 0x12fe25, cl = 0xfffffbfd;
    char name[48];
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
            snprintf(name, sizeof name, "layout-cog2-%c%d", axis ? 't' : 's', (int)(starts[i] * 10));
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->hasCarry = 1;
            k->carry = carries[caseCount % 7];
            k->layout = COG_MIP_LAYOUT + 1;
            k->noDepth = 1;
            k->levels = 3;
            k->environment = environments[i % 4];
            int32_t first = (int32_t)((starts[i] + 0.5) * 1048576.0), other = (int32_t)(12.3 * 1048576.0);
            k->s = axis ? other : first;
            k->t = axis ? first : other;
            k->dsdx = axis ? 0x40000 : 0x100000;
            k->dtdy = axis ? 0x200000 : 0x40000;
        }
    for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++)
        for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
            snprintf(name, sizeof name, "layout-cog2-e%u-mem%u", e, c);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->hasCarry = 1;
            k->carry = carries[caseCount % 7];
            k->layout = COG_MIP_LAYOUT + 1;
            k->noDepth = 1;
            k->levels = 3;
            k->environment = environments[e];
            k->color = colors[c];
            k->coverage = (uint8_t)((c + e) & 3);
            k->s = (int32_t)(3.7 * 1048576.0);
            k->t = (int32_t)(5.2 * 1048576.0);
            k->dsdx = 0x90000;
            k->dtdy = 0x130000;
        }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "layout-cog2-cvg%u", memory);
        Case *k = addRaw(name, mh, ml, ch, cl);
            k->hasCarry = 1;
            k->carry = carries[caseCount % 7];
        k->layout = COG_MIP_LAYOUT + 1;
        k->noDepth = 1;
        k->levels = 3;
        k->environment = environments[memory % 4];
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
        k->s = (int32_t)(1.2 * 1048576.0);
        k->t = (int32_t)(2.9 * 1048576.0);
        k->dsdx = 0xc0000;
        k->dtdy = 0x180000;
    }
}

/* 19ac3f 0c192e10 / 26a004 1f1093ff (the two-cycle mip lerp, then COMBINED * SHADE and
   alpha COMBINED * SHADE; decal depth without update, full coverage, the blender passes, no antialiasing),
   the decal mode of the opened 26a004 151092ff with the second cycle of opa2shade. The game's CI4 mip chain
   of Windy task 29,466 with the mip level field 4 and minimum level 18. The memory depth is the triangle's,
   so the decal test passes. S and T across the wrapped tile, steps across the mip levels, shade colours and
   alphas, the depth window over empty and covered memory, and five memories. */
static void ci4MipCases(void) {
    static const double starts[] = {-6.3, -1.1, 7.6, 30.4, 61.7};
    static const int32_t steps[] = {0, 0x80000, 0x100000, 0x200000, 0x400000, 0x800000, 0x1000000, 0x2000000};
    static const uint32_t shades[] = {0xffffffff, 0x80ff4020, 0x204080c0, 0x00000000, 0xc0a06080};
    static const int offsets[] = {-4096, -2, 0, 2, 4096};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    const uint32_t mh = 0x19ac3f, ml = 0x0c192e10, ch = 0x26a004, cl = 0x1f1093ff;
    const double s0 = layouts[CI4_MIP_LAYOUT].originS, t0 = layouts[CI4_MIP_LAYOUT].originT;
    char name[48];
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
            snprintf(name, sizeof name, "layout-ci4mip-%c%d", axis ? 't' : 's', (int)(starts[i] * 10));
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = CI4_MIP_LAYOUT + 1;
            k->levels = 4;
            k->primitiveLevel = 18u << 8;
            k->shade = 0xffffffff;
            k->depth = packed(k->z);
            int32_t first = (int32_t)((starts[i] + (axis ? t0 : s0)) * 1048576.0);
            int32_t other = (int32_t)((9.3 + (axis ? s0 : t0)) * 1048576.0);
            k->s = axis ? other : first;
            k->t = axis ? first : other;
            k->dsdx = axis ? 0x40000 : 0x100000;
            k->dtdy = axis ? 0x200000 : 0x40000;
        }
    for (unsigned g = 0; g < sizeof steps / sizeof steps[0]; g++) {
        snprintf(name, sizeof name, "layout-ci4mip-g%u", g);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = CI4_MIP_LAYOUT + 1;
        k->levels = 4;
        k->primitiveLevel = 18u << 8;
        k->shade = shades[g % 5];
        k->depth = packed(k->z);
        k->s = (int32_t)((s0 + 3.4) * 1048576.0);
        k->t = (int32_t)((t0 + 11.7) * 1048576.0);
        k->dsdx = k->dtdy = steps[g];
    }
    for (unsigned c = 0; c < sizeof shades / sizeof shades[0]; c++) {
        snprintf(name, sizeof name, "layout-ci4mip-c%u", c);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = CI4_MIP_LAYOUT + 1;
        k->levels = 4;
        k->primitiveLevel = 18u << 8;
        k->shade = shades[c];
        k->depth = packed(k->z);
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->s = (int32_t)((s0 + 20.2) * 1048576.0);
        k->t = (int32_t)((t0 + 40.9) * 1048576.0);
        k->dsdx = 0x90000;
        k->dtdy = 0x130000;
    }
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "layout-ci4mip-m%u-%s%d", covered, far ? "far" : "o", far ? 0 : offsets[o]);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = CI4_MIP_LAYOUT + 1;
            k->levels = 4;
            k->primitiveLevel = 18u << 8;
            k->shade = shades[1 + o % 4];
            k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
            k->s = (int32_t)((s0 + 14.8) * 1048576.0);
            k->t = (int32_t)((t0 + 3.3) * 1048576.0);
            k->dsdx = 0xa0000;
            k->dtdy = 0x150000;
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
}

/* 082caf 00504350 / 121824 ff33ffff (TEXEL0 * SHADE for colour and alpha, noise dither,
   depth compare with image read, the coverage save, the FORCE_BL alpha blend, no antialiasing): the
   particle othermode with the combiner of the opened transparent modes. The game's RGBA16 32 x 64 wrapped
   tile of Barn to Cog Land task 26,105. S and T across the wrap, shade colours and alphas, the depth window
   over empty and covered memory, memory coverage 0 to 7, and noise seeds. */
static void particleTextureCases(void) {
    static const double starts[] = {-6.3, -1.1, 15.6, 30.4, 61.7};
    static const uint32_t shades[] = {0xffffffff, 0x80ff4020, 0x204080c0, 0xffffff00, 0xc0a06080, 0x406080f8};
    static const int offsets[] = {-4096, -2, 0, 2, 4096};
    static const uint32_t seeds[] = {3, 0x12345678, 0xdeadbeef, 0x0001b5e3};
    const uint32_t mh = 0x082caf, ml = 0x00504350, ch = 0x121824, cl = 0xff33ffff;
    char name[48];
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
            snprintf(name, sizeof name, "layout-rgba16w-%c%d", axis ? 't' : 's', (int)(starts[i] * 10));
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = RGBA16_WRAP_LAYOUT + 1;
            k->shade = 0xffffffc0;
            k->seed = 0x2610 + 2 * i + axis;
            int32_t first = (int32_t)(starts[i] * 1048576.0), other = (int32_t)(9.3 * 1048576.0);
            k->s = axis ? other : first;
            k->t = axis ? first : other;
            k->dsdx = axis ? 0x40000 : 0x100000;
            k->dtdy = axis ? 0x200000 : 0x40000;
        }
    for (unsigned c = 0; c < sizeof shades / sizeof shades[0]; c++) {
        snprintf(name, sizeof name, "layout-rgba16w-c%u", c);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = RGBA16_WRAP_LAYOUT + 1;
        k->shade = shades[c];
        k->seed = seeds[c % 4];
        k->s = (int32_t)(3.7 * 1048576.0);
        k->t = (int32_t)(25.2 * 1048576.0);
        k->dsdx = 0x90000;
        k->dtdy = 0x130000;
    }
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "layout-rgba16w-m%u-%s%d", covered, far ? "far" : "o", far ? 0 : offsets[o]);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = RGBA16_WRAP_LAYOUT + 1;
            k->shade = shades[o % 6];
            k->seed = 0x2620 + 8 * covered + o;
            k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
            k->s = (int32_t)(14.8 * 1048576.0);
            k->t = (int32_t)(3.3 * 1048576.0);
            k->dsdx = 0xa0000;
            k->dtdy = 0x150000;
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "layout-rgba16w-cvg%u", memory);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = RGBA16_WRAP_LAYOUT + 1;
        k->shade = shades[memory % 6];
        k->seed = 0x2630 + memory;
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
        k->depth = packed(k->z + 2);
        k->s = (int32_t)(0.4 * 1048576.0);
        k->t = (int32_t)(43.9 * 1048576.0);
        k->dsdx = 0x60000;
        k->dtdy = 0xc0000;
    }
}

/* The actor quad (model_drawActorQuad, Windy to Barn Boys task 8,057): 082c3f 00552230 / 127e24 fffff9fc
   (G_CC_MODULATEI: TEXEL0 * SHADE, alpha TEXEL0; opaque depth with compare and update, full coverage, alpha
   from coverage, the coverage blend without FORCE_BL, magic square RGB dither, alpha dither off), the
   othermode of the opened opa1glow and opa1shadecd. The game's RGBA16 32 x 16 clamped tile of the task. S and
   T across both clamp edges, shade colours and alphas, the depth window over empty and covered memory, and
   memory coverage 0 to 7. */
static void actorQuadCases(void) {
    static const double starts[] = {-6.3, -1.1, 0.4, 7.6, 15.3, 28.6, 33.4};
    static const uint32_t shades[] = {0xffffffff, 0x80ff4020, 0x204080c0, 0x00000000, 0xc0a06000, 0x406080f8};
    static const int offsets[] = {-4096, -2, 0, 2, 4096};
    const uint32_t mh = 0x082c3f, ml = 0x00552230, ch = 0x127e24, cl = 0xfffff9fc;
    const double s0 = layouts[RGBA16_QUAD_LAYOUT].originS, t0 = layouts[RGBA16_QUAD_LAYOUT].originT;
    char name[48];
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
            snprintf(name, sizeof name, "layout-quad-%c%d", axis ? 't' : 's', (int)(starts[i] * 10));
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = RGBA16_QUAD_LAYOUT + 1;
            k->shade = 0xffffffff;
            int32_t first = (int32_t)((starts[i] + (axis ? t0 : s0)) * 1048576.0);
            int32_t other = (int32_t)((5.3 + (axis ? s0 : t0)) * 1048576.0);
            k->s = axis ? other : first;
            k->t = axis ? first : other;
            k->dsdx = axis ? 0x40000 : 0x140000;
            k->dtdy = axis ? 0x180000 : 0x40000;
        }
    for (unsigned c = 0; c < sizeof shades / sizeof shades[0]; c++) {
        snprintf(name, sizeof name, "layout-quad-c%u", c);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = RGBA16_QUAD_LAYOUT + 1;
        k->shade = shades[c];
        k->s = (int32_t)((s0 + 3.7) * 1048576.0);
        k->t = (int32_t)((t0 + 2.2) * 1048576.0);
        k->dsdx = 0x90000;
        k->dtdy = 0xa0000;
    }
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "layout-quad-m%u-%s%d", covered, far ? "far" : "o", far ? 0 : offsets[o]);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = RGBA16_QUAD_LAYOUT + 1;
            k->shade = shades[o % 6];
            k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
            k->s = (int32_t)((s0 + 14.8) * 1048576.0);
            k->t = (int32_t)((t0 + 3.3) * 1048576.0);
            k->dsdx = 0xa0000;
            k->dtdy = 0x90000;
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "layout-quad-cvg%u", memory);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = RGBA16_QUAD_LAYOUT + 1;
        k->shade = shades[memory % 6];
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
        k->depth = memory & 1 ? 0xfffc : packed(k->z + 4096);
        k->s = (int32_t)((s0 + 20.4) * 1048576.0);
        k->t = (int32_t)((t0 + 9.9) * 1048576.0);
        k->dsdx = 0x60000;
        k->dtdy = 0x80000;
    }
}

/* 182caf 0c192078 and 182caf 0c1849d8 / 1219ff ff17fe3f (TEXEL0 * SHADE in the first cycle,
   COMBINED and alpha COMBINED * ENVIRONMENT in the second; noise RGB and alpha dither in two cycles; opaque
   depth, and antialiased translucent depth), the modes of the opened ovf2envnoise and ovfxlu2envnoise without
   the TLUT bit, with the game's RGBA32 32 x 32 wrapped tile of Windy tasks 23,668 and 23,717. S and T across
   the wrap, noise seeds over the same triangle, shade and environment colours over five memories, the depth
   window over empty and partly covered memory, memory coverage 0 to 7, and the span order and the scissor
   (right-major, across the right scissor and across the left scissor). The hash holds the noise state after
   the draw, so it checks the trailing pixel that each span of a two-cycle draw clocks. */
static void rgba32NoiseSet(const char *prefix, uint32_t mh, uint32_t ml, uint32_t ch, uint32_t cl, unsigned salt,
                           unsigned layout);

static void rgba32NoiseCases(void) {
    static const struct { uint32_t ml; const char *name; } modes[] = {{0x0c192078, "layout-rgba32n-opa"},
                                                                       {0x0c1849d8, "layout-rgba32n-xlu"}};
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++)
        rgba32NoiseSet(modes[m].name, 0x182caf, modes[m].ml, 0x1219ff, 0xff17fe3f, 0x2a00 + 0x100 * m,
                       RGBA32_NOISE_LAYOUT);
}

/* The cases of rgba32NoiseCases for one mode over one layout: the case names start with prefix, and salt picks the
   seeds. */
static void rgba32NoiseSet(const char *prefix, uint32_t mh, uint32_t ml, uint32_t ch, uint32_t cl, unsigned salt,
                           unsigned layout) {
    static const double starts[] = {-6.3, -1.1, 15.6, 30.4, 61.7};
    static const uint32_t seeds[] = {3, 0, 0xffffffff, 0x12345678, 0x9e3779b9, 0xdeadbeef, 0x00010000, 0x5a5a5a5a};
    static const uint32_t shades[] = {0xffffffff, 0x80ff4020, 0x204080c0, 0xffffff00, 0xc0a06080};
    static const uint32_t environments[] = {0xffffffff, 0x24b46a5f, 0xffffff80, 0x80c0ff20, 0x000000c0};
    static const int offsets[] = {-4096, -2, 0, 2, 4096};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    const double s0 = layouts[layout].originS, t0 = layouts[layout].originT;
    char name[48];
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
            snprintf(name, sizeof name, "%s-%c%d", prefix, axis ? 't' : 's', (int)(starts[i] * 10));
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = layout + 1;
            k->shade = 0xffffffc0;
            k->seed = salt + 2 * i + axis;
            int32_t first = (int32_t)((starts[i] + (axis ? t0 : s0)) * 1048576.0);
            int32_t other = (int32_t)((9.3 + (axis ? s0 : t0)) * 1048576.0);
            k->s = axis ? other : first;
            k->t = axis ? first : other;
            k->dsdx = axis ? 0x40000 : 0x100000;
            k->dtdy = axis ? 0x200000 : 0x40000;
        }
    for (unsigned i = 0; i < sizeof seeds / sizeof seeds[0]; i++) {
        snprintf(name, sizeof name, "%s-seed%u", prefix, i);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = layout + 1;
        k->shade = 0xffffff80;
        k->seed = seeds[i];
        k->s = (int32_t)((s0 + 3.7) * 1048576.0);
        k->t = (int32_t)((t0 + 6.2) * 1048576.0);
        k->dsdx = 0x90000;
        k->dtdy = 0x130000;
    }
    for (unsigned c = 0; c < sizeof shades / sizeof shades[0]; c++) {
        snprintf(name, sizeof name, "%s-c%u", prefix, c);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = layout + 1;
        k->shade = shades[c];
        k->environment = environments[c];
        k->seed = salt + 0x10 + c;
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = packed(k->z);
        k->s = (int32_t)((s0 + 20.2) * 1048576.0);
        k->t = (int32_t)((t0 + 12.9) * 1048576.0);
        k->dsdx = 0x90000;
        k->dtdy = 0x130000;
    }
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "%s-m%u-%s%d", prefix, covered, far ? "far" : "o",
                     far ? 0 : offsets[o]);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = layout + 1;
            k->shade = shades[1 + o % 4];
            k->seed = salt + 0x20 + 8 * covered + o;
            k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
            k->s = (int32_t)((s0 + 14.8) * 1048576.0);
            k->t = (int32_t)((t0 + 3.3) * 1048576.0);
            k->dsdx = 0xa0000;
            k->dtdy = 0x150000;
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "%s-cvg%u", prefix, memory);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = layout + 1;
        k->shade = shades[memory % 5];
        k->seed = salt + 0x40 + memory;
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
        k->depth = packed(k->z);
        k->s = (int32_t)((s0 + 0.4) * 1048576.0);
        k->t = (int32_t)((t0 + 23.9) * 1048576.0);
        k->dsdx = 0x60000;
        k->dtdy = 0xc0000;
    }
    for (unsigned g = 1; g <= 3; g++)
        for (unsigned i = 0; i < 2; i++) {
            snprintf(name, sizeof name, "%s-geo%u-%u", prefix, g, i);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = layout + 1;
            k->geometry = g;
            k->shade = shades[g];
            k->seed = seeds[2 * g + i];
            k->depth = packed(k->z);
            if (i) {
                k->coverage = 1;
                k->color &= ~1u;
            }
            k->s = (int32_t)((s0 + 2.6) * 1048576.0);
            k->t = (int32_t)((t0 + 9.3) * 1048576.0);
            k->dsdx = 0x70000;
            k->dtdy = 0xd0000;
        }
}

/* 082c3f 00504a50 / 127e24 55fdf8fc ((TEXEL0 - ENVIRONMENT) * SHADE + PRIMITIVE, alpha from the
   combiner's alpha selectors; translucent depth, full coverage, the FORCE_BL alpha blend, magic square, no alpha
   dither), the othermode of xlu1shadecd with the combiner of opa1lerp: the game's I8 32 x 64 clamped tile of
   Windy task 24,852. S and T across the tile and its clamped edges, shade, environment and primitive colours over
   five memories, the depth window over empty and covered memory, and memory coverage 0 to 7. */
static void i8LerpCases(void) {
    static const double starts[] = {-3.3, 0.6, 14.2, 30.7, 61.4};
    static const uint32_t shades[] = {0xffffffff, 0x80ff4020, 0x204080c0, 0xffffff00, 0xc0a06080};
    static const uint32_t environments[] = {0x24b46a5f, 0x00000000, 0xffffffff, 0x80c0ff20, 0x40404080};
    static const uint32_t primitives[] = {0xc8641eff, 0x00000000, 0x20406080, 0xffffff40, 0x8080c0c0};
    static const int offsets[] = {-4096, -2, 0, 2, 4096};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    const uint32_t mh = 0x082c3f, ml = 0x00504a50, ch = 0x127e24, cl = 0x55fdf8fc;
    const double s0 = layouts[I8_CLAMP_LAYOUT].originS, t0 = layouts[I8_CLAMP_LAYOUT].originT;
    char name[48];
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
            snprintf(name, sizeof name, "layout-i8lerp-%c%d", axis ? 't' : 's', (int)(starts[i] * 10));
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = I8_CLAMP_LAYOUT + 1;
            k->shade = 0xffffffc0;
            int32_t first = (int32_t)((starts[i] + (axis ? t0 : s0)) * 1048576.0);
            int32_t other = (int32_t)((9.3 + (axis ? s0 : t0)) * 1048576.0);
            k->s = axis ? other : first;
            k->t = axis ? first : other;
            k->dsdx = axis ? 0x40000 : 0x100000;
            k->dtdy = axis ? 0x200000 : 0x40000;
        }
    for (unsigned c = 0; c < sizeof shades / sizeof shades[0]; c++)
        for (unsigned m = 0; m < sizeof colors / sizeof colors[0]; m++) {
            snprintf(name, sizeof name, "layout-i8lerp-c%u-mem%u", c, m);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = I8_CLAMP_LAYOUT + 1;
            k->shade = shades[c];
            k->environment = environments[(c + m) % 5];
            k->primitive = primitives[(c + 2 * m) % 5];
            k->color = colors[m];
            k->coverage = (uint8_t)((c + m) & 3);
            k->s = (int32_t)((s0 + 20.2) * 1048576.0);
            k->t = (int32_t)((t0 + 40.9) * 1048576.0);
            k->dsdx = 0x90000;
            k->dtdy = 0x130000;
        }
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "layout-i8lerp-m%u-%s%d", covered, far ? "far" : "o", far ? 0 : offsets[o]);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = I8_CLAMP_LAYOUT + 1;
            k->shade = shades[o % 5];
            k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
            k->s = (int32_t)((s0 + 14.8) * 1048576.0);
            k->t = (int32_t)((t0 + 3.3) * 1048576.0);
            k->dsdx = 0xa0000;
            k->dtdy = 0x150000;
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "layout-i8lerp-cvg%u", memory);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = I8_CLAMP_LAYOUT + 1;
        k->shade = shades[memory % 5];
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
        k->s = (int32_t)((s0 + 0.4) * 1048576.0);
        k->t = (int32_t)((t0 + 23.9) * 1048576.0);
        k->dsdx = 0x60000;
        k->dtdy = 0xc0000;
    }
}

/* The layout cases of the CI tiles read with the TLUT off and of the
   LOADTILE layouts, as layoutCases, with the starts relative to the tile's
   origin. The CI tiles are drawn in TEXEL0 * SHADE and in the game's mode,
   whose combiner reads no texel; the LOADTILE layouts in TEXEL0 * SHADE. */
static void tileLayoutCases(void) {
    static const struct { uint32_t mh, ml, ch, cl; const char *name; } modes[] = {
        {0x082c3f, 0x00552078, 0x121824, 0xff33ffff, "tex"},
        {0x182c3f, 0x04d12078, 0xfffe8f, 0xf517f8ff, "fog"},
    };
    static const double starts[] = {-6.3, -1.1, 23.6, 55.3, 60.6, 119.7, 1000.4, -1000.6};
    char name[48];
    for (unsigned l = FIRST_CI_LAYOUT; l < LAYOUT_COUNT; l++)
        for (unsigned m = 0; m < (l < FIRST_LOAD_TILE_LAYOUT ? 2u : 1u); m++)
            for (unsigned axis = 0; axis < 2; axis++)
                for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
                    snprintf(name, sizeof name, "layout-%s-%s-%c%d", layouts[l].name, modes[m].name, axis ? 't' : 's',
                             (int)(starts[i] * 10));
                    Case *k = addRaw(name, modes[m].mh, modes[m].ml, modes[m].ch, modes[m].cl);
                    k->layout = l + 1;
                    k->shade = 0xffffffff;
                    if (m == 1) {
                        k->shade = 0x9c5a31c0;
                        k->k5 = 0x7a;
                    }
                    double s0 = layouts[l].originS, t0 = layouts[l].originT;
                    int32_t start = (int32_t)((starts[i] + (axis ? t0 : s0)) * 1048576.0);
                    int32_t middle = (int32_t)((20 + (axis ? s0 : t0)) * 1048576.0) + 0x48000;
                    k->s = axis ? middle : start;
                    k->t = axis ? start : middle;
                    k->dsdx = axis ? 0x40000 : 0x140000;
                    k->dtdy = axis ? 0x280000 : 0x80000;
                }
}

/* The last combiner cycle beyond 0 to 255: (PRIMITIVE - ENVIRONMENT) *
   SHADE + ONE (0 to 510) and + 0 (-255 to 255), in RGB with alpha 1 and
   the pass blender, and in alpha with colour 1 and the FORCE_BL alpha blend
   over memory. One cycle, and two cycles with the test in the second. The
   four value sets reach 0x100 to 0x17f, 0x180 to 0x1fe, -128 to -1 and
   below -128 in different channels. The gate rejects these modes, so the
   24 measured cases (one cycle, and RGB in two cycles) draw through the
   development gate, which pins the 9-bit rule of combine(). Alpha in the
   second of two cycles is not measured: those 8 cases stay pending. */
static void lastCycleCases(void) {
    static const uint32_t values[4][3] = {
        {0xffc0a0ff, 0x00204000, 0xffffffff}, {0x40608000, 0x80808040, 0xffffffff},
        {0x00000000, 0xff90a0ff, 0xffffffff}, {0xc0b0a0c0, 0x40404040, 0x80808080},
    };
    uint32_t alphaBlend = blender(IN, IN_A, MEM, ONE_MA, IN, IN_A, MEM, ONE_MA) | 0x4000 | 0x40 | 0x200;
    char name[48];
    for (unsigned cycles = 1; cycles <= 2; cycles++)
        for (unsigned alpha = 0; alpha < 2; alpha++)
            for (unsigned d = 0; d < 2; d++)
                for (unsigned v = 0; v < 4; v++) {
                    Cycle t = {C_ZERO_A, C_ZERO_A, C_ZERO_C, C_ONE, A_ZERO, A_ZERO, A_ZERO, A_ONE};
                    if (alpha) {
                        t.aa = A_PRIMITIVE;
                        t.ab = A_ENVIRONMENT;
                        t.ac = A_SHADE;
                        t.ad = d ? A_ONE : A_ZERO;
                    } else {
                        t.a = C_PRIMITIVE;
                        t.b = C_ENVIRONMENT;
                        t.c = C_SHADE;
                        t.d = d ? C_ONE : C_ZERO_D;
                    }
                    snprintf(name, sizeof name, "lastcyc-%uc-%s-d%u-v%u", cycles, alpha ? "a" : "rgb", d, v);
                    Case *k = add(name, cycles == 2 ? TWO_CYCLE : ONE_CYCLE, alpha ? alphaBlend : PASS_LOW,
                                  cycles == 2 ? passColor : t, t);
                    k->primitive = values[v][0];
                    k->environment = values[v][1];
                    k->shade = values[v][2];
                    k->development = cycles == 1 || !alpha;
                }
}

typedef struct { uint32_t mh, ml, ch, cl; const char *name; } UntexturedMode;

static void untexturedMode(const UntexturedMode *mode);

/* The shade and depth packet (0xcd, 28 words) in more modes: two cycles
   with noise dither, SHADE, then alpha SHADE * ENVIRONMENT, the blender
   passes IN in the first cycle and blends with memory by alpha in the second
   (FORCE_BL), translucent depth, full coverage (Barn checkpoint task 1,570
   and Cog Land task 12,740); and the antialiased form of xlu1shade. The depth window over empty and partly covered memory, three
   depth gradients, shade alpha 0 to 255 with three environment alphas,
   memory coverage 0 to 7, five memory colours and depths, and three noise
   seeds. */
static void untexturedTwoCycleCases(void) {
    static const UntexturedMode modes[] = {
        {0x182caf, 0x0c184a50, 0xffffff, 0xff96793f, "xlu2shadenz"},
        /* One cycle, antialiased translucent depth, wrap coverage, colour on
           coverage, the shade combiner of xlu1shade (Windy task 5,739) */
        {0x08ac3f, 0x005049d8, 0x457e8a, 0x55fdf8fc, "aaxlu1shadecd"},
    };
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) untexturedMode(&modes[i]);
}

/* The sweep of one mode of untexturedTwoCycleCases. */
static void untexturedMode(const UntexturedMode *mode) {
    static const int offsets[] = {-4096, -2, 0, 2, 4096};
    static const unsigned alphas[] = {0, 0x40, 0x80, 0xc0, 0xff}, environments[] = {0, 0x5f, 0xff};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const uint32_t seeds[] = {0x1234567, 0x9e3779b9, 0xfffffffe};
    char name[48];
    for (unsigned covered = 0; covered < 2; covered++) {
        for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "open-%s-m%u-%s%d", mode->name, covered, far ? "far" : "o",
                     far ? 0 : offsets[o]);
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            k->untextured = 1;
            k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    }
    for (unsigned v = 0; v < 3; v++) {
        snprintf(name, sizeof name, "open-%s-zgrad%u", mode->name, v);
        Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
        k->untextured = 1;
        if (v == 1) {
            k->dzdx = 0xffedcbaa;
            k->dzdy = 0xfdcba988;
        } else {
            k->z = 0x2c000;
            k->dzdx = 0x00123456;
            k->dzdy = 0x02345678;
        }
        if (v == 2) {
            k->depth = packed(0x2c000 + 4 * 0x11a2);
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++)
        for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++) {
            snprintf(name, sizeof name, "open-%s-a%u-e%u", mode->name, alphas[a], environments[e]);
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            k->untextured = 1;
            k->shade = (k->shade & ~255u) | alphas[a];
            k->environment = (k->environment & ~255u) | environments[e];
        }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "open-%s-cvg%u", mode->name, memory);
        Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
        k->untextured = 1;
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-%s-mem%u", mode->name, c);
        Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
        k->untextured = 1;
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(0x1234 * (c + 1)) & ~3u;
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned n = 0; n < sizeof seeds / sizeof seeds[0]; n++) {
        snprintf(name, sizeof name, "open-%s-seed%u", mode->name, n);
        Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
        k->untextured = 1;
        k->seed = seeds[n];
    }
}

/* The decal mode aadecal2fog of openedCases at the triangle's own depth,
   where its depth test passes: shade alpha 0 to 255 over empty and partly
   covered memory, texel alpha 0 in tile 0, in tile 1 and in both, the level
   fields 1 and 4 (TEXEL1 from the next tile), the primitive, environment and
   shade values of overflowCases, three fog colours and five memory colours. */
static void decalFogCases(void) {
    static const struct { uint32_t mh, ml, ch, cl; const char *name; } mode = {
        0x19ac3f, 0x04d04dd8, 0x269880, 0x1514feff, "aadecal2fog"};
    static const unsigned alphas[] = {0, 0x40, 0x80, 0xc0, 0xff}, levelFields[] = {1, 4};
    static const uint32_t fogs[] = {0x00000000, 0xffffffff, 0x80c04020};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    char name[48];
    for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-%s-z-a%u-m%u", mode.name, alphas[a], covered);
            Case *k = addRaw(name, mode.mh, mode.ml, mode.ch, mode.cl);
            k->depth = packed(k->z);
            k->shade = (k->shade & ~255u) | alphas[a];
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned tiles = 1; tiles < 4; tiles++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-%s-z-alpha%u-m%u", mode.name, tiles, covered);
            Case *k = addRaw(name, mode.mh, mode.ml, mode.ch, mode.cl);
            k->depth = packed(k->z);
            for (unsigned t = 0; t < 2; t++)
                if (tiles >> t & 1) k->texels[t] &= (uint16_t)~1u;
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned l = 0; l < 2; l++) {
        snprintf(name, sizeof name, "open-%s-z-lv%u", mode.name, levelFields[l]);
        Case *k = addRaw(name, mode.mh, mode.ml, mode.ch, mode.cl);
        k->depth = packed(k->z);
        k->levels = levelFields[l];
    }
    for (unsigned v = 0; v < 8; v++) {
        snprintf(name, sizeof name, "open-%s-z-v%u", mode.name, v);
        Case *k = addRaw(name, mode.mh, mode.ml, mode.ch, mode.cl);
        k->depth = packed(k->z);
        k->primitive = overflowValues[v][0];
        k->environment = overflowValues[v][1];
        k->shade = overflowValues[v][2];
    }
    for (unsigned f = 0; f < sizeof fogs / sizeof fogs[0]; f++) {
        snprintf(name, sizeof name, "open-%s-z-fog%u", mode.name, f);
        Case *k = addRaw(name, mode.mh, mode.ml, mode.ch, mode.cl);
        k->depth = packed(k->z);
        k->fog = fogs[f];
    }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-%s-z-mem%u", mode.name, c);
        Case *k = addRaw(name, mode.mh, mode.ml, mode.ch, mode.cl);
        k->depth = packed(k->z);
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->delta = (uint8_t)(c & 3);
    }
}

/* The 8-bit colour image of the shadow (picture_shadow.c). The three modes
   that the attract run measured are controls: the silhouette and the mip
   shadow (0xce, 40 words) and the untextured shadow (0xcc, 24 words). The
   fourth mode is the K5 combiner of fogOpaque in the silhouette's othermode
   (Windy to Barn Boys task 2,882): the fog blend, then IN, no antialiasing.
   The game's registers are fog 0x00000001 (fog weight 0), primitive 0,
   environment 0x000000ff and K5 255. The cases sweep the fog weight around
   8, fog colours, memory bytes and, for K5, combiner results beyond 0 to 255.
   fog7 (fog red 0, fog alpha 7) is the largest fog alpha of weight 0. */
static void shadow8Cases(void) {
    static const struct { uint32_t mh, ml, ch, cl; const char *name; int shadeOnly; } modes[] = {
        {0x182c3f, 0x07c24000, 0xff9880, 0xf514feff, "sil", 0},
        {0x182c3f, 0x07c24000, 0x26a080, 0x151492ff, "mip", 0},
        {0x082c3f, 0x00000000, 0xffe9ff, 0xffd21f0f, "unt", 1},
        {0x182c3f, 0x07c24000, 0xfffe8f, 0xf517f8ff, "k5", 0},
    };
    static const uint32_t fogs[] = {0x00000001, 0x00000000, 0x80c04007, 0x80c04008, 0x5a28d290, 0x804020ff,
                                    0xffffffff, 0x00c04007};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0x00ff};
    /* Primitive, environment, shade and K5 for the K5 combiner
       (SHADE - ENVIRONMENT) * K5 + PRIMITIVE: the game's, then results
       below 0 and above 255 in red and green. */
    static const uint32_t k5Values[][4] = {
        {0x00000000, 0x000000ff, 0x315a879c, 0xff},
        {0x00000000, 0x000000ff, 0xffffffff, 0xff},
        {0x00000000, 0xff40ffff, 0x10f0809c, 0xff},
        {0xc8641eff, 0x24b46a5f, 0x315a879c, 0x6c},
        {0x80808000, 0x40c08000, 0xc040809c, 0xff},
        {0x80808000, 0x40c08000, 0xc040809c, 0x1ab},
        {0xff00ff00, 0x00000000, 0x80808080, 0x1ff},
        {0x20e01000, 0xf0100000, 0x10f08080, 0x100},
    };
    char name[48];
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        for (unsigned f = 0; f < sizeof fogs / sizeof fogs[0]; f++)
            for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
                snprintf(name, sizeof name, "shadow8-%s-fog%u-mem%u", modes[i].name, f, c);
                Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
                k->target8 = 1;
                k->noDepth = !modes[i].shadeOnly;
                k->shadeOnly = modes[i].shadeOnly;
                k->fog = fogs[f];
                k->color = colors[c];
                if (i == 3) {
                    k->primitive = k5Values[0][0];
                    k->environment = k5Values[0][1];
                    k->k5 = k5Values[0][3];
                }
            }
    }
    for (unsigned v = 0; v < sizeof k5Values / sizeof k5Values[0]; v++)
        for (unsigned f = 0; f < 3; f++) {
            static const uint32_t k5Fogs[] = {0x00000001, 0x804020ff, 0x80c04090};
            snprintf(name, sizeof name, "shadow8-k5-v%u-fog%u", v, f);
            Case *k = addRaw(name, modes[3].mh, modes[3].ml, modes[3].ch, modes[3].cl);
            k->target8 = 1;
            k->noDepth = 1;
            k->fog = k5Fogs[f];
            k->primitive = k5Values[v][0];
            k->environment = k5Values[v][1];
            k->shade = k5Values[v][2];
            k->k5 = k5Values[v][3];
        }
}

/* The shade packet (0xcc, 24 words) in one cycle: SHADE, alpha SHADE, the
   FORCE_BL alpha blend, full coverage, no antialiasing, no depth (Cog Land
   task 9,126). Shade alpha 0 to 255, memory coverage 0 to 7 and five memory
   colours. */
static void shadeOnlyCases(void) {
    static const struct { uint32_t mh, ml, ch, cl; const char *name; } mode = {
        0x082c3f, 0x00504240, 0xffffff, 0xfffe793c, "xlu1shadecc"};
    static const unsigned alphas[] = {0, 0x08, 0x40, 0x80, 0xc0, 0xf8, 0xff};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const uint32_t shades[] = {0xffffff80, 0x00000080, 0x0718f980};
    char name[48];
    for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++) {
        snprintf(name, sizeof name, "open-%s-a%u", mode.name, alphas[a]);
        Case *k = addRaw(name, mode.mh, mode.ml, mode.ch, mode.cl);
        k->shadeOnly = 1;
        k->shade = (k->shade & ~255u) | alphas[a];
    }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "open-%s-cvg%u", mode.name, memory);
        Case *k = addRaw(name, mode.mh, mode.ml, mode.ch, mode.cl);
        k->shadeOnly = 1;
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-%s-mem%u", mode.name, c);
        Case *k = addRaw(name, mode.mh, mode.ml, mode.ch, mode.cl);
        k->shadeOnly = 1;
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(0x1234 * (c + 1)) & ~3u;
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned v = 0; v < sizeof shades / sizeof shades[0]; v++) {
        snprintf(name, sizeof name, "open-%s-shade%u", mode.name, v);
        Case *k = addRaw(name, mode.mh, mode.ml, mode.ch, mode.cl);
        k->shadeOnly = 1;
        k->shade = shades[v];
    }
}

/* 182caf 0c192078 / ffffff ff96793f, the shade and depth packet (0xcd, 28 words) in two cycles
   with noise RGB and alpha dither, SHADE and alpha SHADE * ENVIRONMENT (the combiner of xlu2shadenz), and the
   antialiased opaque depth othermode of set r (layout-rgba32n-opa): Windy to Barn Boys task 8,058. The depth
   window over empty and covered memory, depth gradients, shade alpha against environment alpha, memory coverage 0
   to 7, five memories, eight noise seeds, and the span order and both scissors (two-cycle noise: one trailing
   clocked pixel per span). */
static void opaTwoCycleShadeCases(void) {
    /* The second mode (the cases "open-aaxlu2shadenz-*"): the antialiased translucent depth othermode of set r
       (layout-rgba32n-xlu), Windy to Barn Boys task 8,066. */
    static const struct { uint32_t ml; const char *name; } modes[] = {{0x0c192078, "opa2shadenz"},
                                                                      {0x0c1849d8, "aaxlu2shadenz"}};
    const uint32_t mh = 0x182caf, ch = 0xffffff, cl = 0xff96793f;
    static const int offsets[] = {-4096, -2, 0, 2, 4096};
    static const unsigned alphas[] = {0, 0x40, 0x80, 0xc0, 0xff}, environments[] = {0, 0x5f, 0xff};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const uint32_t seeds[] = {3, 0, 0xffffffff, 0x12345678, 0x9e3779b9, 0xdeadbeef, 0x00010000, 0x5a5a5a5a};
    static const uint32_t shades[] = {0xffffffff, 0x80ff4020, 0x204080c0, 0xffffff00, 0xc0a06080};
    char name[48];
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++) {
        const uint32_t ml = modes[m].ml, salt = 0x2c00 + 0x100 * m;
        for (unsigned covered = 0; covered < 2; covered++)
            for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
                int far = o == sizeof offsets / sizeof offsets[0];
                snprintf(name, sizeof name, "open-%s-m%u-%s%d", modes[m].name, covered, far ? "far" : "o", far ? 0 : offsets[o]);
                Case *k = addRaw(name, mh, ml, ch, cl);
                k->untextured = 1;
                k->seed = salt + 8 * covered + o;
                k->shade = shades[1 + o % 4];
                k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
                if (covered) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
        for (unsigned v = 0; v < 3; v++) {
            snprintf(name, sizeof name, "open-%s-zgrad%u", modes[m].name, v);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->untextured = 1;
            k->seed = salt + 0x20 + v;
            if (v == 1) {
                k->dzdx = 0xffedcbaa;
                k->dzdy = 0xfdcba988;
            } else {
                k->z = 0x2c000;
                k->dzdx = 0x00123456;
                k->dzdy = 0x02345678;
            }
            if (v == 2) {
                k->depth = packed(0x2c000 + 4 * 0x11a2);
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
        for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++)
            for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++) {
                snprintf(name, sizeof name, "open-%s-a%u-e%u", modes[m].name, alphas[a], environments[e]);
                Case *k = addRaw(name, mh, ml, ch, cl);
                k->untextured = 1;
                k->seed = salt + 0x30 + 3 * a + e;
                k->shade = (k->shade & ~255u) | alphas[a];
                k->environment = (k->environment & ~255u) | environments[e];
            }
        for (unsigned memory = 0; memory < 8; memory++) {
            snprintf(name, sizeof name, "open-%s-cvg%u", modes[m].name, memory);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->untextured = 1;
            k->seed = salt + 0x50 + memory;
            k->shade = shades[memory % 5];
            k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
            k->coverage = (uint8_t)(memory & 3);
            k->depth = packed(k->z);
        }
        for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
            snprintf(name, sizeof name, "open-%s-mem%u", modes[m].name, c);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->untextured = 1;
            k->seed = salt + 0x60 + c;
            k->color = colors[c];
            k->coverage = (uint8_t)(c & 3);
            k->depth = (uint16_t)(0x1234 * (c + 1)) & ~3u;
            k->delta = (uint8_t)(c & 3);
        }
        for (unsigned n = 0; n < sizeof seeds / sizeof seeds[0]; n++) {
            snprintf(name, sizeof name, "open-%s-seed%u", modes[m].name, n);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->untextured = 1;
            k->shade = shades[n % 5];
            k->seed = seeds[n];
        }
        for (unsigned g = 1; g <= 3; g++)
            for (unsigned i = 0; i < 2; i++) {
                snprintf(name, sizeof name, "open-%s-geo%u-%u", modes[m].name, g, i);
                Case *k = addRaw(name, mh, ml, ch, cl);
                k->untextured = 1;
                k->geometry = g;
                k->shade = shades[g];
                k->seed = seeds[2 * g + i];
                k->depth = packed(k->z);
                if (i) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
    }
}

/* The modes of the stopped picture tasks of the seven campaign segments that the pipeline
   already draws, each with the sweep of openedMode and, after it, fog colours, memory colours, depth gradients,
   noise seeds (each case of a noisy mode has its own seed), and the span order and the scissors (geometry 1 to
   3). Last in build(), so no earlier case has a new predecessor. */
typedef struct {
    OpenedMode mode;
    int noisy, fogs;
} ElevenMode;

static const ElevenMode elevenModes[] = {
    /* TEXEL0, alpha TEXEL0 * SHADE, then (SHADE - ENVIRONMENT) * COMBINED + PRIMITIVE, alpha COMBINED *
       ENVIRONMENT; the fog blend, then the alpha blend; antialiased translucent depth with depth update, wrap
       coverage, colour on coverage (Windy to Barn Boys task 25,513 and on). */
    {{0x18ac3f, 0x04d049f8, 0xff9880, 0xf514feff, "aaxlu2fogzu", 0, 1, 1, 1, 0, 1}, 0, 1},
    /* TEXEL0, alpha TEXEL0 (G_CC_DECALRGBA; the name says shade, wrongly), noise, translucent depth, full coverage
       (Windy to Barn Boys task 3,367). */
    {{0x082caf, 0x00504a50, 0xffffff, 0xfffcf279, "xlu1shadenoise", 0, 0, 0, 0, 0, 1}, 1, 0},
    /* TEXEL0 * SHADE, alpha TEXEL0 * SHADE, magic square and pattern dither, translucent depth, the coverage
       save (Windy to Barn Boys task 2,751). */
    {{0x082c0f, 0x00504b50, 0x121824, 0xff33ffff, "xlu1savepat", 0, 1, 0, 0, 0, 1}, 0, 0},
    /* (TEXEL0 - ENVIRONMENT) * SHADE, alpha TEXEL0 * ENVIRONMENT, noise, antialiased translucent depth, wrap
       coverage, colour on coverage (Windy to Barn Boys task 29,376). */
    {{0x082caf, 0x005049d8, 0x121a24, 0xff37ffff, "aaxlu1texenv", 0, 1, 1, 0, 0, 1}, 1, 0},
    /* The combiner of cvga2noise in the antialiased translucent depth othermode (Windy to Barn Boys task
       8,066). */
    {{0x18acaf, 0x0c1849d8, 0x127fff, 0xff17f23f, "aaxlu2cvganoise", 0, 1, 1, 0, 0, 1}, 1, 0},
    /* TEXEL0, alpha TEXEL0 (G_CC_DECALRGBA; the name says shade, wrongly), magic square and pattern dither, the IN
       blend, antialiased opaque depth, coverage times alpha, alpha from coverage (Windy to Barn Boys task 18,673). */
    {{0x082c0f, 0x0f0a3238, 0xffffff, 0xfffcf279, "cut1shade", 0, 0, 1, 0, 0, 1}, 0, 0},
    /* The two-cycle mip of alphaMips with alpha SHADE * ENVIRONMENT in the second cycle, noise, antialiased
       opaque depth (Barn to Cog Land task 27,868). */
    {{0x19acaf, 0x0c192078, 0x26a004, 0x1f9493ff, "opa2mipshadenoise", 0, 1, 1, 0, 0, 1}, 1, 0},
};
static const uint32_t elevenFogs[] = {0x00000000, 0xffffffff, 0x80c04020, 0x5a28d200, 0x204080ff};

/* The sweep of one mode of elevenCases. The salt index m keeps the noise seeds of each mode apart. */
static void elevenMode(const ElevenMode *entry, unsigned m) {
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const uint32_t seeds[] = {3, 0, 0xffffffff, 0x12345678, 0x9e3779b9, 0xdeadbeef, 0x00010000, 0x5a5a5a5a};
    char name[48];
    const OpenedMode *mode = &entry->mode;
    const unsigned first = caseCount;
    openedMode(mode);
    for (unsigned f = 0; entry->fogs && f < sizeof elevenFogs / sizeof elevenFogs[0]; f++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-%s-fog%u-m%u", mode->name, f, covered);
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            k->fog = elevenFogs[f];
            k->depth = packed(k->z);
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-%s-mem%u", mode->name, c);
        Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(0x1234 * (c + 1)) & ~3u;
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned v = 0; v < 3; v++) {
        snprintf(name, sizeof name, "open-%s-zgrad%u", mode->name, v);
        Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
        if (v == 1) {
            k->dzdx = 0xffedcbaa;
            k->dzdy = 0xfdcba988;
        } else {
            k->z = 0x2c000;
            k->dzdx = 0x00123456;
            k->dzdy = 0x02345678;
        }
        if (v == 2) {
            k->depth = packed(0x2c000 + 4 * 0x11a2);
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    for (unsigned n = 0; entry->noisy && n < sizeof seeds / sizeof seeds[0]; n++) {
        snprintf(name, sizeof name, "open-%s-seed%u", mode->name, n);
        Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
        k->seed = seeds[n];
    }
    for (unsigned g = 1; g <= 3; g++)
        for (unsigned i = 0; i < 2; i++) {
            snprintf(name, sizeof name, "open-%s-geo%u-%u", mode->name, g, i);
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            k->geometry = g;
            k->depth = packed(k->z);
            if (i) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* Each case of a noisy mode has its own seed, the seed cases keep theirs. */
    for (unsigned i = first; entry->noisy && i < caseCount; i++)
        if (!strstr(cases[i].name, "-seed")) cases[i].seed = 0x3b00 + 0x80 * m + (i - first);
}

static void elevenCases(void) {
    for (unsigned m = 0; m < sizeof elevenModes / sizeof elevenModes[0]; m++) elevenMode(&elevenModes[m], m);
}

/* Set b: the shade and texture packet without depth words (0xce, 40 words) in the fog mode of
   fogOpaque with zap coverage, image read and no depth (Cog Land task 1,166 and 18 later tasks): the sweep of
   noDepthFogMode, then fog colours and the span order and scissors. */
static void elevenNoDepthMode(const NoDepthMode *pointer) {
    const NoDepthMode mode = *pointer;
    static const uint32_t fogs[] = {0x00000000, 0xffffffff, 0x80c04020, 0x5a28d200, 0x204080ff};
    char name[48];
    noDepthFogMode(&mode);
    for (unsigned f = 0; f < sizeof fogs / sizeof fogs[0]; f++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-%s-fog%u-m%u", mode.name, f, covered);
            Case *k = addRaw(name, mode.mh, mode.ml, mode.ch, mode.cl);
            k->noDepth = 1;
            k->fog = fogs[f];
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned g = 1; g <= 3; g++)
        for (unsigned i = 0; i < 2; i++) {
            snprintf(name, sizeof name, "open-%s-geo%u-%u", mode.name, g, i);
            Case *k = addRaw(name, mode.mh, mode.ml, mode.ch, mode.cl);
            k->noDepth = 1;
            k->geometry = g;
            if (i) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
}

static void elevenNoDepthCases(void) {
    static const NoDepthMode mode = {0x18ac3f, 0x04d12248, 0xff9880, 0xf514feff, "fogzapnz", 0};
    elevenNoDepthMode(&mode);
}

/* Set c: the modes of elevenCases over memory at the far plane, where the depth test passes,
   so that the span order and scissors, the fog colours and the memory coverage show in the pixels of the
   translucent modes too (over memory at the triangle's own depth they change no pixel). */
static void elevenFarCases(void) {
    char name[48];
    for (unsigned m = 0; m < sizeof elevenModes / sizeof elevenModes[0]; m++) {
        const OpenedMode *mode = &elevenModes[m].mode;
        const unsigned first = caseCount;
        for (unsigned g = 1; g <= 3; g++)
            for (unsigned i = 0; i < 2; i++) {
                snprintf(name, sizeof name, "open-%s-geofar%u-%u", mode->name, g, i);
                Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
                k->geometry = g;
                if (i) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
        for (unsigned f = 0; elevenModes[m].fogs && f < sizeof elevenFogs / sizeof elevenFogs[0]; f++)
            for (unsigned covered = 0; covered < 2; covered++) {
                snprintf(name, sizeof name, "open-%s-fogfar%u-m%u", mode->name, f, covered);
                Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
                k->fog = elevenFogs[f];
                if (covered) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
        for (unsigned memory = 0; memory < 8; memory++) {
            snprintf(name, sizeof name, "open-%s-cvgfar%u", mode->name, memory);
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
            k->coverage = (uint8_t)(memory & 3);
        }
        for (unsigned i = first; elevenModes[m].noisy && i < caseCount; i++) cases[i].seed = 0x4300 + 0x40 * m + (i - first);
    }
}

/* Set d: the stops that sets a and b uncovered later in the same tasks. Barn to Cog Land task
   27,868 (88 tasks): one cycle, noise, antialiased decal depth, the memory blend in the first blender half (the
   othermode of aadecal1noise), TEXEL0 * ENVIRONMENT + PRIMITIVE, alpha TEXEL0 * ENVIRONMENT. Cog Land task 1,166
   (19 tasks): the fog mode of set b with clamp coverage, coverage times alpha and alpha from coverage, in the
   packet without depth words. */
static void elevenLaterCases(void) {
    static const ElevenMode decal = {{0x082caf, 0x00404dd8, 0x129a25, 0xff35feff, "aadecal1envnoise", 1, 1, 1, 0, 0, 0},
                                     1, 0};
    static const NoDepthMode fog = {0x18ac3f, 0x04d13048, 0xff9880, 0xf514feff, "fogcvganz", 0};
    elevenMode(&decal, 8);
    elevenNoDepthMode(&fog);
}

/* Set e: the decal mode of set d at the triangle's own depth, where it draws (its seed, texel
   alpha and memory colour cases of set d are at the far plane or at other depths, and change no pixel). */
static void elevenDecalCases(void) {
    const uint32_t mh = 0x082caf, ml = 0x00404dd8, ch = 0x129a25, cl = 0xff35feff;
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const uint32_t seeds[] = {3, 0, 0xffffffff, 0x12345678, 0x9e3779b9, 0xdeadbeef, 0x00010000, 0x5a5a5a5a};
    char name[48];
    for (unsigned n = 0; n < sizeof seeds / sizeof seeds[0]; n++) {
        snprintf(name, sizeof name, "open-aadecal1envnoise-zseed%u", n);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->depth = packed(k->z);
        k->seed = seeds[n];
        if (n & 1) {
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    for (unsigned tiles = 1; tiles < 4; tiles++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-aadecal1envnoise-zalpha%u-m%u", tiles, covered);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->depth = packed(k->z);
            k->seed = 0x4600 + 2 * tiles + covered;
            for (unsigned t = 0; t < 2; t++)
                if (tiles >> t & 1) k->texels[t] &= (uint16_t)~1u;
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-aadecal1envnoise-zmem%u", c);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->depth = packed(k->z);
        k->seed = 0x4610 + c;
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->delta = (uint8_t)(c & 3);
    }
}

/* Perspective-divided S and T past 16 bits (Barn Boys task 1,525, logic frame 1,529, VI field 4,642: both
   draws at pixel (85, 136) divide S and T to -65,884 to -83,699). The layout cases end near +-1,000 texels
   (+-32,000 after the divide), so no earlier case reaches the end of the 16-bit range. A texel is 32 after
   the divide. With W 0x4000 >> k, the divide doubles the integer S and T k + 1 times. All of these cases
   were exact before the shade rule (shadeRangeCases): the 16-bit clamp of the divided coordinate holds.

   1. The "tex" mode of layoutCases over the wrapped RGBA16 tile rgba16w: S, then T, at one divided value per
      case from -262,400 to 262,400, stepping by 10 for each pixel (S along x, T along y). The other
      coordinate is 9.3 texels.
   2. The second draw of the task, in its modes (08ac3f 00504e50 / 121824 5531feff: decal depth, FORCE_BL alpha
      blend) over its CI8 tile with the TLUT (layout barnci8), with its S, T and W lanes and its shade, over
      the memory colour, coverage and depth that the native first draw left. Then the same with nonzero
      fractions of S and T, near the 16-bit end, and in range.
   3. The first draw of the task, in its modes (19ac3f 0c192230 / 26a004 151092ff: the two-cycle mip lerp)
      with its registers and levels field over the CI4 mip chain ci4mip (the task's tiles 0 to 4 have the same
      SETTILE words): its S, T and W lanes, S or T alone past 16 bits, positive, past 2^17, near the end, and
      in range with large steps. */
static void coordinateOverflowCases(void) {
    static const int32_t divided[] = {-32700, -33000, -50000, -66000, -100000, -131200, -262400,
                                      33000, 50000, 66000, 100000, 131200, 262400};
    const uint32_t mh = 0x082c3f, ml = 0x00552078, ch = 0x121824, cl = 0xff33ffff;
    char name[48];
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof divided / sizeof divided[0]; i++) {
            int32_t d = divided[i];
            unsigned k2 = 0;
            while ((d < 0 ? -d : d) >> (k2 + 1) > 32000) k2++;
            snprintf(name, sizeof name, "stovf-tex-%c%d", axis ? 't' : 's', (int)d);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = RGBA16_WRAP_LAYOUT + 1;
            k->shade = 0xffffffff;
            k->w = (int32_t)(0x40000000u >> k2);
            /* A divided unit is 2^15 >> k2 in the lane. */
            int32_t first = (int32_t)(((int64_t)d * 32768) >> k2), step = (int32_t)((10 * 32768) >> k2);
            int32_t other = (int32_t)(((int64_t)(9.3 * 32 * 32768)) >> k2);
            k->s = axis ? other : first;
            k->t = axis ? first : other;
            k->dsdx = axis ? 0 : step;
            k->dtdy = axis ? step : 0;
        }
    /* The second draw: its S, T and W lanes at the pixel, its shade (255, 255, 195, 255) and the native memory
       under it (0x4185, coverage 7, depth 0x3bd78 with dz exponent 15; the pixel's depth is 0x3bd7f, so the decal
       test passes). The flat triangle of packet() puts the depth at k->z. */
    static const struct { int32_t s, t; const char *name; } second[] = {
        {(int32_t)0xeb753000, (int32_t)0xea1a9000, "game"},
        {(int32_t)0xeb75f000, (int32_t)0xea1a0800, "frac"},
        {(int32_t)0xf8000000, (int32_t)0xf9000000, "near"},
        {(int32_t)0x00203000, (int32_t)0x00309000, "in"},
    };
    for (unsigned i = 0; i < sizeof second / sizeof second[0]; i++) {
        snprintf(name, sizeof name, "stovf-barn2-%s", second[i].name);
        Case *k = addRaw(name, 0x08ac3f, 0x00504e50, 0x121824, 0x5531feff);
        k->layout = BARN_CI8_LAYOUT + 1;
        k->primitive = 0x000000ff;
        k->environment = 0x000000ff;
        k->shade = 0xffffc3ff;
        k->w = (int32_t)0x0936fc00;
        k->s = second[i].s;
        k->t = second[i].t;
        k->z = 0x3bd7f;
        k->color = 0x4185;
        k->coverage = 3;
        k->depth = (uint16_t)(packed(0x3bd78) | 3);
        k->delta = 3;
    }
    /* The first draw: its modes and registers (minimum level 18, primitive and environment 0x000000ff, white
       shade) with the levels field 4 of the task over ci4mip. Its S, T and W lanes at the
       pixel (divided -83,699 and -65,884), then other divided values: S or T alone past 16 bits, positive, past
       2^17, and both in range with large steps (the coarsest level without an overflow). */
    static const struct { int32_t s, t, w, dsdx, dtdy; const char *name; } first[] = {
        {(int32_t)0xe8795c00, (int32_t)0xed7bf800, (int32_t)0x0936fc00, 0, 0, "game"},
        {(int32_t)(-70000 * 8192), (int32_t)(9000 * 8192), 0x10000000, 10 * 8192, 10 * 8192, "s"},
        {(int32_t)(9000 * 8192), (int32_t)(-70000 * 8192), 0x10000000, 10 * 8192, 10 * 8192, "t"},
        {(int32_t)(70000 * 8192), (int32_t)(40000 * 8192), 0x10000000, 10 * 8192, 10 * 8192, "pos"},
        {(int32_t)(-140000 * 4096), (int32_t)(-20000 * 4096), 0x08000000, 10 * 4096, 10 * 4096, "far"},
        {(int32_t)(-40000 * 8192), (int32_t)(-36000 * 8192), 0x10000000, 10 * 8192, 10 * 8192, "near"},
        {(int32_t)(9000 * 8192), (int32_t)(9000 * 8192), 0x10000000, 2000 * 8192, 2000 * 8192, "steep"},
    };
    for (unsigned i = 0; i < sizeof first / sizeof first[0]; i++) {
        snprintf(name, sizeof name, "stovf-barn1-%s", first[i].name);
        Case *k = addRaw(name, 0x19ac3f, 0x0c192230, 0x26a004, 0x151092ff);
        k->layout = CI4_MIP_LAYOUT + 1;
        k->levels = 4;
        k->primitiveLevel = (18u << 8) | 0x80;
        k->primitive = 0x000000ff;
        k->environment = 0x000000ff;
        k->shade = 0xffffffff;
        k->w = first[i].w;
        k->s = first[i].s;
        k->t = first[i].t;
        k->dsdx = first[i].dsdx;
        k->dtdy = first[i].dtdy;
    }
}

/* Shade values past 0 to 255 (Barn Boys task 1,525, logic frame 1,529, VI field 4,642: at pixel (85, 136) the
   first draw's shade is 394, 437 and 498 before the clamp; the reference draws the pixel black). Every earlier
   case has shade from 0 to 255. Each case adds an offset to the shade lanes and steps them by 8 for each pixel
   along x, so the 16 columns cover 128 values; the shade bytes give each channel its own phase.

   1. The opened one-cycle shade mode xlu1shade (08ac3f 00504a50 / 457e8a 55fdf8fc: SHADE, FORCE_BL alpha blend
      with shade alpha over memory), untextured, offsets -384 to 896: RGB and alpha.
   2. The first draw's modes (19ac3f 0c192230 / 26a004 151092ff: the mip lerp, then COMBINED * SHADE) over the
      CI4 mip chain ci4mip at S and T in range, offsets -256, 0, 256 and 512. */
static void shadeRangeCases(void) {
    static const int offsets[] = {-384, -256, -128, 0, 128, 256, 384, 512, 640, 768, 896};
    char name[48];
    for (unsigned i = 0; i < sizeof offsets / sizeof offsets[0]; i++) {
        snprintf(name, sizeof name, "shade-xlu1-o%d", offsets[i]);
        Case *k = addRaw(name, 0x08ac3f, 0x00504a50, 0x457e8a, 0x55fdf8fc);
        k->untextured = 1;
        k->shadeOffset = offsets[i] * 65536;
        k->shadeDx = 8 * 65536;
    }
    for (unsigned i = 1; i < 9; i += 2) {
        snprintf(name, sizeof name, "shade-barn1-o%d", offsets[i]);
        Case *k = addRaw(name, 0x19ac3f, 0x0c192230, 0x26a004, 0x151092ff);
        k->layout = CI4_MIP_LAYOUT + 1;
        k->levels = 4;
        k->primitiveLevel = (18u << 8) | 0x80;
        k->primitive = 0x000000ff;
        k->environment = 0x000000ff;
        k->s = (int32_t)(270.3 * 1048576.0);
        k->t = (int32_t)(262.6 * 1048576.0);
        k->dsdx = 0x40000;
        k->dtdy = 0x40000;
        k->shadeOffset = offsets[i] * 65536;
        k->shadeDx = 8 * 65536;
    }
}

/* The full-length Windy to Barn Boys replay, task 49,398 and on, and task 51,424: the shade and depth
   packet (0xcd, 28 words) in the othermode of aaxlu1noise with the combiner of aaxlu1cb (SHADE, alpha SHADE *
   ENVIRONMENT, one cycle, noise RGB and alpha dither, antialiased translucent depth, wrap coverage, colour on
   coverage, the alpha blend). The cases "open-aaxlu1cb-*" measured the mode with the shade, texture and depth
   packet only. The depth window over empty and covered memory, depth gradients, shade alpha against environment
   alpha, memory coverage 0 to 7 at the far plane and at the triangle's own depth, five memories, eight noise
   seeds, and the span order and both scissors at the far plane. Translucent depth draws nothing over memory at
   the triangle's own depth, so the cases that must change pixels are at the far plane. Each case has its own
   noise seed, the seed cases keep theirs. After shadeRangeCases() in build() (only carryCases() comes after it),
   so no earlier case has a new predecessor. */
static void fullLengthShadeCases(void) {
    const uint32_t mh = 0x082caf, ml = 0x005049d8, ch = 0xffcbff, cl = 0xff967f3f;
    static const int offsets[] = {-4096, -2, 0, 2, 4096};
    static const unsigned alphas[] = {0, 0x40, 0x80, 0xc0, 0xff}, environments[] = {0, 0x5f, 0xff};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const uint32_t seeds[] = {3, 0, 0xffffffff, 0x12345678, 0x9e3779b9, 0xdeadbeef, 0x00010000, 0x5a5a5a5a};
    static const uint32_t shades[] = {0xffffffff, 0x80ff4020, 0x204080c0, 0xffffff00, 0xc0a06080};
    const unsigned first = caseCount;
    char name[48];
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "open-aaxlu1cbcd-m%u-%s%d", covered, far ? "far" : "o", far ? 0 : offsets[o]);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->untextured = 1;
            k->shade = shades[1 + o % 4];
            k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned v = 0; v < 3; v++) {
        snprintf(name, sizeof name, "open-aaxlu1cbcd-zgrad%u", v);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->untextured = 1;
        if (v == 1) {
            k->dzdx = 0xffedcbaa;
            k->dzdy = 0xfdcba988;
        } else {
            k->z = 0x2c000;
            k->dzdx = 0x00123456;
            k->dzdy = 0x02345678;
        }
        if (v == 2) {
            k->depth = packed(0x2c000 + 4 * 0x11a2);
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++)
        for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++) {
            snprintf(name, sizeof name, "open-aaxlu1cbcd-a%u-e%u", alphas[a], environments[e]);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->untextured = 1;
            k->shade = (shades[(a + e) % 5] & ~255u) | alphas[a];
            k->environment = (k->environment & ~255u) | environments[e];
        }
    for (unsigned at = 0; at < 2; at++)
        for (unsigned memory = 0; memory < 8; memory++) {
            snprintf(name, sizeof name, "open-aaxlu1cbcd-cvg%s%u", at ? "z" : "far", memory);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->untextured = 1;
            k->shade = shades[memory % 5];
            k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
            k->coverage = (uint8_t)(memory & 3);
            if (at) k->depth = packed(k->z);
        }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-aaxlu1cbcd-mem%u", c);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->untextured = 1;
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(0x1234 * (c + 1)) & ~3u;
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned n = 0; n < sizeof seeds / sizeof seeds[0]; n++) {
        snprintf(name, sizeof name, "open-aaxlu1cbcd-seed%u", n);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->untextured = 1;
        k->shade = shades[n % 5];
        k->seed = seeds[n];
    }
    for (unsigned g = 1; g <= 3; g++)
        for (unsigned i = 0; i < 2; i++) {
            snprintf(name, sizeof name, "open-aaxlu1cbcd-geo%u-%u", g, i);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->untextured = 1;
            k->geometry = g;
            k->shade = shades[g];
            if (i) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned i = first; i < caseCount; i++)
        if (!strstr(cases[i].name, "-seed")) cases[i].seed = 0x4800 + (i - first);
}

/* The carried memory colour: the two-cycle form of layout-cogci4 over a memory pattern, so
   that each pixel's first blender cycle reads another colour than its own. The four geometries (span order and
   both scissors), three environment alphas, memory coverage 0 to 7, S and T across the tile, and a prior triangle
   (the same mode, or its one-cycle form) in each geometry before the case, whose last span leaves the value. */
static void carryCases(void) {
    static const uint32_t environments[] = {0xffffff20, 0xffffff80, 0xffffffff, 0x80c0ff40};
    const uint32_t mh = 0x18ac3f, ml = 0x005041c8, ch = 0x12fe25, cl = 0xfffffbfd;
    char name[48];
    for (unsigned n = 0; n < 40; n++) {
        unsigned g = n % 4, e = (n / 4) % 4, variant = n / 16;
        if (variant == 0) snprintf(name, sizeof name, "carry-g%u-e%u", g, e);
        else if (variant == 1) snprintf(name, sizeof name, "carry-g%u-e%u-st", g, e);
        else snprintf(name, sizeof name, "carry-g%u-e%u-cvg", g, e);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = COG_MIP_LAYOUT + 1;
        k->noDepth = 1;
        k->keepMajor = 1;
        k->levels = 3;
        k->pattern = 1;
        k->hasCarry = 1;
        k->carry = carries[n % 7];
        k->geometry = g;
        k->environment = environments[e];
        k->coverage = (uint8_t)(variant == 2 ? n & 3 : 3);
        k->s = (int32_t)((variant == 1 ? 9.6 + n : 3.7) * 1048576.0);
        k->t = (int32_t)((variant == 1 ? 20.4 - n * 0.5 : 5.2) * 1048576.0);
        k->dsdx = variant == 1 ? 0x40000 : 0x90000;
        k->dtdy = variant == 1 ? 0x200000 : 0x130000;
    }
    for (unsigned n = 0; n < 32; n++) {
        unsigned prior = n % 4, g = (n / 4) % 2, oneCycle = (n / 8) % 2, e = 1 + (n / 16);
        snprintf(name, sizeof name, "carry-prior%c%u-g%u-e%u", oneCycle ? 'a' : 'b', prior, g, e);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = COG_MIP_LAYOUT + 1;
        k->noDepth = 1;
        k->keepMajor = 1;
        k->levels = 3;
        k->pattern = 1;
        k->hasCarry = 1;
        k->carry = carries[(n + 3) % 7];
        k->geometry = g;
        k->priorHigh = oneCycle ? 0x08ac3f : mh;
        k->priorGeometry = prior;
        k->environment = environments[e];
        k->s = (int32_t)(3.7 * 1048576.0);
        k->t = (int32_t)(5.2 * 1048576.0);
        k->dsdx = 0x90000;
        k->dtdy = 0x130000;
    }
    /* A prior triangle whose last row is a sliver (the bottom vertex of most triangles): the reference clocks a
       pixel of that row, the pixel that holds the edge (carrySliverCases). Without that rule the port keeps the
       value of row 7 and differs. */
    for (unsigned n = 0; n < 4; n++) {
        unsigned prior = 4 + n % 2, oneCycle = n / 2;
        snprintf(name, sizeof name, "carry-sliver%c%u", oneCycle ? 'a' : 'b', prior);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = COG_MIP_LAYOUT + 1;
        k->noDepth = 1;
        k->keepMajor = 1;
        k->levels = 3;
        k->pattern = 1;
        k->hasCarry = 1;
        k->carry = carries[(n + 5) % 7];
        k->priorHigh = oneCycle ? 0x08ac3f : mh;
        k->priorGeometry = prior;
        k->environment = environments[1];
        k->s = (int32_t)(3.7 * 1048576.0);
        k->t = (int32_t)(5.2 * 1048576.0);
        k->dsdx = 0x90000;
        k->dtdy = 0x130000;
    }
}

/* Target 2 without the TLUT: 182c3f 005041c8 / 12fe25 fffffbfd (0xce, 40 words), where the tasks of target 2 stop
   next. The game reads an RGBA32 mip pair with it (rgba32mip): without LOD, the second cycle's TEXEL0 is tile 1.
   The first blender cycle reads the carried memory colour (raster.h), so each case starts with one. The cases of
   layout-cog2 over this layout (S and T across the tile's edges, environment over memory colours, memory
   coverage), the carry cases over a memory pattern in the four geometries, and a prior triangle of this mode in
   each geometry: is this mode a setter like target 2. Last in build(), so no earlier case has a new predecessor. */
static void noTlutCases(void) {
    static const uint32_t environments[] = {0xffffff20, 0xffffff80, 0xffffffff, 0x80c0ff40, 0xffffff00};
    static const double starts[] = {-3.3, 0.2, 9.6, 14.4, 17.7};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    const uint32_t mh = 0x182c3f, ml = 0x005041c8, ch = 0x12fe25, cl = 0xfffffbfd;
    char name[48];
    unsigned n = 0;
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
            snprintf(name, sizeof name, "notlut-%c%d", axis ? 't' : 's', (int)(starts[i] * 10));
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->hasCarry = 1;
            k->carry = carries[n++ % 7];
            k->layout = RGBA32_MIP_LAYOUT + 1;
            k->noDepth = 1;
            k->levels = 2;
            k->environment = environments[i % 4];
            int32_t first = (int32_t)((starts[i] + 0.5) * 1048576.0), other = (int32_t)(6.3 * 1048576.0);
            k->s = axis ? other : first;
            k->t = axis ? first : other;
            k->dsdx = axis ? 0x40000 : 0x80000;
            k->dtdy = axis ? 0x100000 : 0x40000;
        }
    for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++)
        for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
            snprintf(name, sizeof name, "notlut-e%u-mem%u", e, c);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->hasCarry = 1;
            k->carry = carries[n++ % 7];
            k->layout = RGBA32_MIP_LAYOUT + 1;
            k->noDepth = 1;
            k->levels = 2;
            k->environment = environments[e];
            k->color = colors[c];
            k->coverage = (uint8_t)((c + e) & 3);
            k->s = (int32_t)(3.7 * 1048576.0);
            k->t = (int32_t)(5.2 * 1048576.0);
            k->dsdx = 0x48000;
            k->dtdy = 0x98000;
        }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "notlut-cvg%u", memory);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->hasCarry = 1;
        k->carry = carries[n++ % 7];
        k->layout = RGBA32_MIP_LAYOUT + 1;
        k->noDepth = 1;
        k->levels = 2;
        k->environment = environments[memory % 4];
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
        k->s = (int32_t)(1.2 * 1048576.0);
        k->t = (int32_t)(2.9 * 1048576.0);
        k->dsdx = 0x60000;
        k->dtdy = 0xc0000;
    }
    for (unsigned i = 0; i < 16; i++) {
        unsigned g = i % 4, e = i / 4;
        snprintf(name, sizeof name, "notlut-carry-g%u-e%u", g, e);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = RGBA32_MIP_LAYOUT + 1;
        k->noDepth = 1;
        k->keepMajor = 1;
        k->levels = 2;
        k->pattern = 1;
        k->hasCarry = 1;
        k->carry = carries[n++ % 7];
        k->geometry = g;
        k->environment = environments[e];
        k->coverage = (uint8_t)(i & 3);
        k->s = (int32_t)(3.7 * 1048576.0);
        k->t = (int32_t)(5.2 * 1048576.0);
        k->dsdx = 0x48000;
        k->dtdy = 0x98000;
    }
    for (unsigned i = 0; i < 8; i++) {
        unsigned prior = i % 4, g = i / 4;
        snprintf(name, sizeof name, "notlut-prior%u-g%u", prior, g);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = RGBA32_MIP_LAYOUT + 1;
        k->noDepth = 1;
        k->keepMajor = 1;
        k->levels = 2;
        k->pattern = 1;
        k->hasCarry = 1;
        k->carry = carries[n++ % 7];
        k->geometry = g;
        k->priorHigh = mh;
        k->priorGeometry = prior;
        /* Alpha 0x80: the case's first pixel blends the value that the prior left (at alpha 0xff, it barely shows). */
        k->environment = environments[1];
        k->s = (int32_t)(3.7 * 1048576.0);
        k->t = (int32_t)(5.2 * 1048576.0);
        k->dsdx = 0x48000;
        k->dtdy = 0x98000;
    }
}

/* The glow tile of Cog Land to Bronto task 52,659 (layout cogci8glow) in the game's mode (08ac3f 00552230 /
   121824 5531feff: the TLUT on, opaque depth, alpha from coverage, TEXEL0 * SHADE) and in TEXEL0 * SHADE with
   the TLUT on: along S across the line at 48 texels and the mask at 64, at T 20, 42 (whose bytes pass 2,048
   from S 32), 43 and past the extent; along T across rows 42 and 43, the extent at 44 and the mask at 64, at
   S 20 and across the line. The starts are relative to the tile's origin 256.0. */
static void cogCi8GlowCases(void) {
    static const struct { uint32_t mh, ml, ch, cl; const char *name; } modes[] = {
        {0x08ac3f, 0x00552230, 0x121824, 0x5531feff, "game"},
        {0x08ac3f, 0x00552078, 0x121824, 0xff33ffff, "tex"},
    };
    static const double sStarts[] = {-1.1, 30.6, 50.4}, sRows[] = {20.3, 42.6, 43.4, 55.2};
    static const double tStarts[] = {-1.1, 30.4, 38.2, 50.6};
    static const double tColumns[] = {20.3, 47.4};
    char name[48];
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++) {
        for (unsigned i = 0; i < 12 + 8; i++) {
            int axis = i >= 12;
            double start = axis ? tStarts[(i - 12) % 4] : sStarts[i % 3];
            double across = axis ? tColumns[(i - 12) / 4] : sRows[i / 3];
            snprintf(name, sizeof name, "layout-cogci8glow-%s-%c%d-%d", modes[m].name, axis ? 't' : 's',
                     (int)(start * 10), (int)(across * 10));
            Case *k = addRaw(name, modes[m].mh, modes[m].ml, modes[m].ch, modes[m].cl);
            k->layout = COG_CI8_GLOW_LAYOUT + 1;
            k->shade = 0xffffffff;
            if (m == 0) k->shade = 0x9c5a31c0;
            int32_t first = (int32_t)((start + 256.0) * 1048576.0), other = (int32_t)((across + 256.0) * 1048576.0);
            k->s = axis ? other : first;
            k->t = axis ? first : other;
            k->dsdx = axis ? 0x40000 : 0x140000;
            k->dtdy = axis ? 0x280000 : 0x40000;
        }
    }
    /* The wrapped texels that the game's triangles read: columns 17 to 43 at rows
       43 to 46, where the bytes of a row pass 2,048 and the index wraps to the start, from S 17.0 and 23.0
       along +S, and from S 41.7 along -S (1.5 texels a pixel) at rows 42, 44 and 46. */
    static const double wRows[] = {43.4, 44.3, 45.6, 46.5}, wStarts[] = {17.0, 23.0}, rRows[] = {42.6, 44.1, 46.5};
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++) {
        for (unsigned i = 0; i < 8 + 3; i++) {
            int reverse = i >= 8;
            double start = reverse ? 41.7 : wStarts[i % 2], across = reverse ? rRows[i - 8] : wRows[i / 2];
            snprintf(name, sizeof name, "layout-cogci8glow-%s-%c%d-%d", modes[m].name, reverse ? 'r' : 'w',
                     (int)(start * 10), (int)(across * 10));
            Case *k = addRaw(name, modes[m].mh, modes[m].ml, modes[m].ch, modes[m].cl);
            k->layout = COG_CI8_GLOW_LAYOUT + 1;
            k->shade = 0xffffffff;
            if (m == 0) k->shade = 0x9c5a31c0;
            k->s = (int32_t)((start + 256.0) * 1048576.0);
            k->t = (int32_t)((across + 256.0) * 1048576.0);
            k->dsdx = reverse ? -0x180000 : 0x140000;
            k->dtdy = 0x40000;
        }
    }
}

/* The full-length Cog Land to Bronto replay: the 1,598 tasks that stop at "triangle packet format" draw the
   shade and depth packet (0xcd, 28 words) in two modes. 1,030 tasks (from task 52,656) use the othermode of
   xlu1shadecd (one cycle, translucent depth, full coverage, the alpha blend) with the combiner of opa1shadecd
   (SHADE, alpha SHADE). 568 tasks (from task 30,879) use the othermode of xlu2shadenz with magic-square RGB dither
   and noise alpha dither (182c2f, not 182caf), with its combiner (SHADE, then alpha SHADE * ENVIRONMENT). The cases
   are those of fullLengthShadeCases for each mode: the depth window over empty and covered memory, depth gradients,
   shade alpha against environment alpha, memory coverage 0 to 7 at the far plane and at the triangle's own depth,
   five memories, eight noise seeds, and the span order and both scissors. Last in build(), so no earlier case has a
   new predecessor. */
static void cogShadeCases(void) {
    static const struct { uint32_t mh, ml, ch, cl; const char *name; } modes[] = {
        {0x082c3f, 0x00504a50, 0xffffff, 0xfffe793c, "xlu1shadeacd"},
        {0x182c2f, 0x0c184a50, 0xffffff, 0xff96793f, "xlu2shadeadnz"},
    };
    static const int offsets[] = {-4096, -2, 0, 2, 4096};
    static const unsigned alphas[] = {0, 0x40, 0x80, 0xc0, 0xff}, environments[] = {0, 0x5f, 0xff};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const uint32_t seeds[] = {3, 0, 0xffffffff, 0x12345678, 0x9e3779b9, 0xdeadbeef, 0x00010000, 0x5a5a5a5a};
    static const uint32_t shades[] = {0xffffffff, 0x80ff4020, 0x204080c0, 0xffffff00, 0xc0a06080};
    const unsigned first = caseCount;
    char name[48];
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        for (unsigned covered = 0; covered < 2; covered++)
            for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
                int far = o == sizeof offsets / sizeof offsets[0];
                snprintf(name, sizeof name, "open-%s-m%u-%s%d", modes[i].name, covered, far ? "far" : "o", far ? 0 : offsets[o]);
                Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
                k->untextured = 1;
                k->shade = shades[1 + o % 4];
                k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
                if (covered) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
        for (unsigned v = 0; v < 3; v++) {
            snprintf(name, sizeof name, "open-%s-zgrad%u", modes[i].name, v);
            Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
            k->untextured = 1;
            if (v == 1) {
                k->dzdx = 0xffedcbaa;
                k->dzdy = 0xfdcba988;
            } else {
                k->z = 0x2c000;
                k->dzdx = 0x00123456;
                k->dzdy = 0x02345678;
            }
            if (v == 2) {
                k->depth = packed(0x2c000 + 4 * 0x11a2);
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
        for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++)
            for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++) {
                snprintf(name, sizeof name, "open-%s-a%u-e%u", modes[i].name, alphas[a], environments[e]);
                Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
                k->untextured = 1;
                k->shade = (shades[(a + e) % 5] & ~255u) | alphas[a];
                k->environment = (k->environment & ~255u) | environments[e];
            }
        for (unsigned at = 0; at < 2; at++)
            for (unsigned memory = 0; memory < 8; memory++) {
                snprintf(name, sizeof name, "open-%s-cvg%s%u", modes[i].name, at ? "z" : "far", memory);
                Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
                k->untextured = 1;
                k->shade = shades[memory % 5];
                k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
                k->coverage = (uint8_t)(memory & 3);
                if (at) k->depth = packed(k->z);
            }
        for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
            snprintf(name, sizeof name, "open-%s-mem%u", modes[i].name, c);
            Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
            k->untextured = 1;
            k->color = colors[c];
            k->coverage = (uint8_t)(c & 3);
            k->depth = (uint16_t)(0x1234 * (c + 1)) & ~3u;
            k->delta = (uint8_t)(c & 3);
        }
        for (unsigned n = 0; n < sizeof seeds / sizeof seeds[0]; n++) {
            snprintf(name, sizeof name, "open-%s-seed%u", modes[i].name, n);
            Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
            k->untextured = 1;
            k->shade = shades[n % 5];
            k->seed = seeds[n];
        }
        for (unsigned g = 1; g <= 3; g++)
            for (unsigned j = 0; j < 2; j++) {
                snprintf(name, sizeof name, "open-%s-geo%u-%u", modes[i].name, g, j);
                Case *k = addRaw(name, modes[i].mh, modes[i].ml, modes[i].ch, modes[i].cl);
                k->untextured = 1;
                k->geometry = g;
                k->shade = shades[g];
                if (j) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
    }
    for (unsigned i = first; i < caseCount; i++)
        if (!strstr(cases[i].name, "-seed")) cases[i].seed = 0x4a00 + (i - first);
}

/* The full-length Windy to Barn Boys replay, task 63,391: two accepted two-cycle mip modes without the
   TLUT bit, both with the full packet and the game's IA4 mip chain of four levels (layout ia4mip), the level field
   3, minimum level 18, and primitive and environment 0x000000ff. "open-ia4mipcut-*": 192c3f 0f0a3238 / 26a004
   15fc92f8, the mip cutout (the mip lerp then (COMBINED - ENVIRONMENT) * SHADE + PRIMITIVE, coverage times alpha,
   opaque depth with update, antialiasing). "open-ia4mipopa-*": 192c3f 0c192230 / 26a004 151092ff, the opaque
   two-cycle mip mode, which the task draws between the cutout triangles. For each: S and T across the tile edges,
   LOD steps across the levels and past the last level, shade colours over five memories, the depth window over
   empty and covered memory, memory coverage 0 to 7, primitive and environment pairs, the level fields 1 and 2,
   minimum levels 0 and 31, depth gradients, and the span order and both scissors. Last in build(), so no earlier
   case has a new predecessor. */
static void ia4MipMode(const char *prefix, uint32_t ml, uint32_t cl) {
    static const double starts[] = {-6.3, -1.1, 7.6, 15.4, 30.7};
    static const int32_t steps[] = {0, 0x80000, 0x100000, 0x200000, 0x400000, 0x800000, 0x1000000, 0x2000000};
    static const uint32_t shades[] = {0xffffffff, 0x80ff4020, 0x204080c0, 0x00000000, 0xc0a06080};
    static const int offsets[] = {-4096, -2, 0, 2, 4096};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const uint32_t primitives[] = {0x000000ff, 0xc8641eff, 0x000000ff, 0x80808080, 0xffffff00, 0x204060ff};
    static const uint32_t environments[] = {0x24b46a5f, 0x000000ff, 0xffffffff, 0x80808080, 0x40c02000, 0x00000000};
    const uint32_t mh = 0x192c3f, ch = 0x26a004;
    const double s0 = layouts[IA4_MIP_LAYOUT].originS, t0 = layouts[IA4_MIP_LAYOUT].originT;
    char name[48];
#define IA4MIP(k) do { (k)->layout = IA4_MIP_LAYOUT + 1; (k)->levels = 3; (k)->primitiveLevel = 0xf200; \
        (k)->primitive = 0x000000ff; (k)->environment = 0x000000ff; } while (0)
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
            snprintf(name, sizeof name, "%s-%c%d", prefix, axis ? 't' : 's', (int)(starts[i] * 10));
            Case *k = addRaw(name, mh, ml, ch, cl);
            IA4MIP(k);
            k->shade = 0xffffffff;
            int32_t first = (int32_t)((starts[i] + (axis ? t0 : s0)) * 1048576.0);
            int32_t other = (int32_t)((9.3 + (axis ? s0 : t0)) * 1048576.0);
            k->s = axis ? other : first;
            k->t = axis ? first : other;
            k->dsdx = axis ? 0x40000 : 0x100000;
            k->dtdy = axis ? 0x200000 : 0x40000;
        }
    for (unsigned g = 0; g < sizeof steps / sizeof steps[0]; g++) {
        snprintf(name, sizeof name, "%s-g%u", prefix, g);
        Case *k = addRaw(name, mh, ml, ch, cl);
        IA4MIP(k);
        k->shade = shades[g % 5] | 0xff;
        k->s = (int32_t)((s0 + 3.4) * 1048576.0);
        k->t = (int32_t)((t0 + 11.7) * 1048576.0);
        k->dsdx = k->dtdy = steps[g];
    }
    for (unsigned p = 0; p < 2; p++) { /* past the maximum level, at S and T that reach other texels */
        snprintf(name, sizeof name, "%s-past%u", prefix, p);
        Case *k = addRaw(name, mh, ml, ch, cl);
        IA4MIP(k);
        k->shade = 0xffffffff;
        k->s = (int32_t)((s0 + (p ? 1.6 : 9.0)) * 1048576.0);
        k->t = (int32_t)((t0 + (p ? 4.2 : 0.5)) * 1048576.0);
        k->dsdx = p ? 0x1000000 : 0x400000;
        k->dtdy = p ? 0x400000 : 0x1000000;
    }
    for (unsigned c = 0; c < sizeof shades / sizeof shades[0]; c++) {
        snprintf(name, sizeof name, "%s-c%u", prefix, c);
        Case *k = addRaw(name, mh, ml, ch, cl);
        IA4MIP(k);
        k->shade = shades[c];
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->s = (int32_t)((s0 + 10.2) * 1048576.0);
        k->t = (int32_t)((t0 + 20.9) * 1048576.0);
        k->dsdx = 0x90000;
        k->dtdy = 0x130000;
    }
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "%s-m%u-%s%d", prefix, covered, far ? "far" : "o", far ? 0 : offsets[o]);
            Case *k = addRaw(name, mh, ml, ch, cl);
            IA4MIP(k);
            k->shade = shades[1 + o % 4] | 0xff;
            k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
            k->s = (int32_t)((s0 + 4.8) * 1048576.0);
            k->t = (int32_t)((t0 + 3.3) * 1048576.0);
            k->dsdx = 0xa0000;
            k->dtdy = 0x150000;
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "%s-cvg%u", prefix, memory);
        Case *k = addRaw(name, mh, ml, ch, cl);
        IA4MIP(k);
        k->shade = shades[memory % 5] | 0xff;
        k->color = (uint16_t)((colors[memory % 5] & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
        k->s = (int32_t)((s0 + 1.2) * 1048576.0);
        k->t = (int32_t)((t0 + 2.9) * 1048576.0);
        k->dsdx = 0xc0000;
        k->dtdy = 0x180000;
    }
    for (unsigned i = 0; i < sizeof primitives / sizeof primitives[0]; i++) {
        snprintf(name, sizeof name, "%s-pe%u", prefix, i);
        Case *k = addRaw(name, mh, ml, ch, cl);
        IA4MIP(k);
        k->primitive = primitives[i];
        k->environment = environments[i];
        k->shade = shades[i % 5] | 0xff;
        k->s = (int32_t)((s0 + 6.6) * 1048576.0);
        k->t = (int32_t)((t0 + 14.1) * 1048576.0);
        k->dsdx = 0x120000;
        k->dtdy = 0x260000;
    }
    for (unsigned level = 1; level <= 2; level++) {
        snprintf(name, sizeof name, "%s-lv%u", prefix, level);
        Case *k = addRaw(name, mh, ml, ch, cl);
        IA4MIP(k);
        k->levels = level;
        k->shade = 0xffffffff;
        k->s = (int32_t)((s0 + 2.5) * 1048576.0);
        k->t = (int32_t)((t0 + 5.5) * 1048576.0);
        k->dsdx = k->dtdy = 0x400000;
    }
    for (unsigned m = 0; m < 2; m++) {
        snprintf(name, sizeof name, "%s-min%u", prefix, m ? 31 : 0);
        Case *k = addRaw(name, mh, ml, ch, cl);
        IA4MIP(k);
        k->primitiveLevel = m ? 31u << 8 : 0;
        k->shade = 0xffffffff;
        k->s = (int32_t)((s0 + 8.1) * 1048576.0);
        k->t = (int32_t)((t0 + 1.7) * 1048576.0);
        k->dsdx = k->dtdy = 0x30000;
    }
    for (unsigned v = 0; v < 3; v++) {
        snprintf(name, sizeof name, "%s-zgrad%u", prefix, v);
        Case *k = addRaw(name, mh, ml, ch, cl);
        IA4MIP(k);
        k->shade = 0xffffffff;
        k->s = (int32_t)((s0 + 4.4) * 1048576.0);
        k->t = (int32_t)((t0 + 9.9) * 1048576.0);
        k->dsdx = 0x90000;
        k->dtdy = 0x130000;
        if (v == 1) {
            k->dzdx = 0xffedcbaa;
            k->dzdy = 0xfdcba988;
        } else {
            k->z = 0x2c000;
            k->dzdx = 0x00123456;
            k->dzdy = 0x02345678;
        }
        if (v == 2) {
            k->depth = packed(0x2c000 + 4 * 0x11a2);
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    for (unsigned g = 1; g <= 3; g++)
        for (unsigned i = 0; i < 2; i++) {
            snprintf(name, sizeof name, "%s-geo%u-%u", prefix, g, i);
            Case *k = addRaw(name, mh, ml, ch, cl);
            IA4MIP(k);
            k->geometry = g;
            k->shade = shades[g] | 0xff;
            k->s = (int32_t)((s0 + 3.1) * 1048576.0);
            k->t = (int32_t)((t0 + 7.3) * 1048576.0);
            k->dsdx = 0x90000;
            k->dtdy = 0x130000;
            if (i) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
#undef IA4MIP
}

static void ia4MipCutoutCases(void) {
    ia4MipMode("open-ia4mipcut", 0x0f0a3238, 0x15fc92f8);
    ia4MipMode("open-ia4mipopa", 0x0c192230, 0x151092ff);
}

/* The full-length Cog Land to Bronto replay: the modes of the 6,727 tasks that stop
   at "triangle cycle or combiner" (ten modes), each with the sweep of elevenMode. The four-triangle form 192c3f
   0f0a3238 / 26a004 15fc92f8 (ia4MipCutoutCases) does not occur in this replay. Salt indices 32 to 41 keep the noise seeds apart from
   the other sweeps. Last in build(), so no earlier case has a new predecessor. */
static void cogCycleCases(void) {
    static const ElevenMode modes[] = {
        /* 2,909 tasks from 36,689: ovfxlu2env with the TLUT bit (translucent depth, two cycles, TEXEL0 * SHADE
           and alpha TEXEL0 * SHADE, then alpha COMBINED * ENVIRONMENT). */
        {{0x18ac3f, 0x0c184a50, 0x1219ff, 0xff17fe3f, "xlu2envtlut", 0, 0, 0, 1, 0, 0}, 0, 0},
        /* 2,769 tasks from 30,794: two cycles, antialiased opaque depth, TEXEL0 * SHADE with alpha SHADE, then
           alpha COMBINED * ENVIRONMENT (the othermode of ovf2 without the TLUT bit). */
        {{0x182c3f, 0x0c192078, 0x127fff, 0xff17f83f, "opa2shadeenv", 0, 0, 0, 1, 0, 1}, 0, 0},
        /* 825 tasks from 54,980: aadecal1noise with ENVIRONMENT * SHADE for colour (alpha TEXEL0 *
           ENVIRONMENT). */
        {{0x082caf, 0x00404dd8, 0x521aa4, 0xff37ffff, "aadecal1envshade", 1, 0, 1, 0, 0, 0}, 1, 0},
        /* 124 tasks from 53,028: aaxlu1noise with PRIMITIVE for colour and alpha TEXEL0 * ENVIRONMENT. */
        {{0x082caf, 0x005049d8, 0xf29be5, 0xff35feff, "aaxlu1primtexenv", 0, 1, 1, 0, 0, 1}, 1, 0},
        /* 97 tasks from 53,160: opa2mipshadenoise with magic-square dither. */
        {{0x19ac3f, 0x0c192078, 0x26a004, 0x1f9493ff, "opa2mipshade", 0, 1, 1, 0, 0, 1}, 0, 0},
        /* 2 tasks from 53,169: ovfxlu2envnoise with magic-square dither (antialiased translucent depth, the TLUT
           bit). */
        {{0x18ac3f, 0x0c1849d8, 0x1219ff, 0xff17fe3f, "aaxlu2envtlut", 0, 0, 1, 1, 0, 1}, 0, 0},
        /* 1 task from 53,166: the two-cycle mip with alpha COMBINED * ENVIRONMENT in the second cycle, in the
           othermode of cvga2noise (coverage times alpha, the coverage blend) with the TLUT bit and magic-square
           dither. */
        {{0x19ac3f, 0x0c193078, 0x26a004, 0x1f1493ff, "cvga2mipenv", 0, 1, 0, 0, 0, 1}, 0, 0},
        /* With the seven modes open, the same tasks draw on to three more modes. 893 tasks from 32,625:
           xlu2envtlut with decal depth and full coverage. 9 tasks from 53,161: opa2mipshade in the antialiased
           translucent depth othermode. 1 task from 53,168: cvga2mipenv in the same othermode. */
        {{0x18ac3f, 0x0c184e50, 0x1219ff, 0xff17fe3f, "decal2envtlut", 1, 0, 0, 1, 0, 0}, 0, 0},
        {{0x19ac3f, 0x0c1849d8, 0x26a004, 0x1f9493ff, "aaxlu2mipshade", 0, 1, 1, 0, 0, 1}, 0, 0},
        {{0x19ac3f, 0x0c1849d8, 0x26a004, 0x1f1493ff, "aaxlu2mipenv", 0, 1, 1, 0, 0, 1}, 0, 0},
    };
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++) elevenMode(&modes[m], 32 + m);
}

/* The full-length Barn to Cog Land replay: the two modes of the 312 tasks that stop at "triangle cycle
   or combiner", each with the sweep of elevenMode and noise seeds. Salt indices 42 and 43 keep the noise
   seeds apart from the other sweeps. Last in build(), so no earlier case has a new predecessor. */
static void barnCycleCases(void) {
    static const ElevenMode modes[] = {
        /* 295 tasks from 36,034: the othermode of save1noise (coverage save, noise) with the combiner of
           aaxlu1envprim (TEXEL0 * ENVIRONMENT + PRIMITIVE for colour and alpha, which can pass 255). */
        {{0x082caf, 0x00504350, 0x129a25, 0xff35f6fb, "save1envprim", 0, 0, 0, 1, 0, 1}, 1, 0},
        /* 17 tasks from 55,714: the othermode of xlu1noise (translucent depth, full coverage, noise) with
           TEXEL0 * SHADE and alpha TEXEL0 * SHADE. */
        {{0x082caf, 0x00504a50, 0x121824, 0xff33ffff, "xlu1texnoise", 0, 1, 0, 0, 0, 1}, 1, 0},
    };
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++) elevenMode(&modes[m], 42 + m);
}

/* The full-length Windy to Barn Boys replay (with the puff's quad vertices): the 28 tasks that
   stop at "triangle cycle or combiner" in the mode of the first loss of the noise word, with the sweep of elevenMode
   and noise seeds. Salt index 44 keeps the noise seeds apart from the other sweeps. Last in build(), so no earlier
   case has a new predecessor. */
static void w2CycleCases(void) {
    /* 28 tasks from 34,737 to 54,619: xlu1shadenoise (TEXEL0, alpha TEXEL0, noise, translucent depth) with the
       coverage save. */
    static const ElevenMode mode = {{0x082caf, 0x00504b50, 0xffffff, 0xfffcf279, "xlu1saveshadenoise", 0, 0, 0, 0, 0, 1},
                                    1, 0};
    elevenMode(&mode, 44);
}

/* The glow tile of Windy to Barn Boys task 43,017 (layout glow16) in the game's three modes and in TEXEL0 * SHADE with
   the TLUT on. The game's modes: 18acaf 0c192078 / 1219ff ff17fe3f (1,081 tasks from 43,017) and 18acaf 0c1849d8
   with the same combiner (71 tasks), with primitive 00000028 and environment 000000ff, and 08ac3f 00552230 /
   121824 ff33ffff (152 tasks). Along S across the line at 48 texels and the mask at 64, at T 3, 9, 14, 15 (whose
   texels past the line read bytes 768 to 783, past the block) and 20 (past the mask); along T across the mask at
   16, at S 20, 47 and 55 (past the line). The starts are relative to the tile's origin 256.5. */
static void glow16Cases(void) {
    static const struct { uint32_t mh, ml, ch, cl; const char *name; } modes[] = {
        {0x18acaf, 0x0c192078, 0x1219ff, 0xff17fe3f, "ovf2"},
        {0x18acaf, 0x0c1849d8, 0x1219ff, 0xff17fe3f, "xlu2"},
        {0x08ac3f, 0x00552230, 0x121824, 0xff33ffff, "opa1"},
        {0x08ac3f, 0x00552078, 0x121824, 0xff33ffff, "tex"},
    };
    static const double sStarts[] = {-1.1, 30.6, 50.4}, sRows[] = {3.3, 9.6, 14.5, 15.6, 20.2};
    static const double tStarts[] = {-1.1, 6.4, 12.2, 14.6}, tColumns[] = {20.3, 47.4, 55.3};
    char name[48];
    unsigned n = 0;
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++) {
        for (unsigned i = 0; i < 15 + 12; i++) {
            int axis = i >= 15;
            double start = axis ? tStarts[(i - 15) % 4] : sStarts[i % 3];
            double across = axis ? tColumns[(i - 15) / 4] : sRows[i / 3];
            snprintf(name, sizeof name, "layout-glow16-%s-%c%d-%d", modes[m].name, axis ? 't' : 's',
                     (int)(start * 10), (int)(across * 10));
            Case *k = addRaw(name, modes[m].mh, modes[m].ml, modes[m].ch, modes[m].cl);
            k->layout = GLOW16_LAYOUT + 1;
            k->shade = m < 3 ? 0x9c5a31c0 : 0xffffffff;
            if (m < 2) {
                k->primitive = 0x00000028;
                k->environment = 0x000000ff;
            }
            k->seed = 0x6100 + n++;
            int32_t first = (int32_t)((start + 256.5) * 1048576.0), other = (int32_t)((across + 256.5) * 1048576.0);
            k->s = axis ? other : first;
            k->t = axis ? first : other;
            k->dsdx = axis ? 0x40000 : 0x140000;
            k->dtdy = axis ? 0x280000 : 0x40000;
        }
    }
}

/* The LOADTILE of Windy to Barn Boys task 48,155 (layouts lt292s2, lt292s1, lt292s3 and lt291s2) in TEXEL0 * SHADE:
   along S at T 0.3, 3.6 and 7.2 (the first, a middle and the last row of the load) from S -1.1, 60.6, 200.3 and
   250.5, and along T from -0.6 and 2.4 at S 3.3, 128.4 and 254.6. The starts are relative to the tile's origin. */
static void loadTileOffsetCases(void) {
    static const double sStarts[] = {-1.1, 60.6, 200.3, 250.5}, sRows[] = {0.3, 3.6, 7.2};
    static const double tStarts[] = {-0.6, 2.4}, tColumns[] = {3.3, 128.4, 254.6};
    char name[48];
    for (unsigned l = 0; l < LT_OFFSET_LAYOUTS; l++) {
        unsigned layout = LT292_LAYOUT + l;
        for (unsigned i = 0; i < 12 + 6; i++) {
            int axis = i >= 12;
            double start = axis ? tStarts[(i - 12) % 2] : sStarts[i % 4];
            double across = axis ? tColumns[(i - 12) / 2] : sRows[i / 4];
            snprintf(name, sizeof name, "layout-%s-%c%d-%d", layouts[layout].name, axis ? 't' : 's', (int)(start * 10),
                     (int)(across * 10));
            Case *k = addRaw(name, 0x082c3f, 0x00552078, 0x121824, 0xff33ffff);
            k->layout = layout + 1;
            k->shade = 0xffffffff;
            double s0 = layouts[layout].originS, t0 = layouts[layout].originT;
            int32_t first = (int32_t)((start + (axis ? t0 : s0)) * 1048576.0);
            int32_t other = (int32_t)((across + (axis ? s0 : t0)) * 1048576.0);
            k->s = axis ? other : first;
            k->t = axis ? first : other;
            k->dsdx = axis ? 0x40000 : 0x140000;
            k->dtdy = axis ? 0x100000 : 0x8000;
        }
    }
}

/* The full-length Windy to Barn Boys replay: the other three modes of the tasks
   that stop at "triangle cycle or combiner", each with the sweep of elevenMode
   and noise seeds. Salt indices 45 to 47 keep the noise seeds apart from the
   other sweeps. Last in build(), so no earlier case has a new predecessor. */
static void w2CycleCases2(void) {
    static const ElevenMode modes[] = {
        /* 2,671 tasks from 41,025 to 49,198: the othermode of aadecal1noise (antialiased decal depth, noise) with
           TEXEL0 * ENVIRONMENT and alpha TEXEL0. */
        {{0x082caf, 0x00404dd8, 0x12fe25, 0xfffff3f9, "aadecal1envtex", 1, 0, 1, 0, 0, 0}, 1, 0},
        /* 89 tasks from 35,990 to 54,625: the othermode of save1noise (coverage save, noise) with TEXEL0 *
           PRIMITIVE for colour and alpha. */
        {{0x082caf, 0x00504350, 0x119623, 0xff2fffff, "save1texprim", 0, 0, 0, 0, 0, 1}, 1, 0},
        /* 1 task, 43,318: aaxlu2mipshade with noise dither. */
        {{0x19acaf, 0x0c1849d8, 0x26a004, 0x1f9493ff, "aaxlu2mipshadenoise", 0, 1, 1, 0, 0, 1}, 1, 0},
    };
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++) elevenMode(&modes[m], 45 + m);
}

/* The full-length Barn to Cog Land replay past its sound stop at STATE 58,997 (with diagnostic holds of
   the gReleaseRawBanksPending store): the two modes of the 5,413 tasks that stop at "triangle
   cycle or combiner", each with the sweep of elevenMode. The combiner is TEXEL0 * TEXEL1, then (COMBINED -
   ENVIRONMENT) * SHADE + PRIMITIVE with alpha COMBINED * SHADE, which can pass 255. Salt indices 48 and 49 keep the
   noise seeds apart from the other sweeps. Last in build(), so no earlier case has a new predecessor. */
static void barnHoldCases(void) {
    static const ElevenMode modes[] = {
        /* 5,090 tasks from 61,720: two cycles, the othermode of opa2shade with the TLUT bit. */
        {{0x18ac3f, 0x0c192230, 0x111404, 0xf513feff, "opa2tex1env", 0, 1, 0, 1, 0, 1}, 0, 0},
        /* 323 tasks from 61,575: the same with decal depth and full coverage. */
        {{0x18ac3f, 0x0c184e50, 0x111404, 0xf513feff, "decal2tex1env", 1, 1, 0, 1, 0, 0}, 0, 0},
    };
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++) elevenMode(&modes[m], 48 + m);
}

/* The glow tile of Cog Land tasks 67,525 to 72,742 (layout cogci8clamp) in the game's two modes and in TEXEL0 *
   SHADE with the TLUT on. The game's modes: 08ac3f 0f0a3238 / 127e24 fffff3f9 (738 tasks from 67,525) and 08ac3f
   00552230 / 121824 ff33ffff (50 tasks from 69,809). The tile clamps both axes to 44 texels, so only columns 0 to 43 and
   rows 0 to 43 are read; the bytes of row 42 from column 32 and of all of row 43 pass 2,048. Along S across column 32,
   the clamp at 43 and below 0, at T below 0, 20, across rows 41 to 43, past the extent and past the mask at 64; along T
   across rows 42 and 43, the clamp and the mask, at S 20, 33, across the clamp at 43 and past it; along -S from S 45.7
   at rows 41 to 43, and along +S at half a texel a pixel across column 32 at rows 42 and 43. The starts are relative
   to the tile's origin 256.5. */
static void cogCi8ClampCases(void) {
    static const struct { uint32_t mh, ml, ch, cl; const char *name; } modes[] = {
        {0x08ac3f, 0x0f0a3238, 0x127e24, 0xfffff3f9, "cut"},
        {0x08ac3f, 0x00552230, 0x121824, 0xff33ffff, "opa1"},
        {0x08ac3f, 0x00552078, 0x121824, 0xff33ffff, "tex"},
    };
    static const double sStarts[] = {-1.1, 18.4, 30.6}, sRows[] = {-1.3, 20.3, 41.2, 42.3, 43.2, 47.5, 70.2};
    static const double tStarts[] = {-1.1, 30.4, 38.2, 50.6}, tColumns[] = {20.3, 33.4, 41.6, 46.4};
    static const double rRows[] = {41.6, 42.4, 43.3}, wRows[] = {42.4, 43.3};
    char name[48];
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++) {
        for (unsigned i = 0; i < 21 + 16 + 3 + 2; i++) {
            int kind = i < 21 ? 's' : i < 37 ? 't' : i < 40 ? 'r' : 'w';
            double start, across;
            int32_t dsdx, dtdy;
            if (kind == 's') {
                start = sStarts[i % 3], across = sRows[i / 3], dsdx = 0x140000, dtdy = 0x40000;
            } else if (kind == 't') {
                start = tStarts[(i - 21) % 4], across = tColumns[(i - 21) / 4], dsdx = 0x40000, dtdy = 0x280000;
            } else if (kind == 'r') {
                start = 45.7, across = rRows[i - 37], dsdx = -0x180000, dtdy = 0x40000;
            } else {
                start = 28.3, across = wRows[i - 40], dsdx = 0x80000, dtdy = 0x40000;
            }
            snprintf(name, sizeof name, "layout-cogci8clamp-%s-%c%d-%d", modes[m].name, kind, (int)(start * 10),
                     (int)(across * 10));
            Case *k = addRaw(name, modes[m].mh, modes[m].ml, modes[m].ch, modes[m].cl);
            k->layout = COG_CI8_CLAMP_LAYOUT + 1;
            k->shade = m < 2 ? 0x9c5a31c0 : 0xffffffff;
            int32_t first = (int32_t)((start + 256.5) * 1048576.0), other = (int32_t)((across + 256.5) * 1048576.0);
            k->s = kind == 't' ? other : first;
            k->t = kind == 't' ? first : other;
            k->dsdx = dsdx;
            k->dtdy = dtdy;
        }
    }
}

/* The full-length Barn to Cog Land replay past its MP3 stop at STATE 83,617 (a run
   with the trap off): the 492 tasks from 84,248 that stop at "triangle cycle or combiner" draw ENVIRONMENT for
   colour and alpha in the othermode of aaxlu1noise (082caf 005049d8: one cycle, noise dither, antialiased translucent
   depth without update, wrap coverage, colour on coverage, the FORCE_BL alpha blend). The translucent compare rejects
   every pixel over memory at the triangle's own depth, so each case has memory behind the triangle: at the far plane
   (the default), 4096 behind, at the depths of elevenMode's mem cases 1 to 4, or under zgrad's gradients. The
   combiner reads no shade, so the alpha sweep is of the environment alpha. */
static void barnEnvTriCases(void) {
    static const uint32_t mh = 0x082caf, ml = 0x005049d8, ch = 0xffffff, cl = 0xfffefb7d;
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const uint32_t seeds[] = {3, 0, 0xffffffff, 0x12345678, 0x9e3779b9, 0xdeadbeef, 0x00010000, 0x5a5a5a5a};
    static const unsigned alphas[] = {0x00, 0x40, 0x80, 0xc0, 0xff};
    static const uint32_t environments[] = {0xedd285c8, 0xffffff00, 0x000000ff, 0x80402080};
    char name[48];
    const unsigned first = caseCount;
    /* Empty and partly covered memory, 4096 behind the triangle and at the far plane. */
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned far = 0; far < 2; far++) {
            snprintf(name, sizeof name, "open-aaxlu1env-m%u-%s", covered, far ? "far0" : "o4096");
            Case *k = addRaw(name, mh, ml, ch, cl);
            if (!far) k->depth = packed(k->z + 4096);
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* Memory coverage 0 to 7 at the far plane. */
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "open-aaxlu1env-cvgfar%u", memory);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    /* elevenMode's memory colours, coverage, depths and deltas (its mem0 is in front of the triangle). */
    for (unsigned c = 1; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-aaxlu1env-mem%u", c);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(0x1234 * (c + 1)) & ~3u;
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned v = 0; v < 3; v++) {
        snprintf(name, sizeof name, "open-aaxlu1env-zgrad%u", v);
        Case *k = addRaw(name, mh, ml, ch, cl);
        if (v == 1) {
            k->dzdx = 0xffedcbaa;
            k->dzdy = 0xfdcba988;
        } else {
            k->z = 0x2c000;
            k->dzdx = 0x00123456;
            k->dzdy = 0x02345678;
        }
        if (v == 2) {
            k->depth = packed(0x2c000 + 4 * 0x11a2);
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    for (unsigned n = 0; n < sizeof seeds / sizeof seeds[0]; n++) {
        snprintf(name, sizeof name, "open-aaxlu1env-seed%u", n);
        addRaw(name, mh, ml, ch, cl)->seed = seeds[n];
    }
    /* The three other geometries at the far plane. */
    for (unsigned g = 1; g <= 3; g++)
        for (unsigned i = 0; i < 2; i++) {
            snprintf(name, sizeof name, "open-aaxlu1env-geofar%u-%u", g, i);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->geometry = g;
            if (i) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* The game's environment colour with alpha 0x00 to 0xff, on empty and on partly covered memory. */
    for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-aaxlu1env-enva%u-m%u", alphas[a], covered);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->environment = 0xedd28500 | alphas[a];
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* The game's environment (with its primitive 0 in env0) and three others. The game draws this mode in packet
       0xcf, 44 words, the packet of every case here. */
    for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++) {
        snprintf(name, sizeof name, "open-aaxlu1env-env%u", e);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->environment = environments[e];
        if (e == 0) k->primitive = 0;
        if (e & 1) {
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    /* Each case has its own seed, the seed cases keep theirs. */
    for (unsigned i = first; i < caseCount; i++)
        if (!strstr(cases[i].name, "-seed")) cases[i].seed = 0x8400 + (i - first);
}

/* The full-length Barn to Cog Land replay past prop_waveVertices (a run with the trap off):
   1,861 tasks from 96,179 stop at "triangle cycle or combiner" in 18ac3f 0c184a50 / 111404 ff13ffff: two cycles, the
   TLUT bit, translucent depth without update or antialiasing, coverage zap, the FORCE_BL alpha blend, TEXEL0 * TEXEL1
   for colour and alpha, then COMBINED * SHADE for colour and alpha. The game draws it in packet 0xcf, 44 words, the
   packet of these cases, with primitive 000000ff (or 010101ff), environment 000000ff and minimum level 18; the combiner
   reads neither colour. The translucent compare rejects every pixel over memory at the triangle's own depth, so each
   case has memory behind the triangle: at the far plane (the default), 4096 behind, at the depths of elevenMode's mem
   cases 1 to 4, or under zgrad's gradients. */
static void barnXlu2TexCases(void) {
    static const uint32_t mh = 0x18ac3f, ml = 0x0c184a50, ch = 0x111404, cl = 0xff13ffff;
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const unsigned alphas[] = {0x00, 0x40, 0x80, 0xc0, 0xff};
    static const uint32_t shades[] = {0xffffffff, 0x80408080};
    char name[48];
    const unsigned first = caseCount;
    /* Empty and partly covered memory, 4096 behind the triangle and at the far plane. */
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned far = 0; far < 2; far++) {
            snprintf(name, sizeof name, "open-xlu2texshade-m%u-%s", covered, far ? "far0" : "o4096");
            Case *k = addRaw(name, mh, ml, ch, cl);
            if (!far) k->depth = packed(k->z + 4096);
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* Memory coverage 0 to 7 at the far plane. */
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "open-xlu2texshade-cvgfar%u", memory);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    /* elevenMode's memory colours, coverage, depths and deltas (its mem0 is in front of the triangle). */
    for (unsigned c = 1; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-xlu2texshade-mem%u", c);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(0x1234 * (c + 1)) & ~3u;
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned v = 0; v < 3; v++) {
        snprintf(name, sizeof name, "open-xlu2texshade-zgrad%u", v);
        Case *k = addRaw(name, mh, ml, ch, cl);
        if (v == 1) {
            k->dzdx = 0xffedcbaa;
            k->dzdy = 0xfdcba988;
        } else {
            k->z = 0x2c000;
            k->dzdx = 0x00123456;
            k->dzdy = 0x02345678;
        }
        if (v == 2) {
            k->depth = packed(0x2c000 + 4 * 0x11a2);
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    /* The three other geometries at the far plane. */
    for (unsigned g = 1; g <= 3; g++)
        for (unsigned i = 0; i < 2; i++) {
            snprintf(name, sizeof name, "open-xlu2texshade-geofar%u-%u", g, i);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->geometry = g;
            if (i) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* Texel alpha 0 in tile 0, tile 1 (TEXEL1, the next tile) and both, on partly covered memory. Alpha 0 over fully
       covered memory leaves every pixel as it was (measured), so these cases have no fully covered twin. */
    for (unsigned tiles = 1; tiles < 4; tiles++)
        for (unsigned covered = 1; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-xlu2texshade-alpha%u-m%u", tiles, covered);
            Case *k = addRaw(name, mh, ml, ch, cl);
            for (unsigned t = 0; t < 2; t++)
                if (tiles >> t & 1) k->texels[t] &= (uint16_t)~1u;
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* Shade alpha 0x00 to 0xff, on fully and partly covered memory (alpha 0 on partly covered memory only). */
    for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++)
        for (unsigned covered = !alphas[a]; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-xlu2texshade-far-a%u-m%u", alphas[a], covered);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->shade = (k->shade & ~255u) | alphas[a];
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* Two other shades, and each tile white so that the other one shows alone. */
    for (unsigned v = 0; v < sizeof shades / sizeof shades[0]; v++) {
        snprintf(name, sizeof name, "open-xlu2texshade-shade%u", v);
        addRaw(name, mh, ml, ch, cl)->shade = shades[v];
    }
    for (unsigned t = 0; t < 2; t++) {
        snprintf(name, sizeof name, "open-xlu2texshade-white%u", t);
        addRaw(name, mh, ml, ch, cl)->texels[t] = 0xffff;
    }
    /* The game's registers in every case, and its other primitive in one. */
    for (unsigned i = first; i < caseCount; i++) {
        cases[i].primitive = 0x000000ff;
        cases[i].environment = 0x000000ff;
        cases[i].primitiveLevel = (18u << 8) | 0x80;
    }
    snprintf(name, sizeof name, "open-xlu2texshade-prim1");
    Case *k = addRaw(name, mh, ml, ch, cl);
    k->primitive = 0x010101ff;
    k->environment = 0x000000ff;
    k->primitiveLevel = (18u << 8) | 0x80;
}

/* The tile of Barn tasks 96,462 to 101,356 (layout barnci8wrap) in the game's mode (08ac3f
   00552230 / 121824 5531feff: the TLUT on, opaque depth, alpha from coverage, (TEXEL0 - ENV) * SHADE + PRIMITIVE), in
   it with the game's primitive 010101ff and environment 000000ff, and in TEXEL0 * SHADE with the TLUT on. The tile
   masks both axes to 64 texels; the bytes of rows 32 to 63 pass 2,048. Along S (1.25 texels a pixel) from S -1.1, 30.6
   and 50.4 (across the mask at 64), at T -1.3, 20.3, 31.4 (across the 2,048 seam), 32.3, 45.6, 62.6, 63.4 (across the
   mask at 64) and 140.2 (past the extent); along T (2.5 texels a row) from T -1.1, 24.4 and 52.6, at S 20.3, 47.4 and
   63.6; along -S (1.5 texels a pixel) from S 70.7 at T 31.6 and 50.4. The starts are relative to the tile's origin
   256.0. */
static void barnCi8WrapCases(void) {
    static const struct { uint32_t mh, ml, ch, cl, primitive, environment; const char *name; } modes[] = {
        {0x08ac3f, 0x00552230, 0x121824, 0x5531feff, 0, 0, "game"},
        {0x08ac3f, 0x00552230, 0x121824, 0x5531feff, 0x010101ff, 0x000000ff, "gamek"},
        {0x08ac3f, 0x00552078, 0x121824, 0xff33ffff, 0, 0, "tex"},
    };
    static const double sStarts[] = {-1.1, 30.6, 50.4}, sRows[] = {-1.3, 20.3, 31.4, 32.3, 45.6, 62.6, 63.4, 140.2};
    static const double tStarts[] = {-1.1, 24.4, 52.6}, tColumns[] = {20.3, 47.4, 63.6};
    static const double rRows[] = {31.6, 50.4};
    char name[48];
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++) {
        for (unsigned i = 0; i < 24 + 9 + 2; i++) {
            int kind = i < 24 ? 's' : i < 33 ? 't' : 'r';
            double start, across;
            int32_t dsdx, dtdy;
            if (kind == 's') {
                start = sStarts[i % 3], across = sRows[i / 3], dsdx = 0x140000, dtdy = 0x40000;
            } else if (kind == 't') {
                start = tStarts[(i - 24) % 3], across = tColumns[(i - 24) / 3], dsdx = 0x40000, dtdy = 0x280000;
            } else {
                start = 70.7, across = rRows[i - 33], dsdx = -0x180000, dtdy = 0x40000;
            }
            snprintf(name, sizeof name, "layout-barnci8wrap-%s-%c%d-%d", modes[m].name, kind, (int)(start * 10),
                     (int)(across * 10));
            Case *k = addRaw(name, modes[m].mh, modes[m].ml, modes[m].ch, modes[m].cl);
            k->layout = BARN_CI8_WRAP_LAYOUT + 1;
            k->shade = m < 2 ? 0x9c5a31c0 : 0xffffffff;
            if (modes[m].primitive) {
                k->primitive = modes[m].primitive;
                k->environment = modes[m].environment;
            }
            int32_t first = (int32_t)((start + 256.0) * 1048576.0), other = (int32_t)((across + 256.0) * 1048576.0);
            k->s = kind == 't' ? other : first;
            k->t = kind == 't' ? first : other;
            k->dsdx = dsdx;
            k->dtdy = dtdy;
        }
    }
}

/* The Bronto segment 8 replay (with the teardown list of effect_drawModelFx readable): the
   3,037 tasks from 1,609 that stop at "triangle packet format" draw the shade and depth packet (0xcd, 28 words) in the
   othermode of xlu1shadeacd with the TLUT bit (08ac3f 00504a50 / ffffff fffe793c: one cycle, translucent depth, full
   coverage, the alpha blend, SHADE and alpha SHADE; texture off), primitive and environment 000000ff. The sweep of
   cogShadeCases for this mode, with memory behind the triangle so that every case draws: the depth window behind the
   triangle over fully and partly covered memory, depth gradients, shade alpha against environment alpha (alpha 0
   over partly covered memory), memory coverage 0 to 7 at the far plane and 4,096 behind the triangle, five memories
   behind it, eight noise seeds, the span order and both scissors, and the game's registers. Last in build(), so no
   earlier case has a new predecessor. */
static void brontoShadeCases(void) {
    const uint32_t mh = 0x08ac3f, ml = 0x00504a50, ch = 0xffffff, cl = 0xfffe793c;
    static const int offsets[] = {256, 1024, 4096};
    static const unsigned alphas[] = {0, 0x40, 0x80, 0xc0, 0xff}, environments[] = {0, 0x5f, 0xff};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const uint32_t seeds[] = {3, 0, 0xffffffff, 0x12345678, 0x9e3779b9, 0xdeadbeef, 0x00010000, 0x5a5a5a5a};
    /* The shades of cogShadeCases without ffffff00, whose alpha 0 changes no fully covered pixel. */
    static const uint32_t shades[] = {0xffffffff, 0x80ff4020, 0x204080c0, 0xc0a06080};
    const unsigned first = caseCount;
    char name[48];
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "open-xlu1shadetcd-m%u-%s%d", covered, far ? "far" : "o", far ? 0 : offsets[o]);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->untextured = 1;
            k->shade = shades[1 + o % 3];
            k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned v = 0; v < 3; v++) {
        snprintf(name, sizeof name, "open-xlu1shadetcd-zgrad%u", v);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->untextured = 1;
        if (v == 1) {
            k->dzdx = 0xffedcbaa;
            k->dzdy = 0xfdcba988;
        } else {
            k->z = 0x2c000;
            k->dzdx = 0x00123456;
            k->dzdy = 0x02345678;
        }
        if (v == 2) {
            k->depth = packed(0x2c000 + 4 * 0x11a2);
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++)
        for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++) {
            snprintf(name, sizeof name, "open-xlu1shadetcd-a%u-e%u", alphas[a], environments[e]);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->untextured = 1;
            k->shade = (shades[(a + e) % 4] & ~255u) | alphas[a];
            k->environment = (k->environment & ~255u) | environments[e];
            if (!alphas[a]) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned at = 0; at < 2; at++)
        for (unsigned memory = 0; memory < 8; memory++) {
            snprintf(name, sizeof name, "open-xlu1shadetcd-cvg%s%u", at ? "near" : "far", memory);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->untextured = 1;
            k->shade = shades[memory % 4];
            k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
            k->coverage = (uint8_t)(memory & 3);
            if (at) k->depth = packed(k->z + 4096);
        }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-xlu1shadetcd-mem%u", c);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->untextured = 1;
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(0x2468 + 0x1234 * c) & ~3u;
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned n = 0; n < sizeof seeds / sizeof seeds[0]; n++) {
        snprintf(name, sizeof name, "open-xlu1shadetcd-seed%u", n);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->untextured = 1;
        k->shade = shades[n % 4];
        k->seed = seeds[n];
    }
    for (unsigned g = 1; g <= 3; g++)
        for (unsigned j = 0; j < 2; j++) {
            snprintf(name, sizeof name, "open-xlu1shadetcd-geo%u-%u", g, j);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->untextured = 1;
            k->geometry = g;
            k->shade = shades[g];
            if (j) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned j = 0; j < 2; j++) {
        snprintf(name, sizeof name, "open-xlu1shadetcd-game%u", j);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->untextured = 1;
        k->primitive = 0x000000ff;
        k->environment = 0x000000ff;
        k->shade = shades[1 + j];
        if (j) {
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    for (unsigned i = first; i < caseCount; i++)
        if (!strstr(cases[i].name, "-seed")) cases[i].seed = 0x4c00 + (i - first);
}

/* The game's two CI4 tiles of the mode open-xlu2texshade-* (18ac3f 0c184a50 / 111404 ff13ffff: TEXEL0 * TEXEL1, then
   COMBINED * SHADE, two cycles with the TLUT), with its registers (primitive 000000ff, environment 000000ff, minimum
   level 18), over memory at the far plane. TEXEL1 reads tile 1, whose origin is 15 texels left of tile 0's along S
   and 371 rows above along T, through the same masks. Along S (1.25 texels a pixel) from S -6.3, 23.6 and 55.3 at T
   9.3 and 30.6; along T (2.5 texels a row) from T -6.3 and 13.6 at S 20.3; on partly covered memory along S from
   61.7 at T 9.3. The starts are relative to tile 0's origin. */
static void barnCi4PairCases(void) {
    static const double sStarts[] = {-6.3, 23.6, 55.3}, sRows[] = {9.3, 30.6}, tStarts[] = {-6.3, 13.6};
    char name[48];
    for (unsigned i = 0; i < 6 + 2 + 1; i++) {
        int kind = i < 6 ? 's' : 't';
        double start = i < 6 ? sStarts[i % 3] : i < 8 ? tStarts[i - 6] : 61.7;
        double across = i < 6 ? sRows[i / 3] : i < 8 ? 20.3 : 9.3;
        if (i == 8) kind = 's';
        snprintf(name, sizeof name, "layout-barnci4pair-%c%d-%d%s", kind, (int)(start * 10), (int)(across * 10),
                 i == 8 ? "-m1" : "");
        Case *k = addRaw(name, 0x18ac3f, 0x0c184a50, 0x111404, 0xff13ffff);
        k->layout = BARN_CI4_PAIR_LAYOUT + 1;
        k->primitive = 0x000000ff;
        k->environment = 0x000000ff;
        k->primitiveLevel = (18u << 8) | 0x80;
        k->shade = 0xffffffff;
        if (i == 8) {
            k->coverage = 1;
            k->color &= ~1u;
        }
        int32_t first = (int32_t)((start + 386.5) * 1048576.0), other = (int32_t)((across + 371.25) * 1048576.0);
        if (kind == 't') {
            first = (int32_t)((start + 371.25) * 1048576.0);
            other = (int32_t)((across + 386.5) * 1048576.0);
        }
        k->s = kind == 't' ? other : first;
        k->t = kind == 't' ? first : other;
        k->dsdx = kind == 't' ? 0x40000 : 0x140000;
        k->dtdy = kind == 't' ? 0x280000 : 0x40000;
    }
}

/* effect_drawModelFx in Bronto segment 8 (with its teardown list readable and the shade
   row of brontoShadeCases): 943 tasks from 2,371 stop at "triangle cycle or combiner" in 08acaf 00552230 / 123824
   ff73ffff (opaque depth, alpha from coverage) and 547 from 2,404 in 08acaf 00504a50 / 123824 ff73ffff (translucent
   depth, full coverage, the alpha blend). Both draw the full packet (cf, 44 words) with TEXEL0 * SHADE and alpha
   PRIMITIVE * SHADE, the TLUT bit, the CI4 tile of layout brontoci4, environment 0 and primitive alpha 0xff (the
   opaque mode) or 0x2f to 0xf3 (the translucent mode). For each mode, with the game's registers and memory behind the triangle: empty and partly covered memory
   4,096 behind and at the far plane, memory coverage 0 to 7 at the far plane, elevenMode's memories 1 to 4, the depth
   gradients, the three other geometries, primitive alpha 0x00 to 0xff and shade alpha 0x00 to 0xff (alpha 0 over
   partly covered memory only), two other shades, and S across the mask at 64 and T across the clamp at 63. Last in
   build(), so no earlier case has a new predecessor. */
static void brontoModelFxCases(void) {
    static const struct { uint32_t ml; const char *name; } modes[] = {{0x00552230, "mfxopa"}, {0x00504a50, "mfxxlu"}};
    const uint32_t mh = 0x08acaf, ch = 0x123824, cl = 0xff73ffff;
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const unsigned alphas[] = {0x00, 0x3b, 0x80, 0xcf, 0xff};
    static const uint32_t shades[] = {0x80408080, 0xc0a060ff};
    static const double sStarts[] = {-1.1, 50.4}, sRows[] = {20.3, 62.6, 70.2};
    static const double tStarts[] = {-1.1, 50.6}, tColumns[] = {20.3, 47.4};
    char name[48];
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++) {
        const uint32_t ml = modes[m].ml;
        const unsigned first = caseCount;
        for (unsigned covered = 0; covered < 2; covered++)
            for (unsigned far = 0; far < 2; far++) {
                snprintf(name, sizeof name, "open-%s-m%u-%s", modes[m].name, covered, far ? "far0" : "o4096");
                Case *k = addRaw(name, mh, ml, ch, cl);
                if (!far) k->depth = packed(k->z + 4096);
                if (covered) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
        for (unsigned memory = 0; memory < 8; memory++) {
            snprintf(name, sizeof name, "open-%s-cvgfar%u", modes[m].name, memory);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
            k->coverage = (uint8_t)(memory & 3);
        }
        for (unsigned c = 1; c < sizeof colors / sizeof colors[0]; c++) {
            snprintf(name, sizeof name, "open-%s-mem%u", modes[m].name, c);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->color = colors[c];
            k->coverage = (uint8_t)(c & 3);
            k->depth = (uint16_t)(0x1234 * (c + 1)) & ~3u;
            k->delta = (uint8_t)(c & 3);
        }
        for (unsigned v = 0; v < 3; v++) {
            snprintf(name, sizeof name, "open-%s-zgrad%u", modes[m].name, v);
            Case *k = addRaw(name, mh, ml, ch, cl);
            if (v == 1) {
                k->dzdx = 0xffedcbaa;
                k->dzdy = 0xfdcba988;
            } else {
                k->z = 0x2c000;
                k->dzdx = 0x00123456;
                k->dzdy = 0x02345678;
            }
            if (v == 2) {
                k->depth = packed(0x2c000 + 4 * 0x11a2);
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
        for (unsigned g = 1; g <= 3; g++)
            for (unsigned i = 0; i < 2; i++) {
                snprintf(name, sizeof name, "open-%s-geofar%u-%u", modes[m].name, g, i);
                Case *k = addRaw(name, mh, ml, ch, cl);
                k->geometry = g;
                if (i) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
        for (unsigned which = 0; which < 2; which++)
            for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++)
                for (unsigned covered = !alphas[a]; covered < 2; covered++) {
                    snprintf(name, sizeof name, "open-%s-%s%u-m%u", modes[m].name, which ? "shadea" : "prima", alphas[a],
                             covered);
                    Case *k = addRaw(name, mh, ml, ch, cl);
                    if (which) k->shade = (k->shade & ~255u) | alphas[a];
                    else k->primitive = alphas[a];
                    if (covered) {
                        k->coverage = 1;
                        k->color &= ~1u;
                    }
                }
        for (unsigned v = 0; v < sizeof shades / sizeof shades[0]; v++) {
            snprintf(name, sizeof name, "open-%s-shade%u", modes[m].name, v);
            addRaw(name, mh, ml, ch, cl)->shade = shades[v];
        }
        for (unsigned i = 0; i < 6 + 4; i++) {
            int axis = i >= 6;
            double start = axis ? tStarts[(i - 6) % 2] : sStarts[i % 2];
            double across = axis ? tColumns[(i - 6) / 2] : sRows[i / 2];
            snprintf(name, sizeof name, "open-%s-%c%d-%d", modes[m].name, axis ? 't' : 's', (int)(start * 10),
                     (int)(across * 10));
            Case *k = addRaw(name, mh, ml, ch, cl);
            int32_t a0 = (int32_t)((start + 256.0) * 1048576.0), b0 = (int32_t)((across + 256.0) * 1048576.0);
            k->s = axis ? b0 : a0;
            k->t = axis ? a0 : b0;
            k->dsdx = axis ? 0x40000 : 0x140000;
            k->dtdy = axis ? 0x280000 : 0x40000;
        }
        /* The game's tile and registers in every case: environment 0, and where no case sets it, the game's primitive
           alpha: 0xff in the opaque mode, and in the translucent mode the eight most frequent values of its tasks in
           turn (none of its 547 tasks has 0xff). */
        static const uint32_t translucentAlphas[] = {0xef, 0xcf, 0x3b, 0xbf, 0x9f, 0x77, 0x2f, 0xdf};
        for (unsigned i = first; i < caseCount; i++) {
            Case *k = &cases[i];
            k->layout = BRONTO_CI4_LAYOUT + 1;
            if (!strstr(k->name, "-prima")) k->primitive = m ? translucentAlphas[(i - first) % 8] : 0x000000ff;
            k->environment = 0x00000000;
            if (!k->s && !k->t) {
                k->s = (int32_t)(259.7 * 1048576.0);
                k->t = (int32_t)(261.2 * 1048576.0);
                k->dsdx = 0x48000;
                k->dtdy = 0x98000;
            }
        }
    }
}

/* Bronto segment 8: 34 tasks from 3,344 to 21,214 stop at "triangle cycle or combiner" in
   182c3f 04d049d8 / fffe80 f514f8ff, the combiner of fog2tex (TEXEL0, then (SHADE - ENVIRONMENT) * COMBINED +
   PRIMITIVE; alpha SHADE, then COMBINED * ENVIRONMENT) in the othermode of aaxlu2fog (two cycles, the fog blend,
   antialiased translucent depth, wrap coverage, colour on coverage). They draw the full packet (cf, 44 words) over the
   I8 tile of layout brontoi8, with primitive 0, environment colour 0 with alpha 0x04 to 0xf9, fog 000000ff and blend
   colour 00000001 or 00000020. With the game's tile and registers and memory behind the triangle: empty and partly
   covered memory 4,096 behind and at the far plane, memory coverage 0 to 7 at the far plane, elevenMode's memories 1
   to 4, the depth gradients, the three other geometries, the game's environment alphas and shade alpha 0x00 to 0xff
   (alpha 0 over partly covered memory only), elevenMode's fog colours, the other blend colour, two other shades, and
   S and T across the clamp at 63. Last in build(), so no earlier case has a new predecessor. */
static void brontoFogCases(void) {
    const uint32_t mh = 0x182c3f, ml = 0x04d049d8, ch = 0xfffe80, cl = 0xf514f8ff;
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const unsigned environmentAlphas[] = {0x00, 0x04, 0x31, 0x36, 0x63, 0x68, 0x95, 0x9a, 0xc7, 0xcc, 0xf9};
    static const unsigned shadeAlphas[] = {0x00, 0x40, 0x80, 0xff};
    static const uint32_t shades[] = {0x80408080, 0xc0a060ff};
    static const double sStarts[] = {-1.1, 50.4}, sRows[] = {20.3, 62.6, 70.2};
    static const double tStarts[] = {-1.1, 50.6}, tColumns[] = {20.3, 47.4};
    const unsigned first = caseCount;
    char name[48];
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned far = 0; far < 2; far++) {
            snprintf(name, sizeof name, "open-aaxlu2fogk5-m%u-%s", covered, far ? "far0" : "o4096");
            Case *k = addRaw(name, mh, ml, ch, cl);
            if (!far) k->depth = packed(k->z + 4096);
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "open-aaxlu2fogk5-cvgfar%u", memory);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    for (unsigned c = 1; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-aaxlu2fogk5-mem%u", c);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(0x1234 * (c + 1)) & ~3u;
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned v = 0; v < 3; v++) {
        snprintf(name, sizeof name, "open-aaxlu2fogk5-zgrad%u", v);
        Case *k = addRaw(name, mh, ml, ch, cl);
        if (v == 1) {
            k->dzdx = 0xffedcbaa;
            k->dzdy = 0xfdcba988;
        } else {
            k->z = 0x2c000;
            k->dzdx = 0x00123456;
            k->dzdy = 0x02345678;
        }
        if (v == 2) {
            k->depth = packed(0x2c000 + 4 * 0x11a2);
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    for (unsigned g = 1; g <= 3; g++)
        for (unsigned i = 0; i < 2; i++) {
            snprintf(name, sizeof name, "open-aaxlu2fogk5-geofar%u-%u", g, i);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->geometry = g;
            if (i) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned a = 0; a < sizeof environmentAlphas / sizeof environmentAlphas[0]; a++)
        for (unsigned covered = !environmentAlphas[a]; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-aaxlu2fogk5-enva%u-m%u", environmentAlphas[a], covered);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->environment = environmentAlphas[a];
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned a = 0; a < sizeof shadeAlphas / sizeof shadeAlphas[0]; a++)
        for (unsigned covered = !shadeAlphas[a]; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-aaxlu2fogk5-shadea%u-m%u", shadeAlphas[a], covered);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->shade = (k->shade & ~255u) | shadeAlphas[a];
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned f = 0; f < sizeof elevenFogs / sizeof elevenFogs[0]; f++) {
        snprintf(name, sizeof name, "open-aaxlu2fogk5-fog%u", f);
        addRaw(name, mh, ml, ch, cl)->fog = elevenFogs[f];
    }
    snprintf(name, sizeof name, "open-aaxlu2fogk5-blend20");
    addRaw(name, mh, ml, ch, cl)->blend = 0x00000020;
    for (unsigned v = 0; v < sizeof shades / sizeof shades[0]; v++) {
        snprintf(name, sizeof name, "open-aaxlu2fogk5-shade%u", v);
        addRaw(name, mh, ml, ch, cl)->shade = shades[v];
    }
    for (unsigned i = 0; i < 6 + 4; i++) {
        int axis = i >= 6;
        double start = axis ? tStarts[(i - 6) % 2] : sStarts[i % 2];
        double across = axis ? tColumns[(i - 6) / 2] : sRows[i / 2];
        snprintf(name, sizeof name, "open-aaxlu2fogk5-%c%d-%d", axis ? 't' : 's', (int)(start * 10), (int)(across * 10));
        Case *k = addRaw(name, mh, ml, ch, cl);
        int32_t a0 = (int32_t)((start + 0.5) * 1048576.0), b0 = (int32_t)((across + 0.5) * 1048576.0);
        k->s = axis ? b0 : a0;
        k->t = axis ? a0 : b0;
        k->dsdx = axis ? 0x40000 : 0x140000;
        k->dtdy = axis ? 0x280000 : 0x40000;
    }
    /* The game's tile and registers in every case: primitive 0, environment alpha 0xc7 (its most frequent), fog
       000000ff and blend colour 00000001, where no case sets them. */
    for (unsigned i = first; i < caseCount; i++) {
        Case *k = &cases[i];
        k->layout = BRONTO_I8_LAYOUT + 1;
        k->primitive = 0x00000000;
        if (!strstr(k->name, "-enva")) k->environment = 0x000000c7;
        if (!strstr(k->name, "-fog")) k->fog = 0x000000ff;
        if (!strstr(k->name, "-blend")) k->blend = 0x00000001;
        if (!k->s && !k->t) {
            k->s = (int32_t)(3.7 * 1048576.0);
            k->t = (int32_t)(5.2 * 1048576.0);
            k->dsdx = 0x48000;
            k->dtdy = 0x98000;
        }
    }
}

/* Segment 9: every picture task from 1,122 to 1,270 stops at "triangle cycle or combiner" in 082c3f
   00504e50 / 127e24 55fdf8fc: (TEXEL0 - ENVIRONMENT) * SHADE + PRIMITIVE, alpha SHADE, in one cycle with
   decal depth, the alpha blend and no antialiasing (the translucent row with decal depth). They draw
   the full packet (cf, 44 words) over the four tiles clubi8m, clubi8w, clubi4 and clubi4m, with
   primitive and environment 000000ff, fog 000000ff and blend colour 00000001. The cases: the sweep of
   openedMode with the edges of the decal window over clubi8m (the tile of 123 of the 149 tasks); on
   each of the four tiles, empty and partly covered memory at the triangle's depth, shade alpha 0x40,
   0x80 and 0xff there, and S and T across 0 and across the mask or the mirror (at 64, or at 128 on T of
   the I4 tiles); and two other shades. Last in build(), so no earlier case has a new predecessor. */
static void clubDecalCases(void) {
    static const OpenedMode mode = {0x082c3f, 0x00504e50, 0x127e24, 0x55fdf8fc, "clubdecal", 1, 0, 0, 0, 0, 0};
    static const char *const tiles[] = {"i8m", "i8w", "i4", "i4m"};
    static const unsigned alphas[] = {0x40, 0x80, 0xff};
    static const uint32_t shades[] = {0x80408080, 0xc0a060ff};
    static const double starts[] = {-1.3, 60.4}, across[] = {20.3, 44.6};
    const uint32_t mh = mode.mh, ml = mode.ml, ch = mode.ch, cl = mode.cl;
    const unsigned first = caseCount;
    char name[48];
    openedMode(&mode);
    for (unsigned v = 0; v < sizeof shades / sizeof shades[0]; v++) {
        snprintf(name, sizeof name, "open-clubdecal-shade%u", v);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->depth = packed(k->z);
        k->shade = shades[v];
    }
    const unsigned firstTiles = caseCount;
    for (unsigned l = 0; l < 4; l++) {
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-clubdecal-%s-m%u", tiles[l], covered);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = CLUB_I8_MIRROR_LAYOUT + 1 + l;
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
        for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++) {
            snprintf(name, sizeof name, "open-clubdecal-%s-a%u", tiles[l], alphas[a]);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = CLUB_I8_MIRROR_LAYOUT + 1 + l;
            k->shade = (k->shade & ~255u) | alphas[a];
        }
        for (unsigned i = 0; i < 8; i++) {
            int axis = i >= 4;
            double start = starts[i % 2] + (axis && l >= 2 && i % 2 ? 64.0 : 0.0); /* T of the I4 tiles: mask 7 */
            snprintf(name, sizeof name, "open-clubdecal-%s-%c%d-%d", tiles[l], axis ? 't' : 's', (int)(start * 10),
                     (int)(across[i / 2 % 2] * 10));
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = CLUB_I8_MIRROR_LAYOUT + 1 + l;
            int32_t a0 = (int32_t)((start + 256.0) * 1048576.0), b0 = (int32_t)((across[i / 2 % 2] + 256.0) * 1048576.0);
            k->s = axis ? b0 : a0;
            k->t = axis ? a0 : b0;
            k->dsdx = axis ? 0x40000 : 0x140000;
            k->dtdy = axis ? 0x280000 : 0x40000;
        }
    }
    /* The game's registers in every case, memory at the triangle's depth where the case sets none (a decal draws only
       inside its depth window), and the tile clubi8m where the case sets no tile. */
    for (unsigned i = first; i < caseCount; i++) {
        Case *k = &cases[i];
        if (!k->layout) k->layout = CLUB_I8_MIRROR_LAYOUT + 1;
        if (i >= firstTiles) k->depth = packed(k->z);
        k->primitive = 0x000000ff;
        k->environment = 0x000000ff;
        k->fog = 0x000000ff;
        k->blend = 0x00000001;
        if (!k->s && !k->t) {
            k->s = (int32_t)(259.7 * 1048576.0);
            k->t = (int32_t)(261.2 * 1048576.0);
            k->dsdx = 0x48000;
            k->dtdy = 0x98000;
        }
    }
}

/* Segment 9: 622 picture tasks from 3,408 to 8,951 stop at "triangle cycle or combiner" in 082c3f
   00504a50 / 127e24 fffff9fc: TEXEL0 * SHADE, alpha SHADE, in one cycle with translucent depth, the
   alpha blend and no antialiasing (the othermode of the translucent row, with the combiner of the
   decal mode without ENVIRONMENT and PRIMITIVE). They draw the full packet (cf, 44 words) over
   the tile clubi8b, with primitive and environment 000000ff, fog 000000ff and blend colour
   00000001. The cases: the sweep of openedMode with shade alpha 0 to 255 at the far plane; memory
   coverage 0 to 7 at the far plane; S across 0 and the mirror at 64 and T across 0 and the mirror
   at 32; and two other shades. Last in build(), so no earlier case has a new predecessor. */
static void clubBlendCases(void) {
    static const OpenedMode mode = {0x082c3f, 0x00504a50, 0x127e24, 0xfffff9fc, "clubxlu", 0, 0, 0, 0, 0, 1};
    static const uint32_t shades[] = {0x80408080, 0xc0a060ff};
    static const double sStarts[] = {-1.3, 60.4}, tStarts[] = {-1.3, 28.6}, across[] = {9.3, 20.3};
    const uint32_t mh = mode.mh, ml = mode.ml, ch = mode.ch, cl = mode.cl;
    const unsigned first = caseCount;
    char name[48];
    openedMode(&mode);
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "open-clubxlu-cvg%u", memory);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->depth = 0xfffc;
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    for (unsigned v = 0; v < sizeof shades / sizeof shades[0]; v++) {
        snprintf(name, sizeof name, "open-clubxlu-shade%u", v);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->depth = 0xfffc;
        k->shade = shades[v];
    }
    for (unsigned i = 0; i < 8; i++) {
        int axis = i >= 4;
        double start = axis ? tStarts[i % 2] : sStarts[i % 2];
        snprintf(name, sizeof name, "open-clubxlu-%c%d-%d", axis ? 't' : 's', (int)(start * 10),
                 (int)(across[i / 2 % 2] * 10));
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->depth = 0xfffc;
        int32_t a0 = (int32_t)((start + 256.5) * 1048576.0), b0 = (int32_t)((across[i / 2 % 2] + 256.5) * 1048576.0);
        k->s = axis ? b0 : a0;
        k->t = axis ? a0 : b0;
        k->dsdx = axis ? 0x40000 : 0x140000;
        k->dtdy = axis ? 0x140000 : 0x40000;
    }
    /* The game's tile and registers in every case. */
    for (unsigned i = first; i < caseCount; i++) {
        Case *k = &cases[i];
        k->layout = CLUB_I8_BLEND_LAYOUT + 1;
        k->primitive = 0x000000ff;
        k->environment = 0x000000ff;
        k->fog = 0x000000ff;
        k->blend = 0x00000001;
        if (!k->s && !k->t) {
            k->s = (int32_t)(259.7 * 1048576.0);
            k->t = (int32_t)(261.2 * 1048576.0);
            k->dsdx = 0x48000;
            k->dtdy = 0x98000;
        }
    }
}

/* The game's registers of the two modes of segment 9 from 25,418 on (clubWhiteCases and clubEnvDecalCases): fog
   000000ff, and the tile clubi8c where the case sets none. */
static void clubRegisters(unsigned first, unsigned layout, uint32_t environment, uint32_t primitive) {
    for (unsigned i = first; i < caseCount; i++) {
        Case *k = &cases[i];
        if (!k->layout) k->layout = layout + 1;
        if (!strstr(k->name, "-env")) k->environment = environment;
        k->primitive = primitive;
        k->fog = 0x000000ff;
        if (!strstr(k->name, "-blend")) k->blend = 0x00000001;
        if (!k->s && !k->t) {
            k->s = (int32_t)(3.7 * 1048576.0);
            k->t = (int32_t)(5.2 * 1048576.0);
            k->dsdx = 0x48000;
            k->dtdy = 0x98000;
        }
    }
}

/* Segment 9: 3,019 picture tasks from 25,418 to 29,454 stop at "triangle cycle or combiner" in 082caf
   00504350 / ff9bff ff377fbf: colour 1 (white), alpha TEXEL0 * ENVIRONMENT, in the othermode of the ff9bff
   rows (noise, depth compare without update, wrap coverage, colour on coverage, the alpha blend). They draw
   the full packet (cf, 44 words) over clubstrip (2,628 tasks) or clubi8c (391), with environment ffffffff or
   ffffff4b to ffffff6e, primitive 0, 0x28 or 0xff, and blend colour 00000001 or 00000020. The cases: the
   sweep of openedMode with shade alpha 0 to 255 at the far plane, over clubi8c; on both tiles, empty and
   partly covered memory at the far plane with the game's environment alphas; S across the clamp of clubi8c
   and the 256 texels of clubstrip, and T across its two rows; and the other blend colour. Last in build(). */
static void clubWhiteCases(void) {
    static const OpenedMode mode = {0x082caf, 0x00504350, 0xff9bff, 0xff377fbf, "clubwhite", 0, 0, 0, 0, 0, 1};
    static const uint32_t environments[] = {0xffffffff, 0xffffff4b, 0xffffff6c, 0xffffff6e};
    static const char *const tiles[] = {"i8c", "strip"};
    const uint32_t mh = mode.mh, ml = mode.ml, ch = mode.ch, cl = mode.cl;
    const unsigned first = caseCount;
    char name[48];
    openedMode(&mode);
    for (unsigned l = 0; l < 2; l++)
        for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++)
            for (unsigned covered = 0; covered < 2; covered++) {
                snprintf(name, sizeof name, "open-clubwhite-%s-env%02x-m%u", tiles[l],
                         (unsigned)(environments[e] & 255), covered);
                Case *k = addRaw(name, mh, ml, ch, cl);
                k->layout = CLUB_I8_CLAMP_LAYOUT + 1 + l;
                k->environment = environments[e];
                k->depth = 0xfffc;
                if (covered) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
    static const double clampStarts[] = {-1.3, 60.4}, stripStarts[] = {-1.3, 250.4};
    for (unsigned l = 0; l < 2; l++)
        for (unsigned i = 0; i < 4; i++) {
            int axis = i >= 2;
            double start = l ? (axis ? -0.6 + i % 2 * 1.2 : stripStarts[i % 2]) : clampStarts[i % 2];
            snprintf(name, sizeof name, "open-clubwhite-%s-%c%d", tiles[l], axis ? 't' : 's', (int)(start * 10));
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = CLUB_I8_CLAMP_LAYOUT + 1 + l;
            k->depth = 0xfffc;
            int32_t a0 = (int32_t)(start * 1048576.0), b0 = (int32_t)((l ? 0.3 : 20.3) * 1048576.0);
            if (axis && l) b0 = (int32_t)(100.3 * 1048576.0);
            k->s = axis ? b0 : a0;
            k->t = axis ? a0 : b0;
            k->dsdx = axis ? 0x40000 : 0x140000;
            k->dtdy = axis ? (l ? 0x20000 : 0x140000) : 0x40000;
        }
    snprintf(name, sizeof name, "open-clubwhite-blend20");
    Case *k = addRaw(name, mh, ml, ch, cl);
    k->depth = 0xfffc;
    k->blend = 0x00000020;
    clubRegisters(first, CLUB_I8_CLAMP_LAYOUT, 0xffffff4b, 0x00000000);
}

/* Segment 9: 78 picture tasks from 28,306 to 28,865 stop at "triangle cycle or combiner" in 082caf 00404dd8 / 129a25
   ff37ffff: TEXEL0 * ENVIRONMENT for colour and alpha (the combiner of the 082caf 00504350 row), in the othermode of
   the 121a24 ff37ffff decal row (noise, antialiased decal depth, full coverage, colour on coverage). They draw the full
   packet (cf, 44 words) over clubi8c, with environment ff831e54 to ff831ec2 and primitive 0. The cases: the sweep of
   openedMode with the edges of the decal window and memory coverage 0 to 7 and shade alpha inside it; the game's
   environment alphas at the triangle's depth, over empty and partly covered memory; and two other environment
   colours. Last in build(). */
static void clubEnvDecalCases(void) {
    static const OpenedMode mode = {0x082caf, 0x00404dd8, 0x129a25, 0xff37ffff, "clubenvdecal", 1, 0, 1, 0, 0, 0};
    static const uint32_t environments[] = {0xff831e54, 0xff831e84, 0xff831ead, 0xff831ec2};
    static const uint32_t others[] = {0x40a0e0ff, 0xffffff80};
    const uint32_t mh = mode.mh, ml = mode.ml, ch = mode.ch, cl = mode.cl;
    const unsigned first = caseCount;
    char name[48];
    openedMode(&mode);
    for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-clubenvdecal-env%02x-m%u", (unsigned)(environments[e] & 255), covered);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->environment = environments[e];
            k->depth = packed(k->z);
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned v = 0; v < sizeof others / sizeof others[0]; v++) {
        snprintf(name, sizeof name, "open-clubenvdecal-envother%u", v);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->environment = others[v];
        k->depth = packed(k->z);
    }
    clubRegisters(first, CLUB_I8_CLAMP_LAYOUT, 0xff831ead, 0x00000000);
}

/* Barn to Cog Land past its audio stop (a run with the trap off): the 776 tasks from 106,553 to 107,598 that
   stop at "triangle packet format" draw the shade and depth packet (0xcd, 28 words) in the othermode of xlu1shade
   with othermode high bit 16, the texture LOD enable (09ac3f 00504a50 / 457e8a 55fdf8fc: one cycle, translucent
   depth, full coverage, the alpha blend, (SHADE - ENVIRONMENT) * PRIMITIVE_ALPHA + PRIMITIVE and alpha SHADE;
   texture off), primitive and environment 000000ff. The sweep of brontoShadeCases for this mode, with memory
   behind the triangle so that every case draws: the depth window behind the triangle over fully and partly
   covered memory, depth gradients, shade alpha against three environment colours (alpha 0 over partly covered
   memory), seven primitives (alpha 0x00 to 0xff), memory coverage 0 to 7 at the far plane and 4,096 behind the triangle, five memories behind
   it, eight noise seeds, the span order and both scissors, and the game's registers. Last in build(), so no
   earlier case has a new predecessor. */
static void barnLodShadeCases(void) {
    const uint32_t mh = 0x09ac3f, ml = 0x00504a50, ch = 0x457e8a, cl = 0x55fdf8fc;
    static const int offsets[] = {256, 1024, 4096};
    static const unsigned alphas[] = {0, 0x40, 0x80, 0xc0, 0xff};
    static const uint32_t environments[] = {0x000000ff, 0x24b46a5f, 0xffffffff};
    static const uint32_t primitives[] = {0x000000ff, 0xc8641eff, 0xffffffff, 0x80808000, 0x30609040, 0x40404080,
                                          0xc8641ec0};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const uint32_t seeds[] = {3, 0, 0xffffffff, 0x12345678, 0x9e3779b9, 0xdeadbeef, 0x00010000, 0x5a5a5a5a};
    static const uint32_t shades[] = {0xffffffff, 0x80ff4020, 0x204080c0, 0xc0a06080};
    const unsigned first = caseCount;
    char name[48];
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "open-xlu1shadelcd-m%u-%s%d", covered, far ? "far" : "o", far ? 0 : offsets[o]);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->untextured = 1;
            k->shade = shades[1 + o % 3];
            k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned v = 0; v < 3; v++) {
        snprintf(name, sizeof name, "open-xlu1shadelcd-zgrad%u", v);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->untextured = 1;
        if (v == 1) {
            k->dzdx = 0xffedcbaa;
            k->dzdy = 0xfdcba988;
        } else {
            k->z = 0x2c000;
            k->dzdx = 0x00123456;
            k->dzdy = 0x02345678;
        }
        if (v == 2) {
            k->depth = packed(0x2c000 + 4 * 0x11a2);
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++)
        for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++) {
            snprintf(name, sizeof name, "open-xlu1shadelcd-a%u-e%u", alphas[a], e);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->untextured = 1;
            k->shade = (shades[(a + e) % 4] & ~255u) | alphas[a];
            k->environment = environments[e];
            if (!alphas[a]) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned p = 0; p < sizeof primitives / sizeof primitives[0]; p++) {
        snprintf(name, sizeof name, "open-xlu1shadelcd-prim%u", p);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->untextured = 1;
        k->shade = shades[p % 4];
        k->primitive = primitives[p];
    }
    for (unsigned at = 0; at < 2; at++)
        for (unsigned memory = 0; memory < 8; memory++) {
            snprintf(name, sizeof name, "open-xlu1shadelcd-cvg%s%u", at ? "near" : "far", memory);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->untextured = 1;
            k->shade = shades[memory % 4];
            k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
            k->coverage = (uint8_t)(memory & 3);
            if (at) k->depth = packed(k->z + 4096);
        }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-xlu1shadelcd-mem%u", c);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->untextured = 1;
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(0x2468 + 0x1234 * c) & ~3u;
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned n = 0; n < sizeof seeds / sizeof seeds[0]; n++) {
        snprintf(name, sizeof name, "open-xlu1shadelcd-seed%u", n);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->untextured = 1;
        k->shade = shades[n % 4];
        k->seed = seeds[n];
    }
    for (unsigned g = 1; g <= 3; g++)
        for (unsigned j = 0; j < 2; j++) {
            snprintf(name, sizeof name, "open-xlu1shadelcd-geo%u-%u", g, j);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->untextured = 1;
            k->geometry = g;
            k->shade = shades[g];
            if (j) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned j = 0; j < 2; j++) {
        snprintf(name, sizeof name, "open-xlu1shadelcd-game%u", j);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->untextured = 1;
        k->primitive = 0x000000ff;
        k->environment = 0x000000ff;
        k->shade = shades[1 + j];
        if (j) {
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    for (unsigned i = first; i < caseCount; i++)
        if (!strstr(cases[i].name, "-seed")) cases[i].seed = 0x4e00 + (i - first);
}

/* Geometries 6 to 18: the triangle of packet() (or of geometry 1, right-major) with rows that a vertex cuts. YH, YM
   and YL in quarter pixels (s11.2); XL and its slope in s15.16, from YM. The edges above YM are those of packet(), from
   row 0, so a YH inside row 0 moves no edge; below YM the minor edge takes XL, its value at YM, with another slope.
   6 to 8: YL inside row 7 (7.25, 7.5, 7.75). 9 and 10: YH inside row 0 (0.25, 0.75). 11: YM inside row 4 (4.5).
   12: all three (YH 0.5, YM 3.25, YL 7.5). 13: right-major, YL 7.5. 14: right-major, YH 0.5, YM 4.25, YL 7.75.
   15 to 17: YM 5, then a minor edge that moves out by 2 a row, YL 7.5, 7.25 and 7.75; 18: the same right-major
   (moving left), YL 7.5. Below YL their minor edge is further out than in the cut row's admitted subrows, so only
   these shapes tell whether the subrows past YL count.
   34 to 53: game triangles of target 2 and its two forms with a sliver subrow (carrySliverCases), with all their edge
   words. Each is moved by whole multiples of 4 rows and 4 pixels, so its fractions and its dither cells stay the
   game's. */
typedef struct {
    unsigned yh, ym, yl;
    int32_t xl, dxldy;
    int rightMajor;
    /* XH, DxHDy, XM and DxMDy, or all 0: the major edge and the minor edge above YM, in place of those of packet()
       (or of geometry 1). */
    int32_t edges[4];
} RowGeometry;

static const RowGeometry rowGeometries[] = {
    {0x00, 0x1d, 0x1d, 0, 0, 0, {0}},
    {0x00, 0x1e, 0x1e, 0, 0, 0, {0}},
    {0x00, 0x1f, 0x1f, 0, 0, 0, {0}},
    {0x01, 0x20, 0x20, 0, 0, 0, {0}},
    {0x03, 0x20, 0x20, 0, 0, 0, {0}},
    {0x00, 0x12, 0x20, 0xd4000, -0x8000, 0, {0}},
    {0x02, 0x0d, 0x1e, 0xf2000, -0x8000, 0, {0}},
    {0x00, 0x1e, 0x1e, 0, 0, 1, {0}},
    {0x02, 0x11, 0x1f, 0xe6000, 0x8000, 1, {0}},
    {0x00, 0x14, 0x1e, 0xc8000, 0x20000, 0, {0}},
    {0x00, 0x14, 0x1d, 0xc8000, 0x20000, 0, {0}},
    {0x00, 0x14, 0x1f, 0xc8000, 0x20000, 0, {0}},
    {0x00, 0x14, 0x1e, 0xf8000, -0x20000, 1, {0}},
    /* 34: the apex alone in subrow 3 (a row with nothing to draw), left-major. seg13 task 8867 (18ac3f, row 169),
       168 rows up and 76 pixels left. */
    {0x07, 0x08, 0x1b, 0x40000, -0x50d8, 0, {0x4399c, -0x4ccd, 0x40000, 0x0}},
    /* 35: the apex alone in subrow 3 (a row with nothing to draw), left-major. hoverboard task 13293 (08ac3f, row
       21), 16 rows up and 212 pixels left. */
    {0x17, 0x21, 0x21, 0x88000, -0x50000, 0, {0x5f338, 0x6666, 0x59338, 0xe666}},
    /* 36: the apex alone in subrow 3 (a row with nothing to draw), right-major. seg13 task 8867 (18ac3f, row 169),
       168 rows up and 56 pixels left. */
    {0x07, 0x1b, 0x1b, 0x44000, 0x48fffb, 1, {0x18399c, -0x4ccd, 0x1af664, -0x3f330}},
    /* 37: the apex alone in subrow 3 (a row with nothing to draw), right-major. seg13 task 8867 (08ac3f, row 158),
       156 rows up and 64 pixels left. */
    {0x0b, 0x11, 0x1c, 0x54000, 0x145d1, 1, {0x9ed30, -0x3c3c, 0xc0000, -0x30000}},
    /* 38: the apex at YH, left-major, the apex pixel right of the drawn subrows. seg13 task 8883 (18ac3f, row 168),
       164 rows up and 56 pixels left. */
    {0x10, 0x25, 0x27, 0x164000, -0x247fee, 0, {0x170000, -0x34de9, 0x170000, -0x2493}},
    /* 39: the apex at YH, left-major, the apex pixel right of the drawn subrows. seg13 task 8870 (08ac3f, row 143),
       136 rows up and 64 pixels left. */
    {0x1c, 0x23, 0x25, 0x6c000, -0x87ffc, 0, {0x70000, -0x20000, 0x70000, -0x2493}},
    /* 40: the apex at YH, left-major. seg13 task 8867 (18ac3f, row 164), 160 rows up and 52 pixels left. */
    {0x11, 0x27, 0x27, 0x1c0000, -0x54fffb, 0, {0x63a30, 0x1745, 0x542ea, 0x3f45a}},
    /* 41: the apex at YH, left-major. seg13 task 8867 (08ac3f, row 158), 156 rows up and 64 pixels left. */
    {0x08, 0x0b, 0x11, 0x9c000, -0x30000, 0, {0x54000, 0x0, 0x54000, 0x5fffe}},
    /* 42: the apex at YH, left-major, in the draw's only row. seg13 task 8868 (08ac3f, row 159), 148 rows up and 68
       pixels left. */
    {0x2d, 0x30, 0x30, 0x6c000, -0xf0000, 0, {0x35556, -0x5556, 0x21556, 0x4aaa9}},
    /* 43: the apex at YH, right-major. hoverboard task 13293 (182c3f, row 16), 16 rows up and 212 pixels left. */
    {0x01, 0x05, 0x0a, 0x20000, 0x9999, 1, {0x6a390, -0x18e39, 0x75000, -0x43ffe}},
    /* 44: the apex at YH, right-major. seg13 task 8867 (08ac3f, row 154), 152 rows up and 68 pixels left. */
    {0x09, 0x1b, 0x1f, 0x5c000, 0x7bffc, 1, {0x67176, 0x13a2d, 0x6ce3a, -0x38e4}},
    /* 45: the apex at YH, right-major, in the draw's only row. seg13 task 8876 (08ac3f, row 158), 156 rows up and 68
       pixels left. */
    {0x08, 0x0b, 0x0c, 0x44000, 0xefff8, 1, {0x4c000, 0x33ffe, 0x4c000, -0xaaab}},
    /* 46: the apex at YH in subrow 2, left-major, the apex pixel right of the drawn subrows. seg13 task 8879
       (08ac3f, row 158), 152 rows up and 64 pixels left. */
    {0x1a, 0x23, 0x25, 0x6c000, -0x57ffe, 0, {0x78ba4, -0x11746, 0x70e3c, -0x1c72}},
    /* 47: the apex at YH at x fraction 0x8000 (subrow 0), left-major. seg13 task 8869 (18ac3f, row 162), 160 rows up
       and 56 pixels left. */
    {0x08, 0x19, 0x20, 0x190000, -0xb2490, 0, {0x68000, -0x2aab, 0x68000, 0x45a56}},
    /* 48: the apex at YH in subrow 2 at x fraction 0x8000, left-major. seg13 task 8890 (182c3f, row 16), 12 rows up
       and 212 pixels left. */
    {0x12, 0x18, 0x19, 0x3c000, -0x5fffd, 0, {0x3db70, -0xb6dc, 0x36aac, 0x2aaa}},
    /* 49: the apex at YH in subrow 2, right-major. seg13 task 8870 (182c3f, row 16), 12 rows up and 212 pixels left. */
    {0x12, 0x17, 0x19, 0x4c000, 0x77ffc, 1, {0x92494, -0x4925, 0xab334, -0x36666}},
    /* 50: the apex at YH at x fraction 0x8000 (subrow 0), right-major. seg13 task 8867 (08ac3f, row 163), 160 rows
       up and 60 pixels left. */
    {0x0c, 0x10, 0x12, 0x28000, 0x9fffb, 1, {0x68000, 0xaaaa, 0x68000, -0x3fffe}},
    /* 51: the apex at YH in subrow 2 at x fraction 0x8000, right-major. seg13 task 8890 (182c3f, row 16), 12 rows up
       and 208 pixels left. */
    {0x12, 0x13, 0x19, 0x58000, 0x7fff, 1, {0x7db70, -0xb6dc, 0xb8000, -0x7fffc}},
    /* 52: the apex alone in subrow 3 at x fraction 0x8000, left-major. seg13 task 8874 (18ac3f, row 162), 160 rows
       up and 56 pixels left. */
    {0x0b, 0x1e, 0x24, 0x198000, -0xd5552, 0, {0x69eba, -0x28f6, 0x38006, 0x3ffff}},
    /* 53: the apex alone in subrow 3 at x fraction 0x8000, right-major. seg13 task 8873 (182c3f, row 16), 16 rows up
       and 212 pixels left. */
    {0x03, 0x07, 0x09, 0x54000, 0x77ffc, 1, {0x9c002, -0x5556, 0xcb000, -0x43ffe}},
};

/* rowGeometries[0] to [12] are geometries 6 to 18. The entries after them are geometries 28 on, because 19 to 27 are
   the scissor shapes of packet(). */
enum { CUT_ROW_SHAPES = 13, SLIVER_GEOMETRY = 34 };

static const RowGeometry *rowGeometry(unsigned geometry) {
    const unsigned count = sizeof rowGeometries / sizeof rowGeometries[0];
    if (geometry >= 6 && geometry < 6 + CUT_ROW_SHAPES) return &rowGeometries[geometry - 6];
    if (geometry >= SLIVER_GEOMETRY && geometry - SLIVER_GEOMETRY < count - CUT_ROW_SHAPES)
        return &rowGeometries[CUT_ROW_SHAPES + geometry - SLIVER_GEOMETRY];
    return NULL;
}

/* The carried memory colour after and within draws whose rows a vertex cuts (geometries 6 to 18, rowGeometries): the
   carry-prior cases with the prior triangle (target 2, or its one-cycle form) in each such geometry before a target
   2 draw in geometry 0; target 2 in each such geometry from a carried value (its spans after a cut row read the value
   that row left); and both. Barn to Cog Land loses the value at 454,275 setter draws to task 109,018, 95% of them
   with YL inside a row. Last in build(), so no earlier case has a new predecessor. */
static void carryRowCases(void) {
    static const uint32_t environments[] = {0xffffff20, 0xffffff80, 0xffffffff, 0x80c0ff40};
    const uint32_t mh = 0x18ac3f, ml = 0x005041c8, ch = 0x12fe25, cl = 0xfffffbfd;
    const unsigned shapes = CUT_ROW_SHAPES;
    char name[48];
    for (unsigned n = 0; n < 4 * shapes; n++) {
        unsigned g = 6 + n % shapes, kind = n / shapes;
        if (kind < 2) snprintf(name, sizeof name, "carry-rows-prior%c%u", kind ? 'a' : 'b', g);
        else if (kind == 2) snprintf(name, sizeof name, "carry-rows-g%u", g);
        else snprintf(name, sizeof name, "carry-rows-both%u", g);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->layout = COG_MIP_LAYOUT + 1;
        k->noDepth = 1;
        k->keepMajor = 1;
        k->levels = 3;
        k->pattern = 1;
        k->hasCarry = 1;
        k->carry = carries[n % 7];
        k->geometry = kind >= 2 ? g : 0;
        if (kind != 2) {
            k->priorHigh = kind == 1 ? 0x08ac3f : mh;
            k->priorGeometry = g;
        }
        k->environment = environments[1 + n % 3];
        k->s = (int32_t)(3.7 * 1048576.0);
        k->t = (int32_t)(5.2 * 1048576.0);
        k->dsdx = 0x90000;
        k->dtdy = 0x130000;
    }
}

/* Hoverboard segment 10 (trap off, development survey): picture tasks 5,025 to 18,054 draw four modes that the gate
   stops at "triangle cycle or combiner" (772 tasks draw the first three, 46 the fourth). All four have the second
   cycle of aaxlu2tlut, (SHADE - ENVIRONMENT) * COMBINED + PRIMITIVE and alpha COMBINED * ENVIRONMENT, noise dither
   and the TLUT bit. The first: TEXEL0 and alpha TEXEL0 * SHADE in the othermode of ovf2envnoise (antialiased opaque
   depth), over the game's tiles cogci4 and hoverci8 (each in all 772 tasks). The other three: the two-cycle mip
   with LOD (TEXEL1 - TEXEL0) * LOD_FRACTION + TEXEL0 in that othermode, with coverage times alpha and the coverage
   blend, and with antialiased translucent depth, over the game's mip chain cogmip. The game's registers: primitive
   00000000 with level 0, environment 000000ff (alpha 0 to 0xd9 in the fourth mode), fog 000000ff and blend colour
   00000001. Each mode has the sweep of elevenMode (salt indices 50 to 53), then on the game's tile with the game's
   registers: S and T across the tile and past its clamped edges, five memories, memory coverage 0 to 7 at the far
   plane, and in the mip modes five environment alphas of the fourth mode and texel steps of 0.75 to 6 texels a
   pixel across the levels of the chain. Last in build(), so no earlier case has a new predecessor. */
static void hoverCycleCases(void) {
    static const ElevenMode modes[] = {
        {{0x18acaf, 0x0c192078, 0xff9880, 0xf514feff, "opa2tlutnoise", 0, 1, 0, 1, 0, 1}, 1, 0},
        {{0x19acaf, 0x0c192078, 0x26a080, 0x151492ff, "opa2miptlut", 0, 1, 0, 1, 0, 1}, 1, 0},
        {{0x19acaf, 0x0c193078, 0x26a080, 0x151492ff, "cvga2miptlut", 0, 1, 0, 1, 0, 1}, 1, 0},
        {{0x19acaf, 0x0c1849d8, 0x26a080, 0x151492ff, "aaxlu2miptlut", 0, 1, 1, 1, 0, 1}, 1, 0},
    };
    static const double starts[] = {-3.3, 0.2, 9.6, 20.4, 28.7, 31.6};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const uint32_t environments[] = {0x00000000, 0x0000001f, 0x0000005d, 0x000000ba, 0x000000d9};
    static const int32_t steps[] = {0xc0000, 0x180000, 0x300000, 0x600000};
    char name[48];
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++) {
        const OpenedMode *mode = &modes[m].mode;
        const int mip = m > 0;
        const unsigned first = caseCount;
        elevenMode(&modes[m], 50 + m);
        const unsigned game = caseCount;
        for (unsigned axis = 0; axis < 2; axis++)
            for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
                snprintf(name, sizeof name, "open-%s-game-%c%d", mode->name, axis ? 't' : 's', (int)(starts[i] * 10));
                Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
                int32_t start = (int32_t)((starts[i] + 0.5) * 1048576.0), other = (int32_t)(12.3 * 1048576.0);
                k->s = axis ? other : start;
                k->t = axis ? start : other;
                k->dsdx = axis ? 0x40000 : 0x100000;
                k->dtdy = axis ? 0x200000 : 0x40000;
            }
        for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
            snprintf(name, sizeof name, "open-%s-game-mem%u", mode->name, c);
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            k->color = colors[c];
            k->coverage = (uint8_t)(c & 3);
            k->depth = (uint16_t)(0x2468 + 0x1234 * c) & ~3u;
            k->delta = (uint8_t)(c & 3);
        }
        for (unsigned memory = 0; memory < 8; memory++) {
            snprintf(name, sizeof name, "open-%s-game-cvg%u", mode->name, memory);
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
            k->coverage = (uint8_t)(memory & 3);
        }
        for (unsigned e = 0; mip && e < sizeof environments / sizeof environments[0]; e++)
            for (unsigned covered = 0; covered < 2; covered++) {
                snprintf(name, sizeof name, "open-%s-game-env%02x-m%u", mode->name, (unsigned)environments[e], covered);
                Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
                k->environment = environments[e];
                if (covered) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
        for (unsigned g = 0; mip && g < sizeof steps / sizeof steps[0]; g++) {
            snprintf(name, sizeof name, "open-%s-game-lod%u", mode->name, g);
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            k->s = (int32_t)(1.3 * 1048576.0);
            k->t = (int32_t)(2.1 * 1048576.0);
            k->dsdx = k->dtdy = steps[g];
        }
        /* The game's tile and registers in the cases after the sweep. */
        for (unsigned i = game; i < caseCount; i++) {
            Case *k = &cases[i];
            k->layout = (mip ? COG_MIP_LAYOUT : COG_CI4_LAYOUT) + 1;
            if (mip) k->levels = 3;
            k->primitive = 0x00000000;
            k->primitiveLevel = 0;
            if (!strstr(k->name, "-env")) k->environment = 0x000000ff;
            k->fog = 0x000000ff;
            k->blend = 0x00000001;
            if (!k->s && !k->t) {
                k->s = (int32_t)(3.7 * 1048576.0);
                k->t = (int32_t)(5.2 * 1048576.0);
                k->dsdx = 0x90000;
                k->dtdy = 0x130000;
            }
        }
        /* Each case has its own seed, the seed cases of the sweep keep theirs. */
        for (unsigned i = game; i < caseCount; i++) cases[i].seed = 0x5600 + 0x80 * m + (i - first);
    }
    /* The first mode also draws over a 64 x 32 CI8 tile with a clamp (the shape of its second tile in the game),
       hoverci8: S and T across it and past its clamped edges, five memories and memory coverage 0 to 7 at the far
       plane, with the game's registers. The starts are relative to the tile's origin. */
    static const double ci8S[] = {-3.3, 0.2, 20.4, 40.2, 60.6, 63.8}, ci8T[] = {-3.3, 0.2, 9.6, 20.4, 28.7, 31.6};
    const OpenedMode *mode = &modes[0].mode;
    const double s0 = layouts[HOVER_CI8_LAYOUT].originS, t0 = layouts[HOVER_CI8_LAYOUT].originT;
    const unsigned ci8 = caseCount;
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < 6; i++) {
            double at = axis ? ci8T[i] : ci8S[i];
            snprintf(name, sizeof name, "open-%s-ci8-%c%d", mode->name, axis ? 't' : 's', (int)(at * 10));
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            int32_t start = (int32_t)(((axis ? t0 : s0) + at) * 1048576.0);
            int32_t other = (int32_t)(((axis ? s0 : t0) + 11.8) * 1048576.0);
            k->s = axis ? other : start;
            k->t = axis ? start : other;
            k->dsdx = axis ? 0x40000 : 0x200000;
            k->dtdy = axis ? 0x200000 : 0x40000;
        }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-%s-ci8-mem%u", mode->name, c);
        Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(0x2468 + 0x1234 * c) & ~3u;
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "open-%s-ci8-cvg%u", mode->name, memory);
        Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    for (unsigned i = ci8; i < caseCount; i++) {
        Case *k = &cases[i];
        k->layout = HOVER_CI8_LAYOUT + 1;
        k->primitive = 0x00000000;
        k->primitiveLevel = 0;
        k->environment = 0x000000ff;
        k->fog = 0x000000ff;
        k->blend = 0x00000001;
        k->seed = 0x5800 + (i - ci8);
        if (!k->s && !k->t) {
            k->s = (int32_t)((s0 + 7.2) * 1048576.0);
            k->t = (int32_t)((t0 + 4.7) * 1048576.0);
            k->dsdx = 0x90000;
            k->dtdy = 0x130000;
        }
    }
}

/* Hoverboard segment 10 past task 18,056 (a development survey): the modes that the gate
   stops at "triangle cycle or combiner" from task 18,056 on, each with the sweep of elevenMode
   (salt indices 54 and on), then cases on the game's tiles with the game's registers. build()
   makes the modes from..to - 1 of the list: the first four before hoverDecalCases and the
   later ones after it, so that each new set of cases comes last and no earlier case has a new
   predecessor. A mode's seeds and salt follow its index in the list, not its place in build().
   - aaopa1full, 08ac3f 00552278 / 121824 5531feff: the antialiased opaque surface of singleOpaque (00552078) with full
     coverage in place of the clamp, (TEXEL0 - ENVIRONMENT) * SHADE + PRIMITIVE and alpha TEXEL0 * SHADE, with the
     TLUT bit (28,213 tasks from 18,056, among them the stop of task 38,826). The game's tiles are the CI4 64 x 64
     tile brontoci4 (a clamp along T) and the same tile with a mirror along T, here hoverci4m (CI4 64 x 32 with a
     mirror along T, from the port's own values), with primitive 000000ff at minimum level 18, environment
     000000ff, fog 000000ff and blend colour 00000001.
   - aaxlu1shadezu, 082caf 005049f8 / ffffff fffcf279: TEXEL0 and alpha TEXEL0 (G_CC_DECALRGBA) in the othermode of
     aaxlu1noise (005049d8) with depth update, noise dither (19,218 tasks from 21,670, among them task 38,826). Its
     cases here keep the default RGBA16 tile, with primitive ffffffff, environment ffffffff, fog 000000ff and blend
     colour 00000001; the cases on the game's RGBA32 tiles are in hoverDecalCases.
   - opa1cut, 082c3f 00553078 / 127e24 55fdf2f9: the masked row without the TLUT bit, (TEXEL0 - ENVIRONMENT) * SHADE +
     PRIMITIVE and alpha TEXEL0, the antialiased opaque surface with coverage times alpha and alpha from coverage
     (16,593 tasks from 18,056). The game's tile is an RGBA16 64 x 32 tile with a mirror along T. The cases use
     hoverrgba16m (RGBA16 16 x 128 with a mirror along T, from the port's own values), with the registers of
     aaopa1full.
   - aaxlu2texenv, 182caf 005049f8 / 12fec3 f5fff238: TEXEL0 * ENVIRONMENT, then (1 - ENVIRONMENT) * PRIMITIVE +
     COMBINED, with alpha TEXEL0, in aaxlu1shadezu's blender in two cycles (234 tasks from 22,776). The game's tile
     is RGBA32 16 x 16 at the extent 0 to 15 (rgba32w16z, task 22,776), with environment 000000ff (layout 0) and
     ffffffff (layout 1), primitive 000000ff, fog 0 and the depth of aaxlu1shadezu's cases "-cvgNz". Its first
     blender cycle reads the carried memory colour, so each case sets that value (carries[]), like notlut-*, and
     the cases "-carryG-cC" draw over the memory pattern in the four geometries.
   - opa2mipcut, 19ac3f 0c193078 / 26a004 15fc92f8: the two-cycle mip (TEXEL1 - TEXEL0) * LOD_FRACTION + TEXEL0 on
     colour and alpha, then (COMBINED - ENVIRONMENT) * SHADE + PRIMITIVE with alpha COMBINED, in the antialiased opaque
     surface with coverage times alpha and alpha from coverage (3,821 tasks from 18,056). The game draws it over a CI8
     mip chain of five tiles; the cases use hovermip8 (five CI8 tiles, the port's own values) with the level field 4
     and the registers of aaopa1full, and also texel steps of 0.75 to 6 texels a pixel across the levels.
   - aaxlu2det, 1dacaf 0c1849f8 / 26a080 1f1093ff: the two-cycle mip with detail and the TLUT, then SHADE * COMBINED
     with alpha COMBINED * SHADE, in aaxlu1shadezu's blender in the second cycle (1,484 tasks from 36,815). The game
     draws it over an IA4 detail tile and a CI4 chain of five tiles; the cases use hoverdet4 (the port's own values)
     with the level field 4, primitive ffffffff at minimum level 18, environment ffffffff, fog 000000ff and blend
     00000020, and also texel steps of 1/8 to 1/2 texel a pixel, where the detail tile counts. */
static void hoverLaterCases(unsigned from, unsigned to) {
    static const struct {
        ElevenMode mode;
        unsigned layoutCount, layouts[2]; /* no layout: the game's cases keep the default tile */
        uint32_t primitive, primitiveLevel, environment, fog, blend;
        int nearDepth; /* the depth of the cases "-cvgNz", from the triangle's own: translucent depth passes only past it */
        uint32_t secondEnvironment; /* if not 0, the environment of the second layout's cases */
        int carried; /* the first blender cycle reads the carried memory colour: each case sets it (carries[]) */
        unsigned levels; /* the level field of the game's cases */
    } modes[] = {
        {{{0x08ac3f, 0x00552278, 0x121824, 0x5531feff, "aaopa1full", 1, 1, 1, 0, 0, 1}, 0, 0},
         2, {BRONTO_CI4_LAYOUT, HOVER_CI4_MIRROR_LAYOUT}, 0x000000ff, 0xf200, 0x000000ff, 0x000000ff, 0x00000001, 0, 0,
         0, 0},
        {{{0x082caf, 0x005049f8, 0xffffff, 0xfffcf279, "aaxlu1shadezu", 1, 0, 1, 0, 0, 1}, 1, 0},
         0, {0, 0}, 0xffffffff, 0, 0xffffffff, 0x000000ff, 0x00000001, 4096, 0, 0, 0},
        {{{0x082c3f, 0x00553078, 0x127e24, 0x55fdf2f9, "opa1cut", 1, 1, 1, 0, 0, 1}, 0, 0},
         1, {HOVER_RGBA16_MIRROR_LAYOUT, 0}, 0x000000ff, 0xf200, 0x000000ff, 0x000000ff, 0x00000001, 0, 0, 0, 0},
        {{{0x182caf, 0x005049f8, 0x12fec3, 0xf5fff238, "aaxlu2texenv", 1, 0, 1, 0, 0, 1}, 1, 0},
         2, {RGBA32_WRAP0_LAYOUT, RGBA32_WRAP0_LAYOUT}, 0x000000ff, 0, 0x000000ff, 0x00000000, 0x00000001, 4096,
         0xffffffff, 1, 0},
        {{{0x19ac3f, 0x0c193078, 0x26a004, 0x15fc92f8, "opa2mipcut", 1, 1, 1, 0, 0, 1}, 0, 0},
         1, {HOVER_MIP8_LAYOUT, 0}, 0x000000ff, 0xf200, 0x000000ff, 0x000000ff, 0x00000001, 0, 0, 0, 4},
        {{{0x1dacaf, 0x0c1849f8, 0x26a080, 0x1f1093ff, "aaxlu2det", 1, 0, 1, 0, 1, 1}, 1, 0},
         1, {HOVER_DETAIL_LAYOUT, 0}, 0xffffffff, 0xf200, 0xffffffff, 0x000000ff, 0x00000020, 4096, 0, 0, 4},
    };
    static const double starts[] = {-3.3, 0.2, 20.4, 40.2, 60.6, 63.8};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    char name[48];
    for (unsigned m = from; m < to && m < sizeof modes / sizeof modes[0]; m++) {
        const OpenedMode *mode = &modes[m].mode.mode;
        const unsigned first = caseCount;
        elevenMode(&modes[m].mode, 54 + m);
        for (unsigned l = 0; l < (modes[m].layoutCount ? modes[m].layoutCount : 1); l++) {
            const int tiled = modes[m].layoutCount != 0;
            const unsigned game = caseCount;
            for (unsigned axis = 0; tiled && axis < 2; axis++)
                for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
                    snprintf(name, sizeof name, "open-%s-g%u-%c%d", mode->name, l, axis ? 't' : 's', (int)(starts[i] * 10));
                    Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
                    const double s0 = tiled ? layouts[modes[m].layouts[l]].originS : 0;
                    const double t0 = tiled ? layouts[modes[m].layouts[l]].originT : 0;
                    int32_t start = (int32_t)((starts[i] + (axis ? t0 : s0)) * 1048576.0);
                    int32_t other = (int32_t)((12.3 + (axis ? s0 : t0)) * 1048576.0);
                    k->s = axis ? other : start;
                    k->t = axis ? start : other;
                    k->dsdx = axis ? 0x40000 : 0x200000;
                    k->dtdy = axis ? 0x200000 : 0x40000;
                }
            for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
                snprintf(name, sizeof name, "open-%s-g%u-mem%u", mode->name, l, c);
                Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
                k->color = colors[c];
                k->coverage = (uint8_t)(c & 3);
                k->depth = (uint16_t)(0x2468 + 0x1234 * c) & ~3u;
                k->delta = (uint8_t)(c & 3);
            }
            /* Memory coverage 0 to 7 at the far plane and at the triangle's own depth, and the span order and the
               scissors over partly covered memory. The starts are relative to the tile's origin. */
            for (unsigned memory = 0; memory < 16; memory++) {
                snprintf(name, sizeof name, "open-%s-g%u-cvg%u%s", mode->name, l, memory & 7, memory < 8 ? "" : "z");
                Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
                k->color = (uint16_t)((k->color & ~1u) | ((memory & 7) >> 2));
                k->coverage = (uint8_t)(memory & 3);
                if (memory >= 8) k->depth = packed((unsigned)((int)k->z + modes[m].nearDepth));
            }
            static const int32_t steps[] = {0xc0000, 0x180000, 0x300000, 0x600000};
            for (unsigned g = 0; modes[m].levels && g < sizeof steps / sizeof steps[0]; g++) {
                snprintf(name, sizeof name, "open-%s-g%u-lod%u", mode->name, l, g);
                Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
                k->s = (int32_t)((layouts[modes[m].layouts[l]].originS + 1.3) * 1048576.0);
                k->t = (int32_t)((layouts[modes[m].layouts[l]].originT + 2.1) * 1048576.0);
                k->dsdx = k->dtdy = steps[g];
            }
            static const int32_t magnified[] = {0x20000, 0x40000, 0x80000};
            for (unsigned g = 0; modes[m].levels && mode->detail && g < sizeof magnified / sizeof magnified[0]; g++) {
                snprintf(name, sizeof name, "open-%s-g%u-mag%u", mode->name, l, g);
                Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
                k->s = (int32_t)((layouts[modes[m].layouts[l]].originS + 3.3) * 1048576.0);
                k->t = (int32_t)((layouts[modes[m].layouts[l]].originT + 6.1) * 1048576.0);
                k->dsdx = k->dtdy = magnified[g];
            }
            for (unsigned g = 1; g <= 3; g++) {
                snprintf(name, sizeof name, "open-%s-g%u-geo%u", mode->name, l, g);
                Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
                k->geometry = g;
                k->coverage = 1;
                k->color &= ~1u;
            }
            /* A mode that reads the carried memory colour: a memory pattern in the four geometries, so that each
               span's first pixel shows which pixel the span before left. */
            for (unsigned g = 0; modes[m].carried && g < 8; g++) {
                snprintf(name, sizeof name, "open-%s-g%u-carry%u-c%u", mode->name, l, g % 4, g / 4 * 3);
                Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
                k->pattern = 1;
                k->geometry = g % 4;
                k->coverage = (uint8_t)(g / 4 * 3);
            }
            for (unsigned i = game; i < caseCount; i++) {
                Case *k = &cases[i];
                if (tiled) k->layout = modes[m].layouts[l] + 1;
                if (modes[m].levels) k->levels = modes[m].levels;
                k->primitive = modes[m].primitive;
                k->primitiveLevel = modes[m].primitiveLevel;
                k->environment = l && modes[m].secondEnvironment ? modes[m].secondEnvironment : modes[m].environment;
                k->fog = modes[m].fog;
                k->blend = modes[m].blend;
                if (tiled && !k->s && !k->t) {
                    k->s = (int32_t)(259.7 * 1048576.0);
                    k->t = (int32_t)(261.2 * 1048576.0);
                    k->dsdx = 0x90000;
                    k->dtdy = 0x130000;
                }
            }
        }
        for (unsigned i = first; i < caseCount; i++) {
            if (!strstr(cases[i].name, "-seed")) cases[i].seed = 0x5a00 + 0x100 * m + (i - first);
            if (modes[m].carried) {
                cases[i].hasCarry = 1;
                cases[i].carry = carries[(i - first) % 7];
            }
        }
    }
}

/* The game's tiles of aaxlu1shadezu, 082caf 005049f8 / ffffff fffcf279 (TEXEL0 and alpha TEXEL0, in the othermode of
   aaxlu1noise with depth update and noise dither; hoverLaterCases has its sweep on the default tile). In the
   hoverboard prefix it draws over RGBA32 16 x 16 with mask 4 and wrap at the extent 0 to 15 (22,631 states from
   task 21,670: the layout rgba32w16z) and over RGBA32 32 x 32 with mask 5 and wrap at the extent 0 to 31 (65
   states from task 23,432: the layout rgba32w, the same format, size and wrap at the extent 256.5 to 287.5).
   The game's registers are primitive ffffffff, environment ffffffff, fog 000000ff and blend colour 00000001 or
   00000020. For each tile: S and T across the tile, five memories, memory coverage 0 to 7 at the far plane and
   4,096 depth units past the triangle's own depth, the span order and both scissors, and the blend colour
   00000020. Last in build(), so no earlier case has a new predecessor. */
static void hoverDecalCases(void) {
    static const unsigned tiles[] = {RGBA32_WRAP0_LAYOUT, RGBA32_NOISE_LAYOUT};
    static const double starts[] = {-3.3, 0.2, 7.6, 15.4, 20.2, 31.8};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    const uint32_t mh = 0x082caf, ml = 0x005049f8, ch = 0xffffff, cl = 0xfffcf279;
    char name[48];
    const unsigned first = caseCount;
    for (unsigned l = 0; l < sizeof tiles / sizeof tiles[0]; l++) {
        const unsigned game = caseCount;
        const double s0 = layouts[tiles[l]].originS, t0 = layouts[tiles[l]].originT;
        for (unsigned axis = 0; axis < 2; axis++)
            for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
                snprintf(name, sizeof name, "decalzu-g%u-%c%d", l, axis ? 't' : 's', (int)(starts[i] * 10));
                Case *k = addRaw(name, mh, ml, ch, cl);
                int32_t start = (int32_t)((starts[i] + (axis ? t0 : s0)) * 1048576.0);
                int32_t other = (int32_t)((5.3 + (axis ? s0 : t0)) * 1048576.0);
                k->s = axis ? other : start;
                k->t = axis ? start : other;
                k->dsdx = axis ? 0x40000 : 0x100000;
                k->dtdy = axis ? 0x100000 : 0x40000;
            }
        for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
            snprintf(name, sizeof name, "decalzu-g%u-mem%u", l, c);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->color = colors[c];
            k->coverage = (uint8_t)(c & 3);
            k->depth = (uint16_t)(0x2468 + 0x1234 * c) & ~3u;
            k->delta = (uint8_t)(c & 3);
        }
        for (unsigned memory = 0; memory < 16; memory++) {
            snprintf(name, sizeof name, "decalzu-g%u-cvg%u%s", l, memory & 7, memory < 8 ? "" : "z");
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->color = (uint16_t)((k->color & ~1u) | ((memory & 7) >> 2));
            k->coverage = (uint8_t)(memory & 3);
            if (memory >= 8) k->depth = packed((unsigned)((int)k->z + 4096));
        }
        for (unsigned g = 1; g <= 3; g++) {
            snprintf(name, sizeof name, "decalzu-g%u-geo%u", l, g);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->geometry = g;
            k->coverage = 1;
            k->color &= ~1u;
        }
        for (unsigned c = 0; c < 2; c++) {
            snprintf(name, sizeof name, "decalzu-g%u-blend%u", l, c);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->color = colors[c + 1];
        }
        for (unsigned i = game; i < caseCount; i++) {
            Case *k = &cases[i];
            k->layout = tiles[l] + 1;
            k->primitive = k->environment = 0xffffffff;
            k->fog = 0x000000ff;
            k->blend = strstr(k->name, "-blend") ? 0x00000020 : 0x00000001;
            if (!k->s && !k->t) {
                k->s = (int32_t)((s0 + 3.7) * 1048576.0);
                k->t = (int32_t)((t0 + 5.2) * 1048576.0);
                k->dsdx = 0x90000;
                k->dtdy = 0x130000;
            }
        }
    }
    for (unsigned i = first; i < caseCount; i++) cases[i].seed = 0x6100 + (i - first);
}

/* The game's tile of aaxlu1shade, 082caf 005049d8 / ffffff fffcf279: TEXEL0 and alpha TEXEL0 (G_CC_DECALRGBA) in the
   othermode of aaxlu1noise (antialiased translucent depth without depth update, wrap coverage, colour on coverage,
   noise dither). particle_drawSpinDebris of Cog Land draws it (1,068 tasks from 1,378) over RGBA32 16 x 16 with mask
   4 and wrap at the extent 0 to 15: the layout rgba32w16z. The game's registers are primitive 00000000, environment
   00000000, fog 000000ff and blend colour 00000001. The openedCases sweep of this mode keeps the default RGBA16 tile,
   with one opaque texel. These cases read the tile's texels, whose alphas reach the alpha blend: S and T across the
   tile, five memories, memory coverage 0 to 7 at the far plane and 4,096 depth units past the triangle's own depth,
   and the span order and both scissors. Last in build(), so no earlier case has a new predecessor. */
static void spinDebrisCases(void) {
    static const double starts[] = {-3.3, 0.2, 7.6, 15.4, 20.2, 31.8};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    const uint32_t mh = 0x082caf, ml = 0x005049d8, ch = 0xffffff, cl = 0xfffcf279;
    const double s0 = layouts[RGBA32_WRAP0_LAYOUT].originS, t0 = layouts[RGBA32_WRAP0_LAYOUT].originT;
    char name[48];
    const unsigned first = caseCount;
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
            snprintf(name, sizeof name, "spindebris-%c%d", axis ? 't' : 's', (int)(starts[i] * 10));
            Case *k = addRaw(name, mh, ml, ch, cl);
            int32_t start = (int32_t)((starts[i] + (axis ? t0 : s0)) * 1048576.0);
            int32_t other = (int32_t)((5.3 + (axis ? s0 : t0)) * 1048576.0);
            k->s = axis ? other : start;
            k->t = axis ? start : other;
            k->dsdx = axis ? 0x40000 : 0x100000;
            k->dtdy = axis ? 0x100000 : 0x40000;
        }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "spindebris-mem%u", c);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(0x2468 + 0x1234 * c) & ~3u;
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned memory = 0; memory < 16; memory++) {
        snprintf(name, sizeof name, "spindebris-cvg%u%s", memory & 7, memory < 8 ? "" : "z");
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->color = (uint16_t)((k->color & ~1u) | ((memory & 7) >> 2));
        k->coverage = (uint8_t)(memory & 3);
        if (memory >= 8) k->depth = packed((unsigned)((int)k->z + 4096));
    }
    for (unsigned g = 1; g <= 3; g++) {
        snprintf(name, sizeof name, "spindebris-geo%u", g);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->geometry = g;
        k->coverage = 1;
        k->color &= ~1u;
    }
    for (unsigned i = first; i < caseCount; i++) {
        Case *k = &cases[i];
        k->layout = RGBA32_WRAP0_LAYOUT + 1;
        k->primitive = k->environment = 0;
        k->fog = 0x000000ff;
        k->blend = 0x00000001;
        if (!k->s && !k->t) {
            k->s = (int32_t)((s0 + 3.7) * 1048576.0);
            k->t = (int32_t)((t0 + 5.2) * 1048576.0);
            k->dsdx = 0x90000;
            k->dtdy = 0x130000;
        }
        k->seed = 0x6200 + (i - first);
    }
}

/* The game's tiles of the three other rows with the combiner ffffff fffcf279 (G_CC_DECALRGBA: TEXEL0 and alpha
   TEXEL0). Their elevenCases sweeps keep the default RGBA16 tile, with one opaque texel. The game's tiles, from a
   development survey of the campaign segments:
   - xlu1shadenoise, 082caf 00504a50 (Windy to Barn Boys, 235 tasks from 3,367): RGBA32 64 x 16, clamp, masks 6 and 4,
     the extent 256.0 to 319.0 and 271.0 (and RGBA32 32 x 16 in tasks 3,367 to 3,384). The cases use rgba32c
     (RGBA32 32 x 32 with a clamp): the game's format and clamp, not its size. Registers: primitive and environment
     000000ff with blend colour 00000001, and primitive ffffffff with environment 0 and blend colour 00000020; fog
     000000ff.
   - cut1shade, 082c0f 0f0a3238 (Windy to Barn Boys tasks 18,673 and 18,674): RGBA32 32 x 32, clamp, masks 5, the
     extent 256.0 to 287.0: the layout rgba32c. Registers: primitive 000000ff at minimum level 18, and primitive
     00000080; environment 000000ff, fog 000000ff, blend colour 00000001.
   - xlu1saveshadenoise, 082caf 00504b50 (Windy to Barn Boys, 28 tasks from 34,737; Bronto, 9 tasks from 16,683): I8
     64 x 32, clamp, masks 6 and 5, the extent 256.0 to 319.0 and 287.0. The cases use i8c (I8 32 x 64 with a clamp):
     the game's format and clamp, not its size; their T starts reach 31.8, not the far edge of i8c at 63.0.
     Registers: primitive and environment 0, and primitive ffffffff with environment ffffff00; fog 000000ff, blend
     colour 00000001.
   For each register set (g0, g1): S and T across the tile and five memories. For g0 also: memory coverage 0 to 7 at
   the far plane and 4,096 depth units past the triangle's own depth, and the span order and both scissors. Last in
   build(), so no earlier case has a new predecessor. */
typedef struct {
    uint32_t mh, ml;
    const char *name;
    unsigned layout, sets, levels; /* sets: the register sets (g0, g1); levels: the triangle's level field */
    uint32_t primitive[2], primitiveLevel[2], environment[2], blend[2];
    double starts[2][6]; /* the starts along S and T, relative to the tile's origin */
} DecalMode;

/* The cases of decalRowCases, decalSizeCases and texOnlyEnvCases: for each register set, S and T across the tile and
   five memories, and for g0 also memory coverage 0 to 7 at the far plane and past the triangle's depth, and the span
   order and both scissors. The combiner is ch and cl. */
static void decalCombinerCases(const char *prefix, const DecalMode *modes, unsigned count, uint32_t seed, uint32_t ch,
                               uint32_t cl) {
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    char name[64];
    const unsigned first = caseCount;
    for (unsigned m = 0; m < count; m++) {
        const uint32_t mh = modes[m].mh, ml = modes[m].ml;
        const double s0 = layouts[modes[m].layout].originS, t0 = layouts[modes[m].layout].originT;
        for (unsigned g = 0; g < modes[m].sets; g++) {
            const unsigned set = caseCount;
            for (unsigned axis = 0; axis < 2; axis++)
                for (unsigned i = 0; i < 6; i++) {
                    const double at = modes[m].starts[axis][i];
                    snprintf(name, sizeof name, "%s-%s-g%u-%c%d", prefix, modes[m].name, g, axis ? 't' : 's',
                             (int)(at * 10));
                    Case *k = addRaw(name, mh, ml, ch, cl);
                    int32_t start = (int32_t)((at + (axis ? t0 : s0)) * 1048576.0);
                    int32_t other = (int32_t)((5.3 + (axis ? s0 : t0)) * 1048576.0);
                    k->s = axis ? other : start;
                    k->t = axis ? start : other;
                    k->dsdx = axis ? 0x40000 : 0x100000;
                    k->dtdy = axis ? 0x100000 : 0x40000;
                }
            for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
                snprintf(name, sizeof name, "%s-%s-g%u-mem%u", prefix, modes[m].name, g, c);
                Case *k = addRaw(name, mh, ml, ch, cl);
                k->color = colors[c];
                k->coverage = (uint8_t)(c & 3);
                k->depth = (uint16_t)(0x2468 + 0x1234 * c) & ~3u;
                k->delta = (uint8_t)(c & 3);
            }
            for (unsigned memory = 0; g == 0 && memory < 16; memory++) {
                snprintf(name, sizeof name, "%s-%s-g%u-cvg%u%s", prefix, modes[m].name, g, memory & 7,
                         memory < 8 ? "" : "z");
                Case *k = addRaw(name, mh, ml, ch, cl);
                k->color = (uint16_t)((k->color & ~1u) | ((memory & 7) >> 2));
                k->coverage = (uint8_t)(memory & 3);
                if (memory >= 8) k->depth = packed((unsigned)((int)k->z + 4096));
            }
            for (unsigned geometry = 1; g == 0 && geometry <= 3; geometry++) {
                snprintf(name, sizeof name, "%s-%s-g%u-geo%u", prefix, modes[m].name, g, geometry);
                Case *k = addRaw(name, mh, ml, ch, cl);
                k->geometry = geometry;
                k->coverage = 1;
                k->color &= ~1u;
            }
            for (unsigned i = set; i < caseCount; i++) {
                Case *k = &cases[i];
                k->layout = modes[m].layout + 1;
                k->levels = modes[m].levels;
                k->primitive = modes[m].primitive[g];
                k->primitiveLevel = modes[m].primitiveLevel[g];
                k->environment = modes[m].environment[g];
                k->fog = 0x000000ff;
                k->blend = modes[m].blend[g];
                if (!k->s && !k->t) {
                    k->s = (int32_t)((s0 + 3.7) * 1048576.0);
                    k->t = (int32_t)((t0 + 5.2) * 1048576.0);
                    k->dsdx = 0x90000;
                    k->dtdy = 0x130000;
                }
            }
        }
    }
    for (unsigned i = first; i < caseCount; i++) cases[i].seed = seed + (i - first);
}

/* The decal rows: the combiner ffffff fffcf279 (G_CC_DECALRGBA). */
static void decalCases(const char *prefix, const DecalMode *modes, unsigned count, uint32_t seed) {
    decalCombinerCases(prefix, modes, count, seed, 0xffffff, 0xfffcf279);
}

#define DECAL_STARTS32 {-3.3, 0.2, 7.6, 15.4, 20.2, 31.8}
#define DECAL_STARTS64 {-3.3, 0.2, 20.4, 40.2, 60.6, 63.8}
#define DECAL_STARTS16 {-3.3, 0.2, 5.6, 11.4, 15.2, 15.8}
#define DECAL_STARTS4 {-3.3, 0.2, 1.4, 2.6, 3.4, 3.8}
#define DECAL_STARTS256 {-3.3, 0.2, 63.6, 127.4, 200.2, 255.8}

static void decalRowCases(void) {
    static const DecalMode modes[] = {
        {0x082caf, 0x00504a50, "xlu1shadenoise", RGBA32_CLAMP_LAYOUT, 2, 0, {0x000000ff, 0xffffffff}, {0xf200, 0x0100},
         {0x000000ff, 0x00000000}, {0x00000001, 0x00000020}, {DECAL_STARTS32, DECAL_STARTS32}},
        {0x082c0f, 0x0f0a3238, "cut1shade", RGBA32_CLAMP_LAYOUT, 2, 0, {0x000000ff, 0x00000080}, {0xf200, 0},
         {0x000000ff, 0x000000ff}, {0x00000001, 0x00000001}, {DECAL_STARTS32, DECAL_STARTS32}},
        {0x082caf, 0x00504b50, "xlu1saveshadenoise", I8_CLAMP_LAYOUT, 2, 0, {0x00000000, 0xffffffff}, {0x0100, 0x0100},
         {0x00000000, 0xffffff00}, {0x00000001, 0x00000001}, {DECAL_STARTS32, DECAL_STARTS32}},
    };
    decalCases("decalrow", modes, sizeof modes / sizeof modes[0], 0x6300);
}

/* xlu1shadenoise and xlu1saveshadenoise on tiles of the game's size (decalRowCases has them on rgba32c and i8c, the
   game's format and clamp at another size): decal64x16 (RGBA32 64 x 16, the tile of 227 states), decal32x16 (RGBA32
   32 x 16, the tile of the 9 states of tasks 3,367 to 3,384, drawn with the level field 4 and the g0 registers) and
   decali8x64 (I8 64 x 32), each from values of the port's own, with the register sets of decalRowCases. Last in
   build(), so no earlier case has a new predecessor. */
static void decalSizeCases(void) {
    static const DecalMode modes[] = {
        {0x082caf, 0x00504a50, "xlu1shadenoise-64x16", DECAL_64X16_LAYOUT, 2, 0, {0x000000ff, 0xffffffff},
         {0xf200, 0x0100}, {0x000000ff, 0x00000000}, {0x00000001, 0x00000020}, {DECAL_STARTS64, DECAL_STARTS16}},
        {0x082caf, 0x00504a50, "xlu1shadenoise-32x16", DECAL_32X16_LAYOUT, 1, 4, {0x000000ff, 0}, {0xf200, 0},
         {0x000000ff, 0}, {0x00000001, 0}, {DECAL_STARTS32, DECAL_STARTS16}},
        {0x082caf, 0x00504b50, "xlu1saveshadenoise-64x32", DECAL_I8_64X32_LAYOUT, 2, 0, {0x00000000, 0xffffffff},
         {0x0100, 0x0100}, {0x00000000, 0xffffff00}, {0x00000001, 0x00000001}, {DECAL_STARTS64, DECAL_STARTS32}},
    };
    decalCases("decalsize", modes, sizeof modes / sizeof modes[0], 0x6400);
}

/* The textureOnly row of raster_mode.c, 082c0f and 08ac0f 0f0a4004 / ffffff fffcf279 (G_CC_DECALRGBA; 08ac0f has
   the TLUT on). Its earlier cases (game-*) keep the default RGBA16 tile. A development survey of the campaign segments
   found one tile 0 for each othermode, all with the level field 0:
   - 08ac0f (all surveyed segments but Bronto and the club): CI8 with line 64 bytes at base 0, palette 0, a clamp and
     mask 0 on both axes, the extent 0.0 to 61.0 and 31.0. The cases use texonlyci8.
   - 082c0f (Windy, Barn to Cog Land and the hoverboard prefix): RGBA32 4 x 256 with line 8 bytes at base 0, a clamp
     with masks 2 and 8, the extent 256.0 to 259.0 and 511.0. The cases use texonlyrgba32.
   Both layouts are the game's tile shape from values of the port's own. Of the survey's register sets, the cases
   take two: primitive 000000ff at minimum level 0 with environment 0 and blend colour 00000020 (g0, the most common
   set of both othermodes), and primitive 000000ff with blend colour 00000001 and environment 000000ff (08ac0f) or 0
   (082c0f) (g1); fog 000000ff. The cases of decalCases. Last in build(), so no earlier case has a new predecessor. */
static void texOnlyCases(void) {
    static const DecalMode modes[] = {
        {0x08ac0f, 0x0f0a4004, "texonlytlut", TEXONLY_CI8_LAYOUT, 2, 0, {0x000000ff, 0x000000ff}, {0, 0},
         {0x00000000, 0x000000ff}, {0x00000020, 0x00000001}, {DECAL_STARTS64, DECAL_STARTS32}},
        {0x082c0f, 0x0f0a4004, "texonlyrgba32", TEXONLY_RGBA32_LAYOUT, 2, 0, {0x000000ff, 0x000000ff}, {0, 0},
         {0x00000000, 0x00000000}, {0x00000020, 0x00000001}, {DECAL_STARTS4, DECAL_STARTS256}},
    };
    decalCases("texonly", modes, sizeof modes / sizeof modes[0], 0x6500);
}

/* Hoverboard segment 10: 182 picture tasks from 74,691 to 74,874 stop at "triangle cycle or
   combiner" in 082caf 00504350 / ff99ff ff337fbf: colour 1 (white), alpha TEXEL0 * SHADE, in the othermode of the
   clubwhite and particle rows (noise, depth compare without update, coverage save, the alpha blend). They draw the
   full packet (cf, 44 words) over the game's I8 strip clubstrip, with environment 000000ff, 000000c8, 000000a6 or
   ffffffff (and in a few draws 2d, 69, a2, a5, c3 or d4), primitives and environments that the combiner does not read,
   fog 000000ff and blend colour 00000020 or 00000001. The cases: the sweep of openedMode with
   memory coverage 0 to 7 and shade alpha 0 to 255 at the far plane; shade alphas over empty and
   partly covered memory at the far plane; S across the 256 texels and T across the two rows of
   clubstrip; four noise seeds; the other environments and blend colour. Last in build(). */
static void hoverWhiteCases(void) {
    static const OpenedMode mode = {0x082caf, 0x00504350, 0xff99ff, 0xff337fbf, "hbwhite", 0, 0, 1, 0, 0, 1};
    static const unsigned shadeAlphas[] = {0x00, 0x21, 0x9a, 0xff};
    static const uint32_t seeds[] = {0x00000000, 0x12345678, 0x9e3779b9, 0xfffffffe};
    static const uint32_t environments[] = {0x000000c8, 0x000000a6, 0xffffffff};
    const uint32_t mh = mode.mh, ml = mode.ml, ch = mode.ch, cl = mode.cl;
    const unsigned first = caseCount;
    char name[48];
    openedMode(&mode);
    for (unsigned a = 0; a < sizeof shadeAlphas / sizeof shadeAlphas[0]; a++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-hbwhite-strip-a%02x-m%u", shadeAlphas[a], covered);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->depth = 0xfffc;
            k->shade = (k->shade & ~255u) | shadeAlphas[a];
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    static const double stripStarts[] = {-1.3, 120.7, 250.4};
    for (unsigned i = 0; i < 5; i++) {
        int axis = i >= 3;
        double start = axis ? -0.6 + (i - 3) * 1.2 : stripStarts[i];
        snprintf(name, sizeof name, "open-hbwhite-strip-%c%d", axis ? 't' : 's', (int)(start * 10));
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->depth = 0xfffc;
        int32_t a0 = (int32_t)(start * 1048576.0), b0 = (int32_t)((axis ? 100.3 : 0.3) * 1048576.0);
        k->s = axis ? b0 : a0;
        k->t = axis ? a0 : b0;
        k->dsdx = axis ? 0x40000 : 0x140000;
        k->dtdy = axis ? 0x20000 : 0x40000;
    }
    for (unsigned i = 0; i < sizeof seeds / sizeof seeds[0]; i++) {
        snprintf(name, sizeof name, "open-hbwhite-seed%u", i);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->depth = 0xfffc;
        k->shade = (k->shade & ~255u) | 0x9a;
        k->seed = seeds[i];
    }
    for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++) {
        snprintf(name, sizeof name, "open-hbwhite-env%08x", (unsigned)environments[e]);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->depth = 0xfffc;
        k->environment = environments[e];
    }
    snprintf(name, sizeof name, "open-hbwhite-blend20");
    Case *k = addRaw(name, mh, ml, ch, cl);
    k->depth = 0xfffc;
    k->blend = 0x00000020;
    for (unsigned i = first; i < caseCount; i++) {
        Case *c = &cases[i];
        c->layout = CLUB_STRIP_LAYOUT + 1;
        if (!strstr(c->name, "-env")) c->environment = 0x000000ff;
        c->primitive = 0x00000000;
        c->fog = 0x000000ff;
        if (!strstr(c->name, "-blend")) c->blend = 0x00000001;
        if (!c->s && !c->t) {
            c->s = (int32_t)(3.7 * 1048576.0);
            c->t = (int32_t)(0.2 * 1048576.0);
            c->dsdx = 0x48000;
            c->dtdy = 0x18000;
        }
    }
}

/* Cog: 289 picture tasks from 99,831 to 100,390 stop at "triangle cycle or combiner" in
   082c3f 00504e50 / 121824 ff33ffff: TEXEL0 * SHADE for colour and alpha in one cycle with perspective, magic-square
   RGB dither and no alpha dither, the FORCE_BL alpha blend, decal depth compare without update, image read and full
   coverage. It is decal1alpha (08ac3f, the TLUT on) without the TLUT, and the othermode of clubdecal. The rest of task
   99,933 draws with noise dither, so the stop loses the noise generator word. The tasks draw 1,763
   triangles (cf, 44 words) with shade alpha 0xff and shade colour near 0x636264, environment 000000ff or 0,
   primitive and fog 000000ff, blend colour 00000001, depth 0x47ab to 0x7f19 with gradients, 444 across the bottom
   scissor, 74 across the left, 39 across the top and 17 across the right. 1,735 use an RGBA32 32 x 32 clamped
   tile and 28 an RGBA32 16 x 16 clamped tile (the layouts cogdecal32 and cogdecal16). The cases: the sweep of
   openedMode with the edges of the decal window and memory coverage 0 to 7; the game's shade, flat and with a
   colour step; on each tile, empty and partly covered memory at the triangle's depth, and S and T across 0 and
   across the clamp edge; the four scissor edges; environment 0; a depth gradient over memory at the triangle's
   first depth and over memory that hides part of the triangle; a texture W other than 1. Each case without its
   own memory depth has the triangle's depth there, so that the decal test passes. Last in build(). */
static void cogDecalCases(void) {
    static const OpenedMode mode = {0x082c3f, 0x00504e50, 0x121824, 0xff33ffff, "cogdecal", 1, 0, 1, 0, 0, 0};
    static const char *const tiles[] = {"t32", "t16"};
    static const double starts[2][2] = {{-1.3, 29.4}, {-1.3, 13.4}};
    const uint32_t mh = mode.mh, ml = mode.ml, ch = mode.ch, cl = mode.cl;
    const unsigned first = caseCount;
    char name[48];
    openedMode(&mode);
    for (unsigned v = 0; v < 2; v++) {
        snprintf(name, sizeof name, "open-cogdecal-shade%u", v);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->depth = packed(k->z);
        if (v) k->shadeDx = 4 * 65536;
    }
    for (unsigned l = 0; l < 2; l++) {
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-cogdecal-%s-m%u", tiles[l], covered);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = COG_DECAL32_LAYOUT + 1 + l;
            k->depth = packed(k->z);
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
        for (unsigned i = 0; i < 4; i++) {
            int axis = i >= 2;
            double start = starts[l][i % 2] + (axis && i % 2 ? 1.0 : 0.0);
            snprintf(name, sizeof name, "open-cogdecal-%s-%c%d", tiles[l], axis ? 't' : 's', (int)(start * 10));
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = COG_DECAL32_LAYOUT + 1 + l;
            k->depth = packed(k->z);
            int32_t a0 = (int32_t)((start + 384.5) * 1048576.0), b0 = (int32_t)((5.3 + 384.5) * 1048576.0);
            k->s = axis ? b0 : a0;
            k->t = axis ? a0 : b0;
            k->dsdx = axis ? 0x40000 : 0x140000;
            k->dtdy = axis ? 0x280000 : 0x40000;
        }
    }
    static const unsigned geometries[] = {2, 3, 19, 20};
    static const char *const edgeNames[] = {"right", "left", "bottom", "top"};
    for (unsigned g = 0; g < 4; g++) {
        snprintf(name, sizeof name, "open-cogdecal-%s", edgeNames[g]);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->depth = packed(k->z);
        k->geometry = geometries[g];
    }
    Case *k = addRaw("open-cogdecal-env0", mh, ml, ch, cl);
    k->depth = packed(k->z);
    k->environment = 0;
    for (unsigned v = 0; v < 2; v++) {
        snprintf(name, sizeof name, "open-cogdecal-zgrad%u", v);
        k = addRaw(name, mh, ml, ch, cl);
        k->z = 0x2c000;
        k->dzdx = 0x00123456;
        k->dzdy = 0x02345678;
        k->depth = packed(0x2c000);
        if (v) {
            k->depth = packed(0x2c000 + 4 * 0x11a2);
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    k = addRaw("open-cogdecal-w", mh, ml, ch, cl);
    k->depth = packed(k->z);
    k->w = 0x20000000;
    /* The decal window at the game's depths (1,724 of the 1,763 triangles are at exponent 3 or more, where the
       window is 8 times the larger of the triangle's dz and the stored dz, without the doubling below exponent 3).
       Flat triangles at exponent 4 and 5, with memory at each edge of the window and one step of the stored depth
       outside it, for the stored dz bits 0 and 3. */
    static const struct { unsigned z, quantum; const char *tag; } flats[] = {{0x3c800, 4, "e4"}, {0x3e400, 2, "e5"}};
    for (unsigned d = 0; d < 2; d++)
        for (unsigned delta = 0; delta < 4; delta += 3) {
            int window = 8 << delta, step = (int)flats[d].quantum;
            const int offsets[] = {-window - step, -window, window, window + step};
            for (unsigned o = 0; o < 4; o++) {
                snprintf(name, sizeof name, "open-cogdecal-%s-d%u-o%d", flats[d].tag, delta, offsets[o]);
                k = addRaw(name, mh, ml, ch, cl);
                k->z = flats[d].z;
                k->depth = packed((unsigned)((int)k->z + offsets[o]));
                k->delta = (uint8_t)delta;
            }
        }
    /* Depth gradients of the game's sizes (dz 2, 16 and 4: the log 1, 4 and 2 of the most common triangles at each
       exponent), one triangle on each side of the exponent 2/3 boundary, and at exponent 4 and 5, with flat memory at
       a depth that the triangle crosses, so that the window edge falls inside it. Stored dz bits 0 and 3, over empty
       and partly covered memory. */
    static const struct { unsigned z; uint32_t dzdx, dzdy; int memory; const char *tag; } slopes[] = {
        {0x37f00, 0x00010000, 0x00008000, 64, "e2"}, {0x38100, 0x00010000, 0x00008000, 64, "e3"},
        {0x3c400, 0x00060000, 0x00040000, 384, "e4"}, {0x3e800, 0xfffe0000, 0x00010000, -128, "e5"},
    };
    for (unsigned g = 0; g < 4; g++)
        for (unsigned delta = 0; delta < 4; delta += 3)
            for (unsigned covered = 0; covered < 2; covered++) {
                snprintf(name, sizeof name, "open-cogdecal-zg%s-d%u-m%u", slopes[g].tag, delta, covered);
                k = addRaw(name, mh, ml, ch, cl);
                k->z = slopes[g].z;
                k->dzdx = slopes[g].dzdx;
                k->dzdy = slopes[g].dzdy;
                k->depth = packed((unsigned)((int)k->z + slopes[g].memory));
                k->delta = (uint8_t)delta;
                if (covered) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
    /* A right-major triangle (the command's bit 23 clear, 855 of the game's triangles). */
    k = addRaw("open-cogdecal-rightmajor", mh, ml, ch, cl);
    k->depth = packed(k->z);
    k->geometry = 1;
    /* The shade of the draws with environment 0 (98 triangles, all 28 on the 16 x 16 tile): white. */
    k = addRaw("open-cogdecal-t16-white-env0", mh, ml, ch, cl);
    k->layout = COG_DECAL16_LAYOUT + 1;
    k->depth = packed(k->z);
    k->environment = 0;
    k->shade = 0xffffffff;
    for (unsigned i = first; i < caseCount; i++) {
        Case *c = &cases[i];
        if (!c->layout) c->layout = COG_DECAL32_LAYOUT + 1;
        if (!strstr(c->name, "-env")) c->environment = 0x000000ff;
        c->primitive = 0x000000ff;
        c->fog = 0x000000ff;
        c->blend = 0x00000001;
        if (!strstr(c->name, "-white")) c->shade = 0x63626400 | (c->shade & 255);
        if (!c->s && !c->t) {
            c->s = (int32_t)((3.7 + 384.5) * 1048576.0);
            c->t = (int32_t)((5.2 + 384.5) * 1048576.0);
            c->dsdx = 0x48000;
            c->dtdy = 0x18000;
        }
    }
}

/* Segment 12: picture tasks from 1,149 stop at "triangle cycle or combiner" in 08ac0f 0f0a4004 /
   129a25 ff37ffff. That is the othermode of the textureOnly row with the TLUT on (one cycle, perspective, bilinear,
   magic-square RGB dither, pattern alpha dither, the pass blend with FORCE_BL, clamp coverage, primitive depth without
   a compare or an update), with TEXEL0 * ENVIRONMENT for colour and alpha. Task 1,309 stops before its camera z row,
   which camera_scanZRow reads in STATE 1,312. A development survey found the mode in 18,682 tasks from 1,149
   to 22,001, all with the full packet (cf) at level 0. Of 131,090 triangles of tasks 1,149 to 4,935, 122,229
   read tile 1, CI4 62 x 32 (the layout texonlyci4), and 8,861 read tile 0, CI8 62 x 32 (the layout texonlyci8
   of texOnlyCases); 68,167 are right-major; 77,621 cross a scissor edge; texture W is 0x2cb1 to 0x4079, with
   a W gradient on nearly every triangle. The environment is 586a62ff (to task 22,001) or c8d9e6ff (from task
   20,583), the primitive mostly 000000ff, the fog 000000ff and the blend colour 00000020 or 00000001. To task
   22,001, the survey's register states show only these two tiles and these two environments. The combiner
   reads no primitive, and the blend reads no blend colour. The cases: the cases of decalCases on both tiles,
   for g0 (primitive 000000ff, environment 586a62ff, blend colour 00000020) and g1 (primitive 0, environment
   c8d9e6ff, blend colour 00000001); and on texonlyci4 five other environments, the top and bottom scissors,
   and two flat texture W values of the game's range (no case has a W gradient). Last in build(). */
static void texOnlyEnvCases(void) {
    static const DecalMode modes[] = {
        {0x08ac0f, 0x0f0a4004, "ci8", TEXONLY_CI8_LAYOUT, 2, 0, {0x000000ff, 0x00000000}, {0, 0},
         {0x586a62ff, 0xc8d9e6ff}, {0x00000020, 0x00000001}, {DECAL_STARTS64, DECAL_STARTS32}},
        {0x08ac0f, 0x0f0a4004, "ci4", TEXONLY_CI4_LAYOUT, 2, 0, {0x000000ff, 0x00000000}, {0, 0},
         {0x586a62ff, 0xc8d9e6ff}, {0x00000020, 0x00000001}, {DECAL_STARTS64, DECAL_STARTS32}},
    };
    const uint32_t mh = 0x08ac0f, ml = 0x0f0a4004, ch = 0x129a25, cl = 0xff37ffff;
    decalCombinerCases("open-texonlyenv", modes, sizeof modes / sizeof modes[0], 0x6600, ch, cl);
    const unsigned first = caseCount;
    char name[48];
    static const uint32_t environments[] = {0xffffffff, 0x00000000, 0x586a6200, 0x586a6280, 0x80c040a0};
    for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++) {
        snprintf(name, sizeof name, "open-texonlyenv-ci4-env%08x", (unsigned)environments[e]);
        addRaw(name, mh, ml, ch, cl)->environment = environments[e];
    }
    static const unsigned geometries[] = {19, 20};
    static const char *const edgeNames[] = {"bottom", "top"};
    for (unsigned g = 0; g < 2; g++) {
        snprintf(name, sizeof name, "open-texonlyenv-ci4-%s", edgeNames[g]);
        addRaw(name, mh, ml, ch, cl)->geometry = geometries[g];
    }
    static const int32_t ws[] = {0x2d000000, 0x3c000000};
    for (unsigned i = 0; i < 2; i++) {
        snprintf(name, sizeof name, "open-texonlyenv-ci4-w%02x", (unsigned)(ws[i] >> 24));
        addRaw(name, mh, ml, ch, cl)->w = ws[i];
    }
    const double s0 = layouts[TEXONLY_CI4_LAYOUT].originS, t0 = layouts[TEXONLY_CI4_LAYOUT].originT;
    for (unsigned i = first; i < caseCount; i++) {
        Case *k = &cases[i];
        k->layout = TEXONLY_CI4_LAYOUT + 1;
        k->primitive = 0x000000ff;
        k->primitiveLevel = 0;
        if (!strstr(k->name, "-env")) k->environment = 0x586a62ff;
        k->fog = 0x000000ff;
        k->blend = 0x00000020;
        k->s = (int32_t)((s0 + 3.7) * 1048576.0);
        k->t = (int32_t)((t0 + 5.2) * 1048576.0);
        k->dsdx = 0x90000;
        k->dtdy = 0x130000;
        k->seed = 0x6700 + (i - first);
    }
}

/* Segment 12: from task 20,583, picture tasks stop at "triangle cycle or combiner" in the mode 182c3f
   04d049f8 / ff9880 f514feff. That is aaxlu2fogzu of elevenModes (18ac3f) without the TLUT: TEXEL0, alpha TEXEL0 *
   SHADE, then (SHADE - ENVIRONMENT) * COMBINED + PRIMITIVE, alpha COMBINED * ENVIRONMENT; the fog blend, then the alpha
   blend; antialiased translucent depth with depth update, wrap coverage, colour on coverage. Task 20,584 stops before
   it writes the z-buffer that flare_sampleGlowDepths reads in STATE 20,589. A development survey
   found the mode in tasks 20,583 to 22,001, all with the full packet (cf) at level 0 over tile 0: IA8
   32 x 32 (the layout fogia8) or RGBA32 16 x 16 with clamp and mask 4 (the game's set-tile words of
   cogdecal16), both with the extent from 0.5. The primitive is 0, the fog 000000ff and the blend
   colour 00000001. The environment is 000000ff, or on the IA8 tile one of 44 dark blue values such as
   363259ff. Shade alpha is 0xff with no gradient. The largest shade channel runs from 11 to 254 (below
   32 on 3,686 of 7,962 triangles, most near 1e1b1b, and 128 to 159 on 1,576, most near 8d7d7c), mostly
   with a gradient. The cases use 1e1b1bff, one case 8d7d7cff and one a shade step. The depth is at
   exponent 1, 2, 3 and 7, and texture W runs from 0x2c00 to 0x40ff with gradients. The cases:
   - the sweep of elevenMode on the default RGBA16 tile, with the far cases of elevenFarCases, as aaxlu2fogzu
   - the cases of decalCombinerCases on both game tiles, with environment 000000ff (g0) and, on fogia8, 363259ff (g1)
   - on fogia8: depth gradients of the game's sizes at exponents 1, 2 and 3 and a flat depth at exponent 7, over far
     memory, memory that the triangle crosses and nearer memory; four more environments; the top and bottom
     scissors; two flat texture W values; the game's lighter shade, and a shade step
   Last in build(), so no earlier case has a new predecessor. */
static void fogXlu2UpdateCases(void) {
    const uint32_t mh = 0x182c3f, ml = 0x04d049f8, ch = 0xff9880, cl = 0xf514feff;
    static const ElevenMode sweep = {{0x182c3f, 0x04d049f8, 0xff9880, 0xf514feff, "fogxlu2zu", 0, 1, 1, 1, 0, 1}, 0, 1};
    char name[64];
    elevenMode(&sweep, 0);
    for (unsigned g = 1; g <= 3; g++)
        for (unsigned i = 0; i < 2; i++) {
            snprintf(name, sizeof name, "open-fogxlu2zu-geofar%u-%u", g, i);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->geometry = g;
            if (i) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned f = 0; f < sizeof elevenFogs / sizeof elevenFogs[0]; f++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-fogxlu2zu-fogfar%u-m%u", f, covered);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->fog = elevenFogs[f];
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "open-fogxlu2zu-cvgfar%u", memory);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    static const DecalMode modes[] = {
        {0x182c3f, 0x04d049f8, "t32", COG_DECAL16_LAYOUT, 1, 0, {0, 0}, {0, 0}, {0x000000ff, 0}, {0x00000001, 0},
         {DECAL_STARTS16, DECAL_STARTS16}},
        {0x182c3f, 0x04d049f8, "ia8", FOG_IA8_LAYOUT, 2, 0, {0, 0}, {0, 0}, {0x000000ff, 0x363259ff},
         {0x00000001, 0x00000001}, {DECAL_STARTS32, DECAL_STARTS32}},
    };
    const unsigned game = caseCount;
    decalCombinerCases("open-fogxlu2zu", modes, sizeof modes / sizeof modes[0], 0x6900, ch, cl);
    for (unsigned i = game; i < caseCount; i++) cases[i].shade = 0x1e1b1bff;
    const unsigned first = caseCount;
    /* Depth gradients of the game's sizes: a triangle of each exponent with the depth words of a game triangle, and
       a flat triangle at exponent 7, over far memory, over flat memory that the triangle crosses, and over nearer
       memory, each over empty and partly covered memory. */
    static const struct { unsigned z; uint32_t dzdx, dzdy; int memory; const char *tag; } slopes[] = {
        {0x29000, 0x003ac920, 0x00065920, 400, "e1"}, {0x35000, 0x00272e00, 0x00042300, 300, "e2"},
        {0x36100, 0xfffa89a0, 0x00038100, -40, "e2s"}, {0x38200, 0x004758a0, 0xffc970e0, 600, "e3"},
        {0x3fb9f, 0, 0, 0, "e7"},
    };
    static const char *const memoryNames[] = {"far", "cross", "near"};
    for (unsigned g = 0; g < sizeof slopes / sizeof slopes[0]; g++)
        for (unsigned m = 0; m < 3; m++)
            for (unsigned covered = 0; covered < 2; covered++) {
                snprintf(name, sizeof name, "open-fogxlu2zu-z%s-%s-m%u", slopes[g].tag, memoryNames[m], covered);
                Case *k = addRaw(name, mh, ml, ch, cl);
                k->z = slopes[g].z;
                k->dzdx = slopes[g].dzdx;
                k->dzdy = slopes[g].dzdy;
                k->depth = m == 0 ? 0xfffc
                                  : packed((unsigned)((int)k->z + (m == 1 ? slopes[g].memory : -2048)));
                if (covered) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
    static const uint32_t environments[] = {0x302450ff, 0x312652ff, 0x35315bff, 0x393352ff};
    for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++) {
        snprintf(name, sizeof name, "open-fogxlu2zu-ia8-env%08x", (unsigned)environments[e]);
        addRaw(name, mh, ml, ch, cl)->environment = environments[e];
    }
    static const unsigned geometries[] = {19, 20};
    static const char *const edgeNames[] = {"bottom", "top"};
    for (unsigned g = 0; g < 2; g++) {
        snprintf(name, sizeof name, "open-fogxlu2zu-ia8-%s", edgeNames[g]);
        addRaw(name, mh, ml, ch, cl)->geometry = geometries[g];
    }
    static const int32_t ws[] = {0x2d000000, 0x3e000000};
    for (unsigned i = 0; i < 2; i++) {
        snprintf(name, sizeof name, "open-fogxlu2zu-ia8-w%02x", (unsigned)(ws[i] >> 24));
        addRaw(name, mh, ml, ch, cl)->w = ws[i];
    }
    addRaw("open-fogxlu2zu-ia8-shade8d", mh, ml, ch, cl)->shade = 0x8d7d7cff;
    addRaw("open-fogxlu2zu-ia8-shadestep", mh, ml, ch, cl)->shadeDx = 0x00030000;
    const double s0 = layouts[FOG_IA8_LAYOUT].originS, t0 = layouts[FOG_IA8_LAYOUT].originT;
    for (unsigned i = first; i < caseCount; i++) {
        Case *k = &cases[i];
        k->layout = FOG_IA8_LAYOUT + 1;
        k->primitive = 0;
        k->primitiveLevel = 0;
        if (!strstr(k->name, "-env")) k->environment = 0x000000ff;
        k->fog = 0x000000ff;
        k->blend = 0x00000001;
        if (!strstr(k->name, "-shade8d")) k->shade = 0x1e1b1bff;
        k->s = (int32_t)((s0 + 3.7) * 1048576.0);
        k->t = (int32_t)((t0 + 5.2) * 1048576.0);
        k->dsdx = 0x90000;
        k->dtdy = 0x130000;
        k->seed = 0x6a00 + (i - first);
    }
}

/* Segment 11: from task 4,151, picture tasks stop at "triangle cycle or combiner" in the mode
   082caf 005049d8 / ff9bff ff36ff7f. Its combiner gives ENVIRONMENT for colour and TEXEL0 * ENVIRONMENT for alpha
   (the combiner of the save1env row and of the sprite row envsave8). Its othermode is the othermode of aaxlu1noise:
   one cycle, perspective, bilinear, noise dither in both paths, the FORCE_BL alpha blend, antialiased translucent
   depth with a compare and without an update, wrap coverage and colour on coverage. A development survey of the
   segment to STATE 128,768 found 10,483 triangles in 5,252 tasks from 4,151 to 117,314. All have
   the full packet (cf) at level 0 over tile 0, I8 64 x 64 with a clamp and mask 6 (the set-tile
   words of clubi8c). The primitive is 0, the fog 000000ff, the blend colour 00000001 and the
   shade ffffffff. The environment is ff0000 with alpha 0x80 to 0xfe on 9,453 triangles, or
   32ff00 with alpha 0x84 to 0xf3 on 1,030 triangles (tasks 38,602 to 56,515), 231 environment
   words in all. The depth is at exponent 3 to 7. No triangle crosses a scissor edge. The cases:
   - the sweep of elevenMode on the default RGBA16 tile, with the far cases of elevenFarCases
   - the cases of decalCombinerCases on envi8c, with environment ff0000bf (g0) and ff000080 (g1)
   - on envi8c, depth gradients with the depth words of game triangles at exponents 3 to 7, and one that crosses from
     exponent 4 into 5, over far memory, memory that the triangle crosses, and nearer memory
   - on envi8c, ten more environments (three ff0000 and four 32ff00 alphas in the game's range, three outside it)
   - on envi8c, two flat texture W values
   Each case has its own noise seed, except the seed cases of the sweep. Last in build(), so no earlier case has a new
   predecessor. */
static void envXlu1Cases(void) {
    const uint32_t mh = 0x082caf, ml = 0x005049d8, ch = 0xff9bff, cl = 0xff36ff7f;
    static const ElevenMode sweep = {{0x082caf, 0x005049d8, 0xff9bff, 0xff36ff7f, "envxlu1", 0, 1, 1, 0, 0, 1}, 1, 0};
    char name[64];
    const unsigned first = caseCount;
    elevenMode(&sweep, 0);
    for (unsigned g = 1; g <= 3; g++)
        for (unsigned i = 0; i < 2; i++) {
            snprintf(name, sizeof name, "open-envxlu1-geofar%u-%u", g, i);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->geometry = g;
            if (i) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "open-envxlu1-cvgfar%u", memory);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    static const DecalMode modes[] = {
        {0x082caf, 0x005049d8, "i8", ENV_I8_LAYOUT, 2, 0, {0, 0}, {0, 0}, {0xff0000bf, 0xff000080},
         {0x00000001, 0x00000001}, {DECAL_STARTS64, DECAL_STARTS64}},
    };
    const unsigned game = caseCount;
    decalCombinerCases("open-envxlu1", modes, sizeof modes / sizeof modes[0], 0, ch, cl);
    for (unsigned i = game; i < caseCount; i++) cases[i].shade = 0xffffffff;
    const unsigned extra = caseCount;
    /* Depth gradients with the depth words of game triangles at exponents 3 to 7 (the flat one at exponent 5 has only
       a step along x), over far memory, over flat memory that the triangle crosses, and over nearer memory, each over
       empty and partly covered memory. */
    static const struct { unsigned z; uint32_t dzdx, dzdy; int memory; const char *tag; } slopes[] = {
        {0x3bc88, 0x00295ac0, 0x0005e860, 400, "e3"}, {0x3cb0c, 0xfff99980, 0x00066660, -40, "e4"},
        {0x3ef65, 0x000fffe0, 0, 8, "e5"}, {0x3f0af, 0xfffd7080, 0xfffae120, -40, "e6"},
        {0x3fa22, 0, 0xfff00000, -60, "e7"}, {0x3df00, 0x00088880, 0x00088880, 300, "e45"},
    };
    static const char *const memoryNames[] = {"far", "cross", "near"};
    for (unsigned g = 0; g < sizeof slopes / sizeof slopes[0]; g++)
        for (unsigned m = 0; m < 3; m++)
            for (unsigned covered = 0; covered < 2; covered++) {
                snprintf(name, sizeof name, "open-envxlu1-z%s-%s-m%u", slopes[g].tag, memoryNames[m], covered);
                Case *k = addRaw(name, mh, ml, ch, cl);
                k->z = slopes[g].z;
                k->dzdx = slopes[g].dzdx;
                k->dzdy = slopes[g].dzdy;
                k->depth = m == 0 ? 0xfffc
                                  : packed((unsigned)((int)k->z + (m == 1 ? slopes[g].memory : -2048)));
                if (covered) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
    /* The game's two environment colours, ff0000 (alpha 0x80 to 0xfe) and 32ff00 (alpha 0x84 to 0xf3), at a few
       alphas, then a colour and two alphas outside the game's range. */
    static const uint32_t environments[] = {0xff000080, 0xff0000a0, 0xff0000df, 0x32ff0084, 0x32ff00b0,
                                            0x32ff00d0, 0x32ff00f3, 0xff0000ff, 0x00ff00c0, 0xff000000};
    for (unsigned e = 0; e < sizeof environments / sizeof environments[0]; e++) {
        snprintf(name, sizeof name, "open-envxlu1-i8-env%08x", (unsigned)environments[e]);
        addRaw(name, mh, ml, ch, cl)->environment = environments[e];
    }
    static const int32_t ws[] = {0x37000000, 0x3f000000};
    for (unsigned i = 0; i < 2; i++) {
        snprintf(name, sizeof name, "open-envxlu1-i8-w%02x", (unsigned)(ws[i] >> 24));
        addRaw(name, mh, ml, ch, cl)->w = ws[i];
    }
    const double s0 = layouts[ENV_I8_LAYOUT].originS, t0 = layouts[ENV_I8_LAYOUT].originT;
    for (unsigned i = extra; i < caseCount; i++) {
        Case *k = &cases[i];
        k->layout = ENV_I8_LAYOUT + 1;
        k->primitive = 0;
        k->primitiveLevel = 0;
        if (!strstr(k->name, "-i8-env")) k->environment = 0xff0000bf;
        k->fog = 0x000000ff;
        k->blend = 0x00000001;
        k->shade = 0xffffffff;
        k->s = (int32_t)((s0 + 3.7) * 1048576.0);
        k->t = (int32_t)((t0 + 5.2) * 1048576.0);
        k->dsdx = 0x90000;
        k->dtdy = 0x130000;
    }
    for (unsigned i = first; i < caseCount; i++)
        if (!strstr(cases[i].name, "-seed")) cases[i].seed = 0x6c00 + (i - first);
}

/* Segment 12: with the row of fogXlu2UpdateCases open, picture tasks from 20,583 stop at "triangle
   cycle or combiner" in the mode 192c3f 0c184a50 / 26a004 1f1093ff. That is xlu2shade of openedCases (19ac3f) without
   the TLUT: (TEXEL1 - TEXEL0) * LOD_FRACTION + TEXEL0 on colour and alpha, then COMBINED * SHADE on colour and alpha;
   the pass blend, then the alpha blend with FORCE_BL; translucent depth with a compare and no update, full coverage.
   Task 20,621 stops before it writes the z-buffer that STATE 20,627 reads. A development survey
   found 59,257 triangles in 4,088 tasks from 20,583 to 27,083, all the full packet (cf) with the level
   field 4 over tile 0: the IA8 mip chain of the layout mipia8 (32 x 32 to 2 x 2, wrap). The primitive
   is 000000ff, the fog 000000ff and the blend colour 00000001 or 00000020; the environment has 115
   values. The combiner and the blender read none of them. Shade alpha is 0xff with no gradient. The
   shade at the first vertex is red 73 to 260, green 49 to 261 and blue 38 to 261. The cases:
   - the sweep of elevenMode on the default RGBA16 tiles
   - the cases of decalCombinerCases on mipia8 with the level field 4, environment 000000ff and blend colour 00000001
     (g0), or environment 302149ff and blend colour 00000020 (g1)
   - on mipia8: texel steps from 1/4 to 96 texels a pixel, through magnification and every mip level to the
     coarsest, and two steps on one axis only; five flat texture W values, among them one so small that the LOD
     overflows; game shades, a shade past 255 and a colour step; depth gradients with the depth words of game
     triangles at every exponent and every bit length of the slopes that the game uses, over far memory, memory
     that the triangle crosses and nearer memory; the top and bottom scissors
   - on mipia8, at levels 3 and 4: S and T across the tile, memory coverage, the span order, the four scissors, and
     crossed memory at exponents 6 and 7
   Last in build(), so no earlier case has a new predecessor. */
static void mipIa8Cases(void) {
    const uint32_t mh = 0x192c3f, ml = 0x0c184a50, ch = 0x26a004, cl = 0x1f1093ff;
    static const ElevenMode sweep = {{0x192c3f, 0x0c184a50, 0x26a004, 0x1f1093ff, "mipia8", 0, 0, 0, 0, 0, 0}, 0, 0};
    char name[64];
    elevenMode(&sweep, 0);
    static const DecalMode modes[] = {
        {0x192c3f, 0x0c184a50, "ia8", MIP_IA8_LAYOUT, 2, 4, {0x000000ff, 0x000000ff}, {0, 0}, {0x000000ff, 0x302149ff},
         {0x00000001, 0x00000020}, {DECAL_STARTS32, DECAL_STARTS32}},
    };
    const unsigned game = caseCount;
    decalCombinerCases("open-mipia8", modes, 1, 0x6b00, ch, cl);
    for (unsigned i = game; i < caseCount; i++) cases[i].shade = 0x6a4a2aff;
    const unsigned first = caseCount;
    /* Texel steps along both axes: 1/4, 1/2 and 3/4 (magnification), then 1.5 to 96 texels a pixel, which select
       levels 0 to 3 at fraction 128 and then the coarsest level at fraction 255, and 1.09 to 11.9 texels a pixel,
       which select levels 0 to 3 at other fractions. Then a step along S only and along T only. */
    static const int32_t steps[] = {0x40000, 0x80000, 0xc0000, 0x180000, 0x300000, 0x600000, 0xc00000, 0x1800000,
                                    0x3000000, 0x6000000, 0x118000, 0x2b0000, 0x550000, 0xbe0000};
    for (unsigned g = 0; g < sizeof steps / sizeof steps[0]; g++) {
        snprintf(name, sizeof name, "open-mipia8-ia8-lod%u", g);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->dsdx = k->dtdy = steps[g];
    }
    static const int32_t axes[][2] = {{0x500000, 0x40000}, {0x40000, 0x500000}};
    for (unsigned g = 0; g < 2; g++) {
        snprintf(name, sizeof name, "open-mipia8-ia8-axis%c", g ? 't' : 's');
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->dsdx = axes[g][0];
        k->dtdy = axes[g][1];
    }
    /* Flat texture W: the game's W runs from 0x0fff to 0x6d66. W 0x0100 is below the game's smallest W, to make the
       divided S and T overflow, so that the LOD selects the coarsest level. */
    static const int32_t ws[] = {0x01000000, 0x10000000, 0x2c000000, 0x50000000, 0x6d000000};
    for (unsigned i = 0; i < sizeof ws / sizeof ws[0]; i++) {
        snprintf(name, sizeof name, "open-mipia8-ia8-w%04x", (unsigned)(ws[i] >> 16));
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->w = ws[i];
        k->dsdx = 0x100000;
        k->dtdy = 0x180000;
    }
    /* The game's shade at the first vertex: red 73 to 260, green 49 to 261, blue 38 to 261, alpha 0xff with no
       gradient. Three flat shades: 6a4a2aff and the most common exact shades of two other ranges, 553a2bff (red 73
       to 95, green 49 to 63, blue 41 to 55 on 6,744 triangles) and fec32bff (red 249 to 260, green 192 to 221, blue
       41 to 63 on 3,142). 6a4a2aff is in the most common range: red 96 to 127, green 64 to 95, blue 41 to 63 on
       31,371 triangles. Then a shade whose red starts at 260 (alpha 0xfa + 5 = 0xff), where the game's red past 255
       runs from 256 to 260. Then a colour step of 3 a pixel with flat alpha. */
    static const uint32_t shades[] = {0x553a2bff, 0x6a4a2aff, 0xfec32bff};
    for (unsigned i = 0; i < sizeof shades / sizeof shades[0]; i++) {
        snprintf(name, sizeof name, "open-mipia8-ia8-shade%08x", (unsigned)shades[i]);
        addRaw(name, mh, ml, ch, cl)->shade = shades[i];
    }
    Case *over = addRaw("open-mipia8-ia8-shade260", mh, ml, ch, cl);
    over->shade = 0xffc624fa;
    over->shadeOffset = 5 * 65536;
    Case *step = addRaw("open-mipia8-ia8-shadestep", mh, ml, ch, cl);
    step->shade = 0x6a4a2aff;
    step->shadeDx = 0x00030000;
    step->shadeDxColor = 1;
    /* Depth gradients with the depth words of game triangles: one at each exponent, and slopes whose sum of integer
       slopes has the bit lengths 3, 7, 8 to 11, 13 and 15. Every bit length that the game uses then has a case. Over
       far memory, over memory that the triangle crosses (at the given offset from its depth, in the direction of its
       slope along x) and over nearer memory, each over empty and partly covered memory. */
    static const struct { unsigned z; uint32_t dzdx, dzdy; int memory; const char *tag; } slopes[] = {
        {0x19b57, 0xffe81120, 0x000d7600, -600, "e0"}, {0x2cd41, 0x00118660, 0x000485c0, 400, "e1"},
        {0x37150, 0xfff3cbc0, 0x00019ba0, -300, "e2"}, {0x3b9dc, 0x0002eb00, 0xfffe6ce0, 60, "e3"},
        {0x3adb7, 0x00799c00, 0xffef7fa0, 2000, "e3s8"}, {0x3dbed, 0xfffed140, 0x00004760, -30, "e4"},
        {0x3dc0b, 0xff905cc0, 0x002af300, -1500, "e4s8"}, {0x3e850, 0xfffd8880, 0x00000ba0, -100, "e5"},
        {0x3ebe7, 0x14653120, 0xfddaeec0, 3000, "e5s13"}, {0x3f5a3, 0x00009080, 0xffffd140, 12, "e6"},
        {0x3f1e6, 0x669f9940, 0x0d6ff280, 2000, "e6s15"}, {0x3fa12, 0xfffff420, 0x00002f60, -4, "e7"},
        {0x3f85e, 0xff8a03a0, 0xffeccca0, -1000, "e7s8"}, {0x3fb3f, 0x0005aa80, 0x00010360, 120, "e7s3"},
        {0x3f95c, 0xfface900, 0x00076920, -1500, "e7s7"}, {0x3f7c3, 0x00ed5f40, 0xffea2040, 1500, "e6s9"},
        {0x3e97e, 0x0213b040, 0x00405da0, 3000, "e5s10"}, {0x3f584, 0x05f009a0, 0x00200020, 2000, "e6s11"},
    };
    static const char *const memoryNames[] = {"far", "cross", "near"};
    for (unsigned g = 0; g < sizeof slopes / sizeof slopes[0]; g++)
        for (unsigned m = 0; m < 3; m++)
            for (unsigned covered = 0; covered < 2; covered++) {
                snprintf(name, sizeof name, "open-mipia8-ia8-z%s-%s-m%u", slopes[g].tag, memoryNames[m], covered);
                Case *k = addRaw(name, mh, ml, ch, cl);
                k->z = slopes[g].z;
                k->dzdx = slopes[g].dzdx;
                k->dzdy = slopes[g].dzdy;
                k->depth = m == 0 ? 0xfffc
                                  : packed((unsigned)((int)k->z + (m == 1 ? slopes[g].memory : -2048)));
                if (covered) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
    static const unsigned geometries[] = {19, 20};
    static const char *const edgeNames[] = {"bottom", "top"};
    for (unsigned g = 0; g < 2; g++) {
        snprintf(name, sizeof name, "open-mipia8-ia8-%s", edgeNames[g]);
        addRaw(name, mh, ml, ch, cl)->geometry = geometries[g];
    }
    /* Most game triangles draw at levels 3 and 4. At the steps of 12 texels a pixel (level 3 at fraction 128) and
       24 (level 4, the coarsest): S and T starts across the tile, memory coverage, the span order and the four
       scissors, and memory that the triangle crosses at exponents 6 and 7. */
    const double s0 = layouts[MIP_IA8_LAYOUT].originS, t0 = layouts[MIP_IA8_LAYOUT].originT;
    static const int32_t coarse[] = {0xc00000, 0x1800000};
    static const double coarseStarts[] = {-3.3, 15.4, 31.8};
    static const unsigned coarseGeometries[] = {1, 2, 3, 19, 20};
    for (unsigned l = 0; l < 2; l++) {
        const unsigned level = caseCount;
        for (unsigned axis = 0; axis < 2; axis++)
            for (unsigned i = 0; i < sizeof coarseStarts / sizeof coarseStarts[0]; i++) {
                snprintf(name, sizeof name, "open-mipia8-ia8-l%u-%c%d", 3 + l, axis ? 't' : 's',
                         (int)(coarseStarts[i] * 10));
                Case *k = addRaw(name, mh, ml, ch, cl);
                int32_t start = (int32_t)((coarseStarts[i] + (axis ? t0 : s0)) * 1048576.0);
                int32_t other = (int32_t)((5.3 + (axis ? s0 : t0)) * 1048576.0);
                k->s = axis ? other : start;
                k->t = axis ? start : other;
            }
        for (unsigned c = 0; c < 2; c++) {
            snprintf(name, sizeof name, "open-mipia8-ia8-l%u-cvg%u", 3 + l, 3 + 2 * c);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->color = (uint16_t)((k->color & ~1u) | ((3 + 2 * c) >> 2));
            k->coverage = (uint8_t)((3 + 2 * c) & 3);
        }
        for (unsigned g = 0; g < sizeof coarseGeometries / sizeof coarseGeometries[0]; g++) {
            snprintf(name, sizeof name, "open-mipia8-ia8-l%u-geo%u", 3 + l, coarseGeometries[g]);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->geometry = coarseGeometries[g];
            k->coverage = 1;
            k->color &= ~1u;
        }
        for (unsigned g = 0; g < sizeof slopes / sizeof slopes[0]; g++) {
            if (strcmp(slopes[g].tag, "e6") && strcmp(slopes[g].tag, "e7")) continue;
            snprintf(name, sizeof name, "open-mipia8-ia8-l%u-z%s-cross", 3 + l, slopes[g].tag);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->z = slopes[g].z;
            k->dzdx = slopes[g].dzdx;
            k->dzdy = slopes[g].dzdy;
            k->depth = packed((unsigned)((int)k->z + slopes[g].memory));
        }
        for (unsigned i = level; i < caseCount; i++) cases[i].dsdx = cases[i].dtdy = coarse[l];
    }
    for (unsigned i = first; i < caseCount; i++) {
        Case *k = &cases[i];
        k->layout = MIP_IA8_LAYOUT + 1;
        k->levels = 4;
        k->primitive = 0x000000ff;
        k->primitiveLevel = 0;
        k->environment = 0x000000ff;
        k->fog = 0x000000ff;
        k->blend = 0x00000001;
        if (!strstr(k->name, "-shade")) k->shade = 0x6a4a2aff;
        if (!k->s && !k->t) {
            k->s = (int32_t)((s0 + 3.7) * 1048576.0);
            k->t = (int32_t)((t0 + 5.2) * 1048576.0);
        }
        if (!k->dsdx && !k->dtdy) {
            k->dsdx = 0x90000;
            k->dtdy = 0x130000;
        }
    }
    for (unsigned i = first; i < caseCount; i++)
        if (!strstr(cases[i].name, "-seed")) cases[i].seed = 0x6d00 + (i - first);
}

/* Segment 12: with the rows of fogXlu2UpdateCases and the IA8 mip chain open, picture tasks from
   20,795 stop at "triangle cycle or combiner" in the mode 182c3f 0c184e50 / 1219ff ff17fe3f. That is ovfxlu2env of
   openedCases (182c3f 0c184a50) with decal depth (z mode 3) in place of translucent depth, and decal2envtlut of
   cogCycleCases (18ac3f 0c184e50) without the TLUT: TEXEL0 * SHADE for colour and alpha, then COMBINED and alpha
   COMBINED * ENVIRONMENT; the pass blend, then the alpha blend with FORCE_BL; decal depth with a compare and no
   update, full coverage, magic-square RGB dither and no alpha dither. Task 21,763 stops before it writes the z-buffer
   that STATE 21,768 reads. A development survey found 32,068 triangles in 1,575 tasks from 20,795 to
   27,076, all the full packet (cf) at level 0 over tile 0: IA8 64 x 64 or RGBA32 32 x 32 with wrap (the
   layouts dcl12ia8 and dcl12rgba32). The combiner reads the shade, whose start values run far past 0 to
   255 with large gradients, and the alpha of the environment (160 values from 0x0e to 0xff). It reads
   no primitive, fog or blend colour. The decal test passes only where the memory depth is near the
   triangle's, so each case has memory at the triangle's own depth unless it sets another. The cases:
   - the sweep of elevenMode on the default RGBA16 tiles, with the edges of the decal window
   - on each layout: S and T across the tile and its wrap, empty and partly covered memory, memory colours with the
     stored dz bits, the right-major triangle and the four scissors, and texel steps from 1/4 to 16 texels a pixel
   - on dcl12ia8: memory coverage 0 to 7; environment alphas of the game, and three of its environments with a
     colour; exact shades of game triangles, within and past 0 to 255, and shade steps; seven flat texture W values, one below
     0
   - the decal window at every exponent: a flat triangle with memory at each edge of the window and one step
     outside it, for the stored dz logs 0 and 4
   - the depth words of 23 game triangles, at every exponent and every slope size of the game's, among them one
     that starts at a negative depth, over memory that the triangle crosses (stored dz log 0 over empty memory, and
     4 over partly covered memory) and over the far plane
   - a triangle that crosses each exponent boundary over memory at the boundary, for the stored dz logs 0 and 4
   Last in build(), so no earlier case has a new predecessor. */
static Case *decal12(const char *name, unsigned layout) {
    Case *k = addRaw(name, 0x182c3f, 0x0c184e50, 0x1219ff, 0xff17fe3f);
    const double s0 = layouts[layout].originS, t0 = layouts[layout].originT;
    k->layout = layout + 1;
    k->primitive = 0x000000ff;
    k->primitiveLevel = 0;
    k->environment = 0x000000c8;
    k->fog = 0x000000ff;
    k->blend = 0x00000001;
    k->shade = 0xd8c98cff;
    k->depth = packed(k->z);
    k->s = (int32_t)((s0 + 3.7) * 1048576.0);
    k->t = (int32_t)((t0 + 5.2) * 1048576.0);
    k->dsdx = 0x90000;
    k->dtdy = 0x130000;
    return k;
}

static void decalEnv12Cases(void) {
    static const ElevenMode sweep = {{0x182c3f, 0x0c184e50, 0x1219ff, 0xff17fe3f, "decalenv12", 1, 0, 0, 1, 0, 0},
                                     0, 0};
    static const char *const tiles[] = {"ia8", "rgba32"};
    static const unsigned tileLayouts[] = {DECAL12_IA8_LAYOUT, DECAL12_RGBA32_LAYOUT};
    static const double starts[2][6] = {{-3.3, 0.2, 15.4, 31.8, 47.6, 63.6}, DECAL_STARTS32};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const unsigned geometries[] = {1, 2, 3, 19, 20};
    static const char *const geometryNames[] = {"rightmajor", "right", "left", "bottom", "top"};
    static const int32_t steps[] = {0x40000, 0x100000, 0x300000, 0x1000000};
    const unsigned ia8 = DECAL12_IA8_LAYOUT;
    char name[64];
    Case *k;
    elevenMode(&sweep, 0);
    const unsigned first = caseCount;
    for (unsigned l = 0; l < 2; l++) {
        const unsigned layout = tileLayouts[l];
        const double s0 = layouts[layout].originS, t0 = layouts[layout].originT;
        for (unsigned axis = 0; axis < 2; axis++)
            for (unsigned i = 0; i < 6; i++) {
                snprintf(name, sizeof name, "open-decalenv12-%s-%c%d", tiles[l], axis ? 't' : 's',
                         (int)(starts[l][i] * 10));
                k = decal12(name, layout);
                int32_t start = (int32_t)((starts[l][i] + (axis ? t0 : s0)) * 1048576.0);
                int32_t other = (int32_t)((5.3 + (axis ? s0 : t0)) * 1048576.0);
                k->s = axis ? other : start;
                k->t = axis ? start : other;
                k->dsdx = axis ? 0x40000 : 0x100000;
                k->dtdy = axis ? 0x100000 : 0x40000;
            }
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-decalenv12-%s-m%u", tiles[l], covered);
            k = decal12(name, layout);
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
        for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
            snprintf(name, sizeof name, "open-decalenv12-%s-mem%u", tiles[l], c);
            k = decal12(name, layout);
            k->color = colors[c];
            k->coverage = (uint8_t)(c & 3);
            k->delta = (uint8_t)(c & 3);
        }
        for (unsigned g = 0; g < sizeof geometries / sizeof geometries[0]; g++) {
            snprintf(name, sizeof name, "open-decalenv12-%s-%s", tiles[l], geometryNames[g]);
            k = decal12(name, layout);
            k->geometry = geometries[g];
            k->coverage = 1;
            k->color &= ~1u;
        }
        for (unsigned g = 0; g < sizeof steps / sizeof steps[0]; g++) {
            snprintf(name, sizeof name, "open-decalenv12-%s-step%u", tiles[l], g);
            k = decal12(name, layout);
            k->dsdx = k->dtdy = steps[g];
        }
    }
    /* Memory coverage 0 to 7 at the triangle's depth. */
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "open-decalenv12-ia8-cvg%u", memory);
        k = decal12(name, ia8);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    /* Environment alphas of the game's (0x0e is its smallest), and three of its environments with a colour, which
       the game draws with the blend colour 00000020. */
    static const uint32_t environments[] = {0x0000000e, 0x00000021, 0x00000040, 0x00000063, 0x00000080, 0x000000a0,
                                            0x000000e7, 0x000000ff, 0x30214932, 0x4227528e, 0x2f2048fb};
    for (unsigned i = 0; i < sizeof environments / sizeof environments[0]; i++) {
        snprintf(name, sizeof name, "open-decalenv12-ia8-env%08x", (unsigned)environments[i]);
        k = decal12(name, ia8);
        k->environment = environments[i];
        if (environments[i] >> 8) k->blend = 0x00000020;
    }
    /* Exact shades of game triangles (red, green, blue and alpha at the start vertex). Within 0 to 255: d8c98cff,
       ffffff80 and f30000fd, three of the four most common (the fourth, ffffff00, draws nothing), and ffd42afd and
       fe0f0f80, the most common of other colours. Then shades past 0 to 255: the most common with alpha 256, 254 with green
       and blue at -1, and alpha 259; the largest red and alpha (321, 666, 666, 339); the smallest green, blue and
       alpha (255, -884, -884, -444); the largest green and blue (291, 1,020, 1,020, -56); and the smallest red (206,
       -52, -52, -26). The 9-bit wrap gives alpha 0 to the last two (-56 and -26), which would hide the colour, so they
       step by 16 a pixel on each channel and on alpha, as the game's shades have gradients (-444 wraps to 68). Then
       steps of 16 and 64 a pixel on the most common shade, up and down. */
    static const uint32_t shades[] = {0xd8c98cff, 0xffffff80, 0xf30000fd, 0xffd42afd, 0xfe0f0f80};
    for (unsigned i = 0; i < sizeof shades / sizeof shades[0]; i++) {
        snprintf(name, sizeof name, "open-decalenv12-ia8-shade%08x", (unsigned)shades[i]);
        decal12(name, ia8)->shade = shades[i];
    }
    static const struct { int32_t rgba[4]; int step; } past[] = {
        {{216, 201, 140, 256}, 0}, {{243, -1, -1, 254}, 0}, {{243, 0, 0, 259}, 0}, {{321, 666, 666, 339}, 0},
        {{255, -884, -884, -444}, 0}, {{291, 1020, 1020, -56}, 16}, {{206, -52, -52, -26}, 16},
    };
    for (unsigned i = 0; i < sizeof past / sizeof past[0]; i++) {
        snprintf(name, sizeof name, "open-decalenv12-ia8-g%d-%d-%d-%d%s", past[i].rgba[0], past[i].rgba[1],
                 past[i].rgba[2], past[i].rgba[3], past[i].step ? "-dx16" : "");
        k = decal12(name, ia8);
        k->shade = 0;
        for (unsigned c = 0; c < 4; c++) k->shadeAdd[c] = past[i].rgba[c];
        k->shadeDx = past[i].step * 65536;
    }
    static const int shadeSteps[] = {16, -16, 64, -64};
    for (unsigned i = 0; i < sizeof shadeSteps / sizeof shadeSteps[0]; i++) {
        snprintf(name, sizeof name, "open-decalenv12-ia8-shadedx%d", shadeSteps[i]);
        decal12(name, ia8)->shadeDx = shadeSteps[i] * 65536;
    }
    /* Flat texture W: the game's W at the start vertex runs from 6 to 24,582, and 8 triangles start below 0 (from
       -13,995; the last case has -1,317). */
    static const int32_t ws[] = {0x00060000, 0x01000000, 0x10000000, 0x2c000000, 0x50000000, 0x60000000,
                                 (int32_t)0xfadb0000};
    for (unsigned i = 0; i < sizeof ws / sizeof ws[0]; i++) {
        snprintf(name, sizeof name, "open-decalenv12-ia8-w%04x", (unsigned)(uint16_t)(ws[i] >> 16));
        k = decal12(name, ia8);
        k->w = ws[i];
        k->dsdx = 0x100000;
        k->dtdy = 0x180000;
    }
    /* The decal window of a flat triangle at each exponent: memory at each edge of the window and one step of the
       stored depth outside it, for the stored dz logs 0 and 4 (the low depth bits 0 and 1). Below exponent 3 the
       window is 8 times the larger of the doubled stored dz and 16 >> exponent; from exponent 3 it is 8 times the
       stored dz (port_rasterDepthTolerance). */
    static const struct { unsigned z, quantum; } flats[] = {
        {0x10000, 64}, {0x28000, 32}, {0x34000, 16}, {0x3a000, 8}, {0x3d000, 4}, {0x3e800, 2}, {0x3f400, 1}, {0x3fc00, 1},
    };
    for (unsigned e = 0; e < 8; e++)
        for (unsigned log = 0; log <= 4; log += 4) {
            unsigned stored = log ? 32 : 2;
            unsigned floor = e < 3 ? 16u >> e : 0;
            int window = 8 * (int)(e < 3 ? (stored > floor ? stored : floor) : stored / 2);
            const int offsets[] = {-window - (int)flats[e].quantum, -window, window, window + (int)flats[e].quantum};
            for (unsigned o = 0; o < 4; o++) {
                snprintf(name, sizeof name, "open-decalenv12-e%u-log%u-o%d", e, log, offsets[o]);
                k = decal12(name, ia8);
                k->z = flats[e].z;
                k->depth = (uint16_t)(packed((unsigned)((int)k->z + offsets[o])) | (log >> 2));
            }
        }
    /* The depth words of game triangles: at each exponent, with the bit length of the sum of the integer slopes from
       0 to 16, and one that starts at depth -97. Over memory that the triangle
       crosses (its depth at x 10, y 3, or its first depth where that leaves the depth range) with the stored dz log 0 over empty memory and 4 over partly covered memory,
       and over the far plane, where the decal test fails. */
    static const struct { int z; uint32_t dzdx, dzdy; const char *tag; } slopes[] = {
        {0x00089, 0x00000040, 0x00000080, "e0s0"}, {0x0a517, 0x00006700, 0x003f3e20, "e0s6"},
        {0x2fbae, 0xffaaa8c0, 0xff3c5c80, "e1s9"}, {0x36f27, 0x00028680, 0x0011cca0, "e2s5"},
        {0x35788, 0x000f4800, 0x087ec200, "e2s12"}, {0x3870d, 0xfff0d540, 0xffac5fc0, "e3s7"},
        {0x3bfb2, 0xf9356720, 0xe3dbece0, "e3s14"}, {0x3da6d, 0xfff0c100, 0xffdf7ae0, "e4s6"},
        {0x3c7fd, 0xfef55060, 0xfbacbf00, "e4s11"}, {0x3ec48, 0xfff1d340, 0xffdda260, "e5s6"},
        {0x3e39a, 0xe4ca08a0, 0x8bed3380, "e5s16"}, {0x3f2a5, 0x00013840, 0xfff2a860, "e6s4"},
        {0x3f2a2, 0x0838bec0, 0x7fff0e40, "e6s16"}, {0x3fe09, 0xffffc380, 0xffff5ee0, "e7s0"},
        {0x3fb35, 0xfff28780, 0xffe1e400, "e7s6"}, {0x3fffb, 0x004aab20, 0x92f7b460, "e7s15"},
        {-0x61, 0x00029740, 0x004855e0, "neg"}, {0x3fd20, 0x00007180, 0xfffe5ea0, "e7s1"},
        {0x3f52e, 0x00003b40, 0xfffc9480, "e6s2"}, {0x3daf1, 0xfffc8400, 0xfffc4ba0, "e4s3"},
        {0x3f36f, 0x000e6dc0, 0x00a864a0, "e6s8"}, {0x3868f, 0xfbfe8ae0, 0xee206300, "e3s13"},
        {0x3be31, 0xff777be0, 0xfdc7a3a0, "e3s10"},
    };
    static const char *const memories[] = {"cross-log0", "cross-log4-m1", "far"};
    for (unsigned g = 0; g < sizeof slopes / sizeof slopes[0]; g++)
        for (unsigned m = 0; m < 3; m++) {
            snprintf(name, sizeof name, "open-decalenv12-z%s-%s", slopes[g].tag, memories[m]);
            k = decal12(name, ia8);
            k->z = (uint32_t)slopes[g].z;
            k->dzdx = slopes[g].dzdx;
            k->dzdy = slopes[g].dzdy;
            int64_t at = (int64_t)slopes[g].z + (6 * (int64_t)(int32_t)slopes[g].dzdx +
                                                 3 * (int64_t)(int32_t)slopes[g].dzdy) / 8192;
            if (at < 0 || at > 0x3fffe) at = slopes[g].z; /* the slope leaves the depth range: the first depth */
            unsigned memory = (unsigned)at;
            k->depth = m == 2 ? 0xfffc : (uint16_t)(packed(memory) | (m ? 1 : 0));
            if (m == 1) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* A triangle that crosses each exponent boundary along x (64 depth units a pixel, so dz 16), at the boundary at
       x 10, over memory at the boundary: stored dz log 0 over empty memory, 4 over partly covered memory. */
    static const unsigned boundaries[] = {0x20000, 0x30000, 0x38000, 0x3c000, 0x3e000, 0x3f000, 0x3f800};
    for (unsigned b = 0; b < sizeof boundaries / sizeof boundaries[0]; b++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "open-decalenv12-zb%u%u-log%u", b, b + 1, 4 * m);
            k = decal12(name, ia8);
            k->z = boundaries[b] - 6 * 64;
            k->dzdx = 64u << 13;
            k->depth = (uint16_t)(packed(boundaries[b]) | m);
            if (m) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned i = first; i < caseCount; i++)
        if (!strstr(cases[i].name, "-seed")) cases[i].seed = 0x7100 + (i - first);
}

/* Segment 11: picture tasks from 25,157 draw triangles in the mode 082caf 005049f8 / 129a25
   ff37ffff. Before the raster core drew this mode, the replay stopped there with "triangle cycle or combiner". The
   same tasks also draw the mode 19ac3f 04d12278 / fffe8f f517f8ff. The combiner is that of envBlend
   (082caf 005049d8): TEXEL0 * ENVIRONMENT for colour and alpha, in one cycle. The othermode is envBlend's with the depth
   update (bit 0x20), the othermode of aaxlu1shadezu: one cycle, perspective, bilinear, noise RGB and alpha dither; the
   alpha blend IN * A + MEM * (1 - A) with FORCE_BL, antialiased translucent depth (z compare and update, the pixel's
   depth), wrap coverage, colour on coverage and image read. A development survey found 2,959
   triangles in 728 tasks from 25,157 to 35,684, all the full packet (cf) at level 0 over tile
   0: I8 64 x 64 with line 64 bytes, wrap and mask 6 on both axes, the extent 0.0 to 63.0. Each
   has primitive 0, fog 000000ff, blend colour 00000001 (192 triangles 00000020) and environment
   d5dbff with an alpha from 7 to 98. The shade is not read. The depth at the start vertex is at
   exponents 0 to 4 (most at 2 and 3), and the memory under the pixels is at exponents 0 to 7,
   mostly farther than the pixel and fully covered. So every case has the game's registers, the
   most common environment d5dbff3d unless it sets its own, the most common shade ffffffff
   (2,785 triangles), and memory 4,096 past the triangle's depth. The cases:
   - memory nearer, equal, 16 and 4,096 farther, and the far plane, empty and partly covered
   - memory coverage 0 and 2 to 6 at the far plane, 16 and 4,096 farther (1 and 7 are the cases above); memory
     colours with stored dz bits
   - memory with the stored dz logs of the game's memory, at the farthest depth that the port's coverage blend
     window reaches and one depth past it, and crossed by the triangle. In this mode the window does not reach the
     pixel (FORCE_BL blends at every depth that passes, and wrap coverage adds the samples), so these cases pin the
     stored dz bits only
   - memory at each exponent of the game's memory depths
   - the right-major triangle, the four scissors, and two or three scissor edges at once
   - S and T at the start from -0.3 to 31.8 texels (the game's -0.6 to 32.8), and texel steps from 1/8 to 7.9
     texels a pixel, S along x and T along y only. The game's steps: S along x -8.0 to 9.2, S along y -17.9 to 14.6,
     T along x -4.3 to 13.9, T along y -24.4 to 6.5
   - the game's environments
   - flat texture W values of the game's
   - the depth words of game triangles at each exponent and slope bit length of the game's, over memory that the
     triangle crosses, partly covered memory and the far plane; a triangle that crosses each exponent boundary that
     the game's triangles cross
   Each case has its own seed from 0x7800, set in the constructor. Last in build(), so no earlier case has a new
   predecessor. */
static Case *envz(const char *name) {
    static unsigned made;
    Case *k = addRaw(name, 0x082caf, 0x005049f8, 0x129a25, 0xff37ffff);
    k->layout = ENVZ11_I8_LAYOUT + 1;
    k->primitive = 0x00000000;
    k->primitiveLevel = 0;
    k->environment = 0xd5dbff3d;
    k->fog = 0x000000ff;
    k->blend = 0x00000001;
    k->shade = 0xffffffff;
    k->z = 0x37270; /* the depth of the flat game triangle e2s0 (0x37274), on a depth that memory can hold */
    k->depth = packed(0x37270 + 4096); /* the game's memory is farther than the pixel on most pixels */
    k->s = (int32_t)((layouts[ENVZ11_I8_LAYOUT].originS + 10.3) * 1048576.0);
    k->t = (int32_t)((layouts[ENVZ11_I8_LAYOUT].originT + 25.6) * 1048576.0);
    k->dsdx = -0x50000;
    k->dtdy = -0x50000;
    k->seed = 0x7800 + made++;
    return k;
}

static void envz11Cases(void) {
    static const int offsets[] = {-4096, -16, 0, 16, 4096}; /* exponent 2: memory holds every 16th depth */
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const unsigned geometries[] = {1, 2, 3, 19, 20};
    static const char *const geometryNames[] = {"rightmajor", "right", "left", "bottom", "top"};
    char name[64];
    Case *k;
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "open-envz11-m%u-%s%d", covered, far ? "far" : "o", far ? 0 : offsets[o]);
            k = envz(name);
            k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* Memory coverage 1 and 7 are the cases m1 and m0 above, and coverage 4 16 farther is mem0 below. */
    static const char *const places[] = {"far", "in", "past"};
    for (unsigned p = 0; p < 3; p++)
        for (unsigned memory = 0; memory < 8; memory++) {
            if (memory == 1 || memory == 7 || (p == 1 && memory == 4)) continue;
            snprintf(name, sizeof name, "open-envz11-cvg%s%u", places[p], memory);
            k = envz(name);
            k->depth = p == 0 ? 0xfffc : packed(k->z + (p == 1 ? 16 : 4096));
            k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
            k->coverage = (uint8_t)(memory & 3);
        }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-envz11-mem%u", c);
        k = envz(name);
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(packed(k->z + 16 + 64 * c) | (c & 3));
        k->delta = (uint8_t)(c & 3);
    }
    /* The edges of the coverage blend window over partly covered memory (coverage 1), for stored dz logs of the
       game's memory: the farthest memory depth that the window of the flat triangle (dz 1) reaches
       (port_rasterDepthTolerance of that memory), and the next depth that memory can hold. In this mode the window
       does not reach the pixel (a test of the window alone shows it), so the pair of each log pins
       the stored dz bits of memory that the pixel passes, not the window. */
    static const unsigned logs[] = {0, 1, 2, 3, 4, 5, 6, 7, 9, 11};
    for (unsigned i = 0; i < sizeof logs / sizeof logs[0]; i++)
        for (unsigned past = 0; past < 2; past++) {
            snprintf(name, sizeof name, "open-envz11-win-log%u-%s", logs[i], past ? "past" : "edge");
            k = envz(name);
            unsigned word = packed(k->z);
            while (port_rasterExpandZ(word + 4) <= k->z + port_rasterDepthTolerance(word + 4, logs[i], 1)) word += 4;
            if (past) word += 4;
            k->depth = (uint16_t)(word | (logs[i] >> 2));
            k->delta = (uint8_t)(logs[i] & 3);
            k->coverage = 1;
            k->color &= ~1u;
        }
    /* Memory at each exponent of the game's memory depths, empty and partly covered. */
    static const unsigned memories[] = {0x0cc00, 0x28000, 0x34000, 0x3a000, 0x3d000, 0x3e800, 0x3f400, 0x3fd00};
    for (unsigned i = 0; i < sizeof memories / sizeof memories[0]; i++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-envz11-mexp%u-m%u", (unsigned)(packed(memories[i]) >> 13), covered);
            k = envz(name);
            k->depth = packed(memories[i]);
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned g = 0; g < sizeof geometries / sizeof geometries[0]; g++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-envz11-%s-m%u", geometryNames[g], covered);
            k = envz(name);
            k->geometry = geometries[g];
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* S and T at the start across the game's range (-0.6 to 32.8 texels), and texel steps a pixel within the game's
       range for S along x (-8.0 to 9.2) and T along y (-24.4 to 6.5). */
    static const double starts[] = {-0.3, 0.2, 7.9, 15.4, 23.7, 31.8};
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
            snprintf(name, sizeof name, "open-envz11-%c%d", axis ? 't' : 's', (int)(starts[i] * 10));
            k = envz(name);
            const double s0 = layouts[ENVZ11_I8_LAYOUT].originS, t0 = layouts[ENVZ11_I8_LAYOUT].originT;
            int32_t start = (int32_t)((starts[i] + (axis ? t0 : s0)) * 1048576.0);
            int32_t other = (int32_t)((5.3 + (axis ? s0 : t0)) * 1048576.0);
            k->s = axis ? other : start;
            k->t = axis ? start : other;
        }
    static const int32_t steps[][2] = {{-0x40000, -0x40000}, {0x80000, 0x20000}, {0x100000, -0x100000}, {-0x200000, 0x200000},
                                       {0x400000, -0x400000}, {-0x7e6666, 0x666666}};
    for (unsigned i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        snprintf(name, sizeof name, "open-envz11-step%u", i);
        k = envz(name);
        k->dsdx = steps[i][0];
        k->dtdy = steps[i][1];
    }
    /* The game's environments. */
    static const uint32_t environments[] = {0xd5dbff07, 0xd5dbff0c, 0xd5dbff18, 0xd5dbff24, 0xd5dbff30, 0xd5dbff48, 0xd5dbff54,
                                            0xd5dbff62};
    for (unsigned i = 0; i < sizeof environments / sizeof environments[0]; i++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-envz11-env%08x-m%u", (unsigned)environments[i], covered);
            k = envz(name);
            k->environment = environments[i];
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* The blend colour of 192 game triangles, which the mode does not read. */
    envz("open-envz11-blend20")->blend = 0x00000020;
    /* Flat texture W values of the game's start values. */
    static const int32_t ws[] = {0x03f60000, 0x10000000, 0x20000000, 0x30000000, 0x40500000};
    for (unsigned i = 0; i < sizeof ws / sizeof ws[0]; i++) {
        snprintf(name, sizeof name, "open-envz11-w%04x", (unsigned)(uint16_t)(ws[i] >> 16));
        envz(name)->w = ws[i];
    }
    /* The depth words of game triangles: one for each exponent and bit length of the sum of the integer slopes that
       the game has. Over memory that the triangle crosses (its depth at x 10, y 3, or
       nearer the left edge on row 3 where that leaves the depth range) with the stored dz
       log 0 over empty memory and 4 over partly covered memory, and over the far plane. */
    static const struct { int z; uint32_t dzdx, dzdy; const char *tag; } slopes[] = {
        {0x1e2ba, 0xffe185c0, 0x000bfe80, "e0s6"}, {0x00052, 0xffdcb280, 0x00431dc0, "e0s7"},
        {0x1841f, 0x0058a7c0, 0xffd52900, "e0s8"}, {0x16e2f, 0xff7c3cc0, 0x00d41b60, "e0s9"},
        {0x174c5, 0x0232cdc0, 0xfc6ee8a0, "e0s11"}, {0x2f154, 0xfff91180, 0x0006fa00, "e1s4"},
        {0x2f838, 0x0007e7a0, 0x000ed000, "e1s5"}, {0x233e9, 0xffeb0900, 0x000c0140, "e1s6"},
        {0x2e408, 0x003da2a0, 0xffe7e240, "e1s7"}, {0x2e28c, 0x008e81a0, 0xffb97420, "e1s8"},
        {0x21c2c, 0x008eda60, 0xff106300, "e1s9"}, {0x23f7c, 0x0155ad40, 0xfdb69a40, "e1s10"},
        {0x263da, 0xf2a619c0, 0x174107c0, "e1s14"}, {0x37274, 0xffff8880, 0xffff79c0, "e2s0"},
        {0x361f3, 0x00010420, 0x00002a80, "e2s1"}, {0x364ce, 0x0001c340, 0xfffe6f20, "e2s2"},
        {0x34560, 0xfffb4120, 0xfffe6e60, "e2s3"}, {0x361cf, 0xfffc7b60, 0x0007b300, "e2s4"},
        {0x36177, 0x000ac440, 0xfff9ad80, "e2s5"}, {0x317fe, 0xffee3ac0, 0xfff07620, "e2s6"},
        {0x32b34, 0x003bf340, 0xffe3a620, "e2s7"}, {0x319f8, 0xffb4c8e0, 0x008e3880, "e2s8"},
        {0x34b63, 0x00969dc0, 0xfefed620, "e2s9"}, {0x32f99, 0xff13d500, 0x01a76680, "e2s10"},
        {0x3471a, 0x019b9620, 0xfd4160a0, "e2s11"}, {0x33ded, 0xf9ad7620, 0x0afe0e40, "e2s13"},
        {0x38a6b, 0x00000e60, 0x0000cc40, "e3s0"}, {0x387e9, 0x000048e0, 0x00018200, "e3s1"},
        {0x38f39, 0x0001f620, 0xfffef6e0, "e3s2"}, {0x380da, 0xfffe6d40, 0xfffca180, "e3s3"},
        {0x389b0, 0xfff9c240, 0xfffa99a0, "e3s4"}, {0x3800a, 0xfff083c0, 0xfff58460, "e3s5"},
        {0x39c4c, 0xffebf3e0, 0xffee4400, "e3s6"}, {0x39eca, 0x00226360, 0xffc0c840, "e3s7"},
        {0x39e9d, 0x00546d60, 0xff5dd3e0, "e3s8"}, {0x3a10c, 0x00898480, 0xfef76fa0, "e3s9"},
        {0x3a261, 0x02723720, 0xfb5ea8a0, "e3s11"}, {0x3a4f4, 0xfd32d1a0, 0x054955c0, "e3s12"},
        {0x3c2b8, 0x000019c0, 0xfffb9e40, "e4s3"}, {0x3c695, 0x0002fdc0, 0xfff69640, "e4s4"},
        {-0xe2, 0xffe19420, 0x003b15c0, "neg"},
    };
    static const char *const crossNames[] = {"cross-log0", "cross-log4-m1", "far"};
    for (unsigned g = 0; g < sizeof slopes / sizeof slopes[0]; g++)
        for (unsigned m = 0; m < 3; m++) {
            snprintf(name, sizeof name, "open-envz11-z%s-%s", slopes[g].tag, crossNames[m]);
            k = envz(name);
            k->z = (uint32_t)slopes[g].z;
            k->dzdx = slopes[g].dzdx;
            k->dzdy = slopes[g].dzdy;
            int64_t at = -1;
            for (int x = 6; (at < 0 || at > 0x3fffe) && x >= 0; x--)
                at = (int64_t)slopes[g].z +
                     (x * (int64_t)(int32_t)slopes[g].dzdx + 3 * (int64_t)(int32_t)slopes[g].dzdy) / 8192;
            if (at < 0 || at > 0x3fffe) {
                fprintf(stderr, "envz11Cases: %s has no depth in range on row 3\n", slopes[g].tag);
                exit(1);
            }
            k->depth = m == 2 ? 0xfffc : (uint16_t)(packed((unsigned)at) | (m ? 1 : 0));
            if (m == 1) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* A triangle that crosses each exponent boundary that the game's triangles cross, along x (64 depth units a
       pixel), at the boundary at x 10, over memory at the boundary: stored dz log 0 over empty memory, 4 over partly
       covered memory. */
    static const unsigned boundaries[] = {0x20000, 0x30000, 0x38000, 0x3c000, 0x3e000, 0x3f000, 0x3f800};
    static const unsigned crossed[] = {0, 1, 2, 3, 4};
    for (unsigned i = 0; i < sizeof crossed / sizeof crossed[0]; i++)
        for (unsigned m = 0; m < 2; m++) {
            unsigned b = crossed[i];
            snprintf(name, sizeof name, "open-envz11-zb%u%u-log%u", b, b + 1, 4 * m);
            k = envz(name);
            k->z = boundaries[b] - 6 * 64;
            k->dzdx = 64u << 13;
            k->depth = (uint16_t)(packed(boundaries[b]) | m);
            if (m) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* The stored dz logs of the game's memory that no case above has, over partly covered memory that the
       triangle crosses (64 depth units a pixel along x, the memory depth at x 10). */
    static const unsigned moreLogs[] = {8, 12, 13, 14};
    for (unsigned i = 0; i < sizeof moreLogs / sizeof moreLogs[0]; i++) {
        snprintf(name, sizeof name, "open-envz11-dzlog%u", moreLogs[i]);
        k = envz(name);
        k->z = 0x37270 - 6 * 64;
        k->dzdx = 64u << 13;
        k->depth = (uint16_t)(packed(0x37270) | (moreLogs[i] >> 2));
        k->delta = (uint8_t)(moreLogs[i] & 3);
        k->coverage = 1;
        k->color &= ~1u;
    }
    /* Two or three scissor edges at once, as most game triangles cross: top and left, top, bottom and left, and top,
       bottom and right. */
    static const unsigned edgeGeometries[] = {21, 22, 23};
    static const char *const edgeNames[] = {"topleft-m0", "topbottomleft-m1", "topbottomright-m0"};
    for (unsigned g = 0; g < 3; g++) {
        snprintf(name, sizeof name, "open-envz11-%s", edgeNames[g]);
        k = envz(name);
        k->geometry = edgeGeometries[g];
        if (g == 1) {
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
}
/* Segment 11: with the K5 row open, picture tasks from 23,426 to 36,623 stop at "triangle cycle or
   combiner" in the mode 19ac3f 04d12278 / 26a080 151492ff. It is fogMips (19ac3f 04d12078) with full coverage in place
   of the clamp (bit 0x200), in the othermode of the K5 row (k5Zap11Cases): the mip blend (TEXEL1 - TEXEL0) *
   LOD_FRACTION + TEXEL0 on colour and alpha, then (SHADE - ENVIRONMENT) * COMBINED + PRIMITIVE and alpha COMBINED *
   ENVIRONMENT; the fog blend, then the coverage blend without FORCE_BL; antialiased opaque depth with a compare and an
   update, image read, alpha from coverage, magic-square RGB dither and no alpha dither. A development survey
   found 16,066 triangles in 8,060 tasks, all the full packet (cf) with the level field 3 over tile 0: the
   game's RGBA8 mip chain of four wrapped tiles, read through one TLUT of 256 entries (the layout fogmip8 has
   its format, lines, masks, shifts and wrap). Each has primitive 00000000, environment 000000ff, fog 000000ff
   and blend colour 00000001 (102 triangles 00000020), and shade alpha 255 with no gradient. Most pixels use
   level 3, the coarsest. So every case has the game's registers and shade alpha, and a game shade. The cases:
   - memory at the triangle's own depth, nearer and farther, and the far plane, empty and partly covered
   - memory coverage 0 to 7 at the triangle's depth and at the far plane, and memory colours with stored dz bits
   - the right-major triangle and the four scissors
   - texel steps through magnification and every mip level to the coarsest, and a step on one axis only
   - S and T starts across the tile at levels 0, 2 and 3
   - three flat texture W values of the game's
   - exact start shades of game triangles, within and past 0 to 255, and colour steps along x with a flat alpha
   - the depth words of 33 game triangles, one for each exponent (0 to 4) and slope bit length that the game has, over
     memory that the triangle crosses (stored dz log 0 over empty memory, and 4 over partly covered memory) and over
     the far plane
   - a triangle that crosses each exponent boundary that the game crosses, over memory at the boundary, for the
     stored dz logs 0 and 4
   - the blend colour 00000020, which the mode does not read
   By default a case starts at S 3.7 and T 5.2 texels into the tile and steps 12 texels a pixel on both axes (level
   3 at the fraction 255, as 11,692 of the game's triangles), with the game's most common shade (57, 53, 50) and a
   flat game depth at exponent 2. The mode has no noise. Each case has its own seed from 0x7a00, set where the case
   is made, so no loop matches names. Last in build(), so no earlier case has a new predecessor. */
static Case *fogmip(const char *name) {
    static unsigned made;
    Case *k = addRaw(name, 0x19ac3f, 0x04d12278, 0x26a080, 0x151492ff);
    k->layout = FOG_MIP8_LAYOUT + 1;
    k->levels = 3;
    k->primitive = 0x00000000;
    k->primitiveLevel = 0;
    k->environment = 0x000000ff;
    k->fog = 0x000000ff;
    k->blend = 0x00000001;
    k->k5 = 0xff;
    k->shade = 0x393532ff; /* (57, 53, 50, 255), the most common game shade */
    k->z = 0x37ee3;        /* a flat game triangle at exponent 2 */
    k->s = (int32_t)((layouts[FOG_MIP8_LAYOUT].originS + 3.7) * 1048576.0);
    k->t = (int32_t)((layouts[FOG_MIP8_LAYOUT].originT + 5.2) * 1048576.0);
    k->dsdx = k->dtdy = 0xc00000;
    k->seed = 0x7a00 + made++;
    return k;
}

static void fogMip11Cases(void) {
    /* Memory depth offsets: far, one stored step (16 at exponent 2) and the same depth. */
    static const int offsets[] = {-4096, -16, 0, 16, 4096};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const unsigned geometries[] = {1, 2, 3, 19, 20};
    static const char *const geometryNames[] = {"rightmajor", "right", "left", "bottom", "top"};
    const double s0 = layouts[FOG_MIP8_LAYOUT].originS, t0 = layouts[FOG_MIP8_LAYOUT].originT;
    char name[64];
    Case *k;
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "open-fogmip11-m%u-%s%d", covered, far ? "far" : "o", far ? 0 : offsets[o]);
            k = fogmip(name);
            k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned far = 0; far < 2; far++)
        for (unsigned memory = 0; memory < 8; memory++) {
            snprintf(name, sizeof name, "open-fogmip11-cvg%s%u", far ? "far" : "", memory);
            k = fogmip(name);
            k->depth = far ? 0xfffc : packed(k->z);
            k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
            k->coverage = (uint8_t)(memory & 3);
        }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-fogmip11-mem%u", c);
        k = fogmip(name);
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(packed(k->z + 64 * c) | (c & 3));
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned g = 0; g < sizeof geometries / sizeof geometries[0]; g++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-fogmip11-%s-m%u", geometryNames[g], covered);
            k = fogmip(name);
            k->geometry = geometries[g];
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* Texel steps on both axes (texels a pixel): 1/4, 1/2 and 3/4 (magnification), then 1.09, 1.5, 2.69, 3, 5.3, 6,
       11.9 (levels 0 to 2 at several fractions, then level 3 at fraction 255), and 24 and 48 (the coarsest level).
       Then steps for more fractions: 1.25 and 1.875 (level 0 at 64 and 224), 2, 2.25 and 3.5 (level 1 at 0, 32 and
       192), and 4.5, 5.5, 6.5, 7.5 and 7.875 (level 2 at 32, 96, 160, 224 and 248). Then a step along S only and
       along T only. */
    static const int32_t steps[] = {0x40000, 0x80000, 0xc0000, 0x118000, 0x180000, 0x2b0000, 0x300000, 0x550000,
                                    0x600000, 0xbe0000, 0x1800000, 0x3000000, 0x140000, 0x1e0000, 0x200000,
                                    0x240000, 0x380000, 0x480000, 0x580000, 0x680000, 0x780000, 0x7e0000};
    for (unsigned g = 0; g < sizeof steps / sizeof steps[0]; g++) {
        snprintf(name, sizeof name, "open-fogmip11-lod%u", g);
        k = fogmip(name);
        k->dsdx = k->dtdy = steps[g];
    }
    static const int32_t axes[][2] = {{0x500000, 0x40000}, {0x40000, 0x500000}};
    for (unsigned g = 0; g < 2; g++) {
        snprintf(name, sizeof name, "open-fogmip11-axis%c", g ? 't' : 's');
        k = fogmip(name);
        k->dsdx = axes[g][0];
        k->dtdy = axes[g][1];
    }
    /* S and T starts across the tile (and past it, which wraps) at 1.5 texels a pixel (level 0 at fraction 128), at 6
       (level 2 at fraction 128) and at 12 (level 3 at fraction 255). The game's S at the start vertex runs from -10 to
       31 texels, and its T from -10 to 18: the last start is 30.6 for S and 17.6 for T. */
    static const struct { unsigned level; int32_t step; } startSteps[] = {{0, 0x180000}, {2, 0x600000}, {3, 0xc00000}};
    static const double starts[2][3] = {{-3.3, 15.4, 30.6}, {-3.3, 15.4, 17.6}};
    for (unsigned l = 0; l < sizeof startSteps / sizeof startSteps[0]; l++)
        for (unsigned axis = 0; axis < 2; axis++)
            for (unsigned i = 0; i < 3; i++) {
                snprintf(name, sizeof name, "open-fogmip11-l%u-%c%d", startSteps[l].level, axis ? 't' : 's',
                         (int)(starts[axis][i] * 10));
                k = fogmip(name);
                int32_t start = (int32_t)((starts[axis][i] + (axis ? t0 : s0)) * 1048576.0);
                int32_t other = (int32_t)((5.3 + (axis ? s0 : t0)) * 1048576.0);
                k->s = axis ? other : start;
                k->t = axis ? start : other;
                k->dsdx = k->dtdy = startSteps[l].step;
            }
    /* Flat texture W: the game's smallest and largest W at the start vertex (15,198 and 16,871) and one between. */
    static const int32_t ws[] = {0x3b5e0000, 0x3f000000, 0x41e70000};
    for (unsigned i = 0; i < sizeof ws / sizeof ws[0]; i++) {
        snprintf(name, sizeof name, "open-fogmip11-w%04x", (unsigned)(uint16_t)(ws[i] >> 16));
        fogmip(name)->w = ws[i];
    }
    /* Exact start shades of game triangles (red, green, blue; alpha 255 on every game triangle). Within 0 to 255: the
       most common (57, 53, 50), the most common from 0 to 31 (27, 25, 23), the most common grey (254, 254, 254), the
       grey (119, 119, 119), the most common from 128 to 253 that is not grey (165, 150, 144), and (255, 255, 255). Past
       255: the most common (271, 271, 271) and (273, 273, 273), and the largest (406, 406, 406). Below 0: the most
       common (-3, -3, -4) and (-18, -17, -18), (1, 0, -1) with both signs, and the smallest (-238, -234, -229). Each
       over empty and partly covered memory at the far plane. */
    static const int32_t shades[][3] = {
        {57, 53, 50}, {27, 25, 23}, {254, 254, 254}, {119, 119, 119}, {165, 150, 144}, {255, 255, 255},
        {271, 271, 271}, {273, 273, 273}, {406, 406, 406}, {-3, -3, -4}, {-18, -17, -18}, {1, 0, -1},
        {-238, -234, -229},
    };
    for (unsigned i = 0; i < sizeof shades / sizeof shades[0]; i++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-fogmip11-g%d-%d-%d-m%u", shades[i][0], shades[i][1], shades[i][2],
                     covered);
            k = fogmip(name);
            k->shade = 0x000000ff;
            for (unsigned c = 0; c < 3; c++) k->shadeAdd[c] = shades[i][c];
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* Colour steps along x with a flat alpha: the game's integer dR/dx runs from -660 to 647. */
    static const int shadeSteps[] = {16, -16, 64, -64, 256, -660, 647};
    for (unsigned i = 0; i < sizeof shadeSteps / sizeof shadeSteps[0]; i++) {
        snprintf(name, sizeof name, "open-fogmip11-shadedx%d", shadeSteps[i]);
        k = fogmip(name);
        k->shadeDx = shadeSteps[i] * 65536;
        k->shadeDxColor = 1;
    }
    /* The depth words of game triangles: one for each exponent and bit length of the sum of the integer slopes that
       the game has (the middle triangle of each; for e2s11, task 31,628, the one of the three whose
       case stays within the game's exponents 0 to 4). Over memory that the triangle crosses (its
       depth at x 10, y 3, or its first depth where that leaves the depth range) with the stored dz
       log 0 over empty memory and 4 over partly covered memory, and over the far plane. */
    static const struct { int z; uint32_t dzdx, dzdy; const char *tag; } slopes[] = {
        {0x195a6, 0x0032cc80, 0x0038a840, "e0s7"}, {0x0b5c8, 0xffa9eea0, 0x0067a3e0, "e0s8"},
        {0x121e5, 0xff356c40, 0x00d72040, "e0s9"}, {0x10bcd, 0xfe8aa800, 0x01b4e680, "e0s10"},
        {0x2e14e, 0xffe6a580, 0xffe568e0, "e1s6"}, {0x26855, 0x00255780, 0x002de340, "e1s7"},
        {0x24d73, 0xff3aa940, 0xffcfffa0, "e1s8"}, {0x2ff69, 0xff318ac0, 0x00529540, "e1s9"},
        {0x24cb7, 0xff313980, 0x016c5160, "e1s10"}, {0x24d65, 0xf3553f20, 0xfb7ff800, "e1s13"},
        {0x37ee3, 0x00000000, 0x00000000, "e2s0"}, {0x37604, 0x00000000, 0xfffca1a0, "e2s2"},
        {0x32545, 0x00011340, 0x00044d60, "e2s3"}, {0x36e9b, 0x000916c0, 0x00060f20, "e2s4"},
        {0x37b26, 0x00057260, 0x001882e0, "e2s5"}, {0x370a0, 0x000ccce0, 0x002666a0, "e2s6"},
        {0x32cfb, 0x002b4b80, 0x004969c0, "e2s7"}, {0x37fcd, 0x002fffc0, 0x00afff40, "e2s8"},
        {0x36c94, 0x008fffe0, 0x00bfffe0, "e2s9"}, {0x3481f, 0x005fffa0, 0x01bffe40, "e2s10"},
        {0x323bb, 0xfef00200, 0xfd0005e0, "e2s11"}, {0x3bc88, 0x00000000, 0x00000000, "e3s0"},
        {0x39be1, 0xfffc1f00, 0x00000000, "e3s2"}, {0x39865, 0xfffc1f00, 0x0003e0e0, "e3s3"},
        {0x38ec8, 0xfff55540, 0x00055540, "e3s4"}, {0x3b22d, 0xfff00000, 0x00000000, "e3s5"},
        {0x3aa3d, 0xfff00000, 0x001fffc0, "e3s6"}, {0x38e15, 0x004ccd40, 0x000ccce0, "e3s7"},
        {0x38b07, 0xff800080, 0xffe00020, "e3s8"}, {0x3c060, 0x00000000, 0x00000000, "e4s0"},
        {0x3c041, 0x00000000, 0x000ccce0, "e4s4"}, {0x3c071, 0x000fffe0, 0x000fffe0, "e4s5"},
        {0x3c0de, 0xfff00000, 0xfff00000, "e4s6"},
    };
    static const char *const memories[] = {"cross-log0", "cross-log4-m1", "far"};
    for (unsigned g = 0; g < sizeof slopes / sizeof slopes[0]; g++)
        for (unsigned m = 0; m < 3; m++) {
            snprintf(name, sizeof name, "open-fogmip11-z%s-%s", slopes[g].tag, memories[m]);
            k = fogmip(name);
            k->z = (uint32_t)slopes[g].z;
            k->dzdx = slopes[g].dzdx;
            k->dzdy = slopes[g].dzdy;
            int64_t at = (int64_t)slopes[g].z + (6 * (int64_t)(int32_t)slopes[g].dzdx +
                                                 3 * (int64_t)(int32_t)slopes[g].dzdy) / 8192;
            if (at < 0 || at > 0x3fffe) at = slopes[g].z; /* the slope leaves the depth range: the first depth */
            k->depth = m == 2 ? 0xfffc : (uint16_t)(packed((unsigned)at) | (m ? 1 : 0));
            if (m == 1) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* A triangle that crosses each exponent boundary that the game crosses (0/1, 1/2, 2/3 and 3/4) along x (64 depth
       units a pixel), at the boundary at x 10, over memory at the boundary: stored dz log 0 over empty memory, 4 over
       partly covered memory. */
    static const unsigned boundaries[] = {0x20000, 0x30000, 0x38000, 0x3c000};
    for (unsigned b = 0; b < sizeof boundaries / sizeof boundaries[0]; b++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "open-fogmip11-zb%u%u-log%u", b, b + 1, 4 * m);
            k = fogmip(name);
            k->z = boundaries[b] - 6 * 64;
            k->dzdx = 64u << 13;
            k->depth = (uint16_t)(packed(boundaries[b]) | m);
            if (m) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* What the mode does not read: the blend colour of 102 game triangles. */
    fogmip("open-fogmip11-blend20")->blend = 0x00000020;
    /* The four texel steps of game triangles at one mip level from 0 to 2, with their W at the start vertex: for each
       level, triangles that cover both signs of each step that the game has at that level, and the triangle with the
       largest cross-axis step. At level 0 the game's dS/dx is always positive and dT/dy
       always negative. Each with the major edge on the left and on the right, which
       turns the sign of the steps along x for the LOD. A negative difference counts one
       less in the LOD (raster.c), so these cases pin that rule at levels 0 to 2. */
    static const struct { unsigned level, task; uint32_t dsdx, dtdx, dsdy, dtdy, w; } grads[] = {
        {0, 24250, 0x000fd76b, 0xfffe6094, 0x00006ac2, 0xfff224f5, 0x3f2a1f59},
        {0, 24256, 0x001114b3, 0x0000c3fb, 0xffffe5b3, 0xfff021d1, 0x3eebcc1b},
        {0, 24254, 0x000f1c8e, 0x000160f4, 0x0003afeb, 0xfff03fbc, 0x3d090cb7},
        {1, 24312, 0x001bb7f6, 0xfffc252c, 0xffffbe5b, 0xffdd8313, 0x3ed1ed5c},
        {1, 24655, 0xffdeaa6e, 0x0033ec49, 0x0038b51a, 0x00351978, 0x3fb30099},
        {1, 31672, 0x0000f6dd, 0x003f52b8, 0x003164e8, 0x00028929, 0x400855c6},
        {2, 24596, 0x00427fff, 0x007affff, 0x004a7fff, 0x0053ffff, 0x3fdd903c},
        {2, 27088, 0xfff2d15a, 0xff85736f, 0xffaaff5b, 0xfff72e7a, 0x3fc8e6c4},
        {2, 27091, 0x0003a4ff, 0xff871bc0, 0xffac5a8a, 0x0004b612, 0x3fb76a69},
    };
    for (unsigned g = 0; g < sizeof grads / sizeof grads[0]; g++)
        for (unsigned right = 0; right < 2; right++) {
            snprintf(name, sizeof name, "open-fogmip11-grad-l%u-%u-%s", grads[g].level, grads[g].task,
                     right ? "rm" : "lm");
            k = fogmip(name);
            k->dsdx = (int32_t)grads[g].dsdx;
            k->dtdx = (int32_t)grads[g].dtdx;
            k->dsdy = (int32_t)grads[g].dsdy;
            k->dtdy = (int32_t)grads[g].dtdy;
            k->w = (int32_t)grads[g].w;
            k->geometry = right;
        }
}

/* Segment 11: picture tasks 23,420 to 36,623 stop at "triangle K5 othermode" in the mode 19ac3f
   04d12278 / fffe8f f517f8ff (11,325 tasks). The combiner is that of the measured k5 fog row (182c3f 04d12078): colour 0
   and alpha SHADE, then (SHADE - ENVIRONMENT) * K5 + PRIMITIVE and alpha COMBINED * ENVIRONMENT. It reads no texel. The
   othermode is that row's with full coverage in place of the clamp (bit 0x200), and with the LOD and TLUT bits, which
   this combiner does not read: two cycles, the fog blend, then the coverage blend without FORCE_BL; antialiased opaque
   depth with a compare and an update, image read, alpha from coverage, magic-square RGB dither and no alpha dither. A
   development survey found 91,555 triangles in these tasks, all the full packet (cf) at level 0
   over tile 0. Each has K5 255, primitive 0, environment 000000ff, fog 000000ff and blend colour
   00000001 (120 triangles 00000020), shade alpha 255 with no gradient, and S and T 0. The shade
   colour runs from -351 to 499, with gradients up to 4,117 a pixel. Its depth runs from 4,007 to
   253,270 (exponents 0 to 4). The game's triangles cross the scissor only at its top edge. So
   every case has the game's registers and shade alpha, and a game shade. The cases:
   - memory at the triangle's own depth, one stored step (16 at exponent 2) nearer and farther, 4,096 nearer and
     farther, and the far plane, empty and partly covered
   - memory coverage 0 to 7 at the triangle's depth and at the far plane, and memory colours with stored dz bits
   - the right-major triangle and the four scissors (beyond the game at the left, right and bottom edges, which no game
     triangle crosses: they measure the scissor of the same pipeline)
   - exact start shades of game triangles, within and past 0 to 255, and colour steps along x with a flat alpha that
     keep the shade within the game's -351 to 499
   - the depth words of 44 game triangles, one for each exponent (0 to 4) and slope bit length (0 to 15) of the
     game's, drawn in the left-major case triangle, and of 10 right-major game triangles, drawn in the right-major
     case triangle, over memory that the triangle crosses (stored dz log 0 over empty memory, and 4 over partly
     covered memory) and over the far plane
   - a triangle that crosses each exponent boundary that the game crosses (0/1 to 3/4) over memory at the boundary,
     for the stored dz logs 0 and 4
   - the blend colour 00000020 and two flat texture W values of the game's, which the mode does not read
   The mode has no noise. Each case has its own seed from 0x7600. Last in build(), so no earlier case has a new
   predecessor. */
static Case *k5zap(const char *name) {
    static unsigned made;
    Case *k = addRaw(name, 0x19ac3f, 0x04d12278, 0xfffe8f, 0xf517f8ff);
    k->primitive = 0x00000000;
    k->primitiveLevel = 0;
    k->environment = 0x000000ff;
    k->fog = 0x000000ff;
    k->blend = 0x00000001;
    k->k5 = 0xff;
    k->shade = 0x383331ff; /* (56, 51, 49, 255), the most common game shade with three channels */
    k->z = 0x37f61; /* a flat game triangle at exponent 2 */
    k->seed = 0x7600 + made++;
    return k;
}

static void k5Zap11Cases(void) {
    static const int offsets[] = {-4096, -16, 0, 16, 4096};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const unsigned geometries[] = {1, 2, 3, 19, 20};
    static const char *const geometryNames[] = {"rightmajor", "right", "left", "bottom", "top"};
    char name[64];
    Case *k;
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "open-k5zap11-m%u-%s%d", covered, far ? "far" : "o", far ? 0 : offsets[o]);
            k = k5zap(name);
            k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned far = 0; far < 2; far++)
        for (unsigned memory = 0; memory < 8; memory++) {
            snprintf(name, sizeof name, "open-k5zap11-cvg%s%u", far ? "far" : "", memory);
            k = k5zap(name);
            k->depth = far ? 0xfffc : packed(k->z);
            k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
            k->coverage = (uint8_t)(memory & 3);
        }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-k5zap11-mem%u", c);
        k = k5zap(name);
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(packed(k->z + 64 * c) | (c & 3));
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned g = 0; g < sizeof geometries / sizeof geometries[0]; g++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-k5zap11-%s-m%u", geometryNames[g], covered);
            k = k5zap(name);
            k->geometry = geometries[g];
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* Exact start shades of game triangles (red, green, blue; alpha 255 on every game triangle). Within 0 to 255: the
       most common (12, 0, 0) and (21, 0, 0), the most common with three channels (56, 51, 49) and (27, 25, 23), the
       greys (120, 120, 120) and (255, 255, 255), and (180, 164, 158), the most common from 128 to 254. Past 255: the
       most common (261, 238, 230) and (269, 244, 236), and the largest (499, 453, 438). Below 0: the most common (-1,
       0, 0) and (-2, 0, 0), the grey (-1, -1, -1), (-1, 1, 0), the most common with both signs, and the smallest (-351,
       -316, -308). Each over empty and partly covered memory at the far plane. */
    static const int32_t shades[][3] = {
        {12, 0, 0}, {21, 0, 0}, {56, 51, 49}, {27, 25, 23}, {120, 120, 120}, {255, 255, 255}, {180, 164, 158},
        {261, 238, 230}, {269, 244, 236}, {499, 453, 438}, {-1, 0, 0}, {-2, 0, 0}, {-1, -1, -1}, {-1, 1, 0},
        {-351, -316, -308},
    };
    for (unsigned i = 0; i < sizeof shades / sizeof shades[0]; i++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-k5zap11-g%d-%d-%d-m%u", shades[i][0], shades[i][1], shades[i][2],
                     covered);
            k = k5zap(name);
            k->shade = 0x000000ff;
            for (unsigned c = 0; c < 3; c++) k->shadeAdd[c] = shades[i][c];
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* Colour steps along x with a flat alpha, within the game's integer dR/dx (-1,688 to 4,117). The game's steep
       gradients are on small triangles. Over the 16 pixels of the case triangle, the steps keep the shade from (56, 51,
       49) within the game's -351 to 499: 24 takes red up to 440, and -16 and -24 take blue down to -207 and -335.
       The 9-bit shade and a clamp to 0 to 255 differ from 384 up and from -129 down. */
    static const int shadeSteps[] = {4, -4, 16, -16, 24, -24};
    for (unsigned i = 0; i < sizeof shadeSteps / sizeof shadeSteps[0]; i++) {
        snprintf(name, sizeof name, "open-k5zap11-shadedx%d", shadeSteps[i]);
        k = k5zap(name);
        k->shadeDx = shadeSteps[i] * 65536;
        k->shadeDxColor = 1;
    }
    /* The depth words of game triangles: one for each exponent and bit length of the sum of the integer slopes that
       the game has (the middle triangle of each). Over memory that the triangle crosses (its depth at x 10, y
       3, or its first depth where that leaves the depth range) with the stored dz log 0 over empty memory and
       4 over partly covered memory, and over the far plane. The game's steep slopes are on small triangles,
       so over the 16 x 8 pixels of the case triangle the depth of 9 of them leaves the game's range (4,007 to
       253,270). Four of them fit in it with another start depth, so their start depth moves into it (the tags
       "...in"; the comment gives the start depth of the game triangle that the words come from). Five do not
       fit: e0s12, e0s13 and e0s15 fall below 0, and e1s13 and e1s14 pass 253,270 to exponents 5 to 7. They
       are beyond the game, kept for the depth compare and update with the game's slope words. */
    static const struct { int z; uint32_t dzdx, dzdy; const char *tag; } slopes[] = {
        {0x1adf1, 0xffd2e800, 0x002403c0, "e0s7"}, {0x0e7be, 0xffba24a0, 0x0045db40, "e0s8"},
        {0x13d6a, 0x00c23a00, 0x0061a640, "e0s9"}, {0x1d371, 0xfff0b0c0, 0x03587940, "e0s10"},
        {0x30bb7, 0xfa07e120, 0xff966e20, "e0s11in" /* z 0x1d902 */}, {0x1f854, 0xf3efec60, 0xfef997e0, "e0s12"},
        {0x1c272, 0xefc64c00, 0xfebffde0, "e0s13"}, {0x18015, 0x90306fc0, 0xf6f00900, "e0s15"},
        {0x29cf1, 0x000f1200, 0x000af5e0, "e1s5"}, {0x2d1c1, 0xffe68880, 0x0019cd20, "e1s6"},
        {0x24f0c, 0xffd971e0, 0x00250340, "e1s7"}, {0x2439a, 0x006f3720, 0x004d0a80, "e1s8"},
        {0x2efe2, 0xfff3a980, 0x018c58e0, "e1s9"}, {0x2a274, 0xfff09780, 0x029559c0, "e1s10"},
        {0x2d685, 0xfb154ca0, 0xff955480, "e1s11"}, {0x3d6cb, 0xf871b9e0, 0xff6aa9a0, "e1s12in" /* z 0x2a7dc */},
        {0x21c9a, 0xff955480, 0x1859c8c0, "e1s13"}, {0x2218a, 0x225feec0, 0x127ff6a0, "e1s14"},
        {0x37f61, 0x00000000, 0x00000000, "e2s0"}, {0x37cfd, 0x00000000, 0xfffebea0, "e2s1"},
        {0x3750f, 0xfffec4e0, 0x00027620, "e2s2"}, {0x3785b, 0x00077120, 0x00000000, "e2s3"},
        {0x35c39, 0x00062300, 0x0002a140, "e2s4"}, {0x37d9a, 0x00020000, 0x00100000, "e2s5"},
        {0x378b4, 0x00000000, 0xffd55500, "e2s6"}, {0x3782d, 0x00200020, 0xffdb6d60, "e2s7"},
        {0x37a78, 0xff8aa9c0, 0x00200020, "e2s8"}, {0x36958, 0x007fff00, 0x00affec0, "e2s9"},
        {0x2fd54, 0x01c002c0, 0x00ccce00, "e2s10in" /* z 0x33420 */},
        {0x30156, 0xff200040, 0x036ffec0, "e2s11in" /* z 0x32699 */},
        {0x3896c, 0xffff0f00, 0x0000f0e0, "e3s0"}, {0x387dd, 0x00000000, 0x00010840, "e3s1"},
        {0x388fc, 0xfffe82e0, 0xfffe82e0, "e3s2"}, {0x384cf, 0x00048480, 0x00018180, "e3s3"},
        {0x381e1, 0xfff425c0, 0x00000000, "e3s4"}, {0x39c33, 0xfff33300, 0x00066660, "e3s5"},
        {0x380eb, 0xfff3cf20, 0x00155560, "e3s6"}, {0x380c8, 0xfff62740, 0x00762800, "e3s7"},
        {0x3809a, 0xffbfff80, 0xff9fff40, "e3s8"}, {0x388e2, 0xff600060, 0x00cfff60, "e3s9"},
        {0x3c0c2, 0x00000000, 0x00000000, "e4s0"}, {0x3c05c, 0x00000000, 0x000fffe0, "e4s4"},
        {0x3c03e, 0x00000000, 0x001fffc0, "e4s5"}, {0x3c231, 0xffe00000, 0x00000000, "e4s6"},
    };
    static const char *const memories[] = {"cross-log0", "cross-log4-m1", "far"};
    for (unsigned g = 0; g < sizeof slopes / sizeof slopes[0]; g++)
        for (unsigned m = 0; m < 3; m++) {
            snprintf(name, sizeof name, "open-k5zap11-z%s-%s", slopes[g].tag, memories[m]);
            k = k5zap(name);
            k->z = (uint32_t)slopes[g].z;
            k->dzdx = slopes[g].dzdx;
            k->dzdy = slopes[g].dzdy;
            int64_t at = (int64_t)slopes[g].z + (6 * (int64_t)(int32_t)slopes[g].dzdx +
                                                 3 * (int64_t)(int32_t)slopes[g].dzdy) / 8192;
            if (at < 0 || at > 0x3fffe) at = slopes[g].z; /* the slope leaves the depth range: the first depth */
            k->depth = m == 2 ? 0xfffc : (uint16_t)(packed((unsigned)at) | (m ? 1 : 0));
            if (m == 1) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* The depth words of right-major game triangles, all within the game's depth range in geometry 1: for
       each exponent, the most common non-zero slope bit length (at exponent 4 the most common one whose
       depth stays in the range) and the largest that stays in the range. Over memory that the triangle
       crosses (its depth at x 18, y 3, 6 pixels left of the major edge) and over the far plane, as above. */
    static const struct { int z; uint32_t dzdx, dzdy; const char *tag; } rightSlopes[] = {
        {0x1b7b4, 0x00357a40, 0x00232200, "e0s7"}, {0x19e62, 0xfffd4ba0, 0x0459b860, "e0s11"},
        {0x2d994, 0x001dd1a0, 0x001745e0, "e1s6"}, {0x29640, 0xfffe03e0, 0x022fa400, "e1s10"},
        {0x359e8, 0x000f0000, 0xfffdffe0, "e2s5"}, {0x33fd6, 0x007c72a0, 0xff3553e0, "e2s9"},
        {0x380a6, 0xfffe16e0, 0x00131ae0, "e3s5"}, {0x381a0, 0x00bfff20, 0x00dfff00, "e3s9"},
        {0x3c0c9, 0x000fffe0, 0x00000000, "e4s4"}, {0x3c231, 0xffe00000, 0x00000000, "e4s6"},
    };
    for (unsigned g = 0; g < sizeof rightSlopes / sizeof rightSlopes[0]; g++)
        for (unsigned m = 0; m < 3; m++) {
            snprintf(name, sizeof name, "open-k5zap11-zrm%s-%s", rightSlopes[g].tag, memories[m]);
            k = k5zap(name);
            k->geometry = 1;
            k->z = (uint32_t)rightSlopes[g].z;
            k->dzdx = rightSlopes[g].dzdx;
            k->dzdy = rightSlopes[g].dzdy;
            int64_t at = (int64_t)rightSlopes[g].z + (-6 * (int64_t)(int32_t)rightSlopes[g].dzdx +
                                                      3 * (int64_t)(int32_t)rightSlopes[g].dzdy) / 8192;
            k->depth = m == 2 ? 0xfffc : (uint16_t)(packed((unsigned)at) | (m ? 1 : 0));
            if (m == 1) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* A triangle that crosses each exponent boundary that the game crosses along x (64 depth units a pixel), at the
       boundary at x 10, over memory at the boundary: stored dz log 0 over empty memory, 4 over partly covered
       memory. */
    static const unsigned boundaries[] = {0x20000, 0x30000, 0x38000, 0x3c000};
    for (unsigned b = 0; b < sizeof boundaries / sizeof boundaries[0]; b++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "open-k5zap11-zb%u%u-log%u", b, b + 1, 4 * m);
            k = k5zap(name);
            k->z = boundaries[b] - 6 * 64;
            k->dzdx = 64u << 13;
            k->depth = (uint16_t)(packed(boundaries[b]) | m);
            if (m) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* What the mode does not read: the blend colour of 120 game triangles, and flat texture W values at both ends of
       the game's start values (15,447 to 18,171). */
    k5zap("open-k5zap11-blend20")->blend = 0x00000020;
    static const int32_t ws[] = {0x3c570000, 0x46fb0000};
    for (unsigned i = 0; i < sizeof ws / sizeof ws[0]; i++) {
        snprintf(name, sizeof name, "open-k5zap11-w%04x", (unsigned)(uint16_t)(ws[i] >> 16));
        k5zap(name)->w = ws[i];
    }
}

/* Segment 13: picture tasks of level 35 stop at "triangle cycle or combiner" in the mode 192c3f
   0c184e50 / 26a004 151092ff, before camera_copyZRow, so the camera reads a stale z row.
   That is the accepted 19ac3f 0c184e50 / 26a004 151092ff without the TLUT: the mip blend (TEXEL1 - TEXEL0)
   * LOD_FRACTION + TEXEL0 on colour and alpha, then (COMBINED - ENVIRONMENT) * SHADE + PRIMITIVE and
   alpha COMBINED * SHADE; the pass blend, then the alpha blend with FORCE_BL; decal depth with a compare
   and no update, full coverage, two cycles, perspective, LOD, the bilinear filter, magic-square RGB
   dither and no alpha dither. A development survey found 20,645 triangles in 2,561 tasks from 18,915 to
   42,700, all the full packet (cf) with the level field 4 over tile 0: the RGBA16 mip chain of the layout
   mip13rgba16 (32 x 32 to 2 x 2, clamp). The primitive, environment and fog are 000000ff and the blend
   colour 00000001 on every triangle. The shade has a gradient on every triangle, and its alpha starts
   past 255 on most. Each case is built by decal13() with the game's registers, the most common exact game
   shade, a game depth and memory at the triangle's own depth, unless it sets another. The cases:
   - S and T across the tile and past both clamp edges, the top and left scissor edges together, memory at both edges
     of a window set by the triangle's dz, memory colours with the stored dz bits, memory coverage 0 to 7, the
     right-major triangle and the four scissors
   - texel steps from 1/4 to 96 texels a pixel, through magnification and every mip level, two steps on one axis
     only, and the LOD overflow
   - magnified at level 0, and at levels 1 to 4: S and T across the clamp edges, memory coverage, the right-major
     triangle and the scissors
   - flat texture W values of the game's range
   - exact shades of game triangles, alpha past 255, the extremes of each channel, and shade steps
   - the decal window at each exponent of the game's: a flat triangle with memory at each edge of the window and one
     step outside it, for the stored dz logs 0 and 4
   - the depth words of game triangles, at each exponent and each slope size of the game's, over memory that the
     triangle crosses (stored dz log 0 over empty memory, 4 over partly covered memory) and over the far plane
   - a triangle that crosses each exponent boundary that the game's triangles cross, over memory at the boundary
   Last in build(), so no earlier case has a new predecessor. */
static Case *decal13(const char *name) {
    Case *k = addRaw(name, 0x192c3f, 0x0c184e50, 0x26a004, 0x151092ff);
    const double s0 = layouts[MIP13_RGBA16_LAYOUT].originS, t0 = layouts[MIP13_RGBA16_LAYOUT].originT;
    k->layout = MIP13_RGBA16_LAYOUT + 1;
    k->levels = 4;
    k->primitive = 0x000000ff;
    k->primitiveLevel = 0;
    k->environment = 0x000000ff;
    k->fog = 0x000000ff;
    k->blend = 0x00000001;
    k->shade = 0xbababaff; /* the most common exact game shade, (186, 186, 186, 255) */
    k->z = 0x3e2e6;
    k->depth = packed(k->z);
    k->w = 0x40000000;
    k->s = (int32_t)((s0 + 3.7) * 1048576.0);
    k->t = (int32_t)((t0 + 5.2) * 1048576.0);
    k->dsdx = 0x90000;
    k->dtdy = 0x130000;
    return k;
}

static void decalMip13Cases(void) {
    static const double starts[] = {-3.3, 0.2, 7.6, 15.4, 24.2, 31.8, 34.5, 40.0};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const unsigned geometries[] = {1, 2, 3, 19, 20};
    static const char *const geometryNames[] = {"rightmajor", "right", "left", "bottom", "top"};
    const double s0 = layouts[MIP13_RGBA16_LAYOUT].originS, t0 = layouts[MIP13_RGBA16_LAYOUT].originT;
    char name[64];
    Case *k;
    const unsigned first = caseCount;
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
            snprintf(name, sizeof name, "open-decalmip13-%c%d", axis ? 't' : 's', (int)(starts[i] * 10));
            k = decal13(name);
            int32_t start = (int32_t)((starts[i] + (axis ? t0 : s0)) * 1048576.0);
            int32_t other = (int32_t)((5.3 + (axis ? s0 : t0)) * 1048576.0);
            k->s = axis ? other : start;
            k->t = axis ? start : other;
            k->dsdx = axis ? 0x40000 : 0x100000;
            k->dtdy = axis ? 0x100000 : 0x40000;
        }
    /* The top and left scissor edges together, as on 93 game triangles. Then memory at the two edges of a decal
       window set by the triangle's dz: the game slope e5s5 (below), whose integer slopes sum to 22, so its dz is 32
       and the window 8 times that, 256. Memory 256 farther and 256 nearer than the triangle's depth at x 10, y 3,
       with the stored dz log 0, so the window's edge crosses the triangle there. (These three take the places of the
       cases m0, m1 and mem0, which had the inputs of cvg7, cvg1 and cvg4.) */
    k = decal13("open-decalmip13-topleft");
    k->geometry = 21;
    k->coverage = 1;
    k->color &= ~1u;
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        if (c == 0) continue; /* the second window edge, below */
        if (c == 1)
            for (int side = 1; side >= -1; side -= 2) {
                snprintf(name, sizeof name, "open-decalmip13-ze5s5-edge%s256", side > 0 ? "+" : "-");
                k = decal13(name);
                k->z = 0x3ef5b;
                k->dzdx = 0xffe95040;
                k->dzdy = 0xffff2c00;
                k->depth = packed((unsigned)((int)k->z + (6 * (int32_t)k->dzdx + 3 * (int32_t)k->dzdy) / 8192 +
                                             256 * side));
            }
        snprintf(name, sizeof name, "open-decalmip13-mem%u", c);
        k = decal13(name);
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "open-decalmip13-cvg%u", memory);
        k = decal13(name);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    for (unsigned g = 0; g < sizeof geometries / sizeof geometries[0]; g++) {
        snprintf(name, sizeof name, "open-decalmip13-%s", geometryNames[g]);
        k = decal13(name);
        k->geometry = geometries[g];
        k->coverage = 1;
        k->color &= ~1u;
    }
    /* Texel steps along both axes: 1/4, 1/2 and 3/4 (magnification, level 0 at fraction 0, as on most game
       triangles), then 1.5 to 12 texels a pixel, which select levels 0 to 3 at fraction 128, then 24, 48 and 96 (the
       coarsest level at fraction 255), and 1.09 to 11.9 texels a pixel, which select levels 0 to 3 at other
       fractions. Then a step along S only and along T only. Then the LOD overflow: with the game's smallest W
       (0x19ff), a step of 768 texels a pixel at W 0x4000 (an S word step of 12,288, in the game's range) takes the
       divided S and T past 17 bits one pixel on, so the LOD selects the coarsest level. */
    static const int32_t steps[] = {0x40000, 0x80000, 0xc0000, 0x180000, 0x300000, 0x600000, 0xc00000, 0x1800000,
                                    0x3000000, 0x6000000, 0x118000, 0x2b0000, 0x550000, 0xbe0000};
    for (unsigned g = 0; g < sizeof steps / sizeof steps[0]; g++) {
        snprintf(name, sizeof name, "open-decalmip13-lod%u", g);
        k = decal13(name);
        k->dsdx = k->dtdy = steps[g];
    }
    static const int32_t axes[][2] = {{0x500000, 0x40000}, {0x40000, 0x500000}};
    for (unsigned g = 0; g < 2; g++) {
        snprintf(name, sizeof name, "open-decalmip13-axis%c", g ? 't' : 's');
        k = decal13(name);
        k->dsdx = axes[g][0];
        k->dtdy = axes[g][1];
    }
    k = decal13("open-decalmip13-lodovf");
    k->w = 0x19ff0000;
    k->dsdx = k->dtdy = 0x30000000;
    /* Magnified at level 0 (steps of 1/2 and 3/4 texel a pixel, fraction 0, as on most game triangles), and at levels
       1 to 4 (steps of 3, 6, 12 and 24 texels a pixel, fraction 128 at levels 1 to 3, the coarsest level 4
       at fraction 255): S and T starts across the clamp edges, memory coverage 3 and 5, the right-major triangle and
       the four scissors. */
    static const double coarseStarts[] = {-3.3, 15.4, 31.8, 40.0};
    static const char *const levelNames[] = {"mag", "l1", "l2", "l3", "l4"};
    for (unsigned l = 0; l <= 4; l++) {
        const unsigned level = caseCount;
        for (unsigned axis = 0; axis < 2; axis++)
            for (unsigned i = 0; i < sizeof coarseStarts / sizeof coarseStarts[0]; i++) {
                snprintf(name, sizeof name, "open-decalmip13-%s-%c%d", levelNames[l], axis ? 't' : 's',
                         (int)(coarseStarts[i] * 10));
                k = decal13(name);
                int32_t start = (int32_t)((coarseStarts[i] + (axis ? t0 : s0)) * 1048576.0);
                int32_t other = (int32_t)((5.3 + (axis ? s0 : t0)) * 1048576.0);
                k->s = axis ? other : start;
                k->t = axis ? start : other;
            }
        for (unsigned c = 0; c < 2; c++) {
            snprintf(name, sizeof name, "open-decalmip13-%s-cvg%u", levelNames[l], 3 + 2 * c);
            k = decal13(name);
            k->color = (uint16_t)((k->color & ~1u) | ((3 + 2 * c) >> 2));
            k->coverage = (uint8_t)((3 + 2 * c) & 3);
        }
        for (unsigned g = 0; g < sizeof geometries / sizeof geometries[0]; g++) {
            snprintf(name, sizeof name, "open-decalmip13-%s-%s", levelNames[l], geometryNames[g]);
            k = decal13(name);
            k->geometry = geometries[g];
            k->coverage = 1;
            k->color &= ~1u;
        }
        for (unsigned i = level; i < caseCount; i++) {
            cases[i].dsdx = l ? (int32_t)(0x180000u << l) : 0x80000;
            cases[i].dtdy = l ? (int32_t)(0x180000u << l) : 0xc0000;
        }
    }
    /* Flat texture W: the game's W at the start vertex runs from 6,655 to 18,552 (0x19ff to 0x4878). */
    static const int32_t ws[] = {0x19ff0000, 0x26000000, 0x33000000, 0x38000000, 0x40000000, 0x48780000};
    for (unsigned i = 0; i < sizeof ws / sizeof ws[0]; i++) {
        snprintf(name, sizeof name, "open-decalmip13-w%04x", (unsigned)(uint16_t)(ws[i] >> 16));
        k = decal13(name);
        k->w = ws[i];
        k->dsdx = 0x100000;
        k->dtdy = 0x180000;
    }
    /* Exact shades of game triangles (red, green, blue and alpha at the start vertex). The constructor has the most
       common, (186, 186, 186, 255). Then the next most common, three of them with alpha past 255, and three more with
       alpha 255, 276 and 270; the largest alpha (281), the alpha 73 of one triangle, and the smallest blue, green and
       red. Then the shades with alpha 0: the first triangle found at the alpha minimum, the largest green and blue,
       and the largest red. The alpha blend leaves memory as it is where alpha is 0, so these step by 16 a pixel on each
       channel and on alpha, as the game's shades have gradients. */
    static const struct { int32_t rgba[4]; int step; } shades[] = {
        {{184, 184, 184, 263}, 0}, {{185, 184, 184, 263}, 0}, {{158, 185, 184, 262}, 0}, {{111, 125, 164, 255}, 0},
        {{113, 127, 164, 276}, 0}, {{105, 118, 157, 270}, 0}, {{113, 138, 164, 281}, 0}, {{152, 177, 224, 73}, 0},
        {{85, 100, 128, 258}, 0}, {{78, 92, 129, 265}, 0}, {{78, 101, 130, 261}, 0}, {{154, 188, 225, 0}, 16},
        {{254, 254, 254, 0}, 16}, {{255, 254, 254, 0}, 16},
    };
    for (unsigned i = 0; i < sizeof shades / sizeof shades[0]; i++) {
        snprintf(name, sizeof name, "open-decalmip13-g%d-%d-%d-%d%s", shades[i].rgba[0], shades[i].rgba[1],
                 shades[i].rgba[2], shades[i].rgba[3], shades[i].step ? "-dx" : "");
        k = decal13(name);
        k->shade = 0;
        for (unsigned c = 0; c < 4; c++) k->shadeAdd[c] = shades[i].rgba[c];
        k->shadeDx = shades[i].step * 65536;
    }
    static const struct { int step, color; } shadeSteps[] = {{16, 0}, {-16, 0}, {64, 0}, {-64, 0}, {16, 1}};
    for (unsigned i = 0; i < sizeof shadeSteps / sizeof shadeSteps[0]; i++) {
        snprintf(name, sizeof name, "open-decalmip13-shadedx%d%s", shadeSteps[i].step, shadeSteps[i].color ? "c" : "");
        k = decal13(name);
        k->shadeDx = shadeSteps[i].step * 65536;
        k->shadeDxColor = shadeSteps[i].color;
    }
    /* The decal window of a flat triangle at each exponent of the game's (2, which only corners reach, and 3 to 7):
       memory at each edge of the window and one step of the stored depth outside it, for the stored dz logs 0 and 4
       (the low depth bits 0 and 1). Below exponent 3 the window is 8 times the larger of the doubled stored dz and
       16 >> exponent; from exponent 3 it is 8 times the stored dz (port_rasterDepthTolerance). */
    static const struct { unsigned e, z, quantum; } flats[] = {
        {2, 0x37e00, 16}, {3, 0x3a000, 8}, {4, 0x3d000, 4}, {5, 0x3e800, 2}, {6, 0x3f400, 1}, {7, 0x3f880, 1},
    };
    for (unsigned f = 0; f < sizeof flats / sizeof flats[0]; f++)
        for (unsigned log = 0; log <= 4; log += 4) {
            const unsigned e = flats[f].e, stored = log ? 32 : 2;
            const unsigned floor = e < 3 ? 16u >> e : 0;
            const int window = 8 * (int)(e < 3 ? (stored > floor ? stored : floor) : stored / 2);
            const int offsets[] = {-window - (int)flats[f].quantum, -window, window, window + (int)flats[f].quantum};
            for (unsigned o = 0; o < 4; o++) {
                snprintf(name, sizeof name, "open-decalmip13-e%u-log%u-o%d", e, log, offsets[o]);
                k = decal13(name);
                k->z = flats[f].z;
                k->depth = (uint16_t)(packed((unsigned)((int)k->z + offsets[o])) | (log >> 2));
            }
        }
    /* The depth words of game triangles: the most common at each exponent of the game's (3 to 7), and others so that
       each bit length of the sum of the integer slopes that the game uses (0 to 14, and 16) has a case. Over memory
       that the triangle crosses (its depth at x 10, y 3, or its first depth where that leaves the depth range) with
       the stored dz log 0 over empty memory and 4 over partly covered memory, and over the far plane, where the decal
       test fails. */
    static const struct { int z; uint32_t dzdx, dzdy; const char *tag; } slopes[] = {
        {0x3bc8e, 0xfffd76e0, 0x00078040, "e3s4"}, {0x3b717, 0xe350ef20, 0x026083e0, "e3s13"},
        {0x3d780, 0xffff1fa0, 0x00002560, "e4s0"}, {0x3d882, 0xfff62680, 0xfffeb5e0, "e4s4"},
        {0x3df3e, 0x0c92e600, 0x00787920, "e4s12"}, {0x3ddc7, 0xda000000, 0xf5e00000, "e4s14"},
        {0x3cada, 0x80009640, 0x27dff2a0, "e4s16"}, {0x3e2e6, 0x000368e0, 0x0002e600, "e5s3"},
        {0x3ef5b, 0xffe95040, 0xffff2c00, "e5s5"}, {0x3e4ac, 0xfe9d99e0, 0xfff2a060, "e5s9"},
        {0x3ef3f, 0xfc4357c0, 0xffde5080, "e5s10"}, {0x3ef3d, 0xfbd2cc60, 0xffda5a20, "e5s11"},
        {0x3f578, 0x00001e00, 0x0000b440, "e6s0"}, {0x3f45e, 0x00010600, 0x0000b2a0, "e6s1"},
        {0x3f12a, 0xffe4bac0, 0x0006ada0, "e6s6"}, {0x3f06a, 0xffb6f1a0, 0x000efc40, "e6s7"},
        {0x3f06d, 0xff8fff20, 0x001777a0, "e6s8"}, {0x3f866, 0xfffd83a0, 0x00011640, "e7s2"},
        {0x3f802, 0x00030120, 0x00010d20, "e7s3"}, {0x3f875, 0xfff84ea0, 0xfffe5c40, "e7s4"},
    };
    static const char *const memories[] = {"cross-log0", "cross-log4-m1", "far"};
    for (unsigned g = 0; g < sizeof slopes / sizeof slopes[0]; g++)
        for (unsigned m = 0; m < 3; m++) {
            snprintf(name, sizeof name, "open-decalmip13-z%s-%s", slopes[g].tag, memories[m]);
            k = decal13(name);
            k->z = (uint32_t)slopes[g].z;
            k->dzdx = slopes[g].dzdx;
            k->dzdy = slopes[g].dzdy;
            int64_t at = (int64_t)slopes[g].z + (6 * (int64_t)(int32_t)slopes[g].dzdx +
                                                 3 * (int64_t)(int32_t)slopes[g].dzdy) / 8192;
            if (at < 0 || at > 0x3fffe) at = slopes[g].z; /* the slope leaves the depth range: the first depth */
            k->depth = m == 2 ? 0xfffc : (uint16_t)(packed((unsigned)at) | (m ? 1 : 0));
            if (m == 1) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* A triangle that crosses each exponent boundary that game triangles cross, along x (64 depth units a pixel, so
       dz 16), at the boundary at x 10, over memory at the boundary: stored dz log 0 over empty memory, 4 over partly
       covered memory. */
    static const unsigned boundaries[] = {0x38000, 0x3c000, 0x3e000, 0x3f000, 0x3f800};
    for (unsigned b = 0; b < sizeof boundaries / sizeof boundaries[0]; b++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "open-decalmip13-zb%05x-log%u", boundaries[b], 4 * m);
            k = decal13(name);
            k->z = boundaries[b] - 6 * 64;
            k->dzdx = 64u << 13;
            k->depth = (uint16_t)(packed(boundaries[b]) | m);
            if (m) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned i = first; i < caseCount; i++)
        if (!strstr(cases[i].name, "-seed")) cases[i].seed = 0x7e00 + (i - first);
}

/* Segment 13: picture tasks from 1,650 draw triangles in the mode 082caf 005049d8 / ffd9ff ffb2ff7f,
   which the gate stopped at "triangle cycle or combiner" (the seg13 trap-on stop at STATE 1,653: sight_drawLens copies
   the framebuffer of task 1,650). The combiner gives ENVIRONMENT for colour and ENVIRONMENT * SHADE for alpha, in one
   cycle: no texel, primitive or shade colour. The othermode is that of aaxlu1noise (082caf 005049d8): one cycle,
   perspective, bilinear, noise RGB and alpha dither; the alpha blend IN * A + MEM * (1 - A) with FORCE_BL, antialiased
   translucent depth (compare, no update, the pixel's depth), wrap coverage, colour on coverage and image read. A
   development survey found 3,643 triangles in 1,699 tasks from 1,650 to 67,172, all the full
   packet (cf) at level 0 over tile 0. Each has primitive 0, fog 000000ff, K5 255, blend colour
   00000020 (24 triangles 00000001) and environment ffe6b6 with an alpha from 0 to 200 in steps of
   5. The shade colour is 255.5 flat. The shade alpha is a plane from 0.5 to 255.5 at the vertices:
   at every pixel it is 0 to 255 before the 9-bit fold. So every case has the game's registers, the
   most common environment ffe6b6c8 unless it sets its own, shade colour 255.5, and the alpha plane
   of game task 1,650 from 255.5 (alphas 235 to 255 on the triangle), and memory 4,096 past the
   triangle's depth, fully covered (most of the game's pixels pass beyond the window). The cases:
   - memory nearer, equal, farther in and past the coverage blend window, and the far plane, empty and partly covered
   - memory coverage 0 to 7 at the far plane, in the window and past it; memory colours with stored dz bits
   - the edges of the coverage blend window for the stored dz logs 0 to 11 of the game's memory, and crossed memory with
     the logs 12 to 14
   - memory at each exponent of the game's memory depths
   - the right-major triangle, the four scissors, and two or three scissor edges at once
   - the game's 41 environment alphas (200, the default, in every other case)
   - shade alpha planes of game triangles (start, x, edge and y steps), each on the triangle (left or right major)
     where its pixels stay in the game's 0 to 255, and four flat alphas from the game's vertex values
   - the blend colour 00000001 of 24 game triangles, which the mode does not read
   - the depth words of game triangles at each exponent and slope bit length of the game's, over memory that the
     triangle crosses, partly covered memory and the far plane; a triangle that crosses each exponent boundary that
     the game's triangles cross
   The texel is not read, so the cases keep the default tile. Each case has its own seed from 0x8000, set in the
   constructor. Last in build(), so no earlier case has a new predecessor. */
static Case *lens13(const char *name) {
    static unsigned made;
    Case *k = addRaw(name, 0x082caf, 0x005049d8, 0xffd9ff, 0xffb2ff7f);
    k->primitive = 0x00000000;
    k->environment = 0xffe6b6c8;
    k->fog = 0x000000ff;
    k->blend = 0x00000020;
    k->k5 = 0xff;
    k->shade = 0xffffffff;
    k->shadeOffset = 0x8000; /* red, green and blue 255.5, as the game's */
    k->gameAlpha = 1;
    k->alpha16[0] = 0x00ff8000; /* the steps of game task 1,650 (its start 256.17 sits outside the case triangle) */
    k->alpha16[1] = 0x000001e2;
    k->alpha16[2] = (int32_t)0xfffd50d7;
    k->alpha16[3] = (int32_t)0xfffd4f79;
    k->z = 0x3874e; /* the depth of the game triangle e3s8, exponent 3, the game's most common */
    k->depth = packed(0x3874e + 4096);
    k->seed = 0x8000 + made++;
    return k;
}

static void lens13Cases(void) {
    static const int offsets[] = {-4096, -32, 0, 32, 4096}; /* exponent 3: memory holds every 8th depth */
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const unsigned geometries[] = {1, 2, 3, 19, 20};
    static const char *const geometryNames[] = {"rightmajor", "right", "left", "bottom", "top"};
    char name[64];
    Case *k;
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "open-lens13-m%u-%s%d", covered, far ? "far" : "o", far ? 0 : offsets[o]);
            k = lens13(name);
            k->depth = far ? 0xfffc : packed((unsigned)((int)k->z + offsets[o]));
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* Memory coverage at the far plane, inside the coverage window and past it (4,096 farther). The window of the flat
       triangle over stored dz log 0 is 8 (z to z + 8), and the only memory depth inside it is packed(z), which holds
       z + 2. Coverage 1 and 7 are the cases above. */
    static const char *const places[] = {"far", "in", "past"};
    for (unsigned p = 0; p < 3; p++)
        for (unsigned memory = 0; memory < 8; memory++) {
            if (memory == 1 || memory == 7) continue;
            snprintf(name, sizeof name, "open-lens13-cvg%s%u", places[p], memory);
            k = lens13(name);
            k->depth = p == 0 ? 0xfffc : packed(k->z + (p == 1 ? 0 : 4096));
            k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
            k->coverage = (uint8_t)(memory & 3);
        }
    /* Memory colours with the stored dz logs 0, 5, 10, 14 and 0 (the game's are 0 to 14). */
    static const unsigned memoryLogs[] = {0, 5, 10, 14, 0};
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-lens13-mem%u", c);
        k = lens13(name);
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(packed(k->z + 32 + 128 * c) | (memoryLogs[c] >> 2));
        k->delta = (uint8_t)(memoryLogs[c] & 3);
    }
    /* The edges of the coverage blend window over partly covered memory (coverage 1), for each stored dz log of the
       game's memory: the farthest memory depth that the window of the flat triangle (dz 1) reaches
       (port_rasterDepthTolerance of that memory), and the next depth that memory can hold. A log whose window
       reaches the last word before the far plane has no edge, and no case (logs 12 to 14). */
    for (unsigned log = 0; log < 15; log++)
        for (unsigned past = 0; past < 2; past++) {
            unsigned word = packed(0x3874e);
            while (word + 4 < 0xfffc && port_rasterExpandZ(word + 4) <= 0x3874e + port_rasterDepthTolerance(word + 4, log, 1))
                word += 4;
            if (word + 4 >= 0xfffc || (log == 0 && !past)) continue; /* the log 0 edge is m1-o0 */
            if (past) word += 4;
            snprintf(name, sizeof name, "open-lens13-win-log%u-%s", log, past ? "past" : "edge");
            k = lens13(name);
            k->depth = (uint16_t)(word | (log >> 2));
            k->delta = (uint8_t)(log & 3);
            k->coverage = 1;
            k->color &= ~1u;
        }
    /* Memory at each exponent of the game's memory depths, empty and partly covered. The triangle (exponent 3) is in
       front of the memory of exponents 3 to 7 and behind that of 0 to 2. */
    static const unsigned memories[] = {0x0cc00, 0x28000, 0x34000, 0x3a000, 0x3d000, 0x3e800, 0x3f400, 0x3fd00};
    for (unsigned i = 0; i < sizeof memories / sizeof memories[0]; i++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-lens13-mexp%u-m%u", (unsigned)(packed(memories[i]) >> 13), covered);
            k = lens13(name);
            k->depth = packed(memories[i]);
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned g = 0; g < sizeof geometries / sizeof geometries[0]; g++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-lens13-%s-m%u", geometryNames[g], covered);
            k = lens13(name);
            k->geometry = geometries[g];
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* The game's environment alphas, 0 to 195 in steps of 5 (200 is the default), on fully covered and (odd steps)
       partly covered memory. */
    for (unsigned a = 0; a < 200; a += 5) {
        snprintf(name, sizeof name, "open-lens13-enva%u", a);
        k = lens13(name);
        k->environment = 0xffe6b600u | a;
        if (a / 5 & 1) {
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    /* The shade alpha planes of game triangles: start (16.16), step along x, along the major edge and along y, as in
       the packet of the game task named, on the left-major (geometry 0) or right-major (1) triangle, the one on which
       the pixels stay in 0 to 255, as every pixel of the game's does. The starts of 1,650, 41,432, 2,867, 2,874 and
       7,997 (256.17 to 266.75) sit outside the case triangle, so these cases start at 255.5, a game vertex value. */
    static const struct { const char *tag; uint32_t a0, dx, de, dy; unsigned geometry; } planes[] = {
        {"t41432", 0x00ff8000, 0xfffff528, 0xfff6ba20, 0xfff6ae7f, 0}, {"t2867", 0x00ff8000, 0xfffe4004, 0xfff0fff1, 0xfff0a3b6, 0},
        {"t2874", 0x00ff8000, 0x0004044c, 0xffee1acf, 0xffec9ffa, 1}, {"t7997", 0x00ff8000, 0x000155a1, 0xfff618d6, 0xfff636b1, 1},
        {"t22474", 0x00008000, 0xfff79327, 0x00000000, 0xffffc12d, 1}, {"t31459", 0x00007fff, 0xfff06444, 0x00000003, 0x00004298, 1},
        {"t40472", 0x00ff8000, 0x00007b67, 0xffe1ffd0, 0xffe1a173, 1}, {"t40723", 0x00008000, 0x0009886c, 0x00000000, 0x00000000, 0},
        {"t56845", 0x00008000, 0xfff6d117, 0x00000000, 0x00001d62, 1}, {"t59387", 0x000014f1, 0x00007b67, 0x0001ac3b, 0xffffff7b, 0},
        {"t59389", 0x00588000, 0x00005663, 0xffffffff, 0xffffffa5, 1}, {"t62382", 0x00ffd34b, 0x00007426, 0xfffeb2d1, 0x00000000, 1},
        {"t63313", 0x00008000, 0x000250c8, 0x00062505, 0x00065e27, 0}, {"t66392", 0x00008000, 0xfffc1f1e, 0x0009ced1, 0x0006c98a, 1},
    };
    for (unsigned i = 0; i < sizeof planes / sizeof planes[0]; i++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "open-lens13-alpha-%s-m%u", planes[i].tag, covered);
            k = lens13(name);
            k->alpha16[0] = (int32_t)planes[i].a0;
            k->alpha16[1] = (int32_t)planes[i].dx;
            k->alpha16[2] = (int32_t)planes[i].de;
            k->alpha16[3] = (int32_t)planes[i].dy;
            k->geometry = planes[i].geometry;
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* Flat alphas of the game's vertex values 0.5, 88.5, 132.5 and 255.5. */
    static const uint32_t flats[] = {0x00008000, 0x00588000, 0x00848000, 0x00ff8000};
    for (unsigned i = 0; i < sizeof flats / sizeof flats[0]; i++) {
        snprintf(name, sizeof name, "open-lens13-flat%u", (unsigned)(flats[i] >> 16));
        k = lens13(name);
        k->alpha16[0] = (int32_t)flats[i];
        k->alpha16[1] = k->alpha16[2] = k->alpha16[3] = 0;
    }
    /* The blend colour of 24 game triangles, which the mode does not read. */
    lens13("open-lens13-blend01")->blend = 0x00000001;
    /* The depth words of game triangles: one for each exponent and bit length of the sum of the integer slopes that
       the game has in segments 12 and 13, and one with a start below 0. Over memory that the triangle
       crosses (its depth at x 10, y 3, or, where that is out of the depth range, at the first x from 9
       down to 4 on row 3 that is in it, or at 64, the first memory depth above 0, where that depth is
       below 64: "e0s7" and "neg", whose pixels all clamp to 0 or stay below 64, so they all pass) with
       the stored dz log 0 over empty memory and 4 over partly covered memory, and over the far plane. */
    static const struct { int z; uint32_t dzdx, dzdy; const char *tag; } slopes[] = {
        {0x00009, 0xff969700, 0x0000c860, "e0s7"}, {0x1fd85, 0xff173ae0, 0x00052de0, "e0s8"},
        {0x1d53c, 0xfee77da0, 0xffff2600, "e0s9"}, {0x06794, 0xfe15a9c0, 0xff328540, "e0s10"},
        {0x24186, 0xff9c0740, 0x0001b4e0, "e1s7"}, {0x23c7a, 0xff147a60, 0x0005e800, "e1s8"},
        {0x2f382, 0xfe336a80, 0xffef84e0, "e1s9"}, {0x2b6ed, 0xfde6c000, 0xffded280, "e1s10"},
        {0x226e0, 0xfae30040, 0xffdd34e0, "e1s11"}, {0x2ec3d, 0xef05ae40, 0xf81eb560, "e1s13"},
        {0x37f4b, 0x0003d180, 0x0000e780, "e2s2"}, {0x37839, 0x0004a4e0, 0x0000f200, "e2s3"},
        {0x35927, 0x00065480, 0xfff93ee0, "e2s4"}, {0x37297, 0xff9e3480, 0xfff4bf80, "e2s7"},
        {0x37368, 0xff14a140, 0x000402c0, "e2s8"}, {0x30e13, 0xfef967e0, 0xfff688e0, "e2s9"},
        {0x37156, 0xfde211a0, 0x00522de0, "e2s10"}, {0x3506e, 0xfcdcfe60, 0x010cd3e0, "e2s11"},
        {0x34964, 0xf8bda940, 0x0276e000, "e2s12"}, {0x34cc4, 0xec88fe40, 0x06d3a4e0, "e2s13"},
        {0x30928, 0xd99bde80, 0xed92a240, "e2s14"}, {0x3ae10, 0xfffe9760, 0xffff0d40, "e3s1"},
        {0x3ae2e, 0x00036d20, 0xffff6b60, "e3s2"}, {0x3afe9, 0x00032280, 0xfffe7f40, "e3s3"},
        {0x3990a, 0x00061240, 0xfff92980, "e3s4"}, {0x3b49a, 0xfff72a80, 0xfff57900, "e3s5"},
        {0x3b5c2, 0x000562c0, 0xffdd0ac0, "e3s6"}, {0x39496, 0xff9aecc0, 0xfff80c00, "e3s7"},
        {0x3874e, 0xff165660, 0xfff9d860, "e3s8"}, {0x38e9d, 0xfebbbce0, 0xfff6b3c0, "e3s9"},
        {0x3a31a, 0xfe9bfe20, 0xff613900, "e3s10"}, {0x3a220, 0xfba52b20, 0xfe3361e0, "e3s11"},
        {0x3b734, 0xfd1c13c0, 0xfad760e0, "e3s12"}, {0x38fc8, 0xe7702320, 0x08e0b8a0, "e3s14"},
        {0x3a5e8, 0xc0bf9f20, 0xe2a1b4e0, "e3s15"}, {0x3c4dc, 0x0000fa80, 0xfffe0640, "e4s1"},
        {0x3c4a1, 0x00017ac0, 0xfffe66a0, "e4s2"}, {0x3dd36, 0xfffad3e0, 0xfffdb160, "e4s3"},
        {0x3dda1, 0x0008b000, 0xfffbbde0, "e4s4"}, {0x3c7a3, 0xfffefe00, 0x0019e840, "e4s5"},
        {0x3cbd7, 0xffd71bc0, 0x00000f40, "e4s6"}, {0x3cc61, 0xffbf7a60, 0xffe145c0, "e4s7"},
        {0x3dea1, 0xff1120e0, 0x000dd500, "e4s8"}, {0x3cb34, 0x000029c0, 0xfe27cb00, "e4s9"},
        {0x3ddd8, 0xfff74d00, 0xfd96e540, "e4s10"}, {0x3ce11, 0xfa67eb40, 0xffff5280, "e4s11"},
        {0x3c57d, 0xfcf78ee0, 0xf871a1e0, "e4s12"}, {0x3e0cf, 0x0009a5a0, 0xfffd3320, "e5s4"},
        {0x3eaad, 0x000269a0, 0xfff0b600, "e5s5"}, {0x3efc4, 0x00142600, 0xffd8e340, "e5s6"},
        {0x3e56e, 0x00545da0, 0x0008ba20, "e5s7"}, {0x3ef63, 0xff1650e0, 0x00000000, "e5s8"},
        {0x3e0be, 0x00074640, 0xfe5492a0, "e5s9"}, {0x3eb2c, 0x00000000, 0xfdfb3b20, "e5s10"},
        {0x3f317, 0xffff1b00, 0xfff79d80, "e6s4"}, {0x3f0c4, 0x0004c2a0, 0xfff0ecc0, "e6s5"},
        {0x3f02e, 0xff1a9740, 0x00003cc0, "e6s8"}, {0x3f466, 0xff0a3b80, 0x001eb880, "e6s9"}, {0x3f386, 0xffbb38c0, 0xfd99c5c0, "e6s10"},
        {-0xf44, 0xff9374c0, 0xfff9f1e0, "neg"}, {0x3f876, 0xff1ccb20, 0x00000000, "e7s8"},
        {0x3fab2, 0xff0a3b80, 0x001e4160, "e7s9"}, {0x3fd5f, 0xff5b6c80, 0xfe6921c0, "e7s10"},
    };
    static const char *const crossNames[] = {"cross-log0", "cross-log4-m1", "far"};
    for (unsigned g = 0; g < sizeof slopes / sizeof slopes[0]; g++)
        for (unsigned m = 0; m < 3; m++) {
            snprintf(name, sizeof name, "open-lens13-z%s-%s", slopes[g].tag, crossNames[m]);
            k = lens13(name);
            k->z = (uint32_t)slopes[g].z;
            k->dzdx = slopes[g].dzdx;
            k->dzdy = slopes[g].dzdy;
            int64_t at = -1;
            for (int x = 6; (at < 0 || at > 0x3fffe) && x >= 0; x--)
                at = (int64_t)slopes[g].z +
                     (x * (int64_t)(int32_t)slopes[g].dzdx + 3 * (int64_t)(int32_t)slopes[g].dzdy) / 8192;
            if (at < 64) at = 64; /* memory below 64 holds depth 0, which no pixel passes: the first depth above 0 */
            if (at > 0x3fffe) {
                fprintf(stderr, "lens13Cases: %s has no depth in range on row 3\n", slopes[g].tag);
                exit(1);
            }
            k->depth = m == 2 ? 0xfffc : (uint16_t)(packed((unsigned)at) | (m ? 1 : 0));
            if (m == 1) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* A triangle that crosses each exponent boundary that the game's triangles cross (0/1 to 6/7), along x (64 depth
       units a pixel), at the boundary at x 10, over memory at the boundary: stored dz log 0 over empty memory, 4 over
       partly covered memory. */
    static const unsigned boundaries[] = {0x20000, 0x30000, 0x38000, 0x3c000, 0x3e000, 0x3f000, 0x3f800};
    for (unsigned b = 0; b < sizeof boundaries / sizeof boundaries[0]; b++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "open-lens13-zb%u%u-log%u", b, b + 1, 4 * m);
            k = lens13(name);
            k->z = boundaries[b] - 6 * 64;
            k->dzdx = 64u << 13;
            k->depth = (uint16_t)(packed(boundaries[b]) | m);
            if (m) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* The stored dz logs 12 to 14 of the game's memory, which have no window edge above: partly covered memory that
       the triangle crosses (64 depth units a pixel along x, the memory depth at x 10). */
    for (unsigned log = 12; log < 15; log++) {
        snprintf(name, sizeof name, "open-lens13-dzlog%u", log);
        k = lens13(name);
        k->z = 0x3874e - 6 * 64;
        k->dzdx = 64u << 13;
        k->depth = (uint16_t)(packed(0x3874e) | (log >> 2));
        k->delta = (uint8_t)(log & 3);
        k->coverage = 1;
        k->color &= ~1u;
    }
    /* Two or more scissor edges at once. The game's sets: bottom and left (147 triangles), all four (63), bottom and
       right (40), and top and right (34). Three sets that no game triangle crosses: top and left, top, bottom and
       left, and top, bottom and right. */
    static const unsigned edgeGeometries[] = {24, 27, 25, 26, 21, 22, 23};
    static const char *const edgeNames[] = {"bottomleft-m1", "allfour-m0", "bottomright-m0", "topright-m1",
                                            "topleft-m0", "topbottomleft-m1", "topbottomright-m0"};
    for (unsigned g = 0; g < sizeof edgeGeometries / sizeof edgeGeometries[0]; g++) {
        snprintf(name, sizeof name, "open-lens13-%s", edgeNames[g]);
        k = lens13(name);
        k->geometry = edgeGeometries[g];
        if (strstr(edgeNames[g], "-m1")) {
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
}

/* The particle tile of segment 13 task 22,045 and segment 12 tasks 16,565 to 80,574 (layout
   glow32) in the game's two modes and in TEXEL0 * SHADE with the TLUT on. The game modes are 18acaf 0c193078 (opaque
   depth, image read, antialiasing, coverage times alpha, alpha from coverage) and 18acaf 0c1849d8 (translucent depth),
   both with 127fff ff17f23f (TEXEL0 * SHADE, alpha TEXEL0, then COMBINED and alpha COMBINED * ENVIRONMENT), RGB and
   alpha noise dither. The registers are the game's: primitive 0, fog 000000ff, blend colour 00000001, environment
   000000ff in the opaque mode and 00000093 in the translucent mode (a particle alpha of the game), and the game shade
   fefefeff. The tile masks S to 64 texels and T to 32 rows; a row of 64 texels passes the line of 48. Along S (1.25
   texels a pixel) from S -1.1, 30.6 (across the line), 37.8 (across the line at the centre) and 50.4 (across the
   mask at 64), at T 3.3, 10.6, 19.4, 28.7, 29.6 and 30.6 (rows 28 to 32: rows 30 and 31, and across the mask at 32);
   along T (2.5 texels a row) from T -1.1, 12.2 and 24.6 (across the mask at 32), at S 20.3, 45.6 (across the line),
   47.4, 60.2 (across the mask at 64) and 63.6; along -S (1.5 texels a pixel) from S 70.7 at T 14.6 and 31.4. The
   starts are relative to the tile's origin 256.5. Then 16 sets of steps along both axes at once, with game steps
   (texels a pixel, the game's percentiles), 12 with T falling down the rows; the starts are solved so that each case
   reads S 47 and 48, S at or past the mask at 64 on rows 30 and 31, S 48 to 63 on row 31, and T 31 and 0 (and T below 0
   when T falls).
   Every case has a game depth with steps, and a stored depth one stored step from the depth inside the triangle
   (glow32Depth). Seeds 0x9400 to 0x94aa. Last in build(), so no earlier case has a new predecessor. */
/* The depth of a glow32 case: one of four sets from the game's triangles in segments 13 and 12, with the start depth
   and the depth steps a pixel along x (toward the viewer) and along y (away). The stored depth is one stored step
   nearer or farther (by the case's index) than the depth at pixel x 6, y 6, so the pixels at the lower left of the
   triangle fail the compare. The stored exponents of the four sets are 5, 4, 2 and 6. */
static void glow32Depth(Case *k, unsigned index) {
    static const struct { double z, dzdx, dzdy; } depths[] = {
        {32113, -1.8, 2.2}, {31097, -5.2, 9.4}, {26060, -1.7, 4.1}, {32400, -0.7, 1.0},
    };
    unsigned d = index % 4;
    k->z = (uint32_t)(depths[d].z * 8);
    k->dzdx = (uint32_t)(int32_t)(depths[d].dzdx * 65536.0);
    k->dzdy = (uint32_t)(int32_t)(depths[d].dzdy * 65536.0);
    uint16_t word = packed((unsigned)((depths[d].z + depths[d].dzdx * 2 + depths[d].dzdy * 6) * 8));
    k->depth = (uint16_t)((index / 4) % 2 ? word + 4 : word - 4);
}

static void glow32Cases(void) {
    static const struct { uint32_t mh, ml, ch, cl, environment, shade; const char *name; } modes[] = {
        {0x18acaf, 0x0c193078, 0x127fff, 0xff17f23f, 0x000000ff, 0xfefefeff, "opa2"},
        {0x18acaf, 0x0c1849d8, 0x127fff, 0xff17f23f, 0x00000093, 0xfefefeff, "xlu2"},
        {0x08ac3f, 0x00552078, 0x121824, 0xff33ffff, 0, 0xffffffff, "tex"},
    };
    static const double sStarts[] = {-1.1, 30.6, 37.8, 50.4}, sRows[] = {3.3, 10.6, 19.4, 28.7, 29.6, 30.6};
    static const double tStarts[] = {-1.1, 12.2, 24.6}, tColumns[] = {20.3, 45.6, 47.4, 60.2, 63.6};
    static const double rRows[] = {14.6, 31.4};
    const double s0 = layouts[GLOW32_LAYOUT].originS, t0 = layouts[GLOW32_LAYOUT].originT;
    char name[48];
    unsigned n = 0;
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++) {
        for (unsigned i = 0; i < 24 + 15 + 2; i++) {
            int kind = i < 24 ? 's' : i < 39 ? 't' : 'r';
            double start, across;
            int32_t dsdx, dtdy;
            if (kind == 's') {
                start = sStarts[i % 4], across = sRows[i / 4], dsdx = 0x140000, dtdy = 0x40000;
            } else if (kind == 't') {
                start = tStarts[(i - 24) % 3], across = tColumns[(i - 24) / 3], dsdx = 0x40000, dtdy = 0x280000;
            } else {
                start = 70.7, across = rRows[i - 39], dsdx = -0x180000, dtdy = 0x40000;
            }
            snprintf(name, sizeof name, "layout-glow32-%s-%c%d-%d", modes[m].name, kind, (int)(start * 10),
                     (int)(across * 10));
            Case *k = addRaw(name, modes[m].mh, modes[m].ml, modes[m].ch, modes[m].cl);
            k->layout = GLOW32_LAYOUT + 1;
            k->shade = modes[m].shade;
            if (m < 2) {
                k->primitive = 0x00000000;
                k->environment = modes[m].environment;
                k->fog = 0x000000ff;
                k->blend = 0x00000001;
            }
            k->seed = 0x9400 + n++;
            int32_t first = (int32_t)((start + (kind == 't' ? t0 : s0)) * 1048576.0);
            int32_t other = (int32_t)((across + (kind == 't' ? s0 : t0)) * 1048576.0);
            k->s = kind == 't' ? other : first;
            k->t = kind == 't' ? first : other;
            k->dsdx = dsdx;
            k->dtdy = dtdy;
            glow32Depth(k, n - 1);
        }
    }
    /* Steps along both axes at once (texels a pixel: S along x, T along x, S along y, T along y), as in the game's
       triangles: eight with T falling down the rows, four with T rising, and four at the medians of segment 13. */
    static const double H = 2.9, M = 1.6, L = 0.7, SX = 2.7, TX = 3.2, SY = 2.9, TY = 3.8;
    static const struct { double dsdx, dtdx, dsdy, dtdy, s, t; } cross[] = {
        {+H, +L, +L, -M, 40.35, -2.9},    {+H, -L, +L, -M, 36.6, 9.6},      {+H, +L, -L, -M, 46.6, -2.4},
        {+H, -L, -L, -M, 40.85, 10.1},    {-H, +L, +L, -M, 1.6, -1.65},     {-H, -L, +L, -M, 1.6, 4.1},
        {-H, +L, -L, -M, 3.6, -1.65},     {-H, -L, -L, -M, 0.85, 3.85},     {+M, +L, +L, +M, 44.35, 19.85},
        {+M, -L, -L, +M, 47.35, 4.35},    {-M, +L, -L, +M, 0.85, 20.35},    {-M, -L, +L, +M, 0.35, -3.15},
        {+SX, +TX, +SY, -TY, 36.35, 2.6}, {-SX, -TX, +SY, -TY, 2.1, 12.6},  {+SX, -TX, -SY, -TY, 53.6, 9.85},
        {-SX, +TX, -SY, -TY, 16.1, 9.35},
    };
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++) {
        for (unsigned i = 0; i < sizeof cross / sizeof cross[0]; i++) {
            snprintf(name, sizeof name, "layout-glow32-%s-x%u", modes[m].name, i);
            Case *k = addRaw(name, modes[m].mh, modes[m].ml, modes[m].ch, modes[m].cl);
            k->layout = GLOW32_LAYOUT + 1;
            k->shade = modes[m].shade;
            if (m < 2) {
                k->primitive = 0x00000000;
                k->environment = modes[m].environment;
                k->fog = 0x000000ff;
                k->blend = 0x00000001;
            }
            k->seed = 0x9400 + n++;
            k->s = (int32_t)((cross[i].s + s0) * 1048576.0);
            k->t = (int32_t)((cross[i].t + t0) * 1048576.0);
            k->dsdx = (int32_t)(cross[i].dsdx * 1048576.0);
            k->dtdx = (int32_t)(cross[i].dtdx * 1048576.0);
            k->dsdy = (int32_t)(cross[i].dsdy * 1048576.0);
            k->dtdy = (int32_t)(cross[i].dtdy * 1048576.0);
            glow32Depth(k, i);
        }
    }
}

/* Segment 13: with decalmip13 and 082caf 005049d8 / ffd9ff ffb2ff7f open, picture task 18,915 of
   the trap-on replay stops at "triangle cycle or combiner" in the mode 192c3f 0c192230 / 26a004 1f1093ff. That is the opened 19ac3f 0c192230 / 26a004
   1f1093ff (opa2shade) without the TLUT, and the opened 192c3f 0c192230 / 26a004 151092ff (ia4mipopa) with COMBINED *
   SHADE in the second cycle: the mip blend (TEXEL1 - TEXEL0) * LOD_FRACTION + TEXEL0 on colour and alpha, then
   COMBINED * SHADE on colour and alpha; the pass blend, then IN * IN_A + MEM * MEM_A without FORCE_BL, antialiasing or
   image read, which writes the colour as it is; opaque depth with a compare and an update, full coverage, alpha from
   coverage, two cycles, perspective, LOD, the bilinear filter, magic-square RGB dither and no alpha dither. A
   development survey found 25,047 triangles in 3,043 tasks from 18,915 to 42,750, all the full packet
   (cf) with the level field 4 over tile 0: the RGBA16 chain of decalmip13 (the layout mip13rgba16), with
   the extents from 256.5. The primitive, environment and fog are 000000ff and the blend colour 00000001
   on every triangle. The shade alpha is 255 with no gradient on every triangle, and the colour 77 to 229
   with small gradients. Each case is built by opa13() with the game's registers, the most common exact
   game shade and a game depth over memory at the far plane, unless it sets another. The cases:
   - S and T across the tile and past both clamp edges, memory at the triangle's depth, one stored step nearer and
     farther, 3,434 nearer, 2,048 farther and at the far plane, over full and partly covered memory, memory coverage
     0 to 6 one step farther, memory colours with the stored dz bits, the right-major triangle, the four scissors and
     each pair of scissor edges that game triangles cross
   - texel steps within the game's range of each step word, through magnification and every mip level, steps along S
     only and T only, cross-axis and negative steps (also at the fine levels, left-major and right-major), the four
     steps of game triangles that use each level, each also right-major, and the LOD overflow
   - magnified at level 0, and at levels 1 to 4: S and T across the clamp edges, memory coverage, the right-major
     triangle and the scissors
   - flat texture W values of the game's range
   - exact shades of game triangles, the extremes of each channel, and colour steps within the game's
   - the compare at each exponent of the game's start depths (3 to 7): memory at the depth of a flat triangle and one
     stored step nearer and farther
   - the depth words of game triangles, one for each exponent and slope size of the game's, left-major and
     right-major, over memory that the triangle crosses (stored dz log 0 over full memory, 4 over partly covered
     memory) and over the far plane
   - a triangle that crosses each exponent boundary 2/3 to 6/7, over memory past it and at it
   The game's memory, where it is not the far plane, runs from 254,208 to 261,700 (exponents 5 to 7), and its pixels
   from 238,738 (exponent 3) up. The memory of 61 cases is outside that range, and 26 of them have memory at exponents
   3 and 4 (beyond the game, labelled where they are made).
   Last in build(), so no earlier case has a new predecessor. */
static Case *opa13(const char *name) {
    Case *k = addRaw(name, 0x192c3f, 0x0c192230, 0x26a004, 0x1f1093ff);
    const double s0 = layouts[MIP13_RGBA16_LAYOUT].originS, t0 = layouts[MIP13_RGBA16_LAYOUT].originT;
    k->layout = MIP13_RGBA16_LAYOUT + 1;
    k->levels = 4;
    k->primitive = 0x000000ff;
    k->primitiveLevel = 0;
    k->environment = 0x000000ff;
    k->fog = 0x000000ff;
    k->blend = 0x00000001;
    k->k5 = 0xff;
    k->shade = 0x5b6599ff; /* the most common exact game shade, (91, 101, 153, 255) */
    k->z = 0x3f5a4; /* the start depth of a game triangle at exponent 6, the most common (task 24,484) */
    k->w = 0x40000000;
    k->s = (int32_t)((s0 + 3.7) * 1048576.0);
    k->t = (int32_t)((t0 + 5.2) * 1048576.0);
    k->dsdx = 0x90000;
    k->dtdy = 0x130000;
    return k;
}

static void opaMip13Cases(void) {
    static const double starts[] = {-3.3, 0.2, 7.6, 15.4, 24.2, 31.8, 34.5, 40.0};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const unsigned geometries[] = {1, 2, 3, 19, 20, 21};
    static const char *const geometryNames[] = {"rightmajor", "right", "left", "bottom", "top", "topleft"};
    const double s0 = layouts[MIP13_RGBA16_LAYOUT].originS, t0 = layouts[MIP13_RGBA16_LAYOUT].originT;
    char name[64];
    Case *k;
    const unsigned first = caseCount;
    /* The game's integer step words: dS/dx -102 to 125, dT/dx -183 to 208, dS/dy -268 to 9,377 and dT/dy 12 to
       16,310 (16 is one texel a pixel at W 0x4000). So every case steps T along y by 3/4 texel or more. */
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
            snprintf(name, sizeof name, "open-opamip13-%c%d", axis ? 't' : 's', (int)(starts[i] * 10));
            k = opa13(name);
            int32_t start = (int32_t)((starts[i] + (axis ? t0 : s0)) * 1048576.0);
            int32_t other = (int32_t)((5.3 + (axis ? s0 : t0)) * 1048576.0);
            k->s = axis ? other : start;
            k->t = axis ? start : other;
            k->dsdx = axis ? 0x40000 : 0x100000;
            k->dtdy = axis ? 0x100000 : 0xc0000;
        }
    /* Memory at the triangle's depth (the test fails: z >= memory), one stored step nearer and farther (1 at exponent
       6), 3,434 nearer (the game's pixel depth is at most 3,435 past the memory's), 2,048 farther and at the far
       plane, over full memory (coverage 7) and partly covered memory (coverage 1). */
    static const int offsets[] = {-3434, -1, 0, 1, 2048};
    for (unsigned covered = 0; covered < 2; covered++)
        for (unsigned o = 0; o <= sizeof offsets / sizeof offsets[0]; o++) {
            int far = o == sizeof offsets / sizeof offsets[0];
            snprintf(name, sizeof name, "open-opamip13-m%u-%s%d", covered, far ? "far" : "o", far ? 0 : offsets[o]);
            k = opa13(name);
            if (!far) k->depth = packed((unsigned)((int)k->z + offsets[o]));
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned memory = 0; memory < 7; memory++) {
        if (memory == 1) continue; /* the case m1-o1 */
        snprintf(name, sizeof name, "open-opamip13-cvg%u", memory);
        k = opa13(name);
        k->depth = packed(k->z + 1);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-opamip13-mem%u", c);
        k = opa13(name);
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(packed(k->z + 64 * c) | (c & 3));
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned g = 0; g < sizeof geometries / sizeof geometries[0]; g++) {
        snprintf(name, sizeof name, "open-opamip13-%s", geometryNames[g]);
        k = opa13(name);
        k->geometry = geometries[g];
        k->coverage = 1;
        k->color &= ~1u;
    }
    /* The other pairs of scissor edges that game triangles cross: bottom and right (65 triangles), top and right (38),
       and bottom and left (29). */
    static const unsigned pairGeometries[] = {25, 26, 24};
    static const char *const pairNames[] = {"bottomright", "topright", "bottomleft"};
    for (unsigned g = 0; g < sizeof pairGeometries / sizeof pairGeometries[0]; g++) {
        snprintf(name, sizeof name, "open-opamip13-%s", pairNames[g]);
        k = opa13(name);
        k->geometry = pairGeometries[g];
        k->coverage = 1;
        k->color &= ~1u;
    }
    /* Texel steps: 1/4 to 7/8 texel a pixel (magnification, level 0 at fraction 0), 1.09 to 6 on both axes (levels 0 to
       2 at fraction 128 and at other fractions), then T along y by 11.9 to 96 (levels 3 and 4, and the coarsest level
       at fraction 255) with S along x by 6. Then a step along S only (7.8 texels, the game's largest dS/dx), along T
       only (16), S along y (80) and T along x (13), and the negative steps S along x (-6), T along x (-11.4) and S
       along y (-16.75), each at the end of the game's range. */
    static const int32_t steps[][2] = {
        {0x40000, 0xc0000}, {0xc0000, 0xc0000}, {0x80000, 0xe0000}, {0x118000, 0x118000}, {0x180000, 0x180000},
        {0x2b0000, 0x2b0000}, {0x300000, 0x300000}, {0x550000, 0x550000}, {0x600000, 0x600000},
        {0x600000, 0xbe0000}, {0x600000, 0xc00000}, {0x600000, 0x1800000}, {0x600000, 0x3000000},
        {0x600000, 0x6000000},
    };
    for (unsigned g = 0; g < sizeof steps / sizeof steps[0]; g++) {
        snprintf(name, sizeof name, "open-opamip13-lod%u", g);
        k = opa13(name);
        k->dsdx = steps[g][0];
        k->dtdy = steps[g][1];
    }
    static const struct { int32_t dsdx, dtdx, dsdy, dtdy; const char *tag; } axes[] = {
        {0x7d0000, 0, 0, 0xc0000, "axis-sx"}, {0x40000, 0, 0, 0x1000000, "axis-ty"},
        {0x40000, 0, 0x5000000, 0xc0000, "axis-sy"}, {0x40000, 0xd00000, 0, 0xc0000, "axis-tx"},
        {-0x600000, 0, 0, 0xc0000, "neg-sx"}, {0x40000, -0xb70000, 0, 0xc0000, "neg-tx"},
        {0x40000, 0, -0x10c0000, 0xc0000, "neg-sy"},
    };
    /* Negative and cross-axis steps at the fine levels, within the game's range of each step word (dT/dy is positive
       on every game triangle): magnified, level 0 and level 1, each with the major edge on the left and on the
       right. The game's dS/dy is positive at levels 0 and 1, so the negative dS/dy of l0-negt and l1-negs is beyond
       the game at those levels, kept for the sign of the step. */
    static const struct { int32_t dsdx, dtdx, dsdy, dtdy; const char *tag; } small[] = {
        {-0x80000, 0x40000, 0x40000, 0xc0000, "mag-negs"}, {0x80000, -0x40000, -0x40000, 0xc0000, "mag-negt"},
        {-0x180000, 0x80000, 0x80000, 0x100000, "l0-negs"}, {0x100000, -0x180000, -0x80000, 0x100000, "l0-negt"},
        {-0x300000, 0x200000, -0x200000, 0x300000, "l1-negs"}, {0x300000, -0x200000, 0x200000, 0x300000, "l1-negt"},
    };
    for (unsigned g = 0; g < sizeof small / sizeof small[0]; g++)
        for (unsigned right = 0; right < 2; right++) {
            snprintf(name, sizeof name, "open-opamip13-%s-%s", small[g].tag, right ? "rm" : "lm");
            k = opa13(name);
            k->dsdx = small[g].dsdx;
            k->dtdx = small[g].dtdx;
            k->dsdy = small[g].dsdy;
            k->dtdy = small[g].dtdy;
            k->geometry = right;
        }
    for (unsigned g = 0; g < sizeof axes / sizeof axes[0]; g++) {
        snprintf(name, sizeof name, "open-opamip13-%s", axes[g].tag);
        k = opa13(name);
        k->dsdx = axes[g].dsdx;
        k->dtdx = axes[g].dtdx;
        k->dsdy = axes[g].dsdy;
        k->dtdy = axes[g].dtdy;
    }
    /* Magnified at level 0 (1/2 and 3/4 texel a pixel), and at levels 1 to 4 (T along y by 3, 6, 12 and 24 texels a
       pixel, S along x by 3 then 6): S and T starts across the clamp edges, memory coverage 3 and 5 (at one stored step
       farther, where the test passes), the right-major triangle and the four scissors. */
    static const double coarseStarts[] = {-3.3, 15.4, 31.8, 40.0};
    static const char *const levelNames[] = {"mag", "l1", "l2", "l3", "l4"};
    for (unsigned l = 0; l <= 4; l++) {
        const unsigned level = caseCount;
        for (unsigned axis = 0; axis < 2; axis++)
            for (unsigned i = 0; i < sizeof coarseStarts / sizeof coarseStarts[0]; i++) {
                snprintf(name, sizeof name, "open-opamip13-%s-%c%d", levelNames[l], axis ? 't' : 's',
                         (int)(coarseStarts[i] * 10));
                k = opa13(name);
                int32_t start = (int32_t)((coarseStarts[i] + (axis ? t0 : s0)) * 1048576.0);
                int32_t other = (int32_t)((5.3 + (axis ? s0 : t0)) * 1048576.0);
                k->s = axis ? other : start;
                k->t = axis ? start : other;
            }
        for (unsigned c = 0; c < 2; c++) {
            snprintf(name, sizeof name, "open-opamip13-%s-cvg%u", levelNames[l], 3 + 2 * c);
            k = opa13(name);
            k->depth = packed(k->z + 1);
            k->color = (uint16_t)((k->color & ~1u) | ((3 + 2 * c) >> 2));
            k->coverage = (uint8_t)((3 + 2 * c) & 3);
        }
        for (unsigned g = 0; g < 5; g++) {
            snprintf(name, sizeof name, "open-opamip13-%s-%s", levelNames[l], geometryNames[g]);
            k = opa13(name);
            k->geometry = geometries[g];
            k->coverage = 1;
            k->color &= ~1u;
        }
        for (unsigned i = level; i < caseCount; i++) {
            cases[i].dsdx = l ? (l == 1 ? 0x300000 : 0x600000) : 0x80000;
            cases[i].dtdy = l ? (int32_t)(0x180000u << l) : 0xc0000;
        }
    }
    /* Flat texture W: the game's W at the start vertex runs from 7,112 to 17,032 (0x1bc8 to 0x4288). */
    static const int32_t ws[] = {0x1bc80000, 0x24000000, 0x2c000000, 0x34000000, 0x3c000000, 0x42880000};
    for (unsigned i = 0; i < sizeof ws / sizeof ws[0]; i++) {
        snprintf(name, sizeof name, "open-opamip13-w%04x", (unsigned)(uint16_t)(ws[i] >> 16));
        k = opa13(name);
        k->w = ws[i];
        k->dsdx = 0x100000;
        k->dtdy = 0x180000;
    }
    /* Exact shades of game triangles (red, green, blue; alpha 255 on every game triangle). The constructor has the
       most common, (91, 101, 153). Then the next four most common with another value, and the triangles at the
       largest and smallest red, green and blue. Then colour steps along x of 1 and 3 from (81, 104, 153) and of -1
       and -3 from (145, 167, 217): the game's integer colour steps along x run from -5 to 4, and over the 16 pixels of
       the case triangle these keep each channel in the game's range (red 77 to 162, green 93 to 192, blue 148 to
       229). */
    static const int32_t shades[][3] = {
        {90, 100, 153}, {81, 104, 153}, {143, 166, 215}, {145, 167, 217}, {162, 184, 221}, {77, 97, 149},
        {149, 192, 221}, {80, 93, 152}, {154, 181, 229}, {80, 109, 148},
    };
    for (unsigned i = 0; i < sizeof shades / sizeof shades[0]; i++) {
        snprintf(name, sizeof name, "open-opamip13-g%d-%d-%d", shades[i][0], shades[i][1], shades[i][2]);
        k = opa13(name);
        k->shade = 0x000000ff;
        for (unsigned c = 0; c < 3; c++) k->shadeAdd[c] = shades[i][c];
    }
    static const int shadeSteps[] = {1, 3, -1, -3};
    for (unsigned i = 0; i < sizeof shadeSteps / sizeof shadeSteps[0]; i++) {
        snprintf(name, sizeof name, "open-opamip13-shadedx%d", shadeSteps[i]);
        k = opa13(name);
        k->shade = shadeSteps[i] > 0 ? 0x516899ff : 0x91a7d9ff;
        k->shadeDx = shadeSteps[i] * 65536;
        k->shadeDxColor = 1;
    }
    /* The compare at the exponents 3, 4, 5 and 7 (6 is the constructor's): a flat triangle at the depth of a game
       triangle, rounded down to the stored step (8, 4, 2 and 1), over memory one step nearer, at its depth and one
       step farther. Only the last passes. The game's memory has exponents 5 to 7 (254,208 to 261,700), so the memory
       of e3-* and e4-* is beyond the game, kept for the compare at the exponent of the game's start depths. */
    static const struct { unsigned e, z, step; } flats[] = {
        {3, 0x3af18, 8}, {4, 0x3d080, 4}, {5, 0x3ecd4, 2}, {7, 0x3fb4d, 1},
    };
    for (unsigned f = 0; f < sizeof flats / sizeof flats[0]; f++)
        for (int o = -1; o <= 1; o++) {
            snprintf(name, sizeof name, "open-opamip13-e%u-o%d", flats[f].e, o * (int)flats[f].step);
            k = opa13(name);
            k->z = flats[f].z;
            k->depth = packed((unsigned)((int)flats[f].z + o * (int)flats[f].step));
        }
    /* The four texel steps of game triangles that use one mip level from 0 to 4, with their W at the start vertex:
       for each level, triangles that cover both signs of each step that the game has at that level, and the triangle
       with the largest cross-axis step. The game's dS/dy is positive at levels 0 and 1, and its
       dT/dy positive at every level. Each with the major edge on the left and on the right. The
       level of a case can differ from the game triangle's, because the case has its W without a
       gradient: the picks of levels 0 and 1 draw at levels 2 and 3. Then the LOD overflow: the
       game's smallest W (0x1bc8) with its largest step of T along y (16,310) takes the divided
       T past 17 bits one row on, so the LOD selects the coarsest level. One game triangle
       overflows (task 38,744); its own steps and W do not overflow over the case triangle. */
    static const struct { unsigned level, task; uint32_t dsdx, dtdx, dsdy, dtdy, w; } grads[] = {
        {0, 19138, 0xfffe805c, 0x0004c152, 0x006d7d5b, 0x0047de81, 0x3bea7478},
        {0, 34235, 0x00003bd6, 0xfffc24a6, 0x003ecb87, 0x005c9ddc, 0x380b9633},
        {0, 19142, 0x0000121e, 0x00059464, 0x00728188, 0x004c6d8b, 0x3bdd3534},
        {1, 19089, 0xfffe3d9c, 0x0006d252, 0x00c1472c, 0x00728e57, 0x3d32059b},
        {1, 23050, 0x00004780, 0xfffe6f13, 0x005c404f, 0x00c4c085, 0x3ba129e8},
        {1, 19092, 0xfffe3c1b, 0x00069b7e, 0x00c34220, 0x00738843, 0x3c2ab3a6},
        {2, 18915, 0xfff982cd, 0x000693f4, 0x011f25e1, 0x009f61bc, 0x3bafdb59},
        {2, 32296, 0x00063af0, 0xfff36eee, 0xfff77804, 0x0078ec5c, 0x3df31dce},
        {2, 19030, 0x000125ef, 0x000b4bed, 0x015a612f, 0x00c1699e, 0x3b78b964},
        {3, 18915, 0xfffca13b, 0x00076eec, 0x013cbbe3, 0x00b09a8e, 0x3cd7b91e},
        {3, 26121, 0x00007628, 0xfff1139b, 0xffd1b0f8, 0x00c9d9bf, 0x3c65ec08},
        {3, 19037, 0x0005555f, 0x000cc64a, 0x017ab88c, 0x00ce8030, 0x3b9d20f2},
        {4, 26112, 0xfff60013, 0x002fffa0, 0xff8280fa, 0x026efb22, 0x3e9982cc},
        {4, 26112, 0x0000f0f2, 0xfff9fff6, 0x003f4bac, 0x02eb6de2, 0x3d7a050b},
        {4, 38888, 0xfffe6663, 0xfffaaea5, 0x044bf51a, 0x05142c9f, 0x3b40097f},
    };
    for (unsigned g = 0; g < sizeof grads / sizeof grads[0]; g++)
        for (unsigned right = 0; right < 2; right++) {
            snprintf(name, sizeof name, "open-opamip13-grad%u-l%u-%u-%s", g % 3, grads[g].level, grads[g].task,
                     right ? "rm" : "lm");
            k = opa13(name);
            k->dsdx = (int32_t)grads[g].dsdx;
            k->dtdx = (int32_t)grads[g].dtdx;
            k->dsdy = (int32_t)grads[g].dsdy;
            k->dtdy = (int32_t)grads[g].dtdy;
            k->w = (int32_t)grads[g].w;
            k->geometry = right;
        }
    k = opa13("open-opamip13-lodovf");
    k->dtdy = 0x3fb60000;
    k->w = 0x1bc89895;
    /* The depth words of game triangles, one for each exponent and bit length of the sum of the integer slopes that
       the game has, left-major (bit 23 of the command set) in the left-major case triangle and right-major (bit 23
       clear) in the right-major one (the middle triangle of each). Over memory that the triangle
       crosses (its depth at x 10, y 3, or x 18, y 3 in the right-major one, 6 pixels from the
       major edge) with the stored dz log 0 over full memory and 4 over partly covered memory, and
       over the far plane. Over the 16 x 8 pixels of the case triangle the depth of 11 of them
       leaves the game's range (238,527 to 262,143): left-major e5s9, e5s10, e6s9 to e6s11, e7s10
       and e7s11, right-major e6s9, e6s10, e7s9 and e7s10. Their span is wider than the game's
       range, so no start depth keeps them in it. They are beyond the game, kept for the compare
       and the update with the game's slope words. The crossed memory of the e3 and e4 slopes (16
       cases) is at exponents 3 and 4, and that of e5s7, e5s8, e7s9, rm e5s8, rm e5s9 and rm e6s8
       (12) lies below 254,208. The game's memory runs from 254,208 to 261,700 (exponents 5 to 7),
       so that memory is beyond the game, kept for the crossed depth of the game's slope words. */
    static const struct { int z; uint32_t dzdx, dzdy; const char *tag; } slopes[] = {
        {0x3aff6, 0x00000c80, 0xfff23ce0, "e3s4"}, {0x3be4b, 0x00002720, 0xffefd560, "e3s5"},
        {0x3cfb4, 0xffffec00, 0xfff4c000, "e4s4"}, {0x3db1f, 0x00003fc0, 0xffefd780, "e4s5"},
        {0x3ed4a, 0x00000000, 0xfff01000, "e5s4"}, {0x3e490, 0x00001c20, 0xffefc080, "e5s5"},
        {0x3e7eb, 0x000024c0, 0xffddc500, "e5s6"}, {0x3e661, 0x00000000, 0xffbda320, "e5s7"},
        {0x3eecd, 0x00000000, 0xff3593c0, "e5s8"}, {0x3e68d, 0x00057260, 0xfea36540, "e5s9"},
        {0x3ea33, 0x000924a0, 0xfde18260, "e5s10"}, {0x3f46e, 0x00003c20, 0xfff8b4a0, "e6s3"},
        {0x3f5cc, 0x0000a720, 0xfff0faa0, "e6s4"}, {0x3f690, 0x000051e0, 0xffeeb820, "e6s5"},
        {0x3f6e5, 0x00000000, 0xffc96280, "e6s6"}, {0x3f5d4, 0x0002fa00, 0xff9dc3e0, "e6s7"},
        {0x3f363, 0x00000000, 0xff44cb80, "e6s8"}, {0x3f2bc, 0xfffef360, 0xfe3cd6c0, "e6s9"},
        {0x3f653, 0xffff01e0, 0xfdfe00e0, "e6s10"}, {0x3f2c7, 0xffe7ffc0, 0xfc0ffa00, "e6s11"},
        {0x3fb70, 0x00000000, 0xfff8af60, "e7s3"}, {0x3fb41, 0x00029cc0, 0xfff58ce0, "e7s4"},
        {0x3f95d, 0x00022220, 0xffeccca0, "e7s5"}, {0x3f854, 0x00000000, 0xffc4ae60, "e7s6"},
        {0x3f8c4, 0x00000000, 0xff8e8320, "e7s7"}, {0x3f840, 0x00000000, 0xff4d7800, "e7s8"},
        {0x3fac5, 0x00000000, 0xfec7fe20, "e7s9"}, {0x3fc13, 0xfff00000, 0xfcc00180, "e7s10"},
        {0x3fffd, 0xfff00000, 0xf8a003a0, "e7s11"},
    };
    static const struct { int z; uint32_t dzdx, dzdy; const char *tag; } rightSlopes[] = {
        {0x3af1f, 0x00000560, 0xfff262e0, "e3s4"}, {0x3bd7e, 0x00001780, 0xffefe340, "e3s5"},
        {0x3d083, 0xffffe7c0, 0xfff46f80, "e4s4"}, {0x3da02, 0x000068a0, 0xffefc0c0, "e4s5"},
        {0x3ecd5, 0xffffe4e0, 0xfff00a00, "e5s4"}, {0x3e914, 0xffffdca0, 0xffef72a0, "e5s5"},
        {0x3e7eb, 0xffffc5c0, 0xffdd8480, "e5s6"}, {0x3e84f, 0xffff81e0, 0xffbfff80, "e5s7"},
        {0x3e781, 0xffff5ce0, 0xff1f32e0, "e5s8"}, {0x3eb6a, 0xfffc6080, 0xfee43860, "e5s9"},
        {0x3f5cf, 0x00000000, 0xfff80c00, "e6s3"}, {0x3f5a4, 0x00000000, 0xfff46840, "e6s4"},
        {0x3f049, 0x00000000, 0xffefcfa0, "e6s5"}, {0x3f59b, 0xfffeeca0, 0xffdfbae0, "e6s6"},
        {0x3f5b0, 0xfffcb7c0, 0xff96f8a0, "e6s7"}, {0x3f375, 0x00000000, 0xff2ede00, "e6s8"},
        {0x3f358, 0xfffb13a0, 0xfe89d680, "e6s9"}, {0x3f25e, 0xfff00000, 0xfd800480, "e6s10"},
        {0x3fb4d, 0x00000000, 0xfff831e0, "e7s3"}, {0x3fb78, 0x00000000, 0xfff24900, "e7s4"},
        {0x3fab1, 0x00000000, 0xffee1440, "e7s5"}, {0x3fa17, 0xfff99980, 0xffdfffc0, "e7s6"},
        {0x3fd23, 0x00000000, 0xffa00040, "e7s7"}, {0x3f85c, 0x00000000, 0xff2ede00, "e7s8"},
        {0x3ffdd, 0x00000000, 0xfe8000c0, "e7s9"}, {0x3f9d5, 0x00000000, 0xfcd00320, "e7s10"},
    };
    static const char *const memories[] = {"cross-log0", "cross-log4-m1", "far"};
    for (unsigned right = 0; right < 2; right++) {
        const unsigned count = right ? sizeof rightSlopes / sizeof rightSlopes[0] : sizeof slopes / sizeof slopes[0];
        for (unsigned g = 0; g < count; g++)
            for (unsigned m = 0; m < 3; m++) {
                const int z = right ? rightSlopes[g].z : slopes[g].z;
                const uint32_t dzdx = right ? rightSlopes[g].dzdx : slopes[g].dzdx;
                const uint32_t dzdy = right ? rightSlopes[g].dzdy : slopes[g].dzdy;
                snprintf(name, sizeof name, "open-opamip13-z%s%s-%s", right ? "rm" : "",
                         right ? rightSlopes[g].tag : slopes[g].tag, memories[m]);
                k = opa13(name);
                k->geometry = right;
                k->z = (uint32_t)z;
                k->dzdx = dzdx;
                k->dzdy = dzdy;
                int64_t at = (int64_t)z +
                             ((right ? -6 : 6) * (int64_t)(int32_t)dzdx + 3 * (int64_t)(int32_t)dzdy) / 8192;
                k->depth = m == 2 ? 0xfffc : (uint16_t)(packed((unsigned)at) | (m ? 1 : 0));
                if (m == 1) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
    }
    /* A triangle that crosses each exponent boundary 2/3 to 6/7, along x (64 depth units a pixel, so dz 16), at the
       boundary at x 10: over full memory 1,024 past the boundary, where every pixel passes and the update writes
       depths on both sides of it (stored dz log 0), and over partly covered memory at the boundary, where the pixels
       before it pass (log 4). By their drawn pixels the game's triangles cross 3/4 to 6/7, and none draws below
       238,738 (exponent 3). So zb38000 (48 pixels at exponent 2) is beyond the game, and the memory of zb38000 and
       zb3c000 (exponents 3 and 4) and of zb3e000-at (253,952) is below the game's (254,208 to 261,700). */
    static const unsigned boundaries[] = {0x38000, 0x3c000, 0x3e000, 0x3f000, 0x3f800};
    for (unsigned b = 0; b < sizeof boundaries / sizeof boundaries[0]; b++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "open-opamip13-zb%05x-%s", boundaries[b], m ? "at-log4-m1" : "past-log0");
            k = opa13(name);
            k->z = boundaries[b] - 6 * 64;
            k->dzdx = 64u << 13;
            k->depth = m ? (uint16_t)(packed(boundaries[b]) | 1) : packed(boundaries[b] + 1024);
            if (m) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned i = first; i < caseCount; i++)
        if (!strstr(cases[i].name, "-seed")) cases[i].seed = 0x8200 + (i - first);
}

/* Segment 13: with decalmip13, opamip13 and 082caf 005049d8 / ffd9ff ffb2ff7f open, picture task
   18,915 of the trap-on replay stops at "triangle cycle or combiner" in the mode 19ac3f 0c184e50 / 26a004 1f9493ff.
   That is the opened 19ac3f 0c192078 and 0c1849d8 / 26a004 1f9493ff (opa2mipshade and aaxlu2mipshade) with decal depth
   and full coverage: the mip blend (TEXEL1 - TEXEL0) * LOD_FRACTION + TEXEL0 on colour and alpha, then COMBINED * SHADE
   on colour and alpha SHADE * ENVIRONMENT; the pass blend, then the alpha blend IN * IN_A + MEM * (1 - IN_A) with
   FORCE_BL and image read; decal depth with a compare and no update, full coverage, no antialiasing, two cycles,
   perspective, LOD, the TLUT (RGBA16), the bilinear filter, magic-square RGB dither and no alpha dither. A development
   survey found 210,150 triangles in 13,758 tasks from 18,915 to 45,018, all the full packet (cf) with the level
   field 4 over tile 0: a CI8 mip chain of five wrapped tiles, 32 x 32 to 2 x 2, read through one TLUT of 256
   entries. The cases use hovermip8 (the game's format, level sizes, masks, shifts and wrap; the port's own texture
   memory, palette and extents). The primitive and fog are 000000ff and the blend colour 00000001 on every triangle.
   The environment colour is black, and its alpha takes 37 values from 128 to 255. The shade has a gradient on every
   triangle: its colour stays from 77 to 255 at the vertices, and its alpha from -1 to 258 at the pixels before the
   fold. Each case is built by dci13() with the game's registers, the most common exact game colour with the alpha
   128, a game depth and memory at the triangle's own depth, unless it sets another. The cases:
   - S and T across the tile, across the wrap and at both ends of the game's start values, memory colours with the
     stored dz bits, memory coverage 0 to 7 (partly covered memory is the case cvg1), the right-major triangle, the
     four scissors, and each pair of scissor edges that game triangles cross
   - texel steps within the game's range of each step word, through magnification and every mip level, steps along
     one axis, cross-axis and negative steps, the four steps of game triangles at each level, each also right-major,
     and the LOD overflow
   - magnified at level 0, and at levels 1 to 4: S and T across the wrap, memory coverage, the right-major triangle
     and the scissors
   - flat texture W values of the game's range, the negative ones too
   - each environment alpha of the game's, flat shade alphas from -1 to 258 (the game's raw pixel alphas), alpha steps
     and an exact game shade with its alpha rising from 0, exact colours of game triangles and the extremes of each
     channel, and colour steps
   - the decal window at each exponent of the game's (1 to 7): a flat triangle with memory at each edge of the window
     and one stored step outside it, for the stored dz logs 0 and 4, at exponent 4 also 8, and the log 15 window over
     the game's largest depth differences
   - the depth words of game triangles, for each exponent and each slope size of the game's, left-major and
     right-major, over memory that the triangle crosses (stored dz log 0 over full memory, 4 over partly covered
     memory), or at its start depth where no crossed depth is in range, and over the far plane, where the decal test
     fails
   - a triangle that crosses each exponent boundary that the game's triangles cross, over memory at the boundary
   - the decal window at the stored dz logs 1, 2, 3 and 6 at exponent 4, and the four texel steps and W of the six
     game triangles with the extremes of the step words
   Last in build(), so no earlier case has a new predecessor. */
static Case *dci13(const char *name) {
    Case *k = addRaw(name, 0x19ac3f, 0x0c184e50, 0x26a004, 0x1f9493ff);
    const double s0 = layouts[HOVER_MIP8_LAYOUT].originS, t0 = layouts[HOVER_MIP8_LAYOUT].originT;
    k->layout = HOVER_MIP8_LAYOUT + 1;
    k->levels = 4;
    k->primitive = 0x000000ff;
    k->primitiveLevel = 0;
    k->environment = 0x000000ff;
    k->fog = 0x000000ff;
    k->blend = 0x00000001;
    k->k5 = 0xff;
    k->shade = 0xfefefe80; /* the most common exact game colour, (254, 254, 254), with the alpha 128 */
    k->z = 0x3f92d; /* the start depth of a game triangle at exponent 7, the most common (task 31,662) */
    k->depth = packed(k->z);
    k->w = 0x40000000;
    k->s = (int32_t)((s0 + 3.7) * 1048576.0);
    k->t = (int32_t)((t0 + 5.2) * 1048576.0);
    k->dsdx = 0x90000;
    k->dtdy = 0x130000;
    return k;
}

static void decalCi13Cases(void) {
    static const double starts[][10] = {
        {-240.0, -3.3, 0.2, 7.6, 15.4, 24.2, 31.8, 34.5, 40.0, 285.0},
        {-225.0, -3.3, 0.2, 7.6, 15.4, 24.2, 31.8, 34.5, 40.0, 385.0},
    };
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    /* The scissors: the right-major triangle, each edge, and each pair of edges that game triangles cross: bottom and
       left (1,891 triangles), bottom and right (1,867), top and left (440) and top and right (413). */
    static const unsigned geometries[] = {1, 2, 3, 19, 20, 24, 25, 21, 26};
    static const char *const geometryNames[] = {"rightmajor", "right", "left", "bottom", "top", "bottomleft",
                                                "bottomright", "topleft", "topright"};
    const double s0 = layouts[HOVER_MIP8_LAYOUT].originS, t0 = layouts[HOVER_MIP8_LAYOUT].originT;
    char name[64];
    Case *k;
    const unsigned first = caseCount;
    /* The game's S / W at the start vertex runs from 248.1 before the origin to 291.9 past it, and T / W from 230.2
       before to 392.0 past (the tile wraps every 32 texels). */
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof starts[0] / sizeof starts[0][0]; i++) {
            snprintf(name, sizeof name, "open-decalci13-%c%d", axis ? 't' : 's', (int)(starts[axis][i] * 10));
            k = dci13(name);
            int32_t start = (int32_t)((starts[axis][i] + (axis ? t0 : s0)) * 1048576.0);
            int32_t other = (int32_t)((5.3 + (axis ? s0 : t0)) * 1048576.0);
            k->s = axis ? other : start;
            k->t = axis ? start : other;
            k->dsdx = axis ? 0x40000 : 0x100000;
            k->dtdy = axis ? 0x100000 : 0x40000;
        }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-decalci13-mem%u", c);
        k = dci13(name);
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(k->depth | (c & 3));
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned memory = 0; memory < 8; memory++) {
        if (memory == 4 || memory == 7) continue; /* the case mem0 and the constructor's memory */
        snprintf(name, sizeof name, "open-decalci13-cvg%u", memory);
        k = dci13(name);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    for (unsigned g = 0; g < sizeof geometries / sizeof geometries[0]; g++) {
        snprintf(name, sizeof name, "open-decalci13-%s", geometryNames[g]);
        k = dci13(name);
        k->geometry = geometries[g];
        k->coverage = 1;
        k->color &= ~1u;
    }
    /* Texel steps along both axes: 1/4 to 3/4 texel a pixel (magnification, level 0 at fraction 0), then 1.09 to 96
       (levels 0 to 4 at fraction 128 and at other fractions, and the coarsest level at fraction 255). The game's
       integer step words run from -32,768 to 32,767 along x (both S and T), -13,866 to 14,062 for S along y and
       -10,745 to 27,141 for T along y (16 is one texel a pixel at W 0x4000). Then steps along S only and T only, S
       along y and T along x, and negative steps on each of the four words. */
    static const int32_t steps[] = {0x40000, 0x80000, 0xc0000, 0x118000, 0x180000, 0x2b0000, 0x300000, 0x550000,
                                    0x600000, 0xbe0000, 0xc00000, 0x1800000, 0x3000000, 0x6000000};
    for (unsigned g = 0; g < sizeof steps / sizeof steps[0]; g++) {
        snprintf(name, sizeof name, "open-decalci13-lod%u", g);
        k = dci13(name);
        k->dsdx = k->dtdy = steps[g];
    }
    static const struct { int32_t dsdx, dtdx, dsdy, dtdy; const char *tag; } axes[] = {
        {0x500000, 0, 0, 0x40000, "axis-sx"}, {0x40000, 0, 0, 0x500000, "axis-ty"},
        {0x40000, 0, 0x500000, 0x40000, "axis-sy"}, {0x40000, 0x500000, 0, 0x40000, "axis-tx"},
        {-0x300000, 0, 0, 0x180000, "neg-sx"}, {0x180000, -0x300000, 0, 0x180000, "neg-tx"},
        {0x180000, 0, -0x300000, 0x180000, "neg-sy"}, {0x180000, 0, 0, -0x300000, "neg-ty"},
    };
    for (unsigned g = 0; g < sizeof axes / sizeof axes[0]; g++) {
        snprintf(name, sizeof name, "open-decalci13-%s", axes[g].tag);
        k = dci13(name);
        k->dsdx = axes[g].dsdx;
        k->dtdx = axes[g].dtdx;
        k->dsdy = axes[g].dsdy;
        k->dtdy = axes[g].dtdy;
    }
    /* Magnified at level 0 (1/2 and 3/4 texel a pixel), and at levels 1 to 4 (3, 6, 12 and 24 texels a pixel): S and T
       starts across the wrap, memory coverage 3 and 5, the right-major triangle and the scissors. */
    static const double coarseStarts[] = {-3.3, 15.4, 31.8, 40.0};
    static const char *const levelNames[] = {"mag", "l1", "l2", "l3", "l4"};
    for (unsigned l = 0; l <= 4; l++) {
        const unsigned level = caseCount;
        for (unsigned axis = 0; axis < 2; axis++)
            for (unsigned i = 0; i < sizeof coarseStarts / sizeof coarseStarts[0]; i++) {
                snprintf(name, sizeof name, "open-decalci13-%s-%c%d", levelNames[l], axis ? 't' : 's',
                         (int)(coarseStarts[i] * 10));
                k = dci13(name);
                int32_t start = (int32_t)((coarseStarts[i] + (axis ? t0 : s0)) * 1048576.0);
                int32_t other = (int32_t)((5.3 + (axis ? s0 : t0)) * 1048576.0);
                k->s = axis ? other : start;
                k->t = axis ? start : other;
            }
        for (unsigned c = 0; c < 2; c++) {
            snprintf(name, sizeof name, "open-decalci13-%s-cvg%u", levelNames[l], 3 + 2 * c);
            k = dci13(name);
            k->color = (uint16_t)((k->color & ~1u) | ((3 + 2 * c) >> 2));
            k->coverage = (uint8_t)((3 + 2 * c) & 3);
        }
        for (unsigned g = 0; g < 5; g++) {
            snprintf(name, sizeof name, "open-decalci13-%s-%s", levelNames[l], geometryNames[g]);
            k = dci13(name);
            k->geometry = geometries[g];
            k->coverage = 1;
            k->color &= ~1u;
        }
        for (unsigned i = level; i < caseCount; i++) {
            cases[i].dsdx = l ? (int32_t)(0x180000u << l) : 0x80000;
            cases[i].dtdy = l ? (int32_t)(0x180000u << l) : 0xc0000;
        }
    }
    /* Flat texture W: the game's W at the start vertex runs from -11,842 to 29,684; its smallest positive is 4,497 and
       its largest negative -1,036. */
    static const int32_t ws[] = {(int32_t)0xd1be0000u, (int32_t)0xfbf40000u, 0x11910000, 0x28000000, 0x34000000,
                                 0x50000000, 0x73f40000};
    for (unsigned i = 0; i < sizeof ws / sizeof ws[0]; i++) {
        snprintf(name, sizeof name, "open-decalci13-w%04x", (unsigned)(uint16_t)(ws[i] >> 16));
        k = dci13(name);
        k->w = ws[i];
        k->dsdx = 0x100000;
        k->dtdy = 0x180000;
    }
    /* The four texel steps of game triangles at one mip level from 0 to 4, with their W at the start vertex: for each
       level, triangles that cover both signs of each step that the game has at that level, and the triangle with the
       largest cross-axis step. Each with the major edge on the left and on the
       right. The level of a case can differ from the game triangle's, because the
       case has its W without a gradient. Then the LOD overflow: the game's
       smallest positive W (4,497) with its largest step of T along y (27,141). */
    static const struct { unsigned level, task; uint32_t dsdx, dtdx, dsdy, dtdy, w; } grads[] = {
        {0, 18915, 0x00046b2f, 0x001a831e, 0xfffb358e, 0xfffeca69, 0x401c927c},
        {0, 21335, 0xffa5a985, 0xff9fd5f0, 0x001ae476, 0x001aa1ff, 0x37145dfd},
        {0, 35743, 0x00042a99, 0x0004f6b9, 0x0082385e, 0x000604e9, 0x3976cf8a},
        {1, 18915, 0x00328230, 0xffd4d847, 0x0001abf3, 0xfff5b0fa, 0x400fde54},
        {1, 22590, 0xffea7eae, 0x00157bd4, 0xfff74635, 0x000604ec, 0x302c9fa6},
        {1, 42269, 0x0145833e, 0x023b9847, 0xffadf5bc, 0xff738538, 0x3de11533},
        {2, 19010, 0x0040fd71, 0xffc046c4, 0x000866d9, 0xffeb1a8e, 0x3e1f83c0},
        {2, 22581, 0xffc2d888, 0x001df0c5, 0xffebafac, 0x0008a071, 0x31212776},
        {2, 21262, 0xfd6dfc58, 0xfbbd2bd0, 0xff8e2de9, 0xff448a98, 0x3ca2878f},
        {3, 18915, 0xff943c9f, 0x00c1c406, 0xffc309c7, 0x00511f55, 0x3e2c83a6},
        {3, 19015, 0x0053c9e1, 0xffb7249c, 0x00005dcd, 0xfff2ee51, 0x3d9fd1d7},
        {3, 27091, 0x0374c228, 0x0781ad85, 0x013758ce, 0x02a7945e, 0x30b8abe6},
        {4, 18915, 0xff63fedd, 0x01187710, 0xffa7154c, 0x00833427, 0x3e09deb6},
        {4, 19145, 0x02fe9786, 0xfd6a8dc3, 0x00f4dd1a, 0xff2290c5, 0x3df8aa18},
        {4, 26064, 0x0d812521, 0x1cfa4db6, 0x04e42c7f, 0x0a779495, 0x3c3d0785},
    };
    for (unsigned g = 0; g < sizeof grads / sizeof grads[0]; g++)
        for (unsigned right = 0; right < 2; right++) {
            snprintf(name, sizeof name, "open-decalci13-grad%u-l%u-%u-%s", g % 3, grads[g].level, grads[g].task,
                     right ? "rm" : "lm");
            k = dci13(name);
            k->dsdx = (int32_t)grads[g].dsdx;
            k->dtdx = (int32_t)grads[g].dtdx;
            k->dsdy = (int32_t)grads[g].dsdy;
            k->dtdy = (int32_t)grads[g].dtdy;
            k->w = (int32_t)grads[g].w;
            k->geometry = right;
        }
    k = dci13("open-decalci13-lodovf");
    k->w = 0x11910000;
    k->dtdy = 0x6a050000;
    /* Each environment alpha of the game's but 255 (the constructor's): 128 on 18,158 triangles, the others on 5 to
       37 each. The environment colour is black on every game triangle. */
    static const uint8_t envAlphas[] = {128, 133, 134, 135, 140, 141, 142, 148, 149, 158, 160, 161, 173, 174, 177, 178,
                                        187, 193, 200, 203, 206, 208, 218, 219, 220, 221, 228, 232, 233, 234, 241, 242,
                                        247, 248, 250, 254};
    for (unsigned i = 0; i < sizeof envAlphas; i++) {
        snprintf(name, sizeof name, "open-decalci13-env%02x", envAlphas[i]);
        dci13(name)->environment = envAlphas[i];
    }
    /* Flat shade alphas: the game's raw pixel alpha runs from -1 to 258 before the 9-bit fold. Then alpha steps along
       x with the colour: 4 a pixel up from (87, 99, 149, 8) and down from (254, 254, 254, 250), and 1 a pixel up to 258
       from (240, 240, 240, 243) and down to -1 from (92, 108, 164, 14). Then the colour of a common game shade, (92,
       108, 164), with its alpha rising from 0 by 4 a pixel, as the game's alphas rise from their start values. */
    static const int alphas[] = {-1, 0, 1, 64, 192, 254, 255, 256, 257, 258};
    for (unsigned i = 0; i < sizeof alphas / sizeof alphas[0]; i++) {
        snprintf(name, sizeof name, "open-decalci13-a%d", alphas[i]);
        k = dci13(name);
        k->shade = 0xfefefe00;
        k->shadeAdd[3] = alphas[i];
    }
    static const struct { uint32_t shade; int step; } alphaSteps[] = {
        {0x57639508, 4}, {0xfefefefa, -4}, {0xf0f0f0f3, 1}, {0x5c6ca40e, -1},
    };
    for (unsigned i = 0; i < sizeof alphaSteps / sizeof alphaSteps[0]; i++) {
        snprintf(name, sizeof name, "open-decalci13-adx%d-%02x", alphaSteps[i].step, alphaSteps[i].shade & 255);
        k = dci13(name);
        k->shade = alphaSteps[i].shade;
        k->shadeDx = alphaSteps[i].step * 65536;
    }
    k = dci13("open-decalci13-g92-108-164-0-dx4");
    k->shade = 0x5c6ca400;
    k->shadeDx = 4 * 65536;
    /* Exact colours of game triangles (at the start vertex, where the colour stays from 77 to 255), with the alpha
       128: the next three most common, the largest red, and the smallest red, green and blue. Then colour steps of 4 a
       pixel up from the smallest blue's triangle and down from the constructor's. */
    static const int32_t shades[][3] = {
        {166, 254, 238}, {129, 254, 201}, {92, 108, 164}, {255, 254, 254}, {77, 95, 149}, {78, 93, 149}, {87, 99, 149},
    };
    for (unsigned i = 0; i < sizeof shades / sizeof shades[0]; i++) {
        snprintf(name, sizeof name, "open-decalci13-g%d-%d-%d", shades[i][0], shades[i][1], shades[i][2]);
        k = dci13(name);
        k->shade = 0x00000080;
        for (unsigned c = 0; c < 3; c++) k->shadeAdd[c] = shades[i][c];
    }
    for (unsigned i = 0; i < 2; i++) {
        snprintf(name, sizeof name, "open-decalci13-shadedx%s", i ? "-4" : "4");
        k = dci13(name);
        k->shade = i ? 0xfefefe80 : 0x57639580;
        k->shadeDx = (i ? -4 : 4) * 65536;
        k->shadeDxColor = 1;
    }
    /* The decal window of a flat triangle at each exponent of the game's (1 to 7), at the depth of a game triangle
       rounded down to the stored step: memory at each edge of the window and one stored step outside it, for the
       stored dz logs 0 and 4 (the low depth bits 0 and 1), and log 8 (bits 2) at the depth of another game triangle at
       exponent 4, where the window's edges stay in the exponent. Below exponent 3 the window is 8 times the larger of
       the doubled stored dz and 16 >> exponent; from exponent 3 it is 8 times the stored dz
       (port_rasterDepthTolerance). Then the stored dz log 15 (bits 3), whose window covers the depth range,
       over the game's largest depth differences: memory 111,823 farther than a pixel at exponent 1 and 246,589
       nearer than one at exponent 7. The memory of log15-o111823 (262,127) is 532 above the game's largest memory
       depth (261,595), kept for the game's largest difference. */
    static const struct { unsigned e, z, quantum, logs; } flats[] = {
        {1, 0x24b20, 32, 0x11}, {2, 0x378c0, 16, 0x11}, {3, 0x3b558, 8, 0x11}, {4, 0x3da94, 4, 0x11},
        {4, 0x3cfec, 4, 0x100}, {5, 0x3ea38, 2, 0x11}, {6, 0x3f70e, 1, 0x11}, {7, 0x3f92d, 1, 0x11},
    };
    for (unsigned f = 0; f < sizeof flats / sizeof flats[0]; f++)
        for (unsigned log = 0; log <= 8; log += 4) {
            if (!(flats[f].logs >> log & 1)) continue;
            const unsigned e = flats[f].e, stored = 1u << log;
            const unsigned floor = e < 3 ? 16u >> e : 0;
            const int window = 8 * (int)(e < 3 ? (2 * stored > floor ? 2 * stored : floor) : stored);
            const int offsets[] = {-window - (int)flats[f].quantum, -window, window, window + (int)flats[f].quantum};
            for (unsigned o = 0; o < 4; o++) {
                snprintf(name, sizeof name, "open-decalci13-e%u-log%u-o%d", e, log, offsets[o]);
                k = dci13(name);
                k->z = flats[f].z;
                k->depth = (uint16_t)(packed((unsigned)((int)k->z + offsets[o])) | (log >> 2));
            }
        }
    static const struct { unsigned z; int offset; } far15[] = {{0x24b20, 111823}, {0x3f92d, -246589}};
    for (unsigned f = 0; f < 2; f++) {
        snprintf(name, sizeof name, "open-decalci13-log15-o%d", far15[f].offset);
        k = dci13(name);
        k->z = far15[f].z;
        k->depth = (uint16_t)(packed((unsigned)((int)k->z + far15[f].offset)) | 3);
        k->delta = 3;
    }
    /* The depth words of game triangles: the most common at each exponent of the game's, then for each bit length of
       the sum of the integer slopes (0 to 15 left-major, 0 to 16 right-major) not yet in the list the most common with
       it, preferring those whose depth stays in the game's range (from the recording's triangles
       of both kinds). Left-major (bit 23 of the command set) in the left-major case triangle, right-major (bit
       23 clear) in the right-major one. Over memory that the triangle crosses with the stored dz log 0 over
       full memory and 4 over partly covered memory: its depth at x 10, y 3 (x 18, y 3 in the right-major one),
       or at x 6, y 1 (x 22, y 1) where that leaves the depth range. The cases "-start-" have memory at the
       start depth, where both leave it. Then over the far plane, where the decal test fails. The slopes marked
       beyond take the depth of some pixels of the case triangle past the game's range (142,188 to 261,625, the
       start and pixel depths of the survey): their span over the 16 x 8 pixels is wider than the range, so no
       start depth keeps them in it. They are kept for the window and the clamp with the game's slope words. */
    static const struct { int z; uint32_t dzdx, dzdy; const char *tag; } slopes[] = {
        {0x25919, 0x00f41c00, 0xffee2da0, "e1s9"}, /* task 40419 */
        {0x3639d, 0x001392c0, 0x00045200, "e2s5"}, /* task 32327 */
        {0x3abff, 0x0015aa40, 0x00052100, "e3s5"}, /* task 32332 */
        {0x3b62c, 0xff8cabe0, 0xffd50660, "e3s8"}, /* task 34741 */
        {0x3d5be, 0x0003e460, 0x0002dba0, "e4s3"}, /* task 32307 */
        {0x3de64, 0x001d90e0, 0xfff40de0, "e4s6"}, /* task 26784 */
        {0x3cfec, 0x0047a9e0, 0x000bc940, "e4s7"}, /* task 26197 */
        {0x3dea2, 0xfd555020, 0xfef99780, "e4s10"}, /* task 26433 */
        {0x3dfb8, 0xfa084f40, 0xfe0855c0, "e4s11"}, /* task 26741, beyond */
        {0x3c802, 0x04f33cc0, 0x03bef620, "e4s12"}, /* task 26968, beyond */
        {0x3c21d, 0xf130bd80, 0xf99ae740, "e4s13"}, /* task 34699, beyond */
        {0x3dfa4, 0xdda044a0, 0xf4c01660, "e4s14"}, /* task 26739, beyond */
        {0x3e90e, 0xfffeede0, 0x0001f9e0, "e5s2"}, /* task 35853 */
        {0x3e090, 0x3aafe2a0, 0xf3900620, "e5s15"}, /* task 26571, beyond */
        {0x3f61c, 0x00001640, 0x0000c860, "e6s0"}, /* task 39244 */
        {0x3f415, 0x00072f00, 0xfffeb180, "e6s4"}, /* task 38972 */
        {0x3f9de, 0x00018ac0, 0x00004ee0, "e7s1"}, /* task 32792 */
    };
    static const struct { int z; uint32_t dzdx, dzdy; const char *tag; } rightSlopes[] = {
        {0x24b2b, 0x00107540, 0xfffc3f80, "e1s5"}, /* task 40433 */
        {0x378c8, 0xffe679a0, 0x0001c640, "e2s5"}, /* task 34818 */
        {0x3b55e, 0x0011cf40, 0x000a2e40, "e3s5"}, /* task 34061 */
        {0x3ae48, 0x00b25640, 0x00dd3a80, "e3s9"}, /* task 32411 */
        {0x3da95, 0xfffd7680, 0xfffffbe0, "e4s2"}, /* task 26481 */
        {0x3dac0, 0x0021a800, 0xfffe2d60, "e4s6"}, /* task 26165 */
        {0x3dd4a, 0xffbf2740, 0xffea3a60, "e4s7"}, /* task 26455 */
        {0x3cc6d, 0x00618940, 0x004adae0, "e4s8"}, /* task 26963 */
        {0x3dcea, 0xfc7e6480, 0xff5ba620, "e4s11"}, /* task 26422, beyond */
        {0x3c578, 0xf82c7260, 0x02e3f3c0, "e4s12"}, /* task 26904, beyond */
        {0x3df43, 0xe84ca640, 0xfbe65fa0, "e4s13"}, /* task 26393, beyond */
        {0x3dcc5, 0xdd900000, 0xfdc00000, "e4s14"}, /* task 26666, beyond */
        {0x3c0bc, 0x8fb27ca0, 0x11b34fe0, "e4s16"}, /* task 34056, beyond */
        {0x3ea38, 0xfffee5e0, 0x0001e020, "e5s2"}, /* task 35849 */
        {0x3ef9e, 0x0002ecc0, 0x0002aaa0, "e5s3"}, /* task 33976 */
        {0x3e3a4, 0x411fbec0, 0xebd01420, "e5s15"}, /* task 26619, beyond */
        {0x3f70e, 0xffff8260, 0x00009260, "e6s0"}, /* task 38951 */
        {0x3f1dc, 0x000c5f20, 0xfffee3c0, "e6s4"}, /* task 39167 */
        {0x3f92d, 0x0000b780, 0x00005bc0, "e7s0"}, /* task 31662 */
        {0x3f9fa, 0xfffeb500, 0x00002f40, "e7s1"}, /* task 32786 */
        {0x3f8ec, 0x011fff80, 0xfeb00060, "e7s10"}, /* task 19090 */
    };
    static const char *const memories[] = {"cross-log0", "cross-log4-m1", "far"};
    static const char *const starts13[] = {"start-log0", "start-log4-m1"};
    for (unsigned right = 0; right < 2; right++) {
        const unsigned count = right ? sizeof rightSlopes / sizeof rightSlopes[0] : sizeof slopes / sizeof slopes[0];
        for (unsigned g = 0; g < count; g++)
            for (unsigned m = 0; m < 3; m++) {
                const int z = right ? rightSlopes[g].z : slopes[g].z;
                const uint32_t dzdx = right ? rightSlopes[g].dzdx : slopes[g].dzdx;
                const uint32_t dzdy = right ? rightSlopes[g].dzdy : slopes[g].dzdy;
                int64_t at = (int64_t)z +
                             ((right ? -6 : 6) * (int64_t)(int32_t)dzdx + 3 * (int64_t)(int32_t)dzdy) / 8192;
                if (at < 0 || at > 0x3fffe)
                    at = (int64_t)z + ((right ? -2 : 2) * (int64_t)(int32_t)dzdx + (int64_t)(int32_t)dzdy) / 8192;
                const int start = at < 0 || at > 0x3fffe;
                if (start) at = z;
                snprintf(name, sizeof name, "open-decalci13-z%s%s-%s", right ? "rm" : "",
                         right ? rightSlopes[g].tag : slopes[g].tag, start && m < 2 ? starts13[m] : memories[m]);
                k = dci13(name);
                k->geometry = right;
                k->z = (uint32_t)z;
                k->dzdx = dzdx;
                k->dzdy = dzdy;
                k->depth = m == 2 ? 0xfffc : (uint16_t)(packed((unsigned)at) | (m ? 1 : 0));
                if (m == 1) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
    }
    /* A triangle that crosses each exponent boundary that game triangles cross by their drawn pixels (1/2 to 6/7),
       along x (64 depth units a pixel, so dz 16), at the boundary at x 10, over memory at the boundary: stored dz log 0
       over full memory, 4 over partly covered memory. */
    static const unsigned boundaries[] = {0x30000, 0x38000, 0x3c000, 0x3e000, 0x3f000, 0x3f800};
    for (unsigned b = 0; b < sizeof boundaries / sizeof boundaries[0]; b++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "open-decalci13-zb%05x-log%u", boundaries[b], 4 * m);
            k = dci13(name);
            k->z = boundaries[b] - 6 * 64;
            k->dzdx = 64u << 13;
            k->depth = (uint16_t)(packed(boundaries[b]) | m);
            if (m) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    k = dci13("open-decalci13-k5-42"); /* K5 of 16 game triangles; the mode does not read it */
    k->k5 = 42;
    /* The decal window of a flat triangle at the stored dz logs 1, 2, 3 and 6, which game memory holds as well (of
       the game triangles with no pixel over the far plane, 59,370 read memory with log 1, 40,310 with log 2, 34,534
       with log 3 and 11,852 with log 6): at the game depth 0x3da94 (exponent 4,
       stored step 4), memory at each edge of the window (8 times the stored dz) and
       one stored step outside it. The log is the low two bits of the depth word times
       4 plus the delta bits. Added after the cases above, so their seeds stay. */
    static const unsigned moreLogs[] = {1, 2, 3, 6};
    for (unsigned g = 0; g < sizeof moreLogs / sizeof moreLogs[0]; g++) {
        const unsigned log = moreLogs[g];
        const int window = 8 << log;
        const int offsets[] = {-window - 4, -window, window, window + 4};
        for (unsigned o = 0; o < 4; o++) {
            snprintf(name, sizeof name, "open-decalci13-e4-log%u-o%d", log, offsets[o]);
            k = dci13(name);
            k->z = 0x3da94;
            k->depth = (uint16_t)(packed((unsigned)((int)k->z + offsets[o])) | (log >> 2));
            k->delta = (uint8_t)(log & 3);
        }
    }
    /* The game's extreme texel steps: for each step word, the game triangle with its smallest and the one with its
       largest value (six triangles: dS/dx and dT/dx reach -32,768 and 32,767, dS/dy -13,866 and 14,062, dT/dy
       -10,745 and 27,141), with its four steps and its W, on its own major (task 26,571 left-major, the others
       right-major). */
    static const struct { unsigned task; uint32_t dsdx, dtdx, dsdy, dtdy, w; unsigned right; } extremes[] = {
        {34056, 0x7fff781d, 0x48347553, 0xdb6a915a, 0xf496ba41, 0x73f472d2, 1},
        {26571, 0x80004ce1, 0x8000966d, 0x20b76fa6, 0x40056001, 0x34b1969c, 0},
        {26032, 0x425d9f0a, 0x7fff80d6, 0x082da6e3, 0x11861c79, 0x2d717ff6, 1},
        {26619, 0x8000b1c1, 0x8000d70d, 0x36eec910, 0x6a0595f9, 0xd1be9c82, 1},
        {23057, 0xa6c3d566, 0xdd2fc76e, 0xc9d60e63, 0xeadf10de, 0x47b250e1, 1},
        {21337, 0x53ec7ffe, 0x5d18fffe, 0xda2a8000, 0xd6078000, 0x3b72091b, 1},
    };
    for (unsigned g = 0; g < sizeof extremes / sizeof extremes[0]; g++) {
        snprintf(name, sizeof name, "open-decalci13-xstep-%u", extremes[g].task);
        k = dci13(name);
        k->dsdx = (int32_t)extremes[g].dsdx;
        k->dtdx = (int32_t)extremes[g].dtdx;
        k->dsdy = (int32_t)extremes[g].dsdy;
        k->dtdy = (int32_t)extremes[g].dtdy;
        k->w = (int32_t)extremes[g].w;
        k->geometry = extremes[g].right;
    }
    for (unsigned i = first; i < caseCount; i++)
        if (!strstr(cases[i].name, "-seed")) cases[i].seed = 0x8600 + (i - first);
}

/* Noise RGB dither with alpha dither off in two cycles. The one-cycle form takes one generator draw per clocked
   pixel, for RGB only (rgbNoiseCases). A two-cycle noisy draw also clocks one trailing pixel per span. These cases
   measure what that pixel and each clocked pixel draw when only RGB is noisy. The combiner is the one of the segment
   12 mode 182cbf 0c184dd8 / 30b5ff fffffe38: PRIMITIVE * TEXEL0, alpha PRIMITIVE * TEXEL1 (the next tile), then
   COMBINED. Three othermode low words: that mode's antialiased decal depth with image read, opaque depth without
   image read or antialiasing, and translucent depth with full coverage and image read. Each form over the 28
   geometries of packet() (both majors, the slivers, the cut rows, the four scissors and their corners), sixteen
   seeds (each with its own geometry and primitive alpha), memory coverage 0 to 7, texel alphas 0 and 0xff, and a
   prior noisy triangle on either side: one with noise in both paths (182caf) and one without noise (182c3f). The
   hash holds the noise state after the draw. No gate row opens these modes, so every case draws through the
   development gate. Beyond the game: the game draws this combiner only in the segment 12 mode (low word 0c184dd8,
   primitive b0b0b0 with alpha 20 to 255; the development surveys of the 13 segment references). The low words
   0c192230 and 0c184a50, the primitive c8641e and the alpha 16 of the first seed case are the port's, to measure the
   dither form. The cases that cross three or four scissor edges, which no game triangle does, are named -beyond. */
static Case *noise2rgb(const char *name, unsigned form) {
    static const uint32_t lows[3] = {0x0c184dd8, 0x0c192230, 0x0c184a50};
    Case *k = addRaw(name, 0x182cbf, lows[form], 0x30b5ff, 0xfffffe38);
    k->primitive = form == 1 ? 0xc8641eff : 0xc8641e80;
    if (form == 0) k->depth = packed(k->z);
    k->development = 1;
    return k;
}

static void noise2rgbCases(void) {
    static const char *const forms[3] = {"aadecal", "opa", "xlu"};
    static const uint32_t seeds[] = {3, 0, 1, 2, 0x7fffffff, 0x80000000, 0xffffffff, 0x12345678,
                                     0x0001b5e3, 0x9e3779b9, 0x00010000, 0x0000ffff, 0xdeadbeef, 0x31415926,
                                     0x5a5a5a5a, 0xa5a5a5a5};
    static const uint32_t priors[2] = {0x182caf, 0x182c3f};
    char name[48];
    const unsigned first = caseCount;
    Case *k;
    for (unsigned f = 0; f < 3; f++)
        for (unsigned g = 0; g < 24; g++) {
            snprintf(name, sizeof name, "noise2rgb-%s-g%u%s", forms[f], g, g >= 22 ? "-beyond" : "");
            k = noise2rgb(name, f);
            k->geometry = g;
        }
    for (unsigned i = 0; i < sizeof seeds / sizeof seeds[0]; i++) {
        snprintf(name, sizeof name, "noise2rgb-aadecal-seed%u%s", i, (5 * i) % 24 >= 22 ? "-beyond" : "");
        k = noise2rgb(name, 0);
        k->seed = seeds[i];
        k->geometry = (5 * i) % 24;
        k->primitive = 0xc8641e00 | (0x10 + 15 * i);
    }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "noise2rgb-aadecal-cvg%u", memory);
        k = noise2rgb(name, 0);
        k->color = (uint16_t)(0x7bde | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
        k->geometry = memory % 3;
    }
    for (unsigned f = 0; f < 3; f += 2)
        for (unsigned a = 0; a < 2; a++) {
            snprintf(name, sizeof name, "noise2rgb-%s-t1a%u", forms[f], a ? 255 : 0);
            k = noise2rgb(name, f);
            k->texels[1] = (uint16_t)(0x5a54 | a);
            k->geometry = 2 * a;
        }
    /* A prior triangle in another two-cycle othermode high word: before this mode (the case's triangle starts from the
       word that the prior one leaves), and after it (the prior one is this mode, and the case's triangle reads the
       word that it leaves). */
    for (unsigned f = 0; f < 3; f += 2)
        for (unsigned p = 0; p < 2; p++)
            for (unsigned after = 0; after < 2; after++)
                for (unsigned g = 0; g < 3; g++) {
                    snprintf(name, sizeof name, "noise2rgb-%s-%s%06x-g%u", forms[f], after ? "then" : "after",
                             (unsigned)priors[p], g);
                    k = noise2rgb(name, f);
                    k->geometry = g;
                    k->priorGeometry = (g + 1) % 3;
                    if (after) {
                        k->priorHigh = 0x182cbf;
                        k->modeHigh = priors[p];
                    } else {
                        k->priorHigh = priors[p];
                    }
                }
    /* The corner geometries of packet() (bottom and left, bottom and right, top and right, and all four edges), added
       after the others so that no earlier seed moves. */
    for (unsigned f = 0; f < 3; f++)
        for (unsigned g = 24; g < 28; g++) {
            snprintf(name, sizeof name, "noise2rgb-%s-g%u%s", forms[f], g, g == 27 ? "-beyond" : "");
            k = noise2rgb(name, f);
            k->geometry = g;
        }
    for (unsigned i = first; i < caseCount; i++)
        if (!strstr(cases[i].name, "-seed")) cases[i].seed = 0x8800 + (i - first);
}

/* Segment 12: picture task 23,195 stops at "triangle cycle or combiner" in the mode 182cbf 0c184dd8 /
   30b5ff fffffe38, and the trap-on replay then reads a stale z row. PRIMITIVE * TEXEL0, alpha PRIMITIVE *
   TEXEL1 (the next tile, as LOD is off), then COMBINED; the pass blend, then the alpha blend with FORCE_BL;
   antialiased decal depth with a compare and no update, wrap coverage, colour on coverage, image read; two
   cycles, perspective, the bilinear filter, noise RGB dither and no alpha dither (the rule of noise2rgbCases).
   A development survey found 6,634 triangles in 387 tasks from 23,195 to 24,031, all the full packet (cf) with
   the level field 0 over tile 0, all with the scissor (2, 0, 290, 216). The development surveys of the 13
   segment references log the mode only in segment 12. The tiles are the RGBA16 and I4 pairs of the layouts
   s12tri32 (5,210 triangles) and s12tri16 (1,424). The primitive is b0b0b0 with alpha 20 to 250 in steps of 10,
   or 255 (5,284). The environment, fog, blend colour and shade are not read. Each case is built by seg12tri()
   with the game's registers and memory at the triangle's own depth, unless it sets another. The cases:
   - S and T starts across both tiles and past the clamp edges, to both ends of the game's starts, on both pairs and
     both majors
   - the game's primitive alphas, on both majors
   - empty and partly covered memory, memory colours with the stored dz bits, memory coverage 0 to 7
   - the right-major triangle, each scissor edge, and the two edges of each corner (the game's triangles cross one
     edge, or two at a corner). Two cases cross three edges, which no game triangle does (named -beyond)
   - texel steps from 1/4 to 4 texels a pixel on both majors, negative steps and the cross-axis steps, and the steps
     of game triangles near 8 and 16 texels a pixel
   - flat texture W at both ends of the game's range
   - sixteen noise seeds
   - the decal window at each exponent of the game's pixels (1 to 6): memory at each edge of the window and one stored
     step outside it, for the stored dz logs 0, 4 and 6, and 8 at exponents 1 to 4
   - the depth words of game triangles, left-major and right-major, at each exponent and slope size of the game's, over
     memory that the triangle crosses (stored dz log 0 over empty memory, 4 over partly covered memory)
   - a triangle that crosses each exponent boundary that the game's drawn pixels cross, over memory at the boundary
   Last in build(), so no earlier case has a new predecessor. */
static Case *seg12tri(const char *name, unsigned layout) {
    Case *k = addRaw(name, 0x182cbf, 0x0c184dd8, 0x30b5ff, 0xfffffe38);
    const double s0 = layouts[layout].originS, t0 = layouts[layout].originT;
    k->layout = layout + 1;
    k->primitive = 0xb0b0b0ff;
    k->environment = 0x00000000;
    k->fog = 0x000000ff;
    k->blend = 0x00000020;
    k->k5 = 0xff;
    k->z = 0x38611; /* a game depth at exponent 3 */
    k->depth = packed(k->z);
    k->w = 0x40000000;
    k->s = (int32_t)((s0 + 3.7) * 1048576.0);
    k->t = (int32_t)((t0 + 5.2) * 1048576.0);
    k->dsdx = 0x90000;
    k->dtdy = 0x130000;
    return k;
}

static void seg12TriCases(void) {
    static const unsigned pairs[2] = {S12TRI32_LAYOUT, S12TRI16_LAYOUT};
    static const char *const pairNames[2] = {"p32", "p16"};
    /* The game's S starts run from -20.8 to 41.7 texels past the tile's origin (256.0 in the game, the layout's origin
       here), its T starts from -31.2 to 60.9. */
    static const double starts[2][2][8] = {{{-20.8, -3.3, 0.2, 7.6, 15.4, 24.2, 31.8, 41.7},
                                            {-31.2, -3.3, 0.2, 7.6, 15.4, 24.2, 31.8, 60.9}},
                                           {{-20.8, -3.3, 0.2, 5.6, 11.4, 15.8, 24.2, 41.7},
                                            {-31.2, -3.3, 0.2, 5.6, 11.4, 15.8, 24.2, 60.9}}};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const unsigned geometries[] = {1, 2, 3, 19, 20, 21, 24, 25, 26, 22, 23};
    static const char *const geometryNames[] = {"rightmajor", "right", "left", "bottom", "top", "topleft",
                                                "bottomleft", "bottomright", "topright", "topbottomleft-beyond",
                                                "topbottomright-beyond"};
    static const uint32_t seeds[] = {3, 0, 1, 2, 0x7fffffff, 0x80000000, 0xffffffff, 0x12345678,
                                     0x0001b5e3, 0x9e3779b9, 0x00010000, 0x0000ffff, 0xdeadbeef, 0x31415926,
                                     0x5a5a5a5a, 0xa5a5a5a5};
    char name[64];
    Case *k;
    const unsigned first = caseCount;
    for (unsigned p = 0; p < 2; p++) {
        const double s0 = layouts[pairs[p]].originS, t0 = layouts[pairs[p]].originT;
        for (unsigned major = 0; major < 2; major++)
            for (unsigned axis = 0; axis < 2; axis++)
                for (unsigned i = 0; i < 8; i++) {
                    snprintf(name, sizeof name, "open-seg12tri-%s%s-%c%d", pairNames[p], major ? "-rm" : "",
                             axis ? 't' : 's', (int)(starts[p][axis][i] * 10));
                    k = seg12tri(name, pairs[p]);
                    k->geometry = major;
                    int32_t start = (int32_t)((starts[p][axis][i] + (axis ? t0 : s0)) * 1048576.0);
                    int32_t other = (int32_t)((5.3 + (axis ? s0 : t0)) * 1048576.0);
                    k->s = axis ? other : start;
                    k->t = axis ? start : other;
                    k->dsdx = axis ? 0x40000 : 0x100000;
                    k->dtdy = axis ? 0x100000 : 0x40000;
                }
        for (unsigned g = 0; g < sizeof geometries / sizeof geometries[0]; g++) {
            snprintf(name, sizeof name, "open-seg12tri-%s-%s", pairNames[p], geometryNames[g]);
            k = seg12tri(name, pairs[p]);
            k->geometry = geometries[g];
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    /* The game's primitive alphas over a memory colour, left-major and right-major. */
    for (unsigned major = 0; major < 2; major++)
        for (unsigned a = 20; a <= 260; a += 10) {
            const unsigned alpha = a > 250 ? 255 : a;
            snprintf(name, sizeof name, "open-seg12tri-%sa%u", major ? "rm-" : "", alpha);
            k = seg12tri(name, S12TRI32_LAYOUT);
            k->primitive = 0xb0b0b000 | alpha;
            k->color = 0x7bdf;
            k->geometry = major;
        }
    for (unsigned covered = 0; covered < 2; covered++) {
        snprintf(name, sizeof name, "open-seg12tri-m%u", covered);
        k = seg12tri(name, S12TRI32_LAYOUT);
        k->primitive = 0xb0b0b080;
        if (covered) {
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-seg12tri-mem%u", c);
        k = seg12tri(name, S12TRI32_LAYOUT);
        k->primitive = 0xb0b0b0a0;
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "open-seg12tri-cvg%u", memory);
        k = seg12tri(name, S12TRI32_LAYOUT);
        k->primitive = 0xb0b0b0c8;
        k->color = (uint16_t)(0xa52c | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
        k->geometry = memory & 1;
    }
    /* Texel steps: 1/4 to 4 texels a pixel on both axes, negative steps, and the cross-axis steps (T along x, S
       along y), each sign. */
    static const int32_t steps[] = {0x40000, 0x80000, 0x100000, 0x180000, 0x200000, 0x400000};
    for (unsigned g = 0; g < sizeof steps / sizeof steps[0]; g++) {
        snprintf(name, sizeof name, "open-seg12tri-step%u", g);
        k = seg12tri(name, S12TRI32_LAYOUT);
        k->dsdx = k->dtdy = steps[g];
    }
    static const int32_t crosses[][4] = {{-0x100000, -0x180000, 0, 0}, {0x80000, 0x80000, 0x60000, 0},
                                         {0x80000, 0x80000, -0x60000, 0}, {0x80000, 0x80000, 0, 0x70000},
                                         {0x80000, 0x80000, 0, -0x70000}, {-0xc0000, 0x100000, 0x50000, -0x50000}};
    for (unsigned g = 0; g < sizeof crosses / sizeof crosses[0]; g++)
        for (unsigned major = 0; major < 2; major++) {
            snprintf(name, sizeof name, "open-seg12tri-%sxstep%u", major ? "rm-" : "", g);
            k = seg12tri(name, S12TRI32_LAYOUT);
            k->geometry = major;
            k->s = (int32_t)((layouts[S12TRI32_LAYOUT].originS + 16.3) * 1048576.0);
            k->t = (int32_t)((layouts[S12TRI32_LAYOUT].originT + 16.7) * 1048576.0);
            k->dsdx = crosses[g][0];
            k->dtdy = crosses[g][1];
            k->dtdx = crosses[g][2];
            k->dsdy = crosses[g][3];
        }
    /* Flat texture W: the game's W at the start vertex runs from 12,326 to 18,414 (0x3026 to 0x47ee). */
    static const int32_t ws[] = {0x30260000, 0x38000000, 0x47ee0000};
    for (unsigned i = 0; i < sizeof ws / sizeof ws[0]; i++) {
        snprintf(name, sizeof name, "open-seg12tri-w%04x", (unsigned)(uint16_t)(ws[i] >> 16));
        k = seg12tri(name, S12TRI32_LAYOUT);
        k->w = ws[i];
        k->dsdx = 0x100000;
        k->dtdy = 0x180000;
    }
    /* Sixteen noise seeds, each with its own geometry and primitive alpha. */
    for (unsigned i = 0; i < sizeof seeds / sizeof seeds[0]; i++) {
        snprintf(name, sizeof name, "open-seg12tri-seed%u%s", i, (5 * i) % 24 >= 22 ? "-beyond" : "");
        k = seg12tri(name, i & 1 ? S12TRI16_LAYOUT : S12TRI32_LAYOUT);
        k->seed = seeds[i];
        k->geometry = (5 * i) % 24;
        k->primitive = 0xb0b0b000 | (20 + 10 * (i % 24));
    }
    /* The decal window of a flat triangle at each exponent of the game's pixels (1 to 6): memory at each edge of the
       window and one stored step outside it, for the stored dz logs 0 and 4 (the low depth bits 0 and 1). Below
       exponent 3 the window is 8 times the larger of the doubled stored dz and 16 >> exponent; from exponent 3 it is 8
       times the stored dz (port_rasterDepthTolerance). The step of the stored depth is 32 at exponent 1, 16 at 2, 8 at
       3, 4 at 4, 2 at 5 and 1 at 6. */
    static const struct { unsigned e, z, quantum; } flats[] = {
        {1, 0x2d000, 32}, {2, 0x34000, 16}, {3, 0x3a000, 8}, {4, 0x3d000, 4}, {5, 0x3e800, 2}, {6, 0x3f400, 1},
    };
    for (unsigned f = 0; f < sizeof flats / sizeof flats[0]; f++)
        for (unsigned log = 0; log <= 4; log += 4) {
            const unsigned e = flats[f].e, stored = log ? 32 : 2;
            const unsigned floor = e < 3 ? 16u >> e : 0;
            const int window = 8 * (int)(e < 3 ? (stored > floor ? stored : floor) : stored / 2);
            const int offsets[] = {-window - (int)flats[f].quantum, -window, window, window + (int)flats[f].quantum};
            for (unsigned o = 0; o < 4; o++) {
                snprintf(name, sizeof name, "open-seg12tri-e%u-log%u-o%d", e, log, offsets[o]);
                k = seg12tri(name, S12TRI32_LAYOUT);
                k->z = flats[f].z;
                k->depth = (uint16_t)(packed((unsigned)((int)k->z + offsets[o])) | (log >> 2));
            }
        }
    /* The depth words of game triangles (slopes[0] from the left-major game triangles, bit 23 of
       word 0 set, drawn on the left-major case triangle; slopes[1] from the right-major ones, on geometry 1): the
       most common at each exponent of the game's, and others so that each bit length of the sum of the integer slopes
       that the game uses has a case. Over memory that the triangle crosses (its depth at x 10, y 3 on the left-major
       triangle, x 18, y 3 on the right-major one), with the stored dz log 0 over empty memory and 4 over partly
       covered memory. The slopes marked beyond leave the game's depth range (180,578 to 259,695) on the case
       triangle, which is larger than the game's triangles of these slopes. They keep the game's words, cross memory
       at x 6 or 22, y 1, and their start moves so that this pixel has the game's start depth. */
    static const struct { int z; uint32_t dzdx, dzdy; const char *tag; } slopes[2][18] = {
        {{0x2e1a5, 0xffe5b9e0, 0xffef85c0, "e1s6"}, {0x2cb09, 0x01002a60, 0x010e5ea0, "e1s10"},
         {0x35f3c, 0x00068a40, 0x0000f1c0, "e2s3"}, {0x33c6b, 0xffefb520, 0xffec87a0, "e2s6"},
         {0x36a71, 0x02a28ec0, 0x02924da0, "e2s11beyond"}, {0x36a4d, 0x04100680, 0x04100680, "e2s12beyond"},
         {0x36922, 0x0ece01c0, 0x0ea17be0, "e2s13beyond"}, {0x334d8, 0xe9c552e0, 0xe85d15c0, "e2s14beyond"},
         {0x329ca, 0x2fd5a900, 0x2cc5a3a0, "e2s15beyond"}, {0x38671, 0x00033cc0, 0x00122ea0, "e3s5"},
         {0x38611, 0x002086c0, 0xfff0d060, "e3s6"}, {0x3a4ba, 0xffe80ba0, 0x00301740, "e3s7"},
         {0x384f6, 0x00514ac0, 0xff96c760, "e3s8"}, {0x39169, 0x00a51140, 0x00a960a0, "e3s9"},
         {0x3c6f6, 0xfffd5360, 0x0007e740, "e4s4"}, {0x3f514, 0x00000000, 0x00000000, "e6s0"},
         {0x3f507, 0xfffed1e0, 0xffff68e0, "e6s1"}, {0x3f5ca, 0x00038e20, 0x00000000, "e6s2beyond"}},
        {{0x2d54b, 0xffe0caa0, 0xffeaf620, "e1s6"}, {0x35b0c, 0x000672e0, 0x000078a0, "e2s3"},
         {0x3530d, 0x00095620, 0xfffcffc0, "e2s4"}, {0x357a8, 0x00228ba0, 0xffeeb5e0, "e2s6"},
         {0x372d4, 0xffdeae80, 0x003b3280, "e2s7"}, {0x37447, 0x0351d5e0, 0x0344a3a0, "e2s11beyond"},
         {0x3449d, 0x046c2780, 0x046e5620, "e2s12beyond"}, {0x379ad, 0x084b57e0, 0x0883d0c0, "e2s13beyond"},
         {0x31d34, 0xed957ba0, 0xed3247c0, "e2s14beyond"}, {0x36e44, 0xdc503d20, 0xd6c046a0, "e2s15beyond"},
         {0x3994f, 0x00219a60, 0xfff1f700, "e3s6"}, {0x38e0e, 0x00523920, 0xff94d280, "e3s8"},
         {0x3976b, 0x00a76c60, 0x00aa14a0, "e3s9"}, {0x39013, 0x01385c80, 0x0156f400, "e3s10"},
         {0x3c04c, 0x000d3780, 0xfff7f460, "e4s5"}, {0x3f598, 0x00000000, 0x00000000, "e6s0"},
         {0x3f509, 0xfffe0f80, 0xfffeb500, "e6s2"}, {0, 0, 0, NULL}},
    };
    for (unsigned major = 0; major < 2; major++)
        for (unsigned g = 0; g < 18 && slopes[major][g].tag; g++)
            for (unsigned m = 0; m < 2; m++) {
                const int beyond = strstr(slopes[major][g].tag, "beyond") != NULL;
                const int dx = (major ? -1 : 1) * (beyond ? 2 : 6), dy = beyond ? 1 : 3;
                const int64_t offset = (dx * (int64_t)(int32_t)slopes[major][g].dzdx +
                                        dy * (int64_t)(int32_t)slopes[major][g].dzdy) / 8192;
                int64_t at = (int64_t)slopes[major][g].z + offset;
                /* A beyond slope whose start, moved back by the slope, would leave 0 to 0x3ffff keeps the game's start
                   and has memory at that depth (named -start-). */
                const int start = beyond && (slopes[major][g].z - offset < 0 || slopes[major][g].z - offset > 0x3ffff);
                snprintf(name, sizeof name, "open-seg12tri-z%s%s-%s-%s", major ? "rm-" : "", slopes[major][g].tag,
                         start ? "start" : "cross", m ? "log4-m1" : "log0");
                k = seg12tri(name, S12TRI32_LAYOUT);
                k->geometry = major;
                k->z = (uint32_t)slopes[major][g].z;
                k->dzdx = slopes[major][g].dzdx;
                k->dzdy = slopes[major][g].dzdy;
                if (beyond) {
                    /* The game's start depth at the crossed pixel (2 pixels along x and 1 along y from the start), and
                       the start moved back by the slope: the plane leaves the depth range only away from that pixel. */
                    at = slopes[major][g].z;
                    if (!start) k->z = (uint32_t)(slopes[major][g].z - offset);
                }
                k->depth = (uint16_t)(packed((unsigned)at) | (m ? 1 : 0));
                if (m) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
    /* A triangle that crosses each exponent boundary that the game's drawn pixels cross (1/2 to 5/6: the game's pixel
       depths run from 180,578 to 259,695, so its corners at exponents 0 and 7 draw no pixel there), along x at 32
       depth units a pixel, with the boundary at x 10 (left-major) or 18 (right-major), over memory at the boundary with the
       stored dz log 4 (partly covered memory). */
    static const unsigned boundaries[] = {0x30000, 0x38000, 0x3c000, 0x3e000, 0x3f000};
    for (unsigned b = 0; b < sizeof boundaries / sizeof boundaries[0]; b++)
        for (unsigned major = 0; major < 2; major++) {
            snprintf(name, sizeof name, "open-seg12tri-%szb%u%u", major ? "rm-" : "", b + 1, b + 2);
            k = seg12tri(name, S12TRI32_LAYOUT);
            k->geometry = major;
            k->z = major ? boundaries[b] + 6 * 32 : boundaries[b] - 6 * 32;
            k->dzdx = 32u << 13;
            k->depth = (uint16_t)(packed(boundaries[b]) | 1);
            k->coverage = 1;
            k->color &= ~1u;
        }
    /* The decal window over the stored dz logs above 4, which most of the game's memory under this mode has (log 5 to
       15 in 849,427 of 1,190,250 read pixels, 517,060 at log 6): log 6 (depth low bits 1, hidden bits 2) at each
       exponent of the game's pixels, and log 8 (low bits 2, hidden bits 0) at exponents 1 to 4, where the window and
       one stored step stay in the exponent. Memory at each edge of the window and one stored step outside it. */
    static const struct { unsigned log, e, z, quantum; } highLogs[] = {
        {6, 1, 0x2d000, 32}, {6, 2, 0x34000, 16}, {6, 3, 0x3a000, 8}, {6, 4, 0x3d000, 4}, {6, 5, 0x3e800, 2},
        {6, 6, 0x3f400, 1}, {8, 1, 0x2d000, 32}, {8, 2, 0x34000, 16}, {8, 3, 0x3a000, 8}, {8, 4, 0x3d000, 4},
    };
    for (unsigned f = 0; f < sizeof highLogs / sizeof highLogs[0]; f++) {
        const unsigned e = highLogs[f].e, delta = port_rasterDepthTolerance((unsigned)e << 13, highLogs[f].log, 0) / 8;
        const int window = 8 * (int)delta;
        const int offsets[] = {-window - (int)highLogs[f].quantum, -window, window, window + (int)highLogs[f].quantum};
        for (unsigned o = 0; o < 4; o++) {
            snprintf(name, sizeof name, "open-seg12tri-e%u-log%u-o%d", e, highLogs[f].log, offsets[o]);
            k = seg12tri(name, S12TRI32_LAYOUT);
            k->z = highLogs[f].z;
            k->depth = (uint16_t)(packed((unsigned)((int)k->z + offsets[o])) | (highLogs[f].log >> 2));
            k->delta = (uint8_t)(highLogs[f].log & 3);
        }
    }
    /* Texel steps past 4 texels a pixel (1,739 of the game's 6,629 triangles with a positive W):
       the four steps of game triangles near 8 and 16 texels a pixel at their start vertex, each on its own major
       (tasks 23,360 and 23,217 left-major, 23,250 and 23,216 right-major), and the step cases above right-major. */
    static const struct { unsigned major, task; double dsdx, dtdx, dsdy, dtdy; } gameSteps[] = {
        {0, 23360, 7.662, 7.534, -7.099, -2.167}, {1, 23250, -5.051, 6.833, -4.559, 7.982},
        {0, 23217, 16.394, 11.595, -10.619, -5.323}, {1, 23216, 16.143, 11.527, -10.452, -5.277},
    };
    for (unsigned g = 0; g < sizeof gameSteps / sizeof gameSteps[0]; g++)
        for (unsigned p = 0; p < 2; p++) {
            snprintf(name, sizeof name, "open-seg12tri-%s%sstep-t%u", p ? "p16-" : "", gameSteps[g].major ? "rm-" : "",
                     gameSteps[g].task);
            k = seg12tri(name, p ? S12TRI16_LAYOUT : S12TRI32_LAYOUT);
            k->geometry = gameSteps[g].major;
            k->dsdx = (int32_t)(gameSteps[g].dsdx * 1048576.0);
            k->dtdx = (int32_t)(gameSteps[g].dtdx * 1048576.0);
            k->dsdy = (int32_t)(gameSteps[g].dsdy * 1048576.0);
            k->dtdy = (int32_t)(gameSteps[g].dtdy * 1048576.0);
        }
    for (unsigned g = 0; g < sizeof steps / sizeof steps[0]; g++) {
        snprintf(name, sizeof name, "open-seg12tri-rm-step%u", g);
        k = seg12tri(name, S12TRI32_LAYOUT);
        k->geometry = 1;
        k->dsdx = k->dtdy = steps[g];
    }
    for (unsigned i = first; i < caseCount; i++)
        if (!strstr(cases[i].name, "-seed")) cases[i].seed = 0x8a00 + (i - first);
}

/* Segment 12: with the rect12 pair and the seg12tri row open, picture task 23,203 stops at "triangle
   cycle or combiner" in 182c0f 0c184b50 / 1235ff fffffe38. TEXEL0 * SHADE, alpha PRIMITIVE * TEXEL1 (the
   next tile, as LOD is off), then COMBINED; the pass blend, then the alpha blend with FORCE_BL;
   translucent depth with a compare and no update, coverage save, no antialiasing, image read; two cycles,
   perspective, the bilinear filter, magic-square RGB dither and pattern alpha dither. A development survey
   found 255 triangles in 102 tasks from 23,199 to 24,004, all the full packet (cf) with the level field 0
   over tile 0, the scissor (2, 0, 290, 216) and the tile pair of the layout s12m3. The development surveys
   of the 13 segment references log the mode only in segment 12. The game's registers: primitive black with
   alpha 255 or one of 13 multiples of 17 from 17 to 221, environment 0, fog 000000ff, blend colour
   00000020, K5 255, and the flat shade 180.5 on each colour channel with alpha 255.5 on every triangle. No
   game triangle is flat: dz/dy is never 0. Each case is built by seg12m3() with these registers, the
   game's texel steps of one triangle, the start depth and depth gradients of the game triangle of task
   23,785 on the case's major, and memory farther than every pixel, unless it sets another. The cases:
   - S and T starts to both ends of the game's, both majors
   - the game's primitive alphas, both majors (the pattern alpha dither on alphas below and at 255)
   - empty and partly covered memory, memory colours with stored dz bits, memory coverage 0 to 7 (kept by the save)
   - the right-major triangle, and the left-major triangle across the game's sets of scissor edges
   - the texel steps of a game triangle of each sign pattern of the game's (negative and cross-axis steps), both majors
   - flat texture W at both ends of the game's range
   - memory one stored step nearer, at, and one step farther than the depth at a pixel inside a triangle at each
     exponent of the game's pixels (1, 2, 3, 6), with the depth gradient of a game triangle at that exponent, and
     memory at the exponents 1, 4 and 5 of the game's memory
   - the depth words of a game triangle of each major, start exponent and slope size of the game's, over memory that
     the triangle crosses
   - a triangle that crosses each exponent boundary of the game's (1/2, 2/3), over memory at the boundary and farther
   - the stored dz logs of the game's memory that no case above has (1, 2, 3, 6, 7, 9, 11, 13)
   - the right-major triangle across the game's sets of scissor edges (geometries 28 to 33)
   Last in build(), so no earlier case has a new predecessor. */
/* The depth gradient words (dz/dx, and dz/dy as the major edge of a case is vertical) of game triangles, one on each
   major for each exponent of the game's start depths: tasks 23,202 (exponent 1), 23,242 (2, right-major), 23,785 (3),
   23,366 (6, right-major), and the left-major triangles of the slope cases below at exponents 2 and 6. */
static const struct { uint32_t dzdx, dzdy; } seg12m3Gradients[8][2] = {
    [1] = {{0x00012ac0, 0x000b0700}, {0x00011c20, 0x000b0a00}},
    [2] = {{0x00006c20, 0x0006ed20}, {0x00008f40, 0x0003d020}},
    [3] = {{0x00003840, 0x00061ec0}, {0x00002440, 0x00061de0}},
    [6] = {{0x0000af20, 0x0000af20}, {0xffffa820, 0x000057c0}},
};

/* The depth of a case triangle at x 10, y 3 (left-major) or x 18, y 3 (right-major), inside every geometry. */
static unsigned seg12m3At(const Case *k, unsigned major) {
    return (unsigned)((int64_t)k->z + ((major ? -6 : 6) * (int64_t)(int32_t)k->dzdx + 3 * (int64_t)(int32_t)k->dzdy) / 8192);
}

static Case *seg12m3(const char *name, unsigned major) {
    Case *k = addRaw(name, 0x182c0f, 0x0c184b50, 0x1235ff, 0xfffffe38);
    k->layout = S12M3_LAYOUT + 1;
    k->geometry = major;
    k->primitive = 0x000000ff;
    k->environment = 0x00000000;
    k->fog = 0x000000ff;
    k->blend = 0x00000020;
    k->k5 = 0xff;
    k->shade = 0xb4b4b4ff;
    k->shadeOffset = 0x8000;
    /* The depth words of the game triangle of task 23,785 on this major (exponent 3), over memory 1,280 farther than
       its start: farther than every pixel of every geometry, so each pixel draws. */
    k->z = 0x3ac98;
    k->dzdx = seg12m3Gradients[3][major].dzdx;
    k->dzdy = seg12m3Gradients[3][major].dzdy;
    k->depth = packed(0x3ac98 + 1280);
    k->s = (int32_t)((layouts[S12M3_LAYOUT].originS + 3.7) * 1048576.0);
    k->t = (int32_t)((layouts[S12M3_LAYOUT].originT - 1.3) * 1048576.0);
    /* The texel steps of task 23,200 (left-major, the most common sign pattern): S along x, T along x, S along y, T
       along y. */
    k->dsdx = 0x0007deca;
    k->dtdx = (int32_t)0xffffab9c;
    k->dsdy = (int32_t)0xfffc767b;
    k->dtdy = (int32_t)0xfffe1a33;
    return k;
}

static void seg12m3Cases(void) {
    char name[48];
    Case *k;
    const unsigned first = caseCount;
    const double s0 = layouts[S12M3_LAYOUT].originS, t0 = layouts[S12M3_LAYOUT].originT;
    /* The game's starts run from -1.2 to 16.0 texels past the origin along S, and from -2.4 to 0.0 along T. */
    static const double starts[2][6] = {{-1.2, 0.3, 4.6, 8.2, 12.7, 16.0}, {-2.4, -1.5, -0.6, 0.0}};
    for (unsigned major = 0; major < 2; major++)
        for (unsigned axis = 0; axis < 2; axis++)
            for (unsigned i = 0; i < (axis ? 4u : 6u); i++) {
                snprintf(name, sizeof name, "open-seg12m3-%s%c%d", major ? "rm-" : "", axis ? 't' : 's',
                         (int)(starts[axis][i] * 10));
                k = seg12m3(name, major);
                if (axis) k->t = (int32_t)((starts[1][i] + t0) * 1048576.0);
                else k->s = (int32_t)((starts[0][i] + s0) * 1048576.0);
            }
    /* The game's primitive alphas over a memory colour, both majors. */
    for (unsigned major = 0; major < 2; major++)
        for (unsigned a = 17; a <= 238; a += 17) {
            const unsigned alpha = a == 238 ? 255 : a;
            snprintf(name, sizeof name, "open-seg12m3-%sa%u", major ? "rm-" : "", alpha);
            k = seg12m3(name, major);
            k->primitive = alpha;
            k->color = 0x7bdf;
        }
    for (unsigned covered = 0; covered < 2; covered++) {
        snprintf(name, sizeof name, "open-seg12m3-m%u", covered);
        k = seg12m3(name, 0);
        k->primitive = 0x00000088;
        if (covered) {
            k->coverage = 1;
            k->color &= ~1u;
        } else {
            k->depth = 0xfffc;
        }
    }
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-seg12m3-mem%u", c);
        k = seg12m3(name, 0);
        k->primitive = 0x000000bb;
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->delta = (uint8_t)(c & 3);
        k->depth |= (uint16_t)(c & 3);
    }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "open-seg12m3-cvg%u", memory);
        k = seg12m3(name, memory & 1);
        k->primitive = 0x000000cc;
        k->color = (uint16_t)(0xa52c | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    /* The right-major triangle, and the game's sets of scissor edges: the top, the top and the right, the left, the
       bottom, the top and the left, the right. */
    static const unsigned geometries[] = {1, 20, 26, 3, 19, 21, 2};
    static const char *const geometryNames[] = {"rightmajor", "top", "topright", "left", "bottom", "topleft", "right"};
    for (unsigned g = 0; g < sizeof geometries / sizeof geometries[0]; g++) {
        snprintf(name, sizeof name, "open-seg12m3-%s", geometryNames[g]);
        k = seg12m3(name, 0);
        k->geometry = geometries[g];
        k->coverage = 1;
        k->color &= ~1u;
    }
    /* The texel steps (S along x, T along x, S along y, T along y) of the first game triangle of each major and sign
       pattern, and of the game triangles with the smallest and largest S step along x (0.21 and 9.1 texels a pixel),
       the smallest T step along x, and the smallest S and T steps along y, on both majors:
       negative and cross-axis steps. The largest T step along x and S and T steps along y are in l1 and l4. */
    static const struct { const char *tag; int32_t dsdx, dtdx, dsdy, dtdy; } steps[] = {
        {"l1", 0x00717503, 0x0009e1f0, 0x0006ac87, 0x005ddcf2}, {"l2", 0x000efb88, 0x00006b81, -0x0003fdc5, 0x0006b8d9},
        {"l3", 0x000ca82c, 0x000029c9, -0x00065742, -0x0000c8f1}, {"l4", 0x007f6d9c, -0x0000999b, 0x0001cccf, 0x00618d6b},
        {"l5", 0x0009db95, -0x00003f55, -0x0003e5da, 0x00016d10}, {"l6", 0x00172b94, 0, -0x0002d493, 0x000439ad},
        {"r1", 0x007fd7b9, 0x000444a9, 0x0003c3a1, 0x00272fa2}, {"r2", 0x000ef596, 0x00007b18, -0x0003fd5f, 0x0006ade0},
        {"r3", 0x000c9a4d, 0x00002c5b, -0x00065299, -0x0000c94e}, {"r4", 0x0009eb69, -0x00004037, -0x0003e92f, 0x00016d32},
        {"r5", 0x00063597, -0x00007e35, -0x0004f024, -0x0000b85d}, {"r6", 0x0006db21, 0, -0x0006b2b5, -0x00037d51},
        {"dsdxmin", 0x00035622, -0x000086cc, -0x000481d8, -0x000394d5},
        {"dsdxmax", 0x0091ad9f, -0x0000a34d, 0x000271fb, 0x002b07f0},
        {"dtdxmin", 0x0018d76a, -0x0000d3d7, -0x00031719, 0x001033ef},
        {"dsdymin", 0x0008326d, 0x00007cd4, -0x000d0fca, -0x0003f724},
        {"dtdymin", 0x0004d811, -0x000029e5, -0x0009c5a9, -0x0006860e},
    };
    for (unsigned g = 0; g < sizeof steps / sizeof steps[0]; g++)
        for (unsigned major = 0; major < 2; major++) {
            snprintf(name, sizeof name, "open-seg12m3-%sstep-%s", major ? "rm-" : "", steps[g].tag);
            k = seg12m3(name, major);
            k->s = (int32_t)((s0 + 6.3) * 1048576.0);
            k->t = (int32_t)((t0 - 0.6) * 1048576.0);
            k->dsdx = steps[g].dsdx;
            k->dtdx = steps[g].dtdx;
            k->dsdy = steps[g].dsdy;
            k->dtdy = steps[g].dtdy;
        }
    /* Flat texture W: the game's W at the start vertex runs from 16,314 to 16,438 (0x3fba to 0x4036). */
    static const int32_t ws[] = {0x3fba0000, 0x40360000};
    for (unsigned i = 0; i < sizeof ws / sizeof ws[0]; i++) {
        snprintf(name, sizeof name, "open-seg12m3-w%04x", (unsigned)(uint16_t)(ws[i] >> 16));
        k = seg12m3(name, i);
        k->w = ws[i];
    }
    /* Translucent depth: a pixel draws only where its depth is less than the memory's. A triangle at each exponent of
       the game's pixels (1, 2, 3 and 6), with the depth gradient of a game triangle at that exponent, over memory one
       stored step nearer than its depth at x 10 or 18, y 3, at that depth, and one stored step farther: the pixels
       nearer than the memory draw. The stored step is 32 at exponent 1, 16 at 2, 8 at 3 and 1 at 6. Then memory at
       another exponent of the game's memory: 1, 4 and 5. The stored dz bits differ in each. */
    static const struct { unsigned z, quantum; } flats[] = {{0x2f000, 32}, {0x34000, 16}, {0x3a000, 8}, {0x3f400, 1}};
    static const unsigned flatExponents[] = {1, 2, 3, 6};
    for (unsigned f = 0; f < sizeof flats / sizeof flats[0]; f++)
        for (int o = -1; o <= 1; o++) {
            snprintf(name, sizeof name, "open-seg12m3-e%u-o%d", flatExponents[f], o * (int)flats[f].quantum);
            k = seg12m3(name, f & 1);
            k->z = flats[f].z;
            k->dzdx = seg12m3Gradients[flatExponents[f]][f & 1].dzdx;
            k->dzdy = seg12m3Gradients[flatExponents[f]][f & 1].dzdy;
            k->depth = (uint16_t)(packed((unsigned)((int)seg12m3At(k, f & 1) + o * (int)flats[f].quantum)) |
                                  (unsigned)(o + 1));
        }
    static const struct { unsigned z, exponent, memory; const char *tag; } across[] = {
        {0x34000, 2, 0x2f000, "e2-mem1"}, {0x3a000, 3, 0x3d000, "e3-mem4"}, {0x3a000, 3, 0x3e800, "e3-mem5"},
        {0x3f400, 6, 0x3d000, "e6-mem4"}, {0x3f400, 6, 0x3e800, "e6-mem5"},
    };
    for (unsigned i = 0; i < sizeof across / sizeof across[0]; i++) {
        snprintf(name, sizeof name, "open-seg12m3-%s", across[i].tag);
        k = seg12m3(name, i & 1);
        k->z = across[i].z;
        k->dzdx = seg12m3Gradients[across[i].exponent][i & 1].dzdx;
        k->dzdy = seg12m3Gradients[across[i].exponent][i & 1].dzdy;
        k->depth = (uint16_t)(packed(across[i].memory) | (i & 3));
    }
    /* The depth words of game triangles: for each major, each start exponent and each bit
       length of the sum of the integer slopes of the game's, one game triangle. Over memory at the triangle's depth at
       x 10, y 3 (left-major) or x 18, y 3 (right-major), so that part of it draws: with the stored dz log 0 over full
       memory, and 4 over partly covered memory. Every depth that the case triangle draws, and its memory, lie in the
       game's ranges (pixels 143,319 to 259,691, memory 189,632 to 260,012). */
    static const struct { int z; uint32_t dzdx, dzdy; const char *tag; } slopes[2][10] = {
        {{0x2f9e6, 0x00012ac0, 0x000b0700, "e1s4"}, {0x2fb84, 0xffff8f40, 0x0011c300, "e1s5"},
         {0x3761e, 0x000082a0, 0x0003d2a0, "e2s2"}, {0x352c5, 0x00006c20, 0x0006ed20, "e2s3"},
         {0x30739, 0x0000e6a0, 0x0008de60, "e2s4"}, {0x30bb5, 0xfffe60c0, 0x00151c00, "e2s5"},
         {0x39921, 0x00000580, 0x00018fe0, "e3s1"}, {0x39921, 0xffffe780, 0x000199a0, "e3s2"},
         {0x38450, 0xffffa200, 0x00044360, "e3s3"}, {0x3f4e8, 0x0000af20, 0x0000af20, "e6s0"}},
        {{0x2fade, 0x00011c20, 0x000b0a00, "e1s4"}, {0x2fb84, 0xffff6b60, 0x0011c5c0, "e1s5"},
         {0x3765a, 0x00008f40, 0x0003d020, "e2s2"}, {0x35321, 0x00007480, 0x0006eac0, "e2s3"},
         {0x35cee, 0xffffc0a0, 0x000791e0, "e2s4"}, {0x30bb5, 0xfffe71a0, 0x00150ca0, "e2s5"},
         {0x3bcc1, 0x000007a0, 0x00017ee0, "e3s1"}, {0x3a027, 0x00005640, 0x00039e60, "e3s2"},
         {0x38423, 0xffffabc0, 0x00043c00, "e3s3"}, {0x3f4c7, 0xffffa820, 0x000057c0, "e6s1"}},
    };
    for (unsigned major = 0; major < 2; major++)
        for (unsigned g = 0; g < 10; g++)
            for (unsigned m = 0; m < 2; m++) {
                snprintf(name, sizeof name, "open-seg12m3-z%s%s-cross-%s", major ? "rm-" : "", slopes[major][g].tag,
                         m ? "log4-m1" : "log0");
                k = seg12m3(name, major);
                k->z = (uint32_t)slopes[major][g].z;
                k->dzdx = slopes[major][g].dzdx;
                k->dzdy = slopes[major][g].dzdy;
                const int64_t at = slopes[major][g].z + ((major ? -6 : 6) * (int64_t)(int32_t)slopes[major][g].dzdx +
                                                         3 * (int64_t)(int32_t)slopes[major][g].dzdy) / 8192;
                k->depth = (uint16_t)(packed((unsigned)at) | m);
                if (m) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
    /* A triangle that crosses each exponent boundary that the game's drawn pixels cross (1/2 and 2/3), with the depth
       gradient of a game triangle on that major whose pixels cross it (tasks 23,202 and 23,240), and the boundary at
       x 10 (left-major) or 18 (right-major), y 3: over memory at the boundary (only the nearer side draws), and over
       memory 1,024 farther than the boundary (both sides draw). */
    static const unsigned boundaries[] = {0x30000, 0x38000};
    static const struct { uint32_t dzdx, dzdy; } crossing[2][2] = {
        {{0x00012ac0, 0x000b0700}, {0x00011c20, 0x000b0a00}}, {{0x00004800, 0x00042080}, {0x00002940, 0x00042420}},
    };
    for (unsigned b = 0; b < 2; b++)
        for (unsigned major = 0; major < 2; major++)
            for (unsigned far = 0; far < 2; far++) {
                snprintf(name, sizeof name, "open-seg12m3-%szb%u%u%s", major ? "rm-" : "", b + 1, b + 2,
                         far ? "-far" : "");
                k = seg12m3(name, major);
                k->dzdx = crossing[b][major].dzdx;
                k->dzdy = crossing[b][major].dzdy;
                k->z = boundaries[b] - (seg12m3At(k, major) - k->z); /* the boundary at x 10 or 18, y 3 */
                k->depth = (uint16_t)(packed(boundaries[b] + (far ? 1024u : 0u)) | 1);
            }
    /* Added after the cases above, so their seeds stay. The stored dz logs of the game's memory that no case above
       has (the log is the low two bits of the depth word times 4 plus the delta bits): 1, 2, 3, 6, 7, 9, 11 and 13,
       over memory at the triangle's depth at x 10 or 18, y 3, so that part of it draws. This mode reads no stored dz
       (no antialiasing, no window). */
    static const unsigned logs[] = {1, 2, 3, 6, 7, 9, 11, 13};
    for (unsigned g = 0; g < sizeof logs / sizeof logs[0]; g++) {
        snprintf(name, sizeof name, "open-seg12m3-%scross-log%u", g & 1 ? "rm-" : "", logs[g]);
        k = seg12m3(name, g & 1);
        k->depth = (uint16_t)(packed(seg12m3At(k, g & 1)) | (logs[g] >> 2));
        k->delta = (uint8_t)(logs[g] & 3);
    }
    /* The right-major triangle across the game's sets of scissor edges: the top, the top and the right, the left,
       the top and the left, the bottom, the right (geometries 28 to 33). */
    static const char *const rightNames[] = {"top", "topright", "left", "topleft", "bottom", "right"};
    for (unsigned g = 0; g < 6; g++) {
        snprintf(name, sizeof name, "open-seg12m3-rm-%s", rightNames[g]);
        k = seg12m3(name, 1);
        k->geometry = 28 + g;
        k->coverage = 1;
        k->color &= ~1u;
    }
    for (unsigned i = first; i < caseCount; i++) cases[i].seed = 0x9800 + (i - first);
}

/* The carried memory colour at sliver subrows (geometries 34 to 53, rowGeometries). The recordings of segments 13
   and 11, Barn, the hoverboard, Cog Land and Bronto have two sliver shapes in the setters 08ac3f, 18ac3f and
   182c3f (005041c8 / 12fe25 fffffbfd), both at the apex at YH, where the two edges start at one quarter-pixel
   position: a row whose first admitted subrow is the apex, and a row whose only admitted subrow (subrow 3) is
   the apex. Geometries 34 to 45 are the first picks. Geometries 46 to 53 add the apex positions that those
   miss, on both majors: the apex in subrow 2 and the apex at the x fraction 0x8000. The kinds of carryRowCases,
   in target 2 and in the form without the TLUT: a prior in the shape before a draw in geometry 0 (priorb,
   priora: the one-cycle form; notlut-prior), a draw in the shape from a carried value (g, notlut-g), and both.
   sliverKinds[] keeps, for each shape, the kinds in which a store reads the value that the sliver leaves:
   without the rule they are pending. Last in build(), so no earlier case has a new predecessor. */
static const unsigned char sliverKinds[] = {0x7d, 0x7d, 0x7d, 0x7d, 0x7d, 0x7d, 0x7d, 0x7d, 0x5b, 0x7d, 0x7d, 0x13,
                                            0x7d, 0x7d, 0x7d, 0x7d, 0x7d, 0x7d, 0x48, 0x7d};

_Static_assert(sizeof sliverKinds == sizeof rowGeometries / sizeof rowGeometries[0] - CUT_ROW_SHAPES,
               "one kind mask for each sliver shape");

static void carrySliverCases(void) {
    static const char *const kinds[] = {"priorb", "priora", "g", "both", "notlut-prior", "notlut-g", "notlut-both"};
    static const uint32_t environments[] = {0xffffff80, 0x80c0ff40};
    const unsigned first = caseCount, shapes = sizeof sliverKinds;
    char name[48];
    for (unsigned kind = 0; kind < 7; kind++)
        for (unsigned i = 0; i < shapes; i++) {
            if (!(sliverKinds[i] >> kind & 1)) continue;
            unsigned g = SLIVER_GEOMETRY + i, n = caseCount - first, notlut = kind >= 4;
            snprintf(name, sizeof name, "carry-sliver-%s%u", kinds[kind], g);
            Case *k = addRaw(name, notlut ? 0x182c3f : 0x18ac3f, 0x005041c8, 0x12fe25, 0xfffffbfd);
            k->layout = notlut ? RGBA32_MIP_LAYOUT + 1 : COG_MIP_LAYOUT + 1;
            k->noDepth = 1;
            k->keepMajor = 1;
            k->levels = notlut ? 2 : 3;
            k->pattern = 1;
            k->hasCarry = 1;
            k->carry = carries[n % 7];
            /* The prior: target 2, its one-cycle form or the form without the TLUT, in the shape. */
            if (kind != 2 && kind != 5) {
                k->priorHigh = kind == 1 ? 0x08ac3f : k->modeHigh;
                k->priorGeometry = g;
            }
            k->geometry = kind == 2 || kind == 3 || kind == 5 || kind == 6 ? g : 0;
            k->environment = k->geometry ? environments[n % 2] : environments[0];
            k->s = (int32_t)(3.7 * 1048576.0);
            k->t = (int32_t)(5.2 * 1048576.0);
            k->dsdx = notlut ? 0x48000 : 0x90000;
            k->dtdy = notlut ? 0x98000 : 0x130000;
            k->seed = 0x9600 + n;
        }
}

/* Segment 12: with the earlier rows forced open, picture task 1,419 of the trap-on replay stops at "triangle
   cycle or combiner" in 19ac3f 0c184a50 / 26a004 1f9493ff, and the noise generator word is lost there. That is
   decalci13 (19ac3f 0c184e50 / 26a004 1f9493ff) with translucent depth: the mip blend (TEXEL1 - TEXEL0) *
   LOD_FRACTION + TEXEL0 on colour and alpha, then COMBINED * SHADE on colour and alpha SHADE * ENVIRONMENT; the
   pass blend, then the alpha blend IN * IN_A + MEM * (1 - IN_A) with FORCE_BL and image read; translucent depth
   with a compare and no update (a pixel draws where its depth is less than the memory's, or over the far
   plane), full coverage, no antialiasing, two cycles, perspective, LOD, the TLUT (RGBA16), the bilinear filter,
   magic-square RGB dither and no alpha dither. Development surveys of the 13 segment references log the mode in
   segment 12 (285,648 triangles in 10,928 tasks from 1,419 to 20,482) and segment 11 (35,814 in 543 tasks from
   132,254 to 134,782), all the full packet (cf) with the level field 4 over tile 0: the CI8 mip chain of five
   wrapped tiles, 32 x 32 to 2 x 2, of decalci13, read through one TLUT of 256 entries. The cases use hovermip8
   (the game's format, level sizes, masks, shifts and wrap; the port's own texture memory, palette and extents).
   The primitive, environment and fog are 000000ff, the blend colour 00000001 or 00000020, and K5 255, on every
   triangle. No game triangle is flat in depth. Each case is built by xci12() with these registers, the most
   common exact game shade, (112, 112, 111) with the alpha 203, and the depth words of a game triangle of task
   1,419 on the case's major (exponent 6, the most common slope class) over memory 1,280 farther than its start,
   farther than every pixel of every geometry, unless it sets another. The cases:
   - S and T starts to both ends of the game's, memory colours with the stored dz bits, memory coverage 0 to 3, 5 and 6
   - the right-major triangle, each scissor edge and each pair of edges that game triangles cross, on both majors
   - texel steps through magnification and every mip level, along one axis, cross-axis and negative; the four steps of
     game triangles at each level, on both majors; the steps of the game triangles with the extremes of each step word,
     on their own major; and the LOD overflow
   - magnified at level 0, and at levels 1 to 4: starts across the wrap, memory coverage, the majors and the scissors
   - flat texture W at both ends of the game's range
   - flat shade alphas, alpha steps and game alpha planes over the game's pixel alphas, game colours and colour steps,
     and the blend colour 00000020
   - memory one stored step nearer and farther than a pixel's depth at each exponent of the game's pixels, over full
     and partly covered memory; memory at each exponent of the game's memory
   - the window edges of the stored dz logs that game memory uses most, and one stored step outside them
   - the depth words of game triangles for each major, exponent and slope size, over crossed memory and the far plane
   - a triangle across each exponent boundary that the game's drawn pixels cross, on both majors
   Last in build(), so no earlier case has a new predecessor. */
/* The depth words (start, dz/dx, and dz/dy as the major edge of a case is vertical) of the game triangles of task
   1,419 on each major: exponent 6, slope bit length 3. */
static const struct { uint32_t z, dzdx, dzdy; } xci12Depth[2] = {
    {0x3f179, 0xffffda80, 0xfffb4d80}, {0x3f318, 0x0000cb40, 0xfff90ae0},
};

/* The depth of a case triangle at x 10, y 3 (left-major) or x 18, y 3 (right-major), inside every geometry. */
static unsigned xci12At(const Case *k, unsigned major) {
    return (unsigned)((int64_t)k->z +
                      ((major ? -6 : 6) * (int64_t)(int32_t)k->dzdx + 3 * (int64_t)(int32_t)k->dzdy) / 8192);
}

/* One stored step of memory at that depth, toward the far plane (farther) or toward 0. */
static unsigned xci12Step(const Case *k, unsigned major, unsigned farther) {
    const unsigned word = packed(xci12At(k, major));
    return farther ? port_rasterExpandZ(word + 4) - port_rasterExpandZ(word)
                   : port_rasterExpandZ(word) - port_rasterExpandZ(word - 4);
}

/* That depth as memory stores it (the nearest packed word, expanded), from which the cases step by stored steps. */
static unsigned xci12Stored(const Case *k, unsigned major) {
    return port_rasterExpandZ(packed(xci12At(k, major)));
}

static Case *xci12(const char *name, unsigned major) {
    Case *k = addRaw(name, 0x19ac3f, 0x0c184a50, 0x26a004, 0x1f9493ff);
    const double s0 = layouts[HOVER_MIP8_LAYOUT].originS, t0 = layouts[HOVER_MIP8_LAYOUT].originT;
    k->layout = HOVER_MIP8_LAYOUT + 1;
    k->levels = 4;
    k->geometry = major;
    k->primitive = 0x000000ff;
    k->primitiveLevel = 0;
    k->environment = 0x000000ff;
    k->fog = 0x000000ff;
    k->blend = 0x00000001;
    k->k5 = 0xff;
    k->shade = 0x70706fcb; /* the most common exact game shade, (112, 112, 111) with the alpha 203 */
    k->z = xci12Depth[major].z;
    k->dzdx = xci12Depth[major].dzdx;
    k->dzdy = xci12Depth[major].dzdy;
    k->depth = packed(k->z + 1280);
    k->w = 0x40000000;
    k->s = (int32_t)((s0 + 3.7) * 1048576.0);
    k->t = (int32_t)((t0 + 5.2) * 1048576.0);
    k->dsdx = 0x90000;
    k->dtdy = 0x130000;
    return k;
}

static void xluCi12Cases(void) {
    static const double starts[][10] = {
        {-146.0, -3.3, 0.2, 7.6, 15.4, 24.2, 31.8, 34.5, 40.0, 176.0},
        {-143.0, -3.3, 0.2, 7.6, 15.4, 24.2, 31.8, 34.5, 40.0, 195.0},
    };
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    /* The scissors: each edge and each pair of edges that game triangles cross, on each major (geometries 0 and 1, 2,
       3, 19 to 21 and 24 to 26 left-major, 28 to 33, 100 and 101 right-major). */
    static const unsigned geometries[] = {1, 2, 3, 19, 20, 24, 25, 21, 26, 33, 30, 32, 28, 100, 101, 31, 29};
    static const char *const geometryNames[] = {"rightmajor", "right", "left", "bottom", "top", "bottomleft",
                                                "bottomright", "topleft", "topright", "rm-right", "rm-left",
                                                "rm-bottom", "rm-top", "rm-bottomleft", "rm-bottomright",
                                                "rm-topleft", "rm-topright"};
    const double s0 = layouts[HOVER_MIP8_LAYOUT].originS, t0 = layouts[HOVER_MIP8_LAYOUT].originT;
    char name[48];
    Case *k;
    const unsigned first = caseCount;
    /* S and T starts: the game's S / W at the start vertex runs from 146.3 before the origin to 176.7 past it,
       and T / W from 143.4 before to 195.2 past (the tile wraps every 32 texels). Left-major, and the two ends of each
       axis right-major. */
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof starts[0] / sizeof starts[0][0]; i++)
            for (unsigned major = 0; major < 2; major++) {
                if (major && i != 0 && i != 9) continue;
                snprintf(name, sizeof name, "open-xluci12-%s%c%d", major ? "rm-" : "", axis ? 't' : 's',
                         (int)(starts[axis][i] * 10));
                k = xci12(name, major);
                int32_t start = (int32_t)((starts[axis][i] + (axis ? t0 : s0)) * 1048576.0);
                int32_t other = (int32_t)((5.3 + (axis ? s0 : t0)) * 1048576.0);
                k->s = axis ? other : start;
                k->t = axis ? start : other;
                k->dsdx = axis ? 0x40000 : 0x100000;
                k->dtdy = axis ? 0x100000 : 0x40000;
            }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-xluci12-mem%u", c);
        k = xci12(name, c & 1);
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(k->depth | (c & 3));
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned memory = 0; memory < 7; memory++) {
        if (memory == 4) continue; /* the case mem0 */
        snprintf(name, sizeof name, "open-xluci12-cvg%u", memory);
        k = xci12(name, memory >> 1 & 1);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    for (unsigned g = 0; g < sizeof geometries / sizeof geometries[0]; g++) {
        const unsigned right = geometries[g] == 1 || geometries[g] >= 28;
        snprintf(name, sizeof name, "open-xluci12-%s", geometryNames[g]);
        k = xci12(name, right);
        k->geometry = geometries[g];
        k->coverage = 1;
        k->color &= ~1u;
    }
    /* Texel steps along both axes: 1/4 to 3/4 texel a pixel (magnification, level 0 at fraction 0), then 1.09 to 96
       (levels 0 to 4 at fraction 128 and at other fractions, and the coarsest level at fraction 255). Then steps along
       S only and T only, S along y and T along x, and negative steps on each of the four words. */
    static const int32_t steps[] = {0x40000, 0x80000, 0xc0000, 0x118000, 0x180000, 0x2b0000, 0x300000, 0x550000,
                                    0x600000, 0xbe0000, 0xc00000, 0x1800000, 0x3000000, 0x6000000};
    for (unsigned g = 0; g < sizeof steps / sizeof steps[0]; g++) {
        snprintf(name, sizeof name, "open-xluci12-lod%u", g);
        k = xci12(name, g & 1);
        k->dsdx = k->dtdy = steps[g];
    }
    static const struct { int32_t dsdx, dtdx, dsdy, dtdy; const char *tag; } axes[] = {
        {0x500000, 0, 0, 0x40000, "axis-sx"}, {0x40000, 0, 0, 0x500000, "axis-ty"},
        {0x40000, 0, 0x500000, 0x40000, "axis-sy"}, {0x40000, 0x500000, 0, 0x40000, "axis-tx"},
        {-0x300000, 0, 0, 0x180000, "neg-sx"}, {0x180000, -0x300000, 0, 0x180000, "neg-tx"},
        {0x180000, 0, -0x300000, 0x180000, "neg-sy"}, {0x180000, 0, 0, -0x300000, "neg-ty"},
    };
    for (unsigned g = 0; g < sizeof axes / sizeof axes[0]; g++)
        for (unsigned major = 0; major < 2; major++) {
            snprintf(name, sizeof name, "open-xluci12-%s%s", major ? "rm-" : "", axes[g].tag);
            k = xci12(name, major);
            k->dsdx = axes[g].dsdx;
            k->dtdx = axes[g].dtdx;
            k->dsdy = axes[g].dsdy;
            k->dtdy = axes[g].dtdy;
        }
    /* Magnified at level 0 (1/2 and 3/4 texel a pixel), and at levels 1 to 4 (3, 6, 12 and 24 texels a pixel): S and T
       starts across the wrap, memory coverage 3 and 5, the right-major triangle and the scissors. */
    static const double coarseStarts[] = {-3.3, 15.4, 31.8, 40.0};
    static const char *const levelNames[] = {"mag", "l1", "l2", "l3", "l4"};
    for (unsigned l = 0; l <= 4; l++) {
        const unsigned level = caseCount;
        for (unsigned axis = 0; axis < 2; axis++)
            for (unsigned i = 0; i < sizeof coarseStarts / sizeof coarseStarts[0]; i++) {
                snprintf(name, sizeof name, "open-xluci12-%s-%c%d", levelNames[l], axis ? 't' : 's',
                         (int)(coarseStarts[i] * 10));
                k = xci12(name, i & 1);
                int32_t start = (int32_t)((coarseStarts[i] + (axis ? t0 : s0)) * 1048576.0);
                int32_t other = (int32_t)((5.3 + (axis ? s0 : t0)) * 1048576.0);
                k->s = axis ? other : start;
                k->t = axis ? start : other;
            }
        for (unsigned c = 0; c < 2; c++) {
            snprintf(name, sizeof name, "open-xluci12-%s-cvg%u", levelNames[l], 3 + 2 * c);
            k = xci12(name, c);
            k->color = (uint16_t)((k->color & ~1u) | ((3 + 2 * c) >> 2));
            k->coverage = (uint8_t)((3 + 2 * c) & 3);
        }
        for (unsigned g = 0; g < 5; g++) {
            snprintf(name, sizeof name, "open-xluci12-%s-%s", levelNames[l], geometryNames[g]);
            k = xci12(name, geometries[g] == 1);
            k->geometry = geometries[g];
            k->coverage = 1;
            k->color &= ~1u;
        }
        for (unsigned i = level; i < caseCount; i++) {
            cases[i].dsdx = l ? (int32_t)(0x180000u << l) : 0x80000;
            cases[i].dtdy = l ? (int32_t)(0x180000u << l) : 0xc0000;
        }
    }
    /* Flat texture W: the game's W at the start vertex runs from 1,561 to 32,767 (0x0619 to 0x7fff), 14,080 (0x3700)
       the most common. */
    static const int32_t ws[] = {0x06190000, 0x14000000, 0x37000000, 0x60000000, 0x7fff0000};
    for (unsigned i = 0; i < sizeof ws / sizeof ws[0]; i++) {
        snprintf(name, sizeof name, "open-xluci12-w%04x", (unsigned)(uint16_t)(ws[i] >> 16));
        k = xci12(name, i & 1);
        k->w = ws[i];
        k->dsdx = 0x100000;
        k->dtdy = 0x180000;
    }
    /* The four texel steps of game triangles at one mip level from 0 to 4, with their W at the start vertex: for each
       level, triangles that cover both signs of each step that the game has at that level, and the triangle with the
       largest cross-axis step. Each on both majors. Then the LOD overflow: the
       game's smallest W (1,561) with its largest step of T along y (32,767). */
    static const struct { unsigned level, task; uint32_t dsdx, dtdx, dsdy, dtdy, w; } grads[] = {
        {0, 1420, 0xfffa4237, 0xfffa3a36, 0x0049c8a0, 0x00479542, 0x389462c4},
        {0, 1511, 0x00649d29, 0x0065dcf5, 0xff524b63, 0xff497bce, 0x3b1889ce},
        {0, 7806, 0x002e1990, 0x00261203, 0x0163f378, 0x012f9991, 0x32c199fa},
        {1, 1421, 0xfff8e5c5, 0xfff7ed80, 0x00573105, 0x0054c349, 0x3a6704d7},
        {1, 1429, 0x00b904c6, 0x00b67178, 0xff20adcf, 0xff1e0576, 0x3af4c0fc},
        {1, 7805, 0x005252e1, 0x0044f6a7, 0x032713ad, 0x02b05751, 0x3353ce52},
        {2, 1424, 0xffea645d, 0xffe5c50b, 0x00d1972a, 0x00cf8f91, 0x3a0db3ac},
        {2, 1430, 0x011cfcfc, 0x011afcf8, 0xfec98f62, 0xfec67644, 0x3ab9c916},
        {2, 7315, 0xfff18f54, 0xfff244e5, 0x053941c1, 0x0484cc47, 0x43418c93},
        {3, 1425, 0x0041528c, 0x003b2544, 0xfec4b318, 0xfec373fb, 0x39510d5d},
        {3, 1426, 0xffd3898f, 0xffccf19b, 0x01bc5740, 0x01bb5a0f, 0x3cd2abcd},
        {3, 7581, 0xfdb82877, 0xfe0c0d91, 0x10adc905, 0x0e36178c, 0x32c809bf},
        {4, 1506, 0x0025f5d7, 0x001eb1de, 0xfd8ae108, 0xfd67bc30, 0x3c9c06c7},
        {4, 1509, 0xffa3ff75, 0xff977f63, 0x09482dee, 0x09ae0e87, 0x3ff9000d},
        {4, 7557, 0x01714224, 0x0137ae43, 0x145a1faf, 0x1155ce92, 0x2bcc27d8},
    };
    for (unsigned g = 0; g < sizeof grads / sizeof grads[0]; g++)
        for (unsigned right = 0; right < 2; right++) {
            snprintf(name, sizeof name, "open-xluci12-grad%u-l%u-%u-%s", g % 3, grads[g].level, grads[g].task,
                     right ? "rm" : "lm");
            k = xci12(name, right);
            k->dsdx = (int32_t)grads[g].dsdx;
            k->dtdx = (int32_t)grads[g].dtdx;
            k->dsdy = (int32_t)grads[g].dsdy;
            k->dtdy = (int32_t)grads[g].dtdy;
            k->w = (int32_t)grads[g].w;
        }
    k = xci12("open-xluci12-lodovf", 0);
    k->w = 0x06190000;
    k->dtdy = 0x7fff0000;
    /* The game's extreme texel steps: for each step word and each major, the game triangle with its least and the one
       with its greatest value (dS/dx -6,151 and 16,669, dT/dx -7,900 and 19,066 left-major, -6,138 and 5,665, -5,667
       and 4,825 right-major; dS/dy and dT/dy -32,768 and 32,767), with its four steps and its W, on its own major. */
    static const struct { unsigned task; uint32_t dsdx, dtdx, dsdy, dtdy, w; unsigned right; } extremes[] = {
        {10276, 0xe7f9674c, 0xe1242265, 0xe03df9b8, 0xd734b1a6, 0x33ac16e5, 0},
        {9878, 0x411d3ee6, 0x4a7ab589, 0x98c1e738, 0x89e8f610, 0x72631b39, 0},
        {7315, 0x0b9d6b18, 0x0a15edd9, 0x80002b2d, 0x800083fb, 0x33e49776, 0},
        {7297, 0x08b77749, 0x075778a8, 0x7fffe48a, 0x7fff7d04, 0x3a308b75, 0},
        {7270, 0xe8060000, 0xec170000, 0xc29b8001, 0xcd048001, 0x3aa48aac, 1},
        {7832, 0x1621a131, 0x12d91c45, 0x7fff377c, 0x7fffe390, 0x2abaaa8a, 1},
        {10222, 0xf02fe454, 0xe9dd2e98, 0xa960bdbf, 0x86b80f52, 0x39becc64, 1},
        {7550, 0xfe8eca74, 0xfec1fdfb, 0x8000a0d1, 0x8000b0a7, 0x5bc105bb, 1},
        {7565, 0x053ed552, 0x0474d40a, 0x7fff368b, 0x6d397e48, 0x41437fe0, 1},
        {7821, 0x0e16d521, 0x0c005200, 0x7ffff0ee, 0x7ffff84e, 0x25727249, 1},
    };
    for (unsigned g = 0; g < sizeof extremes / sizeof extremes[0]; g++) {
        snprintf(name, sizeof name, "open-xluci12-xstep-%u", extremes[g].task);
        k = xci12(name, extremes[g].right);
        k->dsdx = (int32_t)extremes[g].dsdx;
        k->dtdx = (int32_t)extremes[g].dtdx;
        k->dsdy = (int32_t)extremes[g].dsdy;
        k->dtdy = (int32_t)extremes[g].dtdy;
        k->w = (int32_t)extremes[g].w;
    }
    /* Flat shade alphas over the game's raw pixel alphas (0 to 203; the constructor has 203). Then alpha
       x-step words of 4 and 1, positive and negative, on both majors (the colour steps alike). The right-major
       pixels lie left of the start vertex, so there a positive word lowers the alpha. Each start keeps the alpha in
       0 to 203. Then the alpha planes of game triangles, on their own majors, picked from the widest spans,
       whose alphas over the case triangle stay in the game's pixel alphas (measured
       over the pixels of the cases). */
    static const int alphas[] = {0, 1, 64, 101, 128, 192, 202};
    for (unsigned i = 0; i < sizeof alphas / sizeof alphas[0]; i++) {
        snprintf(name, sizeof name, "open-xluci12-a%d", alphas[i]);
        k = xci12(name, i & 1);
        k->shade = (k->shade & ~0xffu) | (uint32_t)alphas[i];
    }
    static const struct { int alpha, step; unsigned right; } alphaSteps[] = {
        {0, 4, 0}, {203, -4, 0}, {188, 1, 0}, {15, -1, 0}, {0, -4, 1}, {203, 4, 1}, {187, -1, 1}, {16, 1, 1},
    };
    for (unsigned i = 0; i < sizeof alphaSteps / sizeof alphaSteps[0]; i++) {
        snprintf(name, sizeof name, "open-xluci12-%sadx%d-%d", alphaSteps[i].right ? "rm-" : "", alphaSteps[i].step,
                 alphaSteps[i].alpha);
        k = xci12(name, alphaSteps[i].right);
        k->shade = (k->shade & ~0xffu) | (uint32_t)alphaSteps[i].alpha;
        k->shadeDx = alphaSteps[i].step * 65536;
    }
    static const struct { unsigned task, right; int32_t a0, dx, de, dy; } alphaPlanes[] = {
        {20035, 0, 0x00008000, 0x0001335f, 0x00155e75, 0x00153e1b},
        {1896, 0, 0x00008000, 0x000bd649, 0x0000003c, 0x0038d162},
        {15995, 1, 0x00008000, (int32_t)0xfffea5bd, 0x00189b27, 0x0017bece},
        {11130, 1, 0x00008000, (int32_t)0xfff422d7, 0x00000005, (int32_t)0xfff17feb},
    };
    for (unsigned i = 0; i < sizeof alphaPlanes / sizeof alphaPlanes[0]; i++) {
        snprintf(name, sizeof name, "open-xluci12-aplane-%u", alphaPlanes[i].task);
        k = xci12(name, alphaPlanes[i].right);
        k->gameAlpha = 1;
        k->alpha16[0] = alphaPlanes[i].a0;
        k->alpha16[1] = alphaPlanes[i].dx;
        k->alpha16[2] = alphaPlanes[i].de;
        k->alpha16[3] = alphaPlanes[i].dy;
    }
    /* Exact colours of game triangles with the alpha 203 (the game's colour stays from 9.48 to 254.52 at the
       vertices): the next three most common, and the least and greatest of each channel there, (20, 20, 20),
       (254, 254, 199) and (254, 254, 254). Then colour x-step words of 4 and -4 on both majors, from 16 and 240. */
    static const uint32_t shades[] = {0x717170cbu, 0x6f6f6ecbu, 0x6e6e6dcbu, 0x141414cbu, 0xfefec7cbu, 0xfefefecbu};
    for (unsigned i = 0; i < sizeof shades / sizeof shades[0]; i++) {
        snprintf(name, sizeof name, "open-xluci12-g%u-%u-%u", shades[i] >> 24, shades[i] >> 16 & 255,
                 shades[i] >> 8 & 255);
        k = xci12(name, i & 1);
        k->shade = shades[i];
    }
    static const struct { uint32_t shade; int step; unsigned right; } colourSteps[] = {
        {0x10100fcbu, 4, 0}, {0xf0f0f0cbu, -4, 0}, {0x10100fcbu, -4, 1}, {0xf0f0f0cbu, 4, 1},
    };
    for (unsigned i = 0; i < sizeof colourSteps / sizeof colourSteps[0]; i++) {
        snprintf(name, sizeof name, "open-xluci12-%sshadedx%d", colourSteps[i].right ? "rm-" : "", colourSteps[i].step);
        k = xci12(name, colourSteps[i].right);
        k->shade = colourSteps[i].shade;
        k->shadeDx = colourSteps[i].step * 65536;
        k->shadeDxColor = 1;
    }
    for (unsigned i = 0; i < 2; i++) {
        snprintf(name, sizeof name, "open-xluci12-%sblend20", i ? "rm-" : "");
        xci12(name, i)->blend = 0x00000020; /* the blend colour of 36,375 game triangles; the mode does not read it */
    }
    /* Translucent depth: a pixel draws only where its depth is less than the memory's. For each exponent of the game's
       drawn pixels (1 to 7) and each major, the depth words of the game triangle of the most common slope class at that
       exponent (the slope cases below), over memory one stored step nearer and one stored step farther than its depth
       at x 10 or 18, y 3 as memory stores it (memory at that depth is the slope case "-cross-log0"): with the stored dz
       log 0 over full memory, and the nearer memory also over partly covered memory (coverage 1, log 4), where an
       opaque depth test would pass the edge pixels within the window. The stored step is that of the memory word (32 at
       exponent 1, 16 at 2, 8 at 3, 4 at 4, 2 at 5 and 1 at 6 and 7). */
    static const struct { int z; uint32_t dzdx, dzdy; } edges[2][7] = {
        {{0x2e6ab, 0xffff9c20, 0xffd96a80}, {0x3026c, 0xfffebe60, 0xffddb920}, {0x3b754, 0xfffdd380, 0xfff8e9c0},
         {0x3ddc1, 0xffffc100, 0xfff99d40}, {0x3ee35, 0x000001a0, 0xfff960c0}, {0x3f179, 0xffffda80, 0xfffb4d80},
         {0x3f80e, 0xffffcc60, 0xfffcc600}},
        {{0x2d867, 0xffffd3a0, 0xffd8c4e0}, {0x379b7, 0xfffaf120, 0xffd9a720}, {0x3bcc9, 0xffffc3a0, 0xfff9da40},
         {0x3db8c, 0xffffc7a0, 0xfff9b660}, {0x3efd8, 0xffffcb20, 0xfffa4720}, {0x3f318, 0x0000cb40, 0xfff90ae0},
         {0x3f80e, 0x0000f120, 0xfff95640}},
    };
    for (unsigned e = 1; e <= 7; e++)
        for (unsigned major = 0; major < 2; major++)
            for (unsigned o = 0; o < 3; o++) {
                Case probe;
                memset(&probe, 0, sizeof probe);
                probe.z = (uint32_t)edges[major][e - 1].z;
                probe.dzdx = edges[major][e - 1].dzdx;
                probe.dzdy = edges[major][e - 1].dzdy;
                const int offset = o == 1 ? (int)xci12Step(&probe, major, 1) : -(int)xci12Step(&probe, major, 0);
                snprintf(name, sizeof name, "open-xluci12-e%u-%s-o%d%s", e, major ? "rm" : "lm", offset,
                         o == 2 ? "-m1" : "");
                k = xci12(name, major);
                k->z = probe.z;
                k->dzdx = probe.dzdx;
                k->dzdy = probe.dzdy;
                k->depth = (uint16_t)(packed((unsigned)((int)xci12Stored(k, major) + offset)) | (o == 2 ? 1 : 0));
                if (o == 2) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
    /* Memory at each exponent of the game's memory (0 to 7), under the game triangle of the class above at another
       exponent, so that the pixel minus the memory stays in segment 12's range (-71,760 to 260,249, inside -108,601 to
       260,249 of segments 12 and 11): nearer memory at exponents 0 and 1 (no pixel draws), farther memory at 2 to 7
       (every pixel draws). */
    static const struct { unsigned memory, exponent; } mexp[] = {
        {0, 2}, {0x28000, 1}, {0x34000, 2}, {0x3a000, 2}, {0x3d000, 3}, {0x3e800, 4}, {0x3f400, 5}, {0x3fa00, 6},
    };
    for (unsigned m = 0; m < 8; m++) {
        snprintf(name, sizeof name, "open-xluci12-mexp%u", m);
        k = xci12(name, m & 1);
        k->z = (uint32_t)edges[m & 1][mexp[m].exponent - 1].z;
        k->dzdx = edges[m & 1][mexp[m].exponent - 1].dzdx;
        k->dzdy = edges[m & 1][mexp[m].exponent - 1].dzdy;
        k->depth = (uint16_t)(packed(mexp[m].memory) | (m & 3));
        k->delta = (uint8_t)(m >> 2 & 3);
    }
    /* The window edges of the stored dz logs that game memory uses most (logs 0 to 8, each read by 612,562 pixels or
       more; logs 9 to 15 are read by 93,746 or fewer), under the game triangle of the class e5s3 (exponent 5, stored
       step 2) on alternate majors: memory 8 times the stored dz nearer and farther than its stored depth at x 10 or 18,
       y 3, and one stored step outside each. This mode reads no window: by the code only the compare decides. The log
       is the low two bits of the depth word times 4 plus the delta bits. */
    static const unsigned logs[] = {0, 1, 2, 3, 4, 5, 6, 7, 8};
    for (unsigned g = 0; g < sizeof logs / sizeof logs[0]; g++) {
        const unsigned log = logs[g], major = g & 1;
        const int window = 8 << log;
        for (unsigned o = 0; o < 4; o++) {
            const int edge = o < 2 ? -window : window;
            snprintf(name, sizeof name, "open-xluci12-log%u-o%d%s", log, edge, o == 0 || o == 3 ? "-out" : "");
            k = xci12(name, major);
            k->z = (uint32_t)edges[major][4].z;
            k->dzdx = edges[major][4].dzdx;
            k->dzdy = edges[major][4].dzdy;
            uint16_t word = packed((unsigned)((int)xci12Stored(k, major) + edge));
            if (o == 0) word = (uint16_t)(word - 4);
            if (o == 3) word = (uint16_t)(word + 4);
            k->depth = (uint16_t)(word | (log >> 2));
            k->delta = (uint8_t)(log & 3);
        }
    }
    /* The depth words of game triangles: for each major, the most common slope class at each start
       exponent of the game's, then for each bit length of the summed integer slopes not yet in the list the most common
       class with it. Left-major (bit 23 of the command set) in the left-major case triangle, right-major (bit 23 clear)
       in the right-major one. Over memory that the triangle crosses, its depth at x 10, y 3 (x 18, y 3 right-major), or
       at x 6, y 1 (x 22, y 1) where that leaves the range: with the stored dz log 0 over full memory and 4 over partly
       covered memory. The cases "-start-" have memory at the start depth, where both leave it. Then over the far
       plane, where every pixel draws. The slopes marked beyond take some pixels of the case triangle past the game's
       pixel range (140,276 to 262,143): their span over the 16 x 8 pixels is wider than the range. */
    static const struct { int z; uint32_t dzdx, dzdy; const char *tag; } slopes[2][21] = {
        {
            {0x2e6ab, 0xffff9c20, 0xffd96a80, "e1s6"}, /* seg12 task 8601 */
            {0x3026c, 0xfffebe60, 0xffddb920, "e2s6"}, /* seg12 task 8606 */
            {0x3b754, 0xfffdd380, 0xfff8e9c0, "e3s4"}, /* seg12 task 7248 */
            {0x3aa22, 0x007ccc20, 0xab708900, "e3s15"}, /* seg11 task 132608, beyond */
            {0x3ddc1, 0xffffc100, 0xfff99d40, "e4s4"}, /* seg12 task 1523 */
            {0x3ee35, 0x000001a0, 0xfff960c0, "e5s3"}, /* seg12 task 1420 */
            {0x3ed14, 0xffe452c0, 0x00306f00, "e5s7"}, /* seg12 task 1515 */
            {0x3ee54, 0x001da8c0, 0xff9da7c0, "e5s8"}, /* seg12 task 4303 */
            {0x3e69e, 0xfc7ff9c0, 0x07f56340, "e5s12"}, /* seg12 task 6920, beyond */
            {0x3ee30, 0xfbb00760, 0xf0801a80, "e5s13"}, /* seg12 task 7309, beyond */
            {0x3e702, 0xef0010e0, 0x1affe500, "e5s14"}, /* seg12 task 9878, beyond */
            {0x3f594, 0x00000440, 0xffff0280, "e6s1"}, /* seg12 task 16152 */
            {0x3f179, 0xffffda80, 0xfffb4d80, "e6s3"}, /* seg12 task 1419 */
            {0x3f570, 0xfffdddc0, 0xfff27d00, "e6s5"}, /* seg12 task 1426 */
            {0x3f75a, 0xffde5080, 0xfef284e0, "e6s9"}, /* seg12 task 1790 */
            {0x3f76f, 0xffe00000, 0xfda00240, "e6s10"}, /* seg12 task 1796 */
            {0x3f77e, 0xffe66620, 0xfbdff940, "e6s11"}, /* seg12 task 7279 */
            {0x3f8ed, 0x00001c00, 0xfffd01c0, "e7s2"}, /* seg12 task 1425 */
            {0x3f80e, 0xffffcc60, 0xfffcc600, "e7s3"}, /* seg12 task 1421 */
        },
        {
            {0x2d867, 0xffffd3a0, 0xffd8c4e0, "e1s6"}, /* seg12 task 8600 */
            {0x379b7, 0xfffaf120, 0xffd9a720, "e2s6"}, /* seg12 task 8596 */
            {0x3bcc9, 0xffffc3a0, 0xfff9da40, "e3s4"}, /* seg12 task 7242 */
            {0x3b80d, 0x00333380, 0x2d8d16c0, "e3s14"}, /* seg12 task 7550, beyond, start */
            {0x3db8c, 0xffffc7a0, 0xfff9b660, "e4s4"}, /* seg12 task 1524 */
            {0x3dc6d, 0xff06bae0, 0xb127e1c0, "e4s15"}, /* seg11 task 132633, beyond */
            {0x3efd8, 0xffffcb20, 0xfffa4720, "e5s3"}, /* seg12 task 1424 */
            {0x3e7a0, 0x001f4a20, 0xff990740, "e5s8"}, /* seg12 task 1514 */
            {0x3eef0, 0x018e3b80, 0xfc2aa3e0, "e5s11"}, /* seg12 task 1509 */
            {0x3e68b, 0x01e66a00, 0xf76655a0, "e5s12"}, /* seg12 task 1518, beyond */
            {0x3e2d1, 0xffbbbb40, 0xef220940, "e5s13"}, /* seg12 task 7557, beyond */
            {0x3e8e3, 0xfbfffa00, 0x800018c0, "e5s16"}, /* seg12 task 7821, beyond */
            {0x3f318, 0x0000cb40, 0xfff90ae0, "e6s3"}, /* seg12 task 1419 */
            {0x3f098, 0x0006c160, 0xfff0b5e0, "e6s5"}, /* seg12 task 1425 */
            {0x3f0e7, 0x00215a40, 0xffdf8c60, "e6s7"}, /* seg12 task 1432 */
            {0x3f55f, 0xfff62740, 0xff04eae0, "e6s9"}, /* seg12 task 1884 */
            {0x3f1fa, 0x00111120, 0xfc4cc5a0, "e6s10"}, /* seg12 task 1788 */
            {0x3fa97, 0x000032e0, 0xffff05a0, "e7s1"}, /* seg12 task 16064 */
            {0x3f959, 0x00000000, 0xfffd8540, "e7s2"}, /* seg12 task 1428 */
            {0x3f80e, 0x0000f120, 0xfff95640, "e7s3"}, /* seg12 task 1421 */
        },
    };
    static const char *const memoriesNames[] = {"cross-log0", "cross-log4-m1", "far"};
    static const char *const startNames[] = {"start-log0", "start-log4-m1"};
    for (unsigned right = 0; right < 2; right++)
        for (unsigned g = 0; g < 21 && slopes[right][g].tag; g++)
            for (unsigned m = 0; m < 3; m++) {
                const int z = slopes[right][g].z;
                const uint32_t dzdx = slopes[right][g].dzdx, dzdy = slopes[right][g].dzdy;
                int64_t at =
                    (int64_t)z + ((right ? -6 : 6) * (int64_t)(int32_t)dzdx + 3 * (int64_t)(int32_t)dzdy) / 8192;
                if (at < 0 || at > 0x3fffe)
                    at = (int64_t)z + ((right ? -2 : 2) * (int64_t)(int32_t)dzdx + (int64_t)(int32_t)dzdy) / 8192;
                const int start = at < 0 || at > 0x3fffe;
                if (start) at = z;
                snprintf(name, sizeof name, "open-xluci12-z%s%s-%s", right ? "rm" : "", slopes[right][g].tag,
                         start && m < 2 ? startNames[m] : memoriesNames[m]);
                k = xci12(name, right);
                k->z = (uint32_t)z;
                k->dzdx = dzdx;
                k->dzdy = dzdy;
                k->depth = m == 2 ? 0xfffc : (uint16_t)(packed((unsigned)at) | (m ? 1 : 0));
                if (m == 1) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
    /* A triangle across each exponent boundary that the game's drawn pixels cross (1/2 to 6/7), with the depth words
       of a game triangle on that major whose pixels cross only it, and the boundary at x 10 (left-major) or 18
       (right-major), y 3: over memory at the boundary (only the nearer side draws), and over memory 1,024 farther than
       the boundary (both sides draw). */
    static const unsigned boundaries[] = {0x30000, 0x38000, 0x3c000, 0x3e000, 0x3f000, 0x3f800};
    static const struct { uint32_t dzdx, dzdy; } crossing[6][2] = {
        {{0x00005f80, 0xffdb87e0}, {0xffff5780, 0xffdaaca0}}, {{0x000015e0, 0xfff52000}, {0x00015780, 0xffde0800}},
        {{0xfffddcc0, 0xfff9f8e0}, {0x00001240, 0xfffaa280}}, {{0xffffff60, 0xfff8c420}, {0x00005420, 0xfff86d00}},
        {{0xffffda80, 0xfffb4d80}, {0xffff5260, 0xfffb2540}}, {{0x00002f60, 0xfff805e0}, {0x0000dfc0, 0xfff8be20}},
    };
    for (unsigned b = 0; b < 6; b++)
        for (unsigned major = 0; major < 2; major++)
            for (unsigned far = 0; far < 2; far++) {
                snprintf(name, sizeof name, "open-xluci12-%szb%u%u%s", major ? "rm-" : "", b + 1, b + 2,
                         far ? "-far" : "");
                k = xci12(name, major);
                k->dzdx = crossing[b][major].dzdx;
                k->dzdy = crossing[b][major].dzdy;
                k->z = boundaries[b] - (xci12At(k, major) - k->z); /* the boundary at x 10 or 18, y 3 */
                k->depth = (uint16_t)(packed(boundaries[b] + (far ? 1024u : 0u)) | 1);
            }
    for (unsigned i = first; i < caseCount; i++) cases[i].seed = 0xa400 + (i - first);
}

/* Segment 13 from task 44,650: two modes without depth in the full packet (0xcf, 44 words), whose depth
   words they do not read. Mode 0 is pass1nz (082c3f 0f0a4000 / 121824 ff33ffff) with the TLUT bit, 08ac3f
   0f0a4000: one cycle, TEXEL0 * SHADE, the IN blend, clamp coverage, no image read. Mode 1 is xlu1fullnz,
   082c3f 00504240 / 121824 ff33ffff: the alpha blend with FORCE_BL and image read, full coverage. Both
   have the pixel depth source and neither compares nor updates depth. The game draws them in the same
   20,653 tasks (44,650 to 67,352), 52 and 8 triangles a task with the same words in each task. The tiles
   are those of the layouts hud13ci8c and hud13ci8w (mode 0) and hud13ia4c and hud13ia4w (mode 1). */
typedef struct {
    unsigned form, right;
    uint32_t s, t, w, dsdx, dtdx, dwdx, dsdy, dtdy, dwdy;
    uint32_t depth[4];
    uint32_t shade;
} Hud13Row;

/* The game's triangles of each mode, from a recording of segment 13: {tile form, right-major, S,
   T, W, dS/dx, dT/dx, dW/dx, dS/dy, dT/dy, dW/dy, the four depth words, the shade}. S, T, W and
   the steps are s15.16 (the packet's integer and fraction words joined). The shade is the integer
   start RGBA; its fraction is 0.5 on every channel, without a gradient, on every game triangle. */
static const Hud13Row hud13Pass[] = {
        {0, 0, 0x100bc1fe, 0x11d89c81, 0x40107fde, 0x0010dbe8, 0xfffe0528, 0x00000000, 0x00000000, 0xfff03b5e, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 0, 0x1013c41e, 0x1328956e, 0x40107fde, 0x0010798e, 0x00001d78, 0x00000000, 0xfffffc57, 0xffef7428, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 0, 0x10a3ea5e, 0x132995b2, 0x40107fde, 0x00108860, 0xffff0b3b, 0x00000000, 0x00000000, 0xffef2d68, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 0, 0x114e1eec, 0x11d89d3a, 0x40107fde, 0x00101b95, 0x00000000, 0x00000000, 0x00000000, 0xfff039eb, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 0, 0x11525f3a, 0x11d8f4d7, 0x40107fde, 0x001009d7, 0x00014cab, 0x00000000, 0x000018ec, 0xffee7579, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 0, 0x1156ef11, 0x11d90125, 0x40107fde, 0x00108b5a, 0x00002c19, 0x00000000, 0xffffac35, 0xffef65a6, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 0, 0x119f2d0a, 0x138bafba, 0x40107fde, 0x000f3a24, 0xfffeae11, 0x00000000, 0x000236a1, 0xffefd6ea, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 0, 0x119f2d0a, 0x138bafba, 0x40107fde, 0x00105a30, 0xffff9c71, 0x00000000, 0x0000fa14, 0xffeed2d7, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 0, 0x119f2d0a, 0x138bafba, 0x40107fde, 0x00105fde, 0xffffdddd, 0x00000000, 0xfffe4169, 0xffeef38f, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 0, 0x119f2d0a, 0x138bafba, 0x40107fde, 0x0011f8da, 0xffffda89, 0x00000000, 0x0001a684, 0xffeeec18, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 0, 0x120ecaa8, 0x10f27f38, 0x40107fde, 0x00146c62, 0x00021d27, 0x00000000, 0x000361d8, 0xfff14068, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 0, 0x1217a1e8, 0x11d95324, 0x40107fde, 0x00117799, 0x0002d03c, 0x00000000, 0x00003d71, 0xfff1da58, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 1, 0x10c3f2de, 0x13271508, 0x40107fde, 0x00105f45, 0xffffdd96, 0x00000000, 0x00000000, 0xffef39c5, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 41306 triangles (2 packets) from task 44650 */
        {0, 1, 0x11591a72, 0x132995b2, 0x40107fde, 0x0011417e, 0x00000000, 0x00000000, 0x00000000, 0xffef2d1d, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 41306 triangles (2 packets) from task 44650 */
        {0, 1, 0x120e4a86, 0x132995b2, 0x40107fde, 0x00101b00, 0x00000000, 0x00000000, 0x00000000, 0xffef2d48, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 41306 triangles (2 packets) from task 44650 */
        {0, 1, 0x101343fc, 0x10f60026, 0x40107fde, 0x000ebc7a, 0x00024927, 0x00000000, 0x0002e8be, 0xffec4262, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 1, 0x1081e156, 0x139030ec, 0x40107fde, 0x000f1285, 0x0000aaab, 0x00000000, 0xfffd58a8, 0xffef6ca1, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 1, 0x1081e156, 0x139030ec, 0x40107fde, 0x00101aa6, 0x00000000, 0x00000000, 0x0000f95e, 0xffeee557, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 1, 0x1081e156, 0x139030ec, 0x40107fde, 0x001078c9, 0x00001d42, 0x00000000, 0xfffece02, 0xffeed8e2, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 1, 0x1081e156, 0x139030ec, 0x40107fde, 0x00114122, 0x00000000, 0x00000000, 0xfffe7ae9, 0xffeee578, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 1, 0x109d19dc, 0x11d9015d, 0x40107fde, 0x00104298, 0x00000000, 0x00000000, 0x000049a0, 0xffef71a6, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 1, 0x10a4d063, 0x11d9015b, 0x40107fde, 0x001126b0, 0xffff5196, 0x00000000, 0x000066de, 0xffef5b4d, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 1, 0x10b1c3fd, 0x11d7b223, 0x40107fde, 0x0010c121, 0xffffe103, 0x00000000, 0x0000c38f, 0xffef5127, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 1, 0x10cf15c0, 0x11d77bcc, 0x40107fde, 0x00105eeb, 0xffffdcea, 0x00000000, 0x00003cae, 0xffef4bbe, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 1, 0x1156ef52, 0x11d90185, 0x40107fde, 0x00114176, 0x00000000, 0x00000000, 0xffff7856, 0xffef7156, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 1, 0x11794e11, 0x11d5868c, 0x40107fde, 0x0011f7cf, 0xffffcd01, 0x00000000, 0xfffe2ed0, 0xffef7aac, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 1, 0x117c23be, 0x132594a2, 0x40107fde, 0x00103d28, 0x0000638e, 0x00000000, 0x00000000, 0xffef3393, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 1, 0x117c23be, 0x132594a2, 0x40107fde, 0x0011f81e, 0xffffcdbe, 0x00000000, 0x00000000, 0xffef3396, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 1, 0x117c23be, 0x132594a2, 0x40107fde, 0x0011f81e, 0xffffda3b, 0x00000000, 0x00000000, 0xffef39ae, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 1, 0x119f2d0a, 0x138bafba, 0x40107fde, 0x0010cf39, 0xffffda38, 0x00000000, 0x00000000, 0xffeee5a9, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xffffffff}, /* 20653 triangles from task 44650 */
        {0, 1, 0x120e4a86, 0x1390b10e, 0x40107fde, 0x00105887, 0x00000547, 0x00000000, 0x00000000, 0xffeed05f, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 1, 0x120f4aca, 0x132213b4, 0x40107fde, 0x0010599a, 0xffff9c18, 0x00000000, 0xfffff32a, 0xffef8afd, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {0, 1, 0x1217a26e, 0x11d951f3, 0x40107fde, 0x00103c8e, 0x0000638e, 0x00000000, 0xfffee71a, 0xffef3c54, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {1, 0, 0x09f11ae0, 0x10d336f9, 0x3f3b0189, 0x00293813, 0x00000000, 0x00000000, 0xfff72e67, 0xffde597a, 0x00575509, {0x6bb40b00, 0x00000000, 0xffe3ce00, 0xffe3ce00}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {1, 0, 0x0a11d13a, 0x1091ecb6, 0x400b0f04, 0x00293d29, 0x00000000, 0x00000000, 0x0004dc16, 0xffd64d26, 0xffd1c3ee, {0x6b70aca8, 0x00000000, 0x000ef8e0, 0x000ef8e0}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {1, 0, 0x0f7caf47, 0x10b193db, 0x3e72960a, 0x0023d068, 0x00000000, 0x00000000, 0x0003627b, 0xfff4c7a9, 0x0069d94c, {0x6bc54640, 0x00000000, 0xffdd8980, 0xffdd8980}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {1, 0, 0x1011d643, 0x10a13274, 0x4028c6d7, 0x00234fa2, 0x00000000, 0x00000000, 0xfffd8466, 0xffddbcba, 0xffc8f6e1, {0x6b368188, 0x00000000, 0x00120220, 0x00120220}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {1, 0, 0x11078000, 0x10878000, 0x3fff8000, 0x00019614, 0xfffaf89d, 0x002f7308, 0xffd55515, 0x00000000, 0x00000000, {0x6b440320, 0xfff08d20, 0x000e73a0, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {1, 0, 0x11078000, 0x10878000, 0x3fff8000, 0x0007510e, 0xffa764c1, 0xff9dc03e, 0xffd36432, 0x00000000, 0x00000000, {0x6b746ae0, 0x001fe640, 0x00018e20, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {1, 0, 0x11078000, 0x10878000, 0x3fff8000, 0xfffa12bd, 0xffee2f82, 0x002e3c21, 0xffd321eb, 0x00000000, 0x00000000, {0x6b746ae0, 0xfff10920, 0x00018d00, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {1, 0, 0x11078000, 0x10878000, 0x3fff8000, 0xfffec1fa, 0xffc2d174, 0xff9db957, 0xffd46bd0, 0x00000000, 0x00000000, {0x6b440320, 0x00203300, 0x000e8a80, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {1, 0, 0x11308faf, 0x10a1329d, 0x4028c6d2, 0x0023ce77, 0x00000000, 0x00000000, 0xfffe3ee4, 0xffddbc83, 0xffc8f6e8, {0x6b366f58, 0x00000000, 0x00121a60, 0x00121a60}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {1, 0, 0x11723aef, 0x1091eca3, 0x400b0efd, 0x00293852, 0x00000000, 0x00000000, 0x0004ab92, 0xffd64d71, 0xffd1c409, {0x6b70acc0, 0x00000000, 0x000ef880, 0x000ef880}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {1, 1, 0x09f11ae0, 0x10d336f9, 0x3f3b0189, 0x00293ca8, 0x00000000, 0x00000000, 0xfff6d20e, 0xffde58db, 0x00575503, {0x6bb40b00, 0x00000000, 0xffe3b800, 0xffe3b800}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {1, 1, 0x0f7cb49b, 0x10b19494, 0x3e729772, 0x00234fa4, 0x00000000, 0x00000000, 0x0004c64e, 0xfff4c638, 0x0069d67b, {0x6bc55bf0, 0x00000000, 0xffdd5e20, 0xffdd5e20}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {1, 1, 0x11078000, 0x10878000, 0x3fff8000, 0x00009986, 0xfffaf7e9, 0x002f7179, 0xffd4682a, 0x00000000, 0x00000000, {0x6b440320, 0xfff07480, 0x000e8ac0, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {1, 1, 0x11078000, 0x10878000, 0x3fff8000, 0x000c983f, 0xffa76326, 0xff9dbfa7, 0xffd32178, 0x00000000, 0x00000000, {0x6b746ae0, 0x001fcca0, 0x00018ce0, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {1, 1, 0x11078000, 0x10878000, 0x3fff8000, 0xfffc8e92, 0xffee2f3a, 0x002e3bf8, 0xffd36394, 0x00000000, 0x00000000, {0x6b746ae0, 0xfff0fd00, 0x00018e40, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
        {1, 1, 0x11078000, 0x10878000, 0x3fff8000, 0xfffcb6d5, 0xffc2ced1, 0xff9db62f, 0xffd5550a, 0x00000000, 0x00000000, {0x6b440320, 0x00200020, 0x000e7380, 0x00000000}, 0xfefefeff}, /* 20653 triangles from task 44650 */
};
static const Hud13Row hud13Xlu[] = {
        {0, 1, 0x1118092e, 0x1223501a, 0x40107fde, 0x001b7372, 0x00000000, 0x00000000, 0xffffa84e, 0xffe4881c, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xff0000e4}, /* 41306 triangles (2 packets) from task 44650 */
        {0, 1, 0x113b929c, 0x1223501a, 0x40107fde, 0x001b7372, 0x00000000, 0x00000000, 0xffffa84e, 0xffe4881c, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xff0000e4}, /* 41306 triangles (2 packets) from task 44650 */
        {0, 1, 0x113f93ac, 0x1223501a, 0x40107fde, 0x001e2d73, 0x00000000, 0x00000000, 0xffffa847, 0xffe48816, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xff0000e4}, /* 41306 triangles (2 packets) from task 44650 */
        {1, 1, 0x111688c8, 0x1223501a, 0x40107fde, 0x001d6964, 0x00000000, 0x00000000, 0xffffa849, 0xffe4880b, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xff0000e4}, /* 41306 triangles (2 packets) from task 44650 */
};

/* The game packets of mode 0 that cross the scissor: {tile form,
   right-major, crossing (1: the right edge, 2: the top edge), then the
   words of Hud13Row}. No game triangle of mode 1 crosses the scissor. */
static const struct {
    unsigned form, right, crossing;
    uint32_t s, t, w, dsdx, dtdx, dwdx, dsdy, dtdy, dwdy;
    uint32_t depth[4];
    uint32_t shade;
} hud13Cross[] = {
        {1, 1, 1, 0x09f11ae0, 0x10d336f9, 0x3f3b0189, 0x00293ca8, 0x00000000, 0x00000000, 0xfff6d20e, 0xffde58db, 0x00575503, {0x6bb40b00, 0x00000000, 0xffe3b800, 0xffe3b800}, 0xfefefeff}, /* p10 */
        {1, 0, 1, 0x0a11d13a, 0x1091ecb6, 0x400b0f04, 0x00293d29, 0x00000000, 0x00000000, 0x0004dc16, 0xffd64d26, 0xffd1c3ee, {0x6b70aca8, 0x00000000, 0x000ef8e0, 0x000ef8e0}, 0xfefefeff}, /* p14 */
        {1, 0, 1, 0x11723aef, 0x1091eca3, 0x400b0efd, 0x00293852, 0x00000000, 0x00000000, 0x0004ab92, 0xffd64d71, 0xffd1c409, {0x6b70acc0, 0x00000000, 0x000ef880, 0x000ef880}, 0xfefefeff}, /* p15 */
        {1, 0, 1, 0x09f11ae0, 0x10d336f9, 0x3f3b0189, 0x00293813, 0x00000000, 0x00000000, 0xfff72e67, 0xffde597a, 0x00575509, {0x6bb40b00, 0x00000000, 0xffe3ce00, 0xffe3ce00}, 0xfefefeff}, /* p13 */
        {1, 1, 2, 0x11078000, 0x10878000, 0x3fff8000, 0x000c983f, 0xffa76326, 0xff9dbfa7, 0xffd32178, 0x00000000, 0x00000000, {0x6b746ae0, 0x001fcca0, 0x00018ce0, 0x00000000}, 0xfefefeff}, /* p8 */
        {1, 0, 2, 0x11078000, 0x10878000, 0x3fff8000, 0xfffa12bd, 0xffee2f82, 0x002e3c21, 0xffd321eb, 0x00000000, 0x00000000, {0x6b746ae0, 0xfff10920, 0x00018d00, 0x00000000}, 0xfefefeff}, /* p11 */
        {1, 1, 2, 0x11078000, 0x10878000, 0x3fff8000, 0xfffc8e92, 0xffee2f3a, 0x002e3bf8, 0xffd36394, 0x00000000, 0x00000000, {0x6b746ae0, 0xfff0fd00, 0x00018e40, 0x00000000}, 0xfefefeff}, /* p9 */
        {1, 0, 2, 0x11078000, 0x10878000, 0x3fff8000, 0x0007510e, 0xffa764c1, 0xff9dc03e, 0xffd36432, 0x00000000, 0x00000000, {0x6b746ae0, 0x001fe640, 0x00018e20, 0x00000000}, 0xfefefeff}, /* p12 */
        {0, 1, 1, 0x1217a26e, 0x11d951f3, 0x40107fde, 0x00103c8e, 0x0000638e, 0x00000000, 0xfffee71a, 0xffef3c54, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* p44 */
        {0, 1, 1, 0x11794e11, 0x11d5868c, 0x40107fde, 0x0011f7cf, 0xffffcd01, 0x00000000, 0xfffe2ed0, 0xffef7aac, 0x00000000, {0x6b01a460, 0x00000000, 0x00000000, 0x00000000}, 0xfefefeff}, /* p43 */
};

/* A case of mode m on tile form f (0: the clamped tile, 1: the other), with the game's registers (mode 0's most
   common primitive and environment, which neither mode reads, the most common blend colour and K5, and the fog), the game's shade of the mode with
   its fraction 0.5, the depth words of the game's most common triangle (Z 219,149 with no slope) over memory nearer
   than it (MEMORY13), and the S, T, W and steps of the first game triangle of the form. Mode 0 draws left-major
   (geometry 0) and mode 1 right-major (geometry 1), as the game's triangles of each. */
enum { MEMORY13 = 0x30000 };
static Case *hud13(const char *name, unsigned m, unsigned f) {
    Case *k = addRaw(name, m ? 0x082c3f : 0x08ac3f, m ? 0x00504240 : 0x0f0a4000, 0x121824, 0xff33ffff);
    k->layout = (m ? HUD13_IA4C_LAYOUT : HUD13_CI8C_LAYOUT) + f + 1;
    k->primitive = 0;
    k->primitiveLevel = 0;
    k->environment = 0;
    k->fog = 0x000000ff;
    k->blend = 0x00000020;
    k->k5 = 0xff;
    k->shadeOffset = 0x8000;
    k->geometry = m; /* every game triangle of mode 1 is right-major */
    k->gameDepth = 1;
    k->depthWords[0] = 0x6b01a460;
    k->depth = packed(MEMORY13);
    const unsigned count = m ? sizeof hud13Xlu / sizeof hud13Xlu[0] : sizeof hud13Pass / sizeof hud13Pass[0];
    for (unsigned i = 0; i < count; i++) {
        const Hud13Row *g = m ? &hud13Xlu[i] : &hud13Pass[i];
        if (g->form != f) continue;
        k->shade = g->shade;
        k->s = (int32_t)g->s;
        k->t = (int32_t)g->t;
        k->w = (int32_t)g->w;
        k->dsdx = (int32_t)g->dsdx;
        k->dtdx = (int32_t)g->dtdx;
        k->dsdy = (int32_t)g->dsdy;
        k->dtdy = (int32_t)g->dtdy;
        break;
    }
    return k;
}

/* A texel coordinate of the S or T word at the game's W 0x40107fde: texels past the tile's origin 256.5. */
static int32_t hud13Coord(double texels) {
    return (int32_t)((texels + 256.5) * 1048576.0 * (double)0x40107fde / (double)0x40000000);
}

static void depthWords13Cases(void) {
    static const char *const prefixes[] = {"open-pass1tlut13", "open-xlu1full13"};
    static const char *const forms[2][2] = {{"ci8c", "ci8w"}, {"ia4c", "ia4w"}};
    char name[64];
    Case *k;
    const unsigned first = caseCount;
    for (unsigned m = 0; m < 2; m++) {
        const char *p = prefixes[m];
        /* The game's triangles: the shade, the S, T and W starts, their steps along x and y, and the four depth words
           of each, on the case triangle of its major (bit 23 of the command set is left-major, as raster.c). Game
           triangles that differ only in their edges and in the steps along their major edge are one case: the major
           edge of the case is vertical, so its steps along it are those along y. */
        const unsigned count = m ? sizeof hud13Xlu / sizeof hud13Xlu[0] : sizeof hud13Pass / sizeof hud13Pass[0];
        for (unsigned i = 0; i < count; i++) {
            const Hud13Row *g = m ? &hud13Xlu[i] : &hud13Pass[i];
            snprintf(name, sizeof name, "%s-g%u-%s-%s", p, i, forms[m][g->form], g->right ? "rm" : "lm");
            k = hud13(name, m, g->form);
            k->geometry = g->right;
            k->shade = g->shade;
            k->s = (int32_t)g->s;
            k->t = (int32_t)g->t;
            k->w = (int32_t)g->w;
            k->dsdx = (int32_t)g->dsdx;
            k->dtdx = (int32_t)g->dtdx;
            k->dwdx = (int32_t)g->dwdx;
            k->dsdy = (int32_t)g->dsdy;
            k->dtdy = (int32_t)g->dtdy;
            k->dwdy = (int32_t)g->dwdy;
            memcpy(k->depthWords, g->depth, sizeof k->depthWords);
        }
        /* S and T starts across each tile, its edges and its clamp or wrap, and the game's least and greatest start
           (texels past the origin), with steps of one texel a pixel along the axis and 0.06 along the other. */
        static const double starts[2][2][2][6] = {
            {{{-3.3, 0.0, 15.4, 31.8, 32.7, 40.0}, {-3.3, 14.4, 31.8, 56.2, 63.6, 70.0}},
             {{-95.5, -3.3, 7.6, 15.4, 22.5, 40.0}, {-3.3, 8.0, 15.4, 17.2, 31.8, 40.0}}},
            {{{-3.3, 7.6, 15.4, 16.6, 19.2, 24.0}, {-3.3, 15.4, 31.8, 33.4, 40.0, 70.0}},
             {{-3.3, 7.6, 15.4, 16.6, 19.2, 24.0}, {-3.3, 15.4, 31.8, 33.4, 40.0, 70.0}}},
        };
        for (unsigned f = 0; f < 2; f++)
            for (unsigned axis = 0; axis < 2; axis++)
                for (unsigned i = 0; i < 6; i++) {
                    const double start = starts[m][f][axis][i];
                    snprintf(name, sizeof name, "%s-%s-%c%d", p, forms[m][f], axis ? 't' : 's', (int)(start * 10));
                    k = hud13(name, m, f);
                    k->s = hud13Coord(axis ? 5.3 : start);
                    k->t = hud13Coord(axis ? start : 5.3);
                    k->dsdx = axis ? hud13Coord(0.06) - hud13Coord(0) : hud13Coord(1) - hud13Coord(0);
                    k->dtdy = axis ? hud13Coord(1) - hud13Coord(0) : hud13Coord(0.06) - hud13Coord(0);
                    k->dtdx = k->dsdy = 0;
                }
        /* Memory coverage 0 to 6 under the partly covered pixels of the minor edge (7 is the memory of every other
           case), and five memory colours with coverage, stored dz bits and memory depths. */
        for (unsigned memory = 0; memory < 7; memory++) {
            snprintf(name, sizeof name, "%s-cvg%u", p, memory);
            k = hud13(name, m, 0);
            k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
            k->coverage = (uint8_t)(memory & 3);
        }
        static const uint16_t colors[] = {0x1085, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
        for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
            snprintf(name, sizeof name, "%s-mem%u", p, c);
            k = hud13(name, m, 0);
            k->color = colors[c];
            k->coverage = (uint8_t)(c & 3);
            k->depth = (uint16_t)(packed(MEMORY13 + 0x1000 * c) | (c & 3));
            k->delta = (uint8_t)(c & 3);
        }
        /* The other major (mode 1: left-major, which the game does not draw), each scissor edge, each pair of edges
           (left-major), and right-major across the right edge, the top edge and both, on each tile form. The game's
           triangles of mode 0 cross the right and the top scissor edges, never two edges; those of mode 1 cross none. */
        static const unsigned geometries[] = {1, 2, 3, 19, 20, 21, 24, 25, 26, 33, 28, 29};
        static const char *const geometryNames[] = {"othermajor", "right", "left", "bottom", "top", "topleft",
                                                    "bottomleft", "bottomright", "topright", "rmright", "rmtop",
                                                    "rmtopright"};
        for (unsigned f = 0; f < 2; f++)
            for (unsigned g = 0; g < sizeof geometries / sizeof geometries[0]; g++) {
                snprintf(name, sizeof name, "%s-%s-%s", p, forms[m][f], geometryNames[g]);
                k = hud13(name, m, f);
                k->geometry = g || !m ? geometries[g] : 0;
                k->coverage = 1;
                k->color &= ~1u;
            }
        /* Texel steps: on mode 0's tile ci8w, each step word alone at the least and the greatest value of the game's
           triangles of mode 0 (S and T along x and y, W along x and y). Mode 1's game triangles have one set of
           steps (S along x 27.45 to 30.18, S along y -0.34, T along y -27.47, no W step), so its cases take steps
           that the game does not have: magnification, minification, negative and cross-axis steps, and W steps. */
        static const struct { unsigned word; int32_t value; } steps[2][12] = {
            {{0, (int32_t)0xfffa12bd}, {0, 0x00293d29}, {1, (int32_t)0xffa76326}, {1, 0x0002d03c},
             {2, (int32_t)0xffd32178}, {2, 0x0004dc16}, {3, (int32_t)0xffd64d26}, {3, 0},
             {4, (int32_t)0xff9db62f}, {4, 0x002f7308}, {5, (int32_t)0xffc8f6e1}, {5, 0x0069d94c}},
            {{0, 0x00080000}, {0, 0x00400000}, {0, (int32_t)0xffe40000}, {1, 0x001b0000},
             {1, (int32_t)0xffe40000}, {2, 0x001b0000}, {2, (int32_t)0xffe40000}, {3, 0x001b0000},
             {3, (int32_t)0xfff80000}, {3, (int32_t)0xffc00000}, {4, 0x00300000}, {5, (int32_t)0xffd00000}},
        };
        static const char *const stepNames[] = {"dsdx", "dtdx", "dsdy", "dtdy", "dwdx", "dwdy"};
        for (unsigned i = 0; i < 12; i++) {
            const int32_t v = steps[m][i].value;
            snprintf(name, sizeof name, "%s-%s%s%x", p, stepNames[steps[m][i].word], v < 0 ? "-" : "",
                     (unsigned)(v < 0 ? -v : v));
            k = hud13(name, m, m ? 0 : 1);
            int32_t *field[] = {&k->dsdx, &k->dtdx, &k->dsdy, &k->dtdy, &k->dwdx, &k->dwdy};
            *field[steps[m][i].word] = v;
        }
        /* Flat W: the game's least and greatest (15,986 and 16,424). */
        static const uint32_t ws[] = {0x3e729700, 0x402874c3};
        for (unsigned i = 0; i < 2; i++) {
            snprintf(name, sizeof name, "%s-w%04x", p, (unsigned)(ws[i] >> 16));
            hud13(name, m, 0)->w = (int32_t)ws[i];
        }
        /* Shades: the game's other shade (mode 0: white), then colours and alphas that the game does not have, and
           steps of 4 a pixel along x. */
        static const uint32_t shades[2][9] = {
            {0xffffffff, 0x8040c8ff, 0x000000ff, 0xfefefe00, 0x4080c0ff, 0, 0, 0, 0},
            {0xff000010, 0xff000020, 0xff000040, 0xff00007f, 0xff000080, 0xff0000c8, 0xff0000fe, 0xff0000ff, 0x40c080e4},
        };
        for (unsigned i = 0; i < 9 && shades[m][i]; i++) {
            snprintf(name, sizeof name, "%s-shade%08x", p, shades[m][i]);
            hud13(name, m, 0)->shade = shades[m][i];
        }
        for (unsigned i = 0; i < 2; i++) {
            snprintf(name, sizeof name, "%s-shadedx%s", p, i ? "-4" : "4");
            k = hud13(name, m, 0);
            k->shade = i ? (m ? 0xff8040e4 : 0xfefefeff) : (m ? 0x402040e4 : 0x402040ff);
            k->shadeDx = (i ? -4 : 4) * 65536;
            k->shadeDxColor = !m;
        }
        /* The depth words: the game's most common and steepest (mode 0's triangle with the greatest DzDx), then words
           that the game does not have: a flat triangle at depth exponents 0, 2, 5 and 7, the far plane, all zero, and
           slope words near their limits, each over memory nearer than the start depth, at it, farther, at the
           far plane, and nearer with the stored dz bits 3 over partly covered memory. A depth compare would hide the
           pixels over nearer memory, and a depth update would write the memory. */
        static const struct { uint32_t words[4]; const char *tag; } depths[] = {
            {{0x6b01a460, 0, 0, 0}, "game"},
            {{0x6b746ae0, 0x001fe640, 0x00018e20, 0}, "gamesteep"},
            {{0x10000000, 0, 0, 0}, "e0"},
            {{0x60000000, 0, 0, 0}, "e2"},
            {{0x7c000000, 0, 0, 0}, "e5"},
            {{0x7f800000, 0, 0, 0}, "e7"},
            {{0x7fffe000, 0, 0, 0}, "far"},
            {{0, 0, 0, 0}, "zero"},
            {{0x6b01a460, 0x7fff0000, 0x80010000, 0x80010000}, "steep"},
        };
        static const char *const memories[] = {"near", "start", "farther", "farplane", "near-dz3"};
        /* near: 0x2000 nearer than the start depth (none for a start below 0x2000); near-dz3: the same with the
           stored dz bits 3 over partly covered memory. */
        for (unsigned d = 0; d < sizeof depths / sizeof depths[0]; d++)
            for (unsigned i = 0; i < 5; i++) {
                if (i == 0 && depths[d].words[0] >> 13 < 0x2000) continue; /* no depth is nearer than 0 */
                if (i == 3 && packed(depths[d].words[0] >> 13) == 0xfffc) continue; /* the start is the far plane */
                snprintf(name, sizeof name, "%s-z%s-%s", p, depths[d].tag, memories[i]);
                k = hud13(name, m, 0);
                memcpy(k->depthWords, depths[d].words, sizeof k->depthWords);
                /* The steepest words are those of one game triangle of mode 0, which is left-major: mode 1 draws them
                   on that major too. Mode 1's game triangles have a flat depth, so for mode 1 they are beyond the
                   game. */
                if (m && d == 1) k->geometry = 0;
                const unsigned z = depths[d].words[0] >> 13;
                if (i == 0) k->depth = packed(z - 0x2000);
                if (i == 1) k->depth = packed(z);
                if (i == 2) k->depth = packed(z + 0x800 > 0x3fffb ? 0x3fffb : z + 0x800);
                if (i == 3) k->depth = 0xfffc;
                if (i == 4) {
                    k->depth = (uint16_t)(packed(z > 0x2000 ? z - 0x2000 : 0) | 3);
                    k->delta = 3;
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
        /* Registers that the modes do not read, with game values: K5 42, the blend colour 1, a primitive and an
           environment of game triangles. */
        snprintf(name, sizeof name, "%s-k5-42", p);
        hud13(name, m, 0)->k5 = 42;
        snprintf(name, sizeof name, "%s-blend1", p);
        hud13(name, m, 0)->blend = 0x00000001;
        snprintf(name, sizeof name, "%s-prime2b26000", p);
        hud13(name, m, 0)->primitive = 0xe2b26000;
        snprintf(name, sizeof name, "%s-envffe6b6c8", p);
        hud13(name, m, 0)->environment = 0xffe6b6c8;
    }
    /* Mode 0's game packets that cross the scissor, each with its planes and depth words on the geometry of its major
       and edge: left-major across the right edge (2) or the top edge (20), right-major across the right edge (33) or
       the top edge (28). */
    for (unsigned i = 0; i < sizeof hud13Cross / sizeof hud13Cross[0]; i++) {
        snprintf(name, sizeof name, "open-pass1tlut13-x%u-%s-%s-%s", i, forms[0][hud13Cross[i].form],
                 hud13Cross[i].crossing == 1 ? "right" : "top", hud13Cross[i].right ? "rm" : "lm");
        k = hud13(name, 0, hud13Cross[i].form);
        k->geometry = hud13Cross[i].right ? (hud13Cross[i].crossing == 1 ? 33 : 28) : (hud13Cross[i].crossing == 1 ? 2 : 20);
        k->shade = hud13Cross[i].shade;
        k->s = (int32_t)hud13Cross[i].s;
        k->t = (int32_t)hud13Cross[i].t;
        k->w = (int32_t)hud13Cross[i].w;
        k->dsdx = (int32_t)hud13Cross[i].dsdx;
        k->dtdx = (int32_t)hud13Cross[i].dtdx;
        k->dwdx = (int32_t)hud13Cross[i].dwdx;
        k->dsdy = (int32_t)hud13Cross[i].dsdy;
        k->dtdy = (int32_t)hud13Cross[i].dtdy;
        k->dwdy = (int32_t)hud13Cross[i].dwdy;
        memcpy(k->depthWords, hud13Cross[i].depth, sizeof k->depthWords);
    }
    /* Mode 1 blends with the colour memory: memory at the least and the greatest 5-bit colour under the game's pixels
       of mode 1 per channel, (3, 2, 2) and (28, 28, 28), with coverage 7. */
    hud13("open-xlu1full13-memgamelo", 1, 0)->color = 0x1885;
    hud13("open-xlu1full13-memgamehi", 1, 0)->color = 0xe739;
    /* Right-major across the left edge (30), the top and the left edges (31) and the bottom edge (32), on each tile
       form of each mode. Every game triangle of mode 1 is right-major. The game's triangles cross none of these
       edges. */
    static const unsigned rmGeometries[] = {30, 31, 32};
    static const char *const rmNames[] = {"rmleft", "rmtopleft", "rmbottom"};
    for (unsigned m = 0; m < 2; m++)
        for (unsigned f = 0; f < 2; f++)
            for (unsigned g = 0; g < 3; g++) {
                snprintf(name, sizeof name, "%s-%s-%s", m ? "open-xlu1full13" : "open-pass1tlut13", forms[m][f],
                         rmNames[g]);
                k = hud13(name, m, f);
                k->geometry = rmGeometries[g];
                k->coverage = 1;
                k->color &= ~1u;
            }
    for (unsigned i = first; i < caseCount; i++) cases[i].seed = 0xa800 + (i - first);
}

/* Segment 13: from task 39,505, picture tasks stop at "triangle cycle or combiner" in the mode 182c3f
   04d04a50 / ff9880 f514feff. That is the opened 182c3f 04d049f8 (fogXlu2UpdateCases) without antialiasing, colour on
   coverage and the depth update, with full coverage: the first cycle is TEXEL0, alpha TEXEL0 * SHADE; the second is
   (SHADE - ENVIRONMENT) * COMBINED + PRIMITIVE, alpha COMBINED * ENVIRONMENT; the blender is the fog blend, then the
   FORCE_BL alpha blend with image read; translucent depth with a compare. A development survey of the segment
   found 1,382 triangles in 448 tasks from 39,505 to 44,939, all over the IA8 64 x 64 tile of fog13ia8,
   with the primitive 00000000, the environment and fog 000000ff, the blend colour 00000001 and K5
   255. Every game triangle but one has both depth slopes (one has dz/dy 0), so the cases have the slopes of a game
   triangle of their major unless they set others. The cases: S and T starts across the clamp, memory colours and
   coverage, the scissor edges on both majors (also wholly right of it, geometries 102 and 104), texel steps with
   negative and cross-axis steps, the steps and W of game triangles on both majors, flat W, game shades and shade
   steps, the compare of a flat triangle at memory exponents 1 to 7 (flat: beyond the game), the depth words of game
   triangles over crossed and far memory, and the exponent boundaries that game pixels cross. Last in build(). */
static Case *fx13(const char *name) {
    Case *k = addRaw(name, 0x182c3f, 0x04d04a50, 0xff9880, 0xf514feff);
    const double s0 = layouts[FOG13_IA8_LAYOUT].originS, t0 = layouts[FOG13_IA8_LAYOUT].originT;
    k->layout = FOG13_IA8_LAYOUT + 1;
    k->primitive = 0x00000000;
    k->primitiveLevel = 0;
    k->environment = 0x000000ff;
    k->fog = 0x000000ff;
    k->blend = 0x00000001;
    k->k5 = 0xff;
    k->shade = 0x313654ff; /* the most common exact game shade, (49, 54, 84) (315 triangles) */
    k->gameAlpha = 1; /* the game's shade alpha: 255.5 at the start vertex, flat */
    k->alpha16[0] = 0x00ff8000;
    /* The depth words of task 44,581 (left-major), of the most common game slope class at exponent 4. A right-major
       case gets those of task 44,585 (fx13Major). */
    k->z = 0x3dce0;
    k->dzdx = 0x0006a9e0;
    k->dzdy = 0xffc91b80;
    k->depth = packed(0x3e2c4); /* game memory farther than the triangle (exponent 5, the start of task 43,272) */
    k->w = 0x40000000;
    k->s = (int32_t)((s0 + 3.7) * 1048576.0);
    k->t = (int32_t)((t0 + 5.2) * 1048576.0);
    k->dsdx = 0x90000;
    k->dtdy = 0x130000;
    return k;
}

/* Sets the geometry of a case of fx13. A right-major case with the depth words of fx13 gets those of a right-major game
   triangle of the same class (task 44,585). */
static void fx13Major(Case *k, unsigned geometry) {
    const int right =
        geometry == 1 || (geometry >= 28 && geometry <= 33) || geometry == 101 || geometry == 103 || geometry == 104;
    k->geometry = geometry;
    if (right && k->z == 0x3dce0 && k->dzdx == 0x0006a9e0 && k->dzdy == 0xffc91b80) {
        k->z = 0x3dc44;
        k->dzdx = 0x0005c760;
        k->dzdy = 0xffcd8b40;
    }
}

static void fogXlu13Cases(void) {
    const double s0 = layouts[FOG13_IA8_LAYOUT].originS, t0 = layouts[FOG13_IA8_LAYOUT].originT;
    char name[64];
    Case *k;
    const unsigned first = caseCount;
    /* The game's S / W at the start vertex runs from 3.68 before the tile's origin to 64.30 past it, and T / W from
       8.00 before to 64.51 past (the tile clamps past 63). */
    static const double starts[][9] = {
        {-3.7, -0.6, 0.2, 15.4, 31.8, 48.3, 62.6, 63.3, 64.3},
        {-8.0, -0.6, 0.2, 15.4, 31.8, 48.3, 62.6, 63.3, 64.5},
    };
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof starts[0] / sizeof starts[0][0]; i++) {
            snprintf(name, sizeof name, "open-fogxlu13-%c%d", axis ? 't' : 's', (int)(starts[axis][i] * 10));
            k = fx13(name);
            int32_t start = (int32_t)((starts[axis][i] + (axis ? t0 : s0)) * 1048576.0);
            int32_t other = (int32_t)((5.3 + (axis ? s0 : t0)) * 1048576.0);
            k->s = axis ? other : start;
            k->t = axis ? start : other;
            k->dsdx = axis ? 0x40000 : 0x100000;
            k->dtdy = axis ? 0x100000 : 0x40000;
        }
    /* Magnified (1/4 texel a pixel) at both clamp edges of each axis. */
    static const double edges[] = {-0.5, 62.9, 63.4};
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < sizeof edges / sizeof edges[0]; i++) {
            snprintf(name, sizeof name, "open-fogxlu13-mag-%c%d", axis ? 't' : 's', (int)(edges[i] * 10));
            k = fx13(name);
            int32_t start = (int32_t)((edges[i] + (axis ? t0 : s0)) * 1048576.0);
            int32_t other = (int32_t)((20.3 + (axis ? s0 : t0)) * 1048576.0);
            k->s = axis ? other : start;
            k->t = axis ? start : other;
            k->dsdx = k->dtdy = 0x40000;
        }
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-fogxlu13-mem%u", c);
        k = fx13(name);
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(k->depth | (c & 3));
        k->delta = (uint8_t)(c & 3);
    }
    for (unsigned memory = 0; memory < 8; memory++) {
        if (memory == 4 || memory == 7) continue; /* the case mem0 and the constructor's memory */
        snprintf(name, sizeof name, "open-fogxlu13-cvg%u", memory);
        k = fx13(name);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    /* Each set of scissor edges that game triangles cross on the rows inside the scissor, on each major
       (with the number of triangles). Left-major: right (607), top (17), bottom (5), left (6), top and right (16),
       bottom and right (12), top, bottom and right (2), wholly right (218). Right-major: right (260), top (34), bottom
       (1), left (3), top and right (9), bottom and right (11), top, bottom and right (12), wholly right (80). By all
       the corners, without the clip to those rows, the right-major counts are top 32, bottom 0, top and right 13,
       bottom and right 13 and wholly right 77. Geometry 21 (top and left) is a shape that the game does not draw. */
    static const unsigned geometries[] = {1, 2, 3, 19, 20, 26, 25, 23, 21, 102, 33, 28, 32, 30, 29, 101, 103, 104};
    static const char *const geometryNames[] = {
        "rightmajor", "right", "left", "bottom", "top", "topright", "bottomright", "topbottomright", "topleft",
        "outsideright", "rm-right", "rm-top", "rm-bottom", "rm-left", "rm-topright", "rm-bottomright",
        "rm-topbottomright", "rm-outsideright",
    };
    _Static_assert(sizeof geometries / sizeof geometries[0] == sizeof geometryNames / sizeof geometryNames[0],
                   "one name for each geometry");
    for (unsigned g = 0; g < sizeof geometries / sizeof geometries[0]; g++) {
        snprintf(name, sizeof name, "open-fogxlu13-%s", geometryNames[g]);
        k = fx13(name);
        fx13Major(k, geometries[g]);
        k->coverage = 1;
        k->color &= ~1u;
    }
    /* Texel steps along both axes, 1/4 to 11.1 texels a pixel (the game's largest positive dS/dx word, 178). */
    static const int32_t steps[] = {0x40000, 0x80000, 0xc0000, 0x100000, 0x180000, 0x300000, 0x600000, 0xb20000};
    for (unsigned g = 0; g < sizeof steps / sizeof steps[0]; g++) {
        snprintf(name, sizeof name, "open-fogxlu13-step%u", g);
        k = fx13(name);
        k->dsdx = k->dtdy = steps[g];
    }
    /* Steps on one axis, the cross-axis steps (T along x, S along y) and a negative step on each of the four words,
       each left-major and right-major. Most game triangles have dS/dx and dT/dy positive and dT/dx and dS/dy
       negative. Then the game's most negative dS/dx word (-9,361). */
    static const struct { int32_t dsdx, dtdx, dsdy, dtdy; const char *tag; } axes[] = {
        {0x500000, 0, 0, 0x40000, "axis-sx"}, {0x40000, 0, 0, 0x500000, "axis-ty"},
        {0x40000, 0, 0x500000, 0x40000, "axis-sy"}, {0x40000, 0x500000, 0, 0x40000, "axis-tx"},
        {-0x300000, 0, 0, 0x180000, "neg-sx"}, {0x180000, -0x300000, 0, 0x180000, "neg-tx"},
        {0x180000, 0, -0x300000, 0x180000, "neg-sy"}, {0x180000, 0, 0, -0x300000, "neg-ty"},
    };
    for (unsigned right = 0; right < 2; right++)
        for (unsigned g = 0; g < sizeof axes / sizeof axes[0]; g++) {
            snprintf(name, sizeof name, "open-fogxlu13-%s%s", axes[g].tag, right ? "-rm" : "");
            k = fx13(name);
            k->dsdx = axes[g].dsdx;
            k->dtdx = axes[g].dtdx;
            k->dsdy = axes[g].dsdy;
            k->dtdy = axes[g].dtdy;
            fx13Major(k, right);
        }
    k = fx13("open-fogxlu13-neg-sx9361");
    k->dsdx = (int32_t)0xdb6fe217u;
    /* The four texel steps and the W of game triangles: for each major, a triangle near the middle of each sign of each
       step, and those with the largest steps. Each is drawn left-major and right-major. */
    static const struct { unsigned task; uint32_t dsdx, dtdx, dsdy, dtdy, w; } grads[] = {
        {42837, 0xfff99bd1, 0xffeed649, 0x00042fb7, 0x000a7fb6, 0x0c49e76c},
        {44589, 0x00098e18, 0xfff6f8ba, 0xffe77429, 0x004915bf, 0x28ec8c86},
        {44926, 0x00092087, 0xfff6e07a, 0xffe64a24, 0x004c1696, 0x2b6ca926},
        {42836, 0x0002aab2, 0x000577e6, 0xfffe49ea, 0xfffc2c06, 0x05853860},
        {44552, 0x00099434, 0xfff6fcd1, 0xffe82d01, 0x00495ac5, 0x2872b514},
        {39510, 0x000edf3d, 0x000217fc, 0x00077f3a, 0x000e5a87, 0x4016f818},
        {44576, 0x0009326d, 0xfff6b476, 0xffe7ef68, 0x00490ce2, 0x2661b33c},
        {39543, 0xdb6fe217, 0xf16791ca, 0xff63d5db, 0x00000000, 0x3d222ddf},
        {39526, 0xfff40150, 0x0007165a, 0x00104213, 0x0011721b, 0x323a1b8b},
        {44617, 0x0008d7e9, 0xfff74f63, 0xffe88dea, 0x00445068, 0x2535a502},
        {43280, 0x000a8f9a, 0xfff78679, 0xfff082a9, 0x0042598c, 0x2b45949b},
        {39520, 0x000986c2, 0x000790e3, 0x000b45fd, 0xfff13307, 0x360328a0},
        {39524, 0xfffc81d8, 0xfff1af6c, 0xffed902f, 0x000ab15d, 0x368df95b},
        {39528, 0x000b1207, 0x0008a26b, 0x000c19a1, 0xffede981, 0x369fb7ea},
        {42760, 0x0001ed44, 0x00000f7f, 0xfffdca46, 0xfffd18d1, 0x40143ed3},
        {39543, 0xddf16596, 0xf24e6cc7, 0xff757a4f, 0x00065edb, 0x4024d904},
        {39512, 0xffbef7b5, 0xffdea871, 0xff708c26, 0xffd842d7, 0x4043feb0},
    };
    for (unsigned g = 0; g < sizeof grads / sizeof grads[0]; g++)
        for (unsigned right = 0; right < 2; right++) {
            snprintf(name, sizeof name, "open-fogxlu13-grad%u-%u-%s", g, grads[g].task, right ? "rm" : "lm");
            k = fx13(name);
            k->dsdx = (int32_t)grads[g].dsdx;
            k->dtdx = (int32_t)grads[g].dtdx;
            k->dsdy = (int32_t)grads[g].dsdy;
            k->dtdy = (int32_t)grads[g].dtdy;
            k->w = (int32_t)grads[g].w;
            fx13Major(k, right);
        }
    /* Flat texture W: the game's W at the start vertex runs from 1,413 to 16,456 (0x0585 to 0x4048). */
    static const int32_t ws[] = {0x05853860, 0x0c49e76c, 0x20000000, 0x2b6ca926, 0x3d222ddf, 0x40485fa2};
    for (unsigned i = 0; i < sizeof ws / sizeof ws[0]; i++) {
        snprintf(name, sizeof name, "open-fogxlu13-w%04x", (unsigned)(uint16_t)(ws[i] >> 16));
        k = fx13(name);
        k->w = ws[i];
        k->dsdx = 0x100000;
        k->dtdy = 0x180000;
    }
    /* Exact game shades (the start vertex; the colour at the vertices runs from 37 to 208): the next two most common,
       the largest red, green and blue, and the smallest red and green, and blue. Then colour steps along x of 1, 4 and
       8 a pixel, up from the smallest and down from the largest, so that the pixels stay in 37 to 208. */
    static const int32_t shades[][3] = {
        {99, 104, 103}, {59, 65, 97}, {205, 186, 150}, {203, 203, 203}, {172, 186, 208}, {37, 41, 79}, {44, 42, 56},
    };
    for (unsigned i = 0; i < sizeof shades / sizeof shades[0]; i++) {
        snprintf(name, sizeof name, "open-fogxlu13-g%d-%d-%d", shades[i][0], shades[i][1], shades[i][2]);
        k = fx13(name);
        k->shade = 0x000000ff;
        for (unsigned c = 0; c < 3; c++) k->shadeAdd[c] = shades[i][c];
    }
    static const int shadeSteps[] = {1, 4, 8};
    for (unsigned i = 0; i < 6; i++) {
        const int step = (i & 1 ? -1 : 1) * shadeSteps[i / 2];
        snprintf(name, sizeof name, "open-fogxlu13-shadedx%d", step);
        k = fx13(name);
        k->shade = step > 0 ? 0x252931ff : 0xc8c8c8ff;
        k->shadeDx = step * 65536;
        k->shadeDxColor = 1;
    }
    /* The compare of a flat triangle at each memory exponent of the game's (1 to 7), at a depth of the game's on the
       stored step of its exponent: memory one stored step farther (drawn), at the triangle's depth and one step nearer
       (not drawn). At exponent 4 also over partly covered memory. No game triangle is flat: these cases are beyond
       the game, so that every pixel meets the compare edge. */
    static const struct { unsigned e, z, quantum; } flats[] = {
        {1, 0x2f300, 32}, {2, 0x368f0, 16}, {3, 0x3a858, 8}, {4, 0x3dce0, 4}, {5, 0x3e2c4, 2}, {6, 0x3f0bd, 1},
        {7, 0x3f8c0, 1},
    };
    static const char *const offsetNames[] = {"near", "at", "far"};
    for (unsigned f = 0; f < sizeof flats / sizeof flats[0]; f++)
        for (unsigned m = 0; m < (flats[f].e == 4 ? 2u : 1u); m++)
            for (unsigned o = 0; o < 3; o++) {
                snprintf(name, sizeof name, "open-fogxlu13-e%u-%s%s", flats[f].e, offsetNames[o], m ? "-m1" : "");
                k = fx13(name);
                k->z = flats[f].z;
                k->dzdx = k->dzdy = 0;
                k->depth = packed(flats[f].z + (unsigned)((int)o - 1) * flats[f].quantum);
                if (m) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
    /* The depth words of game triangles: for each major, the most common at each start exponent of the game's (0 to
       6), then for each bit length of the summed integer slopes not yet in the list the most common with
       it. Over memory that the triangle crosses, its depth at x 10, y 3 (x 18, y 3 right-major), or
       at x 6, y 1 (x 22, y 1) where that leaves the depth range, with the stored dz log 0 over full memory and 4 over
       partly covered memory; then over the far plane. The slopes marked beyond take the depth of some pixels of the
       case triangle past the game's pixel depths (86,176 to 258,291). */
    static const struct { int z; uint32_t dzdx, dzdy; const char *tag; } slopes[] = {
        {0x0812f, 0xffe9d000, 0x00b45640, "e0s8"}, /* task 42835, beyond */
        {0x2b63b, 0x0061d640, 0xffcb7920, "e1s8"}, /* task 42840 */
        {0x2ee4b, 0x00c78200, 0xff885bc0, "e1s9"}, /* task 42838 */
        {0x368f8, 0xfff0d560, 0x000be120, "e2s5"}, /* task 42827 */
        {0x30abf, 0x01db5180, 0xfed62380, "e2s10"}, /* task 42837, beyond */
        {0x3abbd, 0xfffa2b00, 0x00030fc0, "e3s4"}, /* task 42792 */
        {0x3a85f, 0xfff56ae0, 0x00078d60, "e3s5"}, /* task 42824 */
        {0x3dce0, 0x0006a9e0, 0xffc91b80, "e4s6"}, /* task 44581 */
        {0x3d91a, 0x00065bc0, 0xffc3cb00, "e4s7"}, /* task 44909 */
        {0x3eff2, 0xfffe4080, 0x00008840, "e5s1"}, /* task 39542 */
        {0x3e90e, 0x00005260, 0xfffc76a0, "e5s2"}, /* task 39524 */
        {0x3e9a7, 0x000416a0, 0x00025120, "e5s3"}, /* task 39536 */
        {0x3e2c4, 0x0003e7e0, 0xffe0ca20, "e5s6"}, /* task 43272 */
        {0x3f0bd, 0x000052a0, 0x0000a560, "e6s0"}, /* task 39545 */
    };
    static const struct { int z; uint32_t dzdx, dzdy; const char *tag; } rightSlopes[] = {
        {0x1191f, 0xffc8e640, 0x00293080, "e0s7"}, /* task 42833, beyond */
        {0x2daf5, 0xffe6c300, 0x00140200, "e1s6"}, /* task 42830 */
        {0x37f32, 0xfff2c060, 0x000a2b20, "e2s5"}, /* task 42826 */
        {0x341b4, 0xff70b6a0, 0x006392e0, "e2s8"}, /* task 42835 */
        {0x359a2, 0xff76a540, 0x008c0f80, "e2s9"}, /* task 42767 */
        {0x328f1, 0xfe5b0840, 0x0117c860, "e2s10"}, /* task 42836, beyond */
        {0x3ab0b, 0xfff8ea60, 0x0003ab60, "e3s4"}, /* task 42819 */
        {0x3d2a8, 0xfffb0660, 0x0000cb20, "e4s3"}, /* task 42808 */
        {0x3dc44, 0x0005c760, 0xffcd8b40, "e4s6"}, /* task 44585 */
        {0x3ef26, 0xfffe3d80, 0x00008640, "e5s1"}, /* task 39542 */
        {0x3e8db, 0x000057a0, 0xfffc88e0, "e5s2"}, /* task 39525 */
        {0x3e2c4, 0x0003d900, 0xffe0ffc0, "e5s6"}, /* task 43272 */
        {0x3f0b4, 0xffffabc0, 0x00005420, "e6s0"}, /* task 39545 */
    };
    static const char *const memories[] = {"cross-log0", "cross-log4-m1", "far"};
    static const char *const starts13[] = {"start-log0", "start-log4-m1"};
    for (unsigned right = 0; right < 2; right++) {
        const unsigned count = right ? sizeof rightSlopes / sizeof rightSlopes[0] : sizeof slopes / sizeof slopes[0];
        for (unsigned g = 0; g < count; g++)
            for (unsigned m = 0; m < 3; m++) {
                const int z = right ? rightSlopes[g].z : slopes[g].z;
                const uint32_t dzdx = right ? rightSlopes[g].dzdx : slopes[g].dzdx;
                const uint32_t dzdy = right ? rightSlopes[g].dzdy : slopes[g].dzdy;
                int64_t at = (int64_t)z +
                             ((right ? -6 : 6) * (int64_t)(int32_t)dzdx + 3 * (int64_t)(int32_t)dzdy) / 8192;
                if (at < 0 || at > 0x3fffe)
                    at = (int64_t)z + ((right ? -2 : 2) * (int64_t)(int32_t)dzdx + (int64_t)(int32_t)dzdy) / 8192;
                const int start = at < 0 || at > 0x3fffe;
                if (start) at = z;
                snprintf(name, sizeof name, "open-fogxlu13-z%s%s-%s", right ? "rm" : "",
                         right ? rightSlopes[g].tag : slopes[g].tag, start && m < 2 ? starts13[m] : memories[m]);
                k = fx13(name);
                k->geometry = right;
                k->z = (uint32_t)z;
                k->dzdx = dzdx;
                k->dzdy = dzdy;
                k->depth = m == 2 ? 0xfffc : (uint16_t)(packed((unsigned)at) | (m ? 1 : 0));
                if (m == 1) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
    }
    /* A triangle that crosses each exponent boundary that game pixels cross (0/1 to 5/6), along x (64 depth units a
       pixel) at x 10: over full memory farther than all its pixels, so that it writes on both sides of the boundary,
       and over partly covered memory at the boundary, so that the compare splits the triangle there. Its dz/dy is 0,
       as that of one game triangle. */
    static const unsigned boundaries[] = {0x20000, 0x30000, 0x38000, 0x3c000, 0x3e000, 0x3f000};
    for (unsigned b = 0; b < sizeof boundaries / sizeof boundaries[0]; b++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "open-fogxlu13-zb%05x-%s", boundaries[b], m ? "at-m1" : "over");
            k = fx13(name);
            k->z = boundaries[b] - 6 * 64;
            k->dzdx = 64u << 13;
            k->dzdy = 0;
            k->depth = packed(boundaries[b] + (m ? 0 : 1024));
            if (m) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned i = first; i < caseCount; i++) cases[i].seed = 0xa000 + (i - first);
}

/* Segment 14: from task 7,084, picture tasks stop at "triangle cycle or combiner" in the mode 1dac3f
   0c184a50 / 26a004 151092ff. That is the opened 19ac3f 0c184a50 / 26a004 151092ff (opened[] in raster_mode.c,
   "translucent depth, two-cycle mip") with detail texturing. The first cycle blends TEXEL0 and TEXEL1 by the LOD
   fraction on both colour and alpha: the second cycle is (COMBINED - ENVIRONMENT) * SHADE + PRIMITIVE, alpha COMBINED * SHADE; the blender is the FORCE_BL
   alpha blend with image read; translucent depth with a compare and no update; full coverage. A development survey of
   the segment, which stops at STATE 33,861 of 88,987, found 327 triangles in 138 tasks from
   7,084 to 9,372, all over the tiles of det14 (the TLUT 18439655 on 323, 47f72b25 on 4), with the primitive, the
   environment and the fog 000000ff, the blend colour 00000001, K5 255 and the minimum level 18. No other recording
   of the survey reaches the mode. No game pixel passes the depth compare: memory is nearer than or at the depth of
   every pixel that reaches the test. So every case that draws is beyond the game in its memory depth; the cases that
   keep the game's memory draw nothing. Last in build(). */

/* The texel steps, W and W steps of game triangles: for each major and each LOD mask of
   the game's, the triangles that together have each sign of each step at that mask, and
   the one with the largest cross-axis steps, kept where the triangle has a pixel (no
   pick of the LOD mask 0 has one). Words as the packet holds them. Entry 0 (left-major)
   and entry 8 (right-major), task 9,344 at level 2, are the texture of det14(). */
static const struct { unsigned right, task; uint32_t dsdx, dtdx, dsdy, dtdy, w, dwdx, dwdy; } det14Grads[] = {
    {0, 9344, 0x0021534d, 0xffbeb341, 0x00009532, 0xffe99d83, 0x3ec78270, 0x004a7df9, 0x003ff2e1},
    {0, 7671, 0x0034b7a2, 0xffcc60a0, 0xfffefd4c, 0xffc855d1, 0x3ebc8286, 0x0067cae0, 0x00486c53},
    {0, 7692, 0x00157899, 0xffbbbbd3, 0xffe91673, 0xfff3c3b0, 0x3f2ee7d0, 0x002df8bf, 0x00173c5f},
    {0, 7618, 0x00669c7a, 0xff834d1e, 0x001b0b4d, 0xff8ec7a0, 0x3e8d5dc3, 0x00e49d47, 0x0085ea97},
    {0, 7695, 0xfffbe506, 0xff91ff3f, 0xffd393e8, 0xffc542f7, 0x3e1cfdaf, 0x00ecd932, 0x00bca2f9},
    {0, 7125, 0x0070f494, 0xfefcf209, 0x0004f3d7, 0xff7b3c0b, 0x3ee25cd2, 0x00e73e88, 0x007249ec},
    {0, 7682, 0xffc6001c, 0xfe7b00c2, 0xff86003c, 0xfe8d00b9, 0x3e3924d0, 0x0386fe3c, 0x0362fe4e},
    {0, 7703, 0xffe3ffc9, 0xff5b5997, 0xffd39c91, 0xffb8207c, 0x3e0361b6, 0x01a0663f, 0x00f001d1},
    {1, 9344, 0x001ea25d, 0xffc3dd69, 0x0001ccd0, 0xffe73303, 0x3ec78270, 0x0041de5d, 0x0043de61},
    {1, 7671, 0x003776de, 0xffce351d, 0xfffe44c3, 0xffc7a3de, 0x3ef2821a, 0x00688a58, 0x0048b7f4},
    {1, 7694, 0x00170c55, 0xffbb3c86, 0xffea04bd, 0xfff62bd3, 0x3f183b01, 0x002db723, 0x00172997},
    {1, 7618, 0x0052c39d, 0xffb260fe, 0x00170c59, 0xff979dc3, 0x3ef6f681, 0x00a4011e, 0x007986ed},
    {1, 7620, 0x006400b9, 0xff87a75a, 0x0010ea2e, 0xff9ba77f, 0x3ef0151c, 0x00dabfc2, 0x006fc64c},
    {1, 9352, 0x00360063, 0xffbfd827, 0xffff5554, 0xffe875fb, 0x3e7dbca0, 0x00769143, 0x0045b1bb},
    {1, 7084, 0x00574e77, 0xff4e6e2d, 0x00229c0b, 0xff237908, 0x3f337b6d, 0x00c2c995, 0x00b086af},
    {1, 7688, 0xffd34b06, 0xff23c272, 0xffb8780a, 0xff7fff3c, 0x3e0ff2f3, 0x020cf414, 0x01671134},
    {1, 7690, 0xffb5bf90, 0xfeee3e65, 0xffb57f90, 0xff79ff37, 0x3e282bd7, 0x02ae4405, 0x01814241},
};

/* The depth words (Z, DzDx, DzDe, DzDy) of game triangles: for each major, the most common in each class of the start
   exponent and the bit length of the summed integer slopes, and flat triangles as their own class,
   kept where the triangle has a pixel (the classes e7 s4 and e7 s5 left-major and e6 s6 and e7 s6 right-major have
   none). Entry 1 (left-major, task 9,344) and entry 8 (right-major, task 7,696) are the depth of det14(). */
static const struct { unsigned right, task; uint32_t words[4]; } det14Depths[] = {
    {0, 7704, {0x7ebee7d0, 0xffff4fc0, 0xffff3260, 0x00000000}},
    {0, 9344, {0x7e9ed0e0, 0xffff26e0, 0xfffec2a0, 0xffff26e0}},
    {0, 9350, {0x7ec29b60, 0xfffef580, 0xfffe8f00, 0xfffef580}},
    {0, 7697, {0x7ee421a0, 0xfffb13a0, 0xfffd1a80, 0xfffb13a0}},
    {0, 7697, {0x7eda7300, 0x00000000, 0x00000000, 0x00000000}},
    {0, 7684, {0x7f01d1e0, 0xfffe82e0, 0xffff1b40, 0x00000000}},
    {0, 7155, {0x7f1893e0, 0x00000000, 0x00000000, 0x00000000}},
    {1, 7703, {0x7ec96cb0, 0xffff1440, 0xfffe14c0, 0xffff1440}},
    {1, 7696, {0x7edb0800, 0xfffed600, 0xfffdac00, 0xfffed600}},
    {1, 9356, {0x7ec2fb60, 0xfffcfce0, 0xfffc0f80, 0xfffcfce0}},
    {1, 7691, {0x7ee5d350, 0xfff3cf20, 0xfffe34e0, 0xfff9e780}},
    {1, 7681, {0x7f01ec78, 0xfffdddc0, 0xfffccca0, 0xfffdddc0}},
    {1, 7084, {0x7f28e3a0, 0xfffa6f40, 0xfffcd1c0, 0xfffa6f40}},
    {1, 7145, {0x7f23d050, 0xfff7ffe0, 0xfff7ffe0, 0xfff7ffe0}},
    {1, 7682, {0x7f040e00, 0xfffdffe0, 0xfffd1700, 0xfffdffe0}},
};

enum { DET14_LEFT_GRAD = 0, DET14_RIGHT_GRAD = 8, DET14_LEFT_DEPTH = 1, DET14_RIGHT_DEPTH = 8 };

/* The 18-bit depth of a depth word. */
static unsigned det14Z(uint32_t word) {
    return word >> 13;
}

/* Sets the texture plane of det14Grads[g] on case k. */
static void det14Grad(Case *k, unsigned g) {
    k->dsdx = (int32_t)det14Grads[g].dsdx;
    k->dtdx = (int32_t)det14Grads[g].dtdx;
    k->dsdy = (int32_t)det14Grads[g].dsdy;
    k->dtdy = (int32_t)det14Grads[g].dtdy;
    k->w = (int32_t)det14Grads[g].w;
    k->dwdx = (int32_t)det14Grads[g].dwdx;
    k->dwdy = (int32_t)det14Grads[g].dwdy;
}

/* Sets the depth words of det14Depths[d] on case k, over memory 256 farther than its start (beyond the game). */
static void det14Depth(Case *k, unsigned d) {
    k->gameDepth = 1;
    memcpy(k->depthWords, det14Depths[d].words, sizeof k->depthWords);
    k->depth = packed(det14Z(det14Depths[d].words[0]) + 256);
}

/* A case of the row on geometry 0 (left-major) or 1 (right-major), with the game's registers, the most common exact
   game shade, the texture of game task 9,344 on its major and the depth of a common class of its major. The memory
   depth is 256 farther than the start of the triangle, so that its pixels draw: beyond the game. */
static Case *det14(const char *name, unsigned right) {
    Case *k = addRaw(name, 0x1dac3f, 0x0c184a50, 0x26a004, 0x151092ff);
    const double s0 = layouts[DET14_LAYOUT].originS, t0 = layouts[DET14_LAYOUT].originT;
    k->layout = DET14_LAYOUT + 1;
    k->levels = 4;
    k->geometry = right;
    k->primitive = 0x000000ff;
    k->primitiveLevel = 0xf200; /* the game's SETPRIMCOLOR word fa00f200: the minimum level 18, the LOD fraction 0 */
    k->environment = 0x000000ff;
    k->fog = 0x000000ff;
    k->blend = 0x00000001;
    k->k5 = 0xff;
    k->shade = 0x4c5170ff; /* the most common exact game start shade, (76, 81, 112) with the alpha 255 (10 triangles) */
    det14Grad(k, right ? DET14_RIGHT_GRAD : DET14_LEFT_GRAD);
    det14Depth(k, right ? DET14_RIGHT_DEPTH : DET14_LEFT_DEPTH);
    k->s = (int32_t)((s0 + 127.3) * 1048576.0);
    k->t = (int32_t)((t0 + 294.6) * 1048576.0);
    return k;
}

/* The geometries of the scissor: right-major (1), across the left edge on both majors (3, 30), wholly left (105, 106),
   wholly right (102, 104) and wholly above (107, 108), which the game draws; then the other edges and corners, which
   it does not draw (beyond). */
static const struct { unsigned geometry; const char *name; } det14Scissor[] = {
    {3, "left"}, {30, "rm-left"}, {105, "outsideleft"}, {106, "rm-outsideleft"}, {102, "outsideright"},
    {104, "rm-outsideright"}, {107, "outsideabove"}, {108, "rm-outsideabove"}, {2, "right"}, {19, "bottom"},
    {20, "top"}, {21, "topleft"}, {22, "topbottomleft"}, {23, "topbottomright"}, {24, "bottomleft"},
    {25, "bottomright"}, {26, "topright"}, {27, "all"}, {28, "rm-top"}, {29, "rm-topright"}, {31, "rm-topleft"},
    {32, "rm-bottom"}, {33, "rm-right"}, {100, "rm-bottomleft"}, {101, "rm-bottomright"}, {103, "rm-topbottomright"},
};

static unsigned det14Right(unsigned geometry) {
    return geometry == 1 || (geometry >= 28 && geometry <= 33) || geometry == 100 || geometry == 101 ||
           geometry == 103 || geometry == 104 || geometry == 106 || geometry == 108;
}

static void det14Cases(void) {
    const double s0 = layouts[DET14_LAYOUT].originS, t0 = layouts[DET14_LAYOUT].originT;
    static const char *const majors[] = {"lm", "rm"};
    char name[64];
    Case *k;
    const unsigned first = caseCount;
    for (unsigned right = 0; right < 2; right++) {
        snprintf(name, sizeof name, "open-det14-%s", majors[right]);
        det14(name, right);
    }
    /* S and T at the start vertex: the game's S / W runs from 115.3 to 139.9 texels past the origin of tile 1, and T
       / W from 280.6 to 308.7. The starts cross the wrap of tile 1 (mask 5 on S, 6 on T) at 128 and 288. */
    static const double starts[][6] = {
        {115.3, 119.6, 127.8, 128.2, 135.5, 139.9},
        {280.6, 287.8, 288.2, 295.1, 302.4, 308.7},
    };
    for (unsigned axis = 0; axis < 2; axis++)
        for (unsigned i = 0; i < 6; i++)
            for (unsigned right = 0; right < 2; right++) {
                snprintf(name, sizeof name, "open-det14-%c%d-%s", axis ? 't' : 's', (int)(starts[axis][i] * 10),
                         majors[right]);
                k = det14(name, right);
                if (axis)
                    k->t = (int32_t)((t0 + starts[axis][i]) * 1048576.0);
                else
                    k->s = (int32_t)((s0 + starts[axis][i]) * 1048576.0);
            }
    /* The level of detail with flat W and steps along x and y of equal size, in 1/8 texels a pixel. The game draws
       levels 2 (4 to 8 texels a pixel), 3 and 4 (16 and more, the last level, fraction 255). Below 4 texels a pixel is
       beyond the game: levels 0 and 1, and magnified (below 1, where the detail tile blends with the base level by
       the fraction of the clamped LOD, at least the minimum level 18). */
    static const unsigned lods[] = {2, 4, 5, 7, 8, 12, 16, 24, 32, 46, 63, 64, 90, 127, 128, 190, 255, 256, 380, 1600};
    for (unsigned i = 0; i < sizeof lods / sizeof lods[0]; i++)
        for (unsigned right = 0; right < 2; right++) {
            snprintf(name, sizeof name, "open-det14-lod%u-%s", lods[i], majors[right]);
            k = det14(name, right);
            k->w = 0;
            k->dwdx = k->dwdy = 0;
            k->dsdx = (int32_t)(lods[i] << 17);
            k->dtdy = -(int32_t)(lods[i] << 17);
            k->dtdx = k->dsdy = 0;
        }
    /* The minimum level (beyond: game pixels are never magnified): 0, 8, 31 and the game's 18 with a LOD of 1/4 and of
       3/4 texel a pixel. */
    static const unsigned minimums[] = {0, 8, 18, 31};
    for (unsigned i = 0; i < 4; i++)
        for (unsigned m = 0; m < 2; m++) {
            if (minimums[i] == 18 && m == 0) continue; /* the case lod2-lm */
            snprintf(name, sizeof name, "open-det14-min%u-lod%u", minimums[i], m ? 6u : 2u);
            k = det14(name, 0);
            k->primitiveLevel = minimums[i] == 18 ? 0xf200 : minimums[i] << 8;
            k->w = 0;
            k->dwdx = k->dwdy = 0;
            k->dsdx = (int32_t)((m ? 6u : 2u) << 17);
            k->dtdy = -(int32_t)((m ? 6u : 2u) << 17);
            k->dtdx = k->dsdy = 0;
        }
    /* The texel steps, W and W steps of game triangles, each on its own major and on the other (beyond). */
    for (unsigned g = 0; g < sizeof det14Grads / sizeof det14Grads[0]; g++)
        for (unsigned right = 0; right < 2; right++) {
            if (g == (right ? DET14_RIGHT_GRAD : DET14_LEFT_GRAD)) continue; /* the case lm or rm */
            snprintf(name, sizeof name, "open-det14-grad%u-%u-%s%s", g, det14Grads[g].task, majors[right],
                     right == det14Grads[g].right ? "" : "-beyond");
            k = det14(name, right);
            det14Grad(k, g);
        }
    /* Exact game start shades: the smallest red and green (task 7,688), the largest red (7,125), the largest green
       (7,124) and the smallest blue (7,705). Then colour steps along x of 1, 4 and 9 a pixel (the game's largest red
       step along x is 9): up from the smallest game shade, so that the pixels pass the game's largest (beyond), and
       down from (200, 200, 200) (beyond). */
    static const int32_t shades[][3] = {{69, 76, 111}, {93, 93, 112}, {92, 94, 112}, {74, 80, 111}};
    for (unsigned i = 0; i < sizeof shades / sizeof shades[0]; i++)
        for (unsigned right = 0; right < 2; right++) {
            snprintf(name, sizeof name, "open-det14-g%d-%d-%d-%s", shades[i][0], shades[i][1], shades[i][2],
                     majors[right]);
            k = det14(name, right);
            k->shade = 0x000000ff;
            for (unsigned c = 0; c < 3; c++) k->shadeAdd[c] = shades[i][c];
        }
    static const int shadeSteps[] = {1, 4, 9};
    for (unsigned i = 0; i < 6; i++) {
        const int step = (i & 1 ? -1 : 1) * shadeSteps[i / 2];
        snprintf(name, sizeof name, "open-det14-shadedx%d", step);
        k = det14(name, 0);
        k->shade = step > 0 ? 0x454c6fff : 0xc8c8c8ff;
        k->shadeDx = step * 65536;
        k->shadeDxColor = 1;
    }
    /* The shade alpha planes of game triangles (start, step along x, along the major edge and along y, 16.16): the
       least and the greatest of each, by major, kept where the triangle has a pixel. The game's start is 255.5 to 364.8 above the pixels, and its pixels
       read 0 to 253. In the case triangle, near the start vertex, most of these planes read above 255 or below 0:
       beyond the game. */
    static const struct { unsigned right, task; uint32_t plane[4]; } alphas[] = {
        {0, 9372, {0x00ff8000, 0x001b917a, 0xffb72404, 0xffad4b91}},
        {0, 7139, {0x016cca1d, 0x00440083, 0xff6e47d9, 0xff77fef8}},
        {0, 7705, {0x012ddd6c, 0x000aa012, 0xffa34528, 0xff95bf45}},
        {1, 9372, {0x00ff8000, 0x003c005b, 0xffb723f7, 0xffa1b64b}},
        {1, 7085, {0x016cca2d, 0x00b40113, 0xff6e47c4, 0xff87ff48}},
        {1, 7126, {0x00ff8000, 0x00aa0129, 0xff55fed6, 0xff55fed6}},
    };
    for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++) {
        snprintf(name, sizeof name, "open-det14-alpha%u-%u-%s", a, alphas[a].task, majors[alphas[a].right]);
        k = det14(name, alphas[a].right);
        k->gameAlpha = 1;
        for (unsigned i = 0; i < 4; i++) k->alpha16[i] = (int32_t)alphas[a].plane[i];
    }
    /* Flat shade alpha across the game's pixel range, 0 to 253, in steps of 16 (flat: beyond). */
    for (unsigned a = 0; a < 17; a++) {
        const unsigned alpha = a < 16 ? a * 16 + 8 : 253;
        snprintf(name, sizeof name, "open-det14-a%u", alpha);
        k = det14(name, a & 1);
        k->shade = (k->shade & ~0xffu) | alpha;
    }
    /* Memory colours: the least and the greatest 5-bit colour under game pixels, (0, 0, 0) and (12, 12, 16), with
       coverage 7. Then colours and coverage beyond the game. */
    static const uint16_t colors[] = {0x0001, 0x6321, 0xfffe, 0x4212, 0xa52d, 0x7bdf};
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++)
        for (unsigned right = 0; right < 2; right++) {
            snprintf(name, sizeof name, "open-det14-mem%u-%s", c, majors[right]);
            k = det14(name, right);
            k->color = colors[c];
            k->coverage = (uint8_t)(c < 2 ? 3 : c & 3);
        }
    for (unsigned memory = 0; memory < 7; memory++) {
        snprintf(name, sizeof name, "open-det14-cvg%u", memory);
        k = det14(name, memory & 1);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    /* The scissor (det14Scissor), over full and over partly covered memory. */
    for (unsigned g = 0; g < sizeof det14Scissor / sizeof det14Scissor[0]; g++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "open-det14-%s%s", det14Scissor[g].name, m ? "-m1" : "");
            k = det14(name, det14Right(det14Scissor[g].geometry));
            k->geometry = det14Scissor[g].geometry;
            if (m) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* The depth words of each class of game triangles, on their own major, over three memories: 256 past the start of
       the triangle (beyond), at the depth of a pixel inside it (x 10, y 3 left-major; x 18, y 3 right-major; from DzDx
       and DzDe, as the major edge of the case is vertical), and one unit nearer than that pixel. The last two split
       the triangle at the compare where it has a slope. The stored dz log of the memory is the class index mod 8, so
       0 to 5 and 7 occur (the game's). */
    static const char *const relations[] = {"far", "at", "near"};
    for (unsigned d = 0; d < sizeof det14Depths / sizeof det14Depths[0]; d++)
        for (unsigned m = 0; m < 3; m++) {
            const unsigned right = det14Depths[d].right;
            const uint32_t *words = det14Depths[d].words;
            if (m == 0 && d == (right ? DET14_RIGHT_DEPTH : DET14_LEFT_DEPTH)) continue; /* the case lm or rm */
            snprintf(name, sizeof name, "open-det14-z%u-%u-%s-%s", d, det14Depths[d].task, majors[right], relations[m]);
            k = det14(name, right);
            det14Depth(k, d);
            const int64_t at = (int64_t)det14Z(words[0]) +
                               ((right ? -6 : 6) * (int64_t)(int32_t)words[1] + 3 * (int64_t)(int32_t)words[2]) / 8192;
            const unsigned log = d % 8 == 6 ? 7 : d % 8;
            if (m) {
                const unsigned z = (unsigned)at - (m == 2 ? 1u : 0u);
                k->depth = (uint16_t)(packed(z) | (log >> 2));
                k->delta = (uint8_t)(log & 3);
            }
        }
    /* The compare at each stored dz log of the game's (0 to 5 and 7), for a flat triangle at the depth of a game pixel
       (exponent 6): memory one unit farther, at its depth and one unit nearer, over full memory and over partly
       covered memory (beyond: the game's memory is full). The translucent compare has no window. Flat is beyond. */
    static const unsigned logs[] = {0, 1, 2, 3, 4, 5, 7};
    for (unsigned l = 0; l < 7; l++)
        for (unsigned m = 0; m < 2; m++)
            for (unsigned o = 0; o < 3; o++) {
                snprintf(name, sizeof name, "open-det14-dz%u-%s%s", logs[l], relations[o], m ? "-m1" : "");
                k = det14(name, l & 1);
                k->gameDepth = 0;
                k->z = 259570;
                k->dzdx = k->dzdy = 0;
                k->depth = (uint16_t)(packed(259570 + 1 - o) | (logs[l] >> 2));
                k->delta = (uint8_t)(logs[l] & 3);
                if (m) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
    /* The compare of a flat triangle at each memory exponent of the game's (2 to 6) and at exponent 7 (that of some
       game pixels): memory one stored step farther (drawn), at the triangle's depth and one step nearer. Game pixels
       are at exponents 6 and 7 only, so the cases at 2 to 5 are beyond. */
    static const struct { unsigned e, z, quantum; } flats[] = {
        {2, 0x368f0, 16}, {3, 0x3a858, 8}, {4, 0x3dce0, 4}, {5, 0x3e2c4, 2}, {6, 0x3f0bd, 1}, {7, 0x3f8c0, 1},
    };
    for (unsigned f = 0; f < sizeof flats / sizeof flats[0]; f++)
        for (unsigned o = 0; o < 3; o++) {
            snprintf(name, sizeof name, "open-det14-e%u-%s", flats[f].e, relations[o]);
            k = det14(name, f & 1);
            k->gameDepth = 0;
            k->z = flats[f].z;
            k->dzdx = k->dzdy = 0;
            k->depth = packed(flats[f].z + (unsigned)(1 - (int)o) * flats[f].quantum);
        }
    /* A triangle that crosses each exponent boundary along x (64 depth units a pixel) at x 10, on both majors: over
       full memory farther than all its pixels, and over partly covered memory at the boundary. Game pixels cross 6/7
       only (two right-major triangles), so the others and the left-major 6/7 are beyond. */
    static const unsigned boundaries[] = {0x30000, 0x38000, 0x3c000, 0x3e000, 0x3f000, 0x3f800};
    for (unsigned b = 0; b < sizeof boundaries / sizeof boundaries[0]; b++)
        for (unsigned right = 0; right < 2; right++)
            for (unsigned m = 0; m < 2; m++) {
                snprintf(name, sizeof name, "open-det14-zb%05x-%s-%s", boundaries[b], majors[right],
                         m ? "at-m1" : "over");
                k = det14(name, right);
                k->gameDepth = 0;
                k->z = right ? boundaries[b] + 14 * 64 : boundaries[b] - 6 * 64;
                k->dzdx = 64u << 13;
                k->dzdy = 0;
                k->depth = packed(boundaries[b] + (m ? 0 : 1024));
                if (m) {
                    k->coverage = 1;
                    k->color &= ~1u;
                }
            }
    for (unsigned i = first; i < caseCount; i++) cases[i].seed = 0xac00 + (i - first);
}

/* Segment 14: from task 14,222, picture tasks of the bank (level 54) draw triangles in the mode 082caf
   00504358 / 129a25 ff37ffff (2,497 tasks to 20,379, 100,808 triangles). That is the opened row save1noise
   (082caf 00504350) with antialiasing (low bit 3): one cycle, perspective, bilinear, noise RGB and alpha
   dither; TEXEL0 * ENVIRONMENT for colour and alpha; the alpha blend IN * A + MEM * (1 - A) with FORCE_BL;
   opaque depth with a compare and no update, image read, coverage save. The noise draws are those of the
   one-cycle noise rows (two draws for each clocked pixel), and the hash holds the generator word after the
   draw. A development survey found the I8 tile of save14i8 (32 x 32, clamp and mask 5, the extent 0.0 to
   31.0), primitive 0, fog 000000ff, K5 255, the minimum level 18, blend colour 00000020 or 00000001 (not
   read), the white shade 255.5 with no gradient (not read), and the environment ffffff with an alpha from
   0x06 to 0xa3. Most triangles have a texture W gradient and start depth exponents 0 to 6 (most 3 and 4);
   the memory is mostly fully covered. The cases: the texture and depth planes of two game triangles, memory
   coverage 0 to 7 and the depth compare at a depth that the triangle crosses and at its own depth (a failed
   compare stores nothing but still clocks the generator), the game's least and greatest environment alphas,
   colours past the game's, S and T across the clamp edges, every scissor edge on both majors, also wholly
   outside, and rows that a vertex cuts and apex slivers. Seeds from 0xb000. Last in build(). */
/* The packets of two game triangles, the left-major of task 14,329 (entry 0) and the right-major of task 15,085
   (entry 1): their S, T and W words, their steps along x and y, and their depth words, as the packet holds them. Both
   draw (252 and 244 pixels, every one past the depth test, in the survey's depth log). */
static const struct { uint32_t s, t, w, dsdx, dtdx, dwdx, dsdy, dtdy, dwdy, z[4]; } aaSave14Packets[] = {
    {0x00000019, 0xffe712d8, 0x3d42f61b, 0x000faaf3, 0x000f249b, 0x0015bb4b, 0xffede6cd, 0x000fbe52, 0xfff64f83,
     {0x702c23b8, 0xfffa32e0, 0xfffbe4e0, 0x00029860}},
    {0x0209f103, 0x01f0c244, 0x401895c5, 0x000f08c3, 0x0010bc68, 0x000e7057, 0xffee5d04, 0x0011d15d, 0xfffa7c11,
     {0x70da1e10, 0xfffc79e0, 0x00051e40, 0x00013ae0}},
};

static Case *aaSave14(const char *name, unsigned right) {
    Case *k = addRaw(name, 0x082caf, 0x00504358, 0x129a25, 0xff37ffff);
    const double s0 = layouts[SAVE14_I8_LAYOUT].originS, t0 = layouts[SAVE14_I8_LAYOUT].originT;
    k->layout = SAVE14_I8_LAYOUT + 1;
    k->geometry = right;
    k->primitive = 0x00000000;
    k->primitiveLevel = 18u << 8; /* the game's minimum level 18 */
    k->environment = right ? 0xffffff1f : 0xffffff23; /* the environment of each game triangle */
    k->fog = 0x000000ff;
    k->blend = 0x00000001;
    k->k5 = 0xff;
    k->shade = 0xffffffff;
    /* The game packet of aaSave14Packets[right]. S and T move by the extent start of tile 0 (the game's 0.0, the
       layout's s0 and t0). */
    k->gameDepth = 1;
    for (unsigned i = 0; i < 4; i++) k->depthWords[i] = aaSave14Packets[right].z[i];
    k->depth = packed((k->depthWords[0] >> 13) + 512); /* memory farther than every pixel */
    k->s = (int32_t)(s0 * 1048576.0) + (int32_t)aaSave14Packets[right].s;
    k->t = (int32_t)(t0 * 1048576.0) + (int32_t)aaSave14Packets[right].t;
    k->w = (int32_t)aaSave14Packets[right].w;
    k->dsdx = (int32_t)aaSave14Packets[right].dsdx;
    k->dtdx = (int32_t)aaSave14Packets[right].dtdx;
    k->dwdx = (int32_t)aaSave14Packets[right].dwdx;
    k->dsdy = (int32_t)aaSave14Packets[right].dsdy;
    k->dtdy = (int32_t)aaSave14Packets[right].dtdy;
    k->dwdy = (int32_t)aaSave14Packets[right].dwdy;
    return k;
}

/* Memory at the depth of the case's start, 6 pixels along x toward the minor edge and 3 rows down, which the
   triangle crosses. */
static uint16_t aaSave14Crossing(const Case *k) {
    const int dx = k->geometry == 1 ? -6 : 6;
    int64_t at = ((int64_t)(int32_t)k->depthWords[0] + dx * (int64_t)(int32_t)k->depthWords[1] +
                  3 * (int64_t)(int32_t)k->depthWords[3]) / 8192;
    return packed((unsigned)(at < 0 ? 0 : at > 0x3ffff ? 0x3ffff : at));
}

static void aaSave14Cases(void) {
    const double s0 = layouts[SAVE14_I8_LAYOUT].originS, t0 = layouts[SAVE14_I8_LAYOUT].originT;
    static const char *const majors[] = {"lm", "rm"};
    char name[64];
    Case *k;
    const unsigned first = caseCount;
    /* The two game triangles over full memory farther than the triangle, and over partly covered memory (coverage
       1) at a depth that the triangle crosses, where the edge pixels test depth with the window. */
    for (unsigned m = 0; m < 2; m++)
        for (unsigned right = 0; right < 2; right++) {
            snprintf(name, sizeof name, "open-aasave14-%s%s", majors[right], m ? "-m1" : "");
            k = aaSave14(name, right);
            if (m) {
                k->depth = aaSave14Crossing(k);
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* Memory coverage 0 to 7 at that depth (coverage save keeps it). Coverage 1 on the left-major is the case -lm-m1. */
    for (unsigned memory = 0; memory < 8; memory++) {
        if (memory == 1) continue;
        snprintf(name, sizeof name, "open-aasave14-cvg%u", memory);
        k = aaSave14(name, memory & 1);
        k->depth = aaSave14Crossing(k);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    /* The depth compare of the flat triangle at the game's start depth, over full memory one stored step nearer (every
       pixel fails) and one farther, and the far plane. */
    for (unsigned o = 0; o < 3; o++) {
        snprintf(name, sizeof name, "open-aasave14-z%s", o == 0 ? "near" : o == 1 ? "far" : "plane");
        k = aaSave14(name, o & 1);
        k->depthWords[1] = k->depthWords[2] = k->depthWords[3] = 0;
        k->depth = o == 2 ? 0xfffc : (uint16_t)(packed(k->depthWords[0] >> 13) + 8 * o - 4);
    }
    /* The flat triangle over partly covered memory (coverage 1) at its own depth: opaque depth with image read passes
       the edge pixels inside the window, where translucent depth would fail. */
    k = aaSave14("open-aasave14-zat-m1", 0);
    k->depthWords[1] = k->depthWords[2] = k->depthWords[3] = 0;
    k->depth = packed(k->depthWords[0] >> 13);
    k->coverage = 1;
    k->color &= ~1u;
    /* The game's least and greatest environment alphas, 0x06 and 0xa3, and 0xff past them; an environment colour and
       memory colours past the game's; the other blend colour of the game. */
    static const unsigned alphas[] = {0x06, 0xa3, 0xff};
    for (unsigned a = 0; a < 3; a++) {
        snprintf(name, sizeof name, "open-aasave14-ea%02x", alphas[a]);
        k = aaSave14(name, a & 1);
        k->environment = 0xffffff00u | alphas[a];
    }
    k = aaSave14("open-aasave14-env", 0);
    k->environment = 0x40806a80;
    static const uint16_t colors[] = {0xfffe, 0x0843};
    for (unsigned c = 0; c < 2; c++) {
        snprintf(name, sizeof name, "open-aasave14-mem%u", c);
        k = aaSave14(name, c);
        k->color = (uint16_t)(colors[c] | 1);
    }
    aaSave14("open-aasave14-blend20", 1)->blend = 0x00000020;
    /* S and T across the clamp edges of the tile (0.0 and 31.0), flat W, one texel a pixel: S along x from 4 before
       the low edge and from 4 before the high edge, T along y the same. */
    for (unsigned i = 0; i < 4; i++) {
        const unsigned axis = i >= 2, high = i & 1;
        snprintf(name, sizeof name, "open-aasave14-%c%s", axis ? 't' : 's', high ? "hi" : "lo");
        k = aaSave14(name, high);
        k->w = 0;
        k->dwdx = k->dwdy = 0;
        k->dsdx = axis ? 0 : 1 << 20;
        k->dtdy = axis ? 1 << 20 : 0;
        k->dtdx = k->dsdy = 0;
        k->s = (int32_t)((s0 + (axis ? 10.0 : high ? 27.0 : -4.0)) * 1048576.0);
        k->t = (int32_t)((t0 + (axis ? (high ? 27.0 : -4.0) : 10.0)) * 1048576.0);
    }
    /* Every scissor edge that game triangles cross, on both majors (the right, the left, the bottom and the top), and
       triangles wholly right, wholly left and wholly above (the game has each): they draw nothing and clock nothing. */
    static const struct { unsigned geometry; const char *name; } scissors[] = {
        {2, "right"}, {3, "left"}, {19, "bottom"}, {20, "top"},
        {33, "rm-right"}, {30, "rm-left"}, {32, "rm-bottom"}, {28, "rm-top"},
        {102, "out-right"}, {104, "rm-out-right"}, {105, "out-left"}, {106, "rm-out-left"}, {107, "out-above"},
    };
    for (unsigned g = 0; g < sizeof scissors / sizeof scissors[0]; g++) {
        snprintf(name, sizeof name, "open-aasave14-%s", scissors[g].name);
        const unsigned geometry = scissors[g].geometry;
        k = aaSave14(name, geometry == 104 || geometry == 106 || (geometry >= 28 && geometry <= 33));
        k->geometry = geometry;
    }
    /* Rows that a vertex cuts (geometries 6 to 18, both majors) and apex slivers of game triangles with sloped edges
       (geometries 34, 37, 40 and 42 to 45: the apex alone in subrow 3, the apex at YH, and the apex in the draw's only
       row, on both majors), each on the packet of its major. The pixels that such rows clock move the word. */
    static const unsigned slivers[] = {34, 37, 40, 42, 43, 44, 45};
    for (unsigned g = 0; g < CUT_ROW_SHAPES + sizeof slivers / sizeof slivers[0]; g++) {
        const unsigned geometry = g < CUT_ROW_SHAPES ? 6 + g : slivers[g - CUT_ROW_SHAPES];
        snprintf(name, sizeof name, "open-aasave14-g%u", geometry);
        k = aaSave14(name, (unsigned)rowGeometry(geometry)->rightMajor);
        k->geometry = geometry;
    }
    for (unsigned i = first; i < caseCount; i++) cases[i].seed = 0xb000 + (i - first);
}

/* Segment 14: from task 12,276, picture tasks of the bank (level 54) stop at "triangle cycle or
   combiner" in the mode 19ac3f 0c192078 / 26a004 151492ff. That is the opened twoCycle row 19ac3f 0c192078 / 26a004
   151092ff with alpha COMBINED * ENVIRONMENT in the second cycle, in place of COMBINED * SHADE. The othermode takes
   the blender alpha from coverage, without coverage times alpha, alpha compare or alpha dither, so the combiner's alpha
   should reach no pixel: the cases test that on the reference. The first cycle is (TEXEL1 - TEXEL0) * LOD_FRACTION +
   TEXEL0 on colour and alpha; the second is (COMBINED - ENVIRONMENT) * SHADE + PRIMITIVE; the blender passes, then
   the coverage blend; antialiased opaque depth with a compare, the update and image read; clamp coverage. A
   development survey of the segment found the tile words of ci4mip (format, line, texture
   memory, palette, masks and shifts of the five CI4 tiles; the game's extents start at 256.5 and the layout's at 257.0
   and 224.5), the primitive, the environment and the fog 000000ff, the blend colour 00000001, K5 255, the minimum level
   18, and a grey shade with the alpha 255. The cases: the game's registers with a game texture plane on both majors,
   environment and shade alphas (not read), colours past the game's, the levels and fractions of the mip chain, S and T
   starts across the wrap, memory coverage and colours, the depth compare, and the scissor. Last in build(). */
/* The packets of two game triangles of task 12,276 at level 2, the left-major (entry 0) and the right-major (entry 1):
   their S, T and W words and their steps along x and y, and their depth words, as the packet holds them. Both draw
   (341 and 361 pixels in the development survey's depth log). */
static const struct { uint32_t s, t, w, dsdx, dtdx, dwdx, dsdy, dtdy, z[4]; } opaEnv14Packets[] = {
    {0x100aa177, 0x100aa177, 0x400bffe7, 0x002023f8, 0xffff2f33, 0xfffcbe08, 0xfffffc8a, 0xffbeb13f,
     {0x7e6b2ac0, 0x000011c0, 0, 0}},
    {0x11fccb8c, 0x1df82a10, 0x3fd9804c, 0x002023ae, 0xfffe7873, 0xfffcbde1, 0xfffffca2, 0xffbea9c0,
     {0x7e6c2a40, 0x00001420, 0xfffff800, 0}},
};

static Case *opaEnv14(const char *name, unsigned right) {
    Case *k = addRaw(name, 0x19ac3f, 0x0c192078, 0x26a004, 0x151492ff);
    const double s0 = layouts[CI4_MIP_LAYOUT].originS, t0 = layouts[CI4_MIP_LAYOUT].originT;
    k->layout = CI4_MIP_LAYOUT + 1;
    k->levels = 4;
    k->geometry = right;
    k->primitive = 0x000000ff;
    k->primitiveLevel = 18u << 8; /* the game's minimum level 18 */
    k->environment = 0x000000ff;
    k->fog = 0x000000ff;
    k->blend = 0x00000001;
    k->k5 = 0xff;
    k->shade = 0x272727ff; /* a common game shade, (39, 39, 39) with the alpha 255 (the most common is 38) */
    /* The game packet of opaEnv14Packets[right]. S and T move by the difference of the extent starts of tile 0 (the
       game's 256.5, the layout's s0 and t0), so the texels keep the game's phase in tile 0. */
    k->gameDepth = 1;
    for (unsigned i = 0; i < 4; i++) k->depthWords[i] = opaEnv14Packets[right].z[i];
    k->depth = packed((k->depthWords[0] >> 13) + 512); /* memory farther than every pixel */
    k->s = (int32_t)((s0 - 256.5) * 1048576.0) + (int32_t)opaEnv14Packets[right].s;
    k->t = (int32_t)((t0 - 256.5) * 1048576.0) + (int32_t)opaEnv14Packets[right].t;
    k->w = (int32_t)opaEnv14Packets[right].w;
    k->dsdx = (int32_t)opaEnv14Packets[right].dsdx;
    k->dtdx = (int32_t)opaEnv14Packets[right].dtdx;
    k->dwdx = (int32_t)opaEnv14Packets[right].dwdx;
    k->dsdy = (int32_t)opaEnv14Packets[right].dsdy;
    k->dtdy = (int32_t)opaEnv14Packets[right].dtdy;
    return k;
}

static void opaEnv14Cases(void) {
    const double s0 = layouts[CI4_MIP_LAYOUT].originS, t0 = layouts[CI4_MIP_LAYOUT].originT;
    static const char *const majors[] = {"lm", "rm"};
    char name[64];
    Case *k;
    const unsigned first = caseCount;
    for (unsigned right = 0; right < 2; right++) {
        snprintf(name, sizeof name, "open-opaenv14-%s", majors[right]);
        opaEnv14(name, right);
    }
    /* The alphas that the row reads in the combiner and the old row read: environment alpha 0, 0x80 and 0xc0, and
       shade alpha 0 and 0x80, over full memory and over partly covered memory at the triangle's depth (where the edge
       pixels take the coverage blend). The game's are 255. */
    static const unsigned alphas[] = {0x00, 0x80, 0xc0};
    for (unsigned a = 0; a < 5; a++)
        for (unsigned m = 0; m < 2; m++) {
            const unsigned shade = a >= 3;
            snprintf(name, sizeof name, "open-opaenv14-%s%x%s", shade ? "sa" : "ea", alphas[a % 3], m ? "-m1" : "");
            k = opaEnv14(name, m);
            if (shade)
                k->shade = (k->shade & ~0xffu) | alphas[a % 3];
            else
                k->environment = (k->environment & ~0xffu) | alphas[a % 3];
            if (m) {
                k->depth = packed(k->depthWords[0] >> 13);
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    /* Colours past the game's: an environment colour, a primitive colour, and a coloured shade. */
    k = opaEnv14("open-opaenv14-env", 0);
    k->environment = 0x40806aff;
    k = opaEnv14("open-opaenv14-prim", 1);
    k->primitive = 0x6a3080ff;
    k = opaEnv14("open-opaenv14-shade", 0);
    k->shade = 0xd8602cff;
    /* Grey at the least game channel, 23, and at 224 (the game's channels run from 23 to 257). */
    k = opaEnv14("open-opaenv14-g23", 1);
    k->shade = 0x171717ff;
    k = opaEnv14("open-opaenv14-g224", 0);
    k->shade = 0xe0e0e0ff;
    /* Flat W and equal steps along x and y, in 1/8 texels a pixel: magnified (beyond the game), then levels 0 to 4,
       at the fraction 0 and 128 of a level, and past the last level (fraction 255). */
    static const unsigned lods[] = {4, 12, 24, 48, 64, 96, 128, 192, 256, 384, 1024};
    for (unsigned i = 0; i < sizeof lods / sizeof lods[0]; i++) {
        snprintf(name, sizeof name, "open-opaenv14-lod%u", lods[i]);
        k = opaEnv14(name, i & 1);
        k->w = 0;
        k->dwdx = 0;
        k->dsdx = (int32_t)(lods[i] << 17);
        k->dtdy = -(int32_t)(lods[i] << 17);
        k->dtdx = k->dsdy = 0;
    }
    /* The minimum level 0 and 31 (the game's is 18), magnified. */
    for (unsigned i = 0; i < 2; i++) {
        snprintf(name, sizeof name, "open-opaenv14-min%u", i ? 31u : 0u);
        k = opaEnv14(name, 0);
        k->primitiveLevel = (i ? 31u : 0u) << 8;
        k->w = 0;
        k->dwdx = 0;
        k->dsdx = 2 << 17;
        k->dtdy = -(2 << 17);
        k->dtdx = k->dsdy = 0;
    }
    /* S and T at the start vertex across the wrap of tile 0 (32 along S, 64 along T), in the game's coordinates less
       256.0. The game's S / W runs from -92.3 to 778.9, and T / W from -52.6 to 615.9, over many wraps. */
    static const double starts[] = {-2.0, 15.5, 31.8, 35.0, 0.4, 63.8, 128.3, 231.4};
    for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
        const unsigned axis = i >= 4;
        snprintf(name, sizeof name, "open-opaenv14-%c%d", axis ? 't' : 's', (int)(starts[i] * 10));
        k = opaEnv14(name, i & 1);
        if (axis)
            k->t = (int32_t)((t0 - 0.5 + starts[i]) * 1048576.0);
        else
            k->s = (int32_t)((s0 - 0.5 + starts[i]) * 1048576.0);
    }
    /* Memory coverage 0 to 6 at the triangle's depth (the antialiased opaque compare and the coverage blend), and
       memory colours. */
    for (unsigned memory = 0; memory < 7; memory++) {
        snprintf(name, sizeof name, "open-opaenv14-cvg%u", memory);
        k = opaEnv14(name, memory & 1);
        k->depth = packed(k->depthWords[0] >> 13);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    static const uint16_t colors[] = {0x0843, 0xfffe, 0xa52d};
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "open-opaenv14-mem%u", c);
        k = opaEnv14(name, c & 1);
        k->color = colors[c];
        k->coverage = (uint8_t)(c + 1);
    }
    /* The depth compare: memory one stored step nearer than the start, at the start and one step farther, over full
       and over partly covered memory; and the far plane under partly covered memory. */
    static const char *const relations[] = {"near", "at", "far"};
    for (unsigned o = 0; o < 3; o++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "open-opaenv14-z%s%s", relations[o], m ? "-m1" : "");
            k = opaEnv14(name, m);
            k->depthWords[1] = k->depthWords[2] = 0; /* flat */
            const unsigned word = packed(k->depthWords[0] >> 13);
            k->depth = (uint16_t)(word + 4 * o - 4);
            if (m) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    k = opaEnv14("open-opaenv14-farplane-m1", 1);
    k->depth = 0xfffc;
    k->coverage = 1;
    k->color &= ~1u;
    /* The compare of a flat triangle at memory exponents 1, 3, 5 and 7 (game triangles start at exponents 0 to 7):
       memory at the triangle's depth and one stored step farther. */
    static const unsigned flats[] = {0x20400, 0x38400, 0x3e100, 0x3f900};
    for (unsigned f = 0; f < sizeof flats / sizeof flats[0]; f++)
        for (unsigned o = 0; o < 2; o++) {
            snprintf(name, sizeof name, "open-opaenv14-e%u-%s", 2 * f + 1, relations[o + 1]);
            k = opaEnv14(name, f & 1);
            k->depthWords[0] = flats[f] << 13;
            k->depthWords[1] = k->depthWords[2] = 0;
            k->depth = (uint16_t)(packed(flats[f]) + 4 * o);
        }
    /* Shade past the game's: a channel past 255 (the game's greatest is 257) and colour steps along x of 4 and -4 a
       pixel. Flat W at the game's greatest, 32,767, and at 1,024 (beyond: the game's least positive W is lower, with a
       gradient). */
    k = opaEnv14("open-opaenv14-g257", 0);
    k->shade = 0xffffffff;
    k->shadeAdd[0] = 2;
    for (unsigned i = 0; i < 2; i++) {
        snprintf(name, sizeof name, "open-opaenv14-shadedx%s4", i ? "-" : "");
        k = opaEnv14(name, i);
        k->shade = i ? 0xe0e0e0ff : 0x171717ff;
        k->shadeDx = (i ? -4 : 4) * 65536;
        k->shadeDxColor = 1;
    }
    for (unsigned i = 0; i < 2; i++) {
        snprintf(name, sizeof name, "open-opaenv14-w%s", i ? "0400" : "7fff");
        k = opaEnv14(name, i);
        k->w = i ? 0x04000000 : 0x7fff0000;
        k->dwdx = 0;
    }
    /* W of 1 and the game's least W, -3,769, flat: the divider overflows, and the level is the last (the game's
       overflow class, 1,245 triangles). */
    for (unsigned i = 0; i < 2; i++) {
        snprintf(name, sizeof name, "open-opaenv14-w%s", i ? "neg3769" : "0001");
        k = opaEnv14(name, i);
        k->w = i ? -3769 * 65536 : 65536;
        k->dwdx = 0;
    }
    /* The scissor: each edge and corner that game triangles cross, and wholly right of it (2,317 game triangles), on
       the major of the geometry. Game triangles also lie wholly left of it, above and below; no geometry here does. */
    static const struct { unsigned geometry; const char *name; } scissors[] = {
        {2, "right"}, {33, "rm-right"}, {3, "left"}, {30, "rm-left"}, {102, "outsideright"}, {104, "rm-outsideright"},
        {19, "bottom"}, {32, "rm-bottom"}, {20, "top"}, {28, "rm-top"}, {21, "topleft"}, {31, "rm-topleft"},
        {26, "topright"}, {29, "rm-topright"}, {24, "bottomleft"}, {25, "bottomright"},
    };
    for (unsigned g = 0; g < sizeof scissors / sizeof scissors[0]; g++) {
        snprintf(name, sizeof name, "open-opaenv14-%s", scissors[g].name);
        k = opaEnv14(name, strstr(scissors[g].name, "rm-") != NULL);
        k->geometry = scissors[g].geometry;
    }
    for (unsigned i = first; i < caseCount; i++) cases[i].seed = 0xae00 + (i - first);
}

/* Segment 14: from task 11,718, picture tasks of the bank and the end arena (levels 54, 64, 58 and 57)
   stop at "triangle K5 othermode" in the mode 182c3f 04d12278 / fffe8f f517f8ff (9,948 tasks). That is the K5 row of
   segment 11 (k5Zap11Cases, 19ac3f 04d12278) without the LOD and TLUT bits. Its combiner reads no texel: colour 0 and
   alpha SHADE, then (SHADE - ENVIRONMENT) * K5 + PRIMITIVE and alpha COMBINED * ENVIRONMENT. The othermode: two
   cycles, the fog blend, then the coverage blend without FORCE_BL; antialiased opaque depth with a compare and an
   update, image read, full coverage, alpha from coverage, magic-square RGB dither and no alpha dither. A development
   survey found K5 255, primitive 0, environment and fog 000000ff, blend colour 00000001 (and
   00000020), the minimum level 18, shade alpha 255.5 with no gradient, a shade colour gradient on nearly every
   triangle, and depth exponents 0 to 4. The cases add what segment 11 did not have: the shade and depth words of two
   game triangles of task 16,468 (the trap-on stop), the game's least and greatest drawn start shades, and the scissor
   edges that game triangles cross, with memory coverage and the depth compare. Seeds from 0xaf00. */
/* The packets of two game triangles of task 16,468, the left-major (row 0, triangle 2) and the right-major (row 1,
   triangle 1): the 16 shade words (packet words 8 to 23), then the 4 depth words. Both draw (1 and 2 pixels in the
   survey's depth log). */
static const uint32_t k5Zap14Packets[][20] = {
    {0x00650067, 0x008a00ff, 0x0008000e, 0xffd40000, 0x19a7b343, 0x19a98000, 0xaab90018, 0xffb40000,
     0xffe5ffe3, 0xffc90000, 0xffd5ffc9, 0x00170000, 0x996232f4, 0x995b0000, 0xffb6ffa1, 0x00280000,
     0x6b428cc8, 0x00400060, 0xfffddd60, 0xff8aa9c0},
    {0x0064006f, 0x005b00ff, 0x000d000a, 0xfffa0000, 0x001e802b, 0x00218000, 0x24a94936, 0xdb640000,
     0xffedffe3, 0xffe50000, 0xffd1ffcd, 0xfff10000, 0xffd7ffc6, 0xffd40000, 0x85c7b683, 0x24780000,
     0x6b8daa20, 0x00000000, 0xffb0c280, 0xffb0c280},
};

static Case *k5zap14(const char *name, unsigned right) {
    Case *k = addRaw(name, 0x182c3f, 0x04d12278, 0xfffe8f, 0xf517f8ff);
    k->geometry = right;
    k->primitive = 0x00000000;
    k->primitiveLevel = 18u << 8; /* the game's minimum level 18 */
    k->environment = 0x000000ff;
    k->fog = 0x000000ff;
    k->blend = 0x00000001;
    k->k5 = 0xff;
    k->shadeWords = k5Zap14Packets[right];
    k->gameDepth = 1;
    for (unsigned i = 0; i < 4; i++) k->depthWords[i] = k5Zap14Packets[right][16 + i];
    k->depth = 0xfffc; /* the far plane, farther than every pixel */
    return k;
}

/* The stored depth of a game-depth case at the pixel 6 along x toward the minor edge and 3 down from the start, a depth
   that the triangle crosses. */
static uint16_t crossingDepth(const Case *k) {
    const int dx = k->geometry == 1 || k->geometry >= 28 ? -6 : 6;
    int64_t at = ((int64_t)(int32_t)k->depthWords[0] + dx * (int64_t)(int32_t)k->depthWords[1] +
                  3 * (int64_t)(int32_t)k->depthWords[3]) / 8192;
    return packed((unsigned)(at < 0 ? 0 : at > 0x3ffff ? 0x3ffff : at));
}

/* Partly covered memory (coverage 1 and the colour's coverage bit clear) at that depth, where the edge pixels take
   the coverage blend. */
static void coveredCrossing(Case *k) {
    k->depth = crossingDepth(k);
    k->coverage = 1;
    k->color &= ~1u;
}

static void k5Zap14Cases(void) {
    static const char *const majors[] = {"lm", "rm"};
    char name[64];
    Case *k;
    const unsigned first = caseCount;
    /* The two game packets over the far plane, and over partly covered memory at a depth that the triangle crosses. */
    for (unsigned m = 0; m < 2; m++)
        for (unsigned right = 0; right < 2; right++) {
            snprintf(name, sizeof name, "open-k5zap14-%s%s", majors[right], m ? "-m1" : "");
            k = k5zap14(name, right);
            if (m) coveredCrossing(k);
        }
    /* Memory coverage 0 to 7 at a depth that the triangle crosses (the game's memory has each). Coverage 1 on the
       right-major is the case -rm-m1. */
    for (unsigned memory = 0; memory < 8; memory++) {
        if (memory == 1) continue; /* the case -rm-m1 */
        snprintf(name, sizeof name, "open-k5zap14-cvg%u", memory);
        k = k5zap14(name, memory & 1);
        k->depth = crossingDepth(k);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    /* The depth compare of the flat triangle at the game's start depth: memory one stored step nearer and one
       farther, over partly covered memory. */
    for (unsigned o = 0; o < 2; o++) {
        snprintf(name, sizeof name, "open-k5zap14-z%s", o ? "far" : "near");
        k = k5zap14(name, o);
        k->depthWords[1] = k->depthWords[2] = k->depthWords[3] = 0;
        coveredCrossing(k);
        k->depth = (uint16_t)(k->depth + 8 * o - 4);
    }
    /* The blend colour of 2,961 game triangles, which the mode does not read. */
    k5zap14("open-k5zap14-blend20", 0)->blend = 0x00000020;
    /* The start shades of the drawn game triangles with the greatest blue and the least green channel, flat, to the
       integer below: (383, 439, 604)
       from (383.498, 439.498, 604.495) of task 21,107, and (-220, -245, -134) from (-219.506, -244.006, -133.503) of
       task 28,599. */
    static const int32_t k5Extremes[][3] = {
        {383, 439, 604}, {-220, -245, -134},
    };
    for (unsigned i = 0; i < 2; i++) {
        snprintf(name, sizeof name, "open-k5zap14-%s", i ? "least" : "greatest");
        k = k5zap14(name, i);
        k->shadeWords = NULL;
        k->shade = 0x000000ff;
        for (unsigned c = 0; c < 3; c++) k->shadeAdd[c] = k5Extremes[i][c];
    }
    /* The scissor edges that game triangles cross (the scissor is 2, 0, 290, 216): the right, the bottom and the top
       and left together on the left-major, the left and the top on the right-major. */
    static const struct { unsigned geometry; const char *name; } scissors[] = {
        {2, "right"}, {19, "bottom"}, {21, "topleft"}, {30, "rm-left"}, {28, "rm-top"},
    };
    for (unsigned g = 0; g < sizeof scissors / sizeof scissors[0]; g++) {
        snprintf(name, sizeof name, "open-k5zap14-%s", scissors[g].name);
        k = k5zap14(name, scissors[g].geometry >= 28);
        k->geometry = scissors[g].geometry;
    }
    for (unsigned i = first; i < caseCount; i++) cases[i].seed = 0xaf00 + (i - first);
}

/* Segment 14: from task 29,335, picture tasks of the end arena (level 64) stop at "triangle cycle or
   combiner" in the mode 182c3f 04d13078 / fffe80 f514f8ff (487 tasks to 31,312). That is the opened row fog2tex
   (182c3f 04d12078 / fffe80 f514f8ff) with coverage times alpha (bit 12): TEXEL0, then (SHADE - ENVIRONMENT) *
   COMBINED + PRIMITIVE and alpha SHADE, then COMBINED * ENVIRONMENT; the fog blend IN * FOG_A + FOG * (1 - FOG_A), then
   the coverage blend without FORCE_BL; antialiased opaque depth with a compare and an update, image read, clamp
   coverage, alpha from coverage. With coverage times alpha, the combiner's alpha scales the pixel's coverage. A
   development survey found the tile of brontoi8 (I8 at base 0, line 64 bytes, clamp and mask
   6 on both axes, the extent 0.5 to 63.5), K5 255, primitive 0, environment 000000ff, blend colour 00000001, the
   minimum level 18, shade alpha 255.5 with no gradient, and the fog 000000ff or a fog alpha of 0x05 to 0xf9 (16 values,
   6 triangles each). Every triangle has a shade colour gradient and a texture W gradient, and depth exponents 3 to 5.
   The cases: the packets of two game triangles of task 29,440 (the first task that the game reads), memory coverage,
   the depth compare, two game fog alphas, environment and shade alphas below the game's 255 (which coverage times
   alpha reads), S and T across the clamp edges, the game's least and greatest drawn start shades, and the scissor
   edges that game triangles cross. Seeds from 0xaf40. */
/* The packets of two game triangles of task 29,440, the left-major (row 0, triangle 5) and the right-major (row 1,
   triangle 3): the 16 shade words (packet words 8 to 23), the 16 texture words (24 to 39) and the 4 depth words. Both
   draw (14 and 17 pixels in the survey's depth log). */
static const uint32_t fogCvga14Packets[][36] = {
    {0x01030136, 0x013700ff, 0xfffd0006, 0x00060000, 0x93c2a7b6, 0xe2cb8000, 0x67e2c744, 0x9c6c0000,
     0xfff1ffb2, 0xffb20000, 0xffedffbc, 0xffbb0000, 0x3afd75b7, 0x26f10000, 0x705c5ddd, 0xd0790000,
     0x03b6ffcb, 0x403003dd, 0x00140050, 0xffc20000, 0xf000050e, 0xd075558a, 0xc5358100, 0xf1b8268f,
     0xfff50002, 0xffcc0000, 0x00130078, 0xff730000, 0x97fd983d, 0xe9f1190d, 0xf34340f7, 0xadc75168,
     0x7baab148, 0x0004d1e0, 0x000321a0, 0x000a2d00},
    {0x00c80000, 0x000000ff, 0xfffdfff1, 0xfff30000, 0x80008000, 0x80008000, 0x9d1e08bd, 0xc3e60000,
     0x00050024, 0x00250000, 0x00050021, 0x00230000, 0xed112621, 0x7b780000, 0x9291ee8a, 0xab750000,
     0x0396ffd4, 0x400003dd, 0x00180070, 0xff9d0000, 0x0e58ff54, 0x7ffec625, 0x86516e1b, 0xaab0387f,
     0x000f0035, 0xffbd0000, 0x00130046, 0xffaf0000, 0x5fc07bb6, 0xa0c92588, 0x01df23b6, 0x0f6c2de7,
     0x7bb8c4a0, 0x00070fe0, 0x0004b100, 0x0005bce0},
};

static Case *fogcvga14(const char *name, unsigned right) {
    Case *k = addRaw(name, 0x182c3f, 0x04d13078, 0xfffe80, 0xf514f8ff);
    k->layout = BRONTO_I8_LAYOUT + 1;
    k->geometry = right;
    k->primitive = 0x00000000;
    k->primitiveLevel = 18u << 8;
    k->environment = 0x000000ff;
    k->fog = 0x000000ff;
    k->blend = 0x00000001;
    k->k5 = 0xff;
    k->shadeWords = fogCvga14Packets[right];
    k->textureWords = fogCvga14Packets[right] + 16;
    k->gameDepth = 1;
    for (unsigned i = 0; i < 4; i++) k->depthWords[i] = fogCvga14Packets[right][32 + i];
    k->depth = 0xfffc;
    return k;
}

static void fogCvga14Cases(void) {
    static const char *const majors[] = {"lm", "rm"};
    char name[64];
    Case *k;
    const unsigned first = caseCount;
    for (unsigned m = 0; m < 2; m++)
        for (unsigned right = 0; right < 2; right++) {
            snprintf(name, sizeof name, "open-fogcvga14-%s%s", majors[right], m ? "-m1" : "");
            k = fogcvga14(name, right);
            if (m) coveredCrossing(k);
        }
    for (unsigned memory = 0; memory < 8; memory++) {
        if (memory == 1) continue; /* the case -rm-m1 */
        snprintf(name, sizeof name, "open-fogcvga14-cvg%u", memory);
        k = fogcvga14(name, memory & 1);
        k->depth = crossingDepth(k);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    for (unsigned o = 0; o < 2; o++) {
        snprintf(name, sizeof name, "open-fogcvga14-z%s", o ? "far" : "near");
        k = fogcvga14(name, o);
        k->depthWords[1] = k->depthWords[2] = k->depthWords[3] = 0;
        coveredCrossing(k);
        k->depth = (uint16_t)(k->depth + 8 * o - 4);
    }
    /* Two game fog alphas (fog colour 0): the least, 0x05, and 0x8c, both on drawn game triangles. */
    for (unsigned f = 0; f < 2; f++) {
        snprintf(name, sizeof name, "open-fogcvga14-fog%s", f ? "8c" : "05");
        k = fogcvga14(name, f);
        k->fog = f ? 0x0000008c : 0x00000005;
    }
    /* Environment alpha 0x80 and shade alpha 0x80, off the game on purpose (every game triangle has 255), over partly
       covered memory at a depth that the triangle crosses: coverage times alpha takes the alpha into the pixel's
       coverage. */
    for (unsigned a = 0; a < 2; a++) {
        snprintf(name, sizeof name, "open-fogcvga14-%s80-m1", a ? "sa" : "ea");
        k = fogcvga14(name, a);
        coveredCrossing(k);
        if (a) {
            k->shadeWords = NULL;
            k->shade = 0xa0603080; /* made up, not a game value: a shade colour with the alpha 0x80 */
        } else {
            k->environment = 0x00000080;
        }
    }
    /* S and T across the clamp edges of the tile (0.5 and 63.5), flat W, one texel a pixel: S from 56.0 up along x,
       and T from -4.0 down along y. */
    const double s0 = layouts[BRONTO_I8_LAYOUT].originS, t0 = layouts[BRONTO_I8_LAYOUT].originT;
    for (unsigned axis = 0; axis < 2; axis++) {
        snprintf(name, sizeof name, "open-fogcvga14-%c", axis ? 't' : 's');
        k = fogcvga14(name, axis);
        k->textureWords = NULL;
        k->s = (int32_t)((s0 - 0.5 + (axis ? 20.0 : 56.0)) * 1048576.0);
        k->t = (int32_t)((t0 - 0.5 + (axis ? -4.0 : 20.0)) * 1048576.0);
        k->dsdx = 1 << 20;
        k->dtdy = 1 << 20;
    }
    /* The start shades of the drawn game triangles with the greatest and the least blue channel (by the sum of the
       channels, the start of task 29,549 is greater), flat, to the integer below: (205, 302, 350)
       from (205.5, 302.001, 350.002) of task 30,228, and (52, -108, -152) from (52.001, -107.503, -151.004) of
       task 31,255. */
    static const int32_t fogExtremes[][3] = {
        {205, 302, 350}, {52, -108, -152},
    };
    for (unsigned i = 0; i < 2; i++) {
        snprintf(name, sizeof name, "open-fogcvga14-%s", i ? "least" : "greatest");
        k = fogcvga14(name, i);
        k->shadeWords = NULL;
        k->shade = 0x000000ff;
        for (unsigned c = 0; c < 3; c++) k->shadeAdd[c] = fogExtremes[i][c];
    }
    /* The scissor edges that game triangles cross: the right and the top on the left-major, the left on the
       right-major. */
    static const struct { unsigned geometry; const char *name; } scissors[] = {
        {2, "right"}, {20, "top"}, {30, "rm-left"},
    };
    for (unsigned g = 0; g < sizeof scissors / sizeof scissors[0]; g++) {
        snprintf(name, sizeof name, "open-fogcvga14-%s", scissors[g].name);
        k = fogcvga14(name, scissors[g].geometry >= 28);
        k->geometry = scissors[g].geometry;
    }
    for (unsigned i = first; i < caseCount; i++) cases[i].seed = 0xaf40 + (i - first);
}

/* Segment 14's end arena: 594 picture tasks from 71,720 to 72,555 (level 64) stop at "triangle
   packet format" in the shade and depth packet (0xcd, 28 words) of 082c3f 005049d8 / 457e8a 55fdf8fc.
   That is aaxlu1shadecd without the TLUT bit (othermode high bit 15), which this packet reads no
   texel through: one cycle, (SHADE - ENVIRONMENT) * PRIMITIVE_ALPHA + PRIMITIVE, alpha SHADE,
   antialiased translucent depth with a compare and no update, wrap coverage, colour on coverage and
   the FORCE_BL alpha blend, magic-square RGB dither. The cases: the sweep of untexturedMode, then
   primitive alphas over the far plane and over partly covered memory at a depth that a sloped
   triangle crosses, the primitive, environment and shade values of overflowCases, shade colours past
   255 and below 0, memory coverage 0 to 7 at that crossed depth, the right-major triangle and scissor
   edges. No survey logged these triangles of the game, so the values are the port's own. */
static uint16_t arenaCrossing(const Case *k) {
    /* The depth of the case's own plane (z, dzdx, dzdy) at the pixel 6 along x toward the minor edge and 3 down. */
    const int dx = k->geometry == 1 || k->geometry >= 28 ? -6 : 6;
    int64_t at = ((int64_t)k->z * 8192 + dx * (int64_t)(int32_t)k->dzdx + 3 * (int64_t)(int32_t)k->dzdy) / 8192;
    return packed((unsigned)(at < 0 ? 0 : at > 0x3ffff ? 0x3ffff : at));
}

static void arenaSlope(Case *k) {
    k->z = 0x2c000;
    k->dzdx = 0x00123456;
    k->dzdy = 0x02345678;
}

static void arenaShadeCases(void) {
    static const UntexturedMode mode = {0x082c3f, 0x005049d8, 0x457e8a, 0x55fdf8fc, "aaxlu1shade14"};
    /* The default primitive alpha is 0xff (the cases of untexturedMode). */
    static const unsigned alphas[] = {0x00, 0x21, 0x80, 0xc0, 0xfe};
    static const struct { unsigned geometry; const char *name; } edges[] = {
        {1, "rm"}, {2, "right"}, {3, "left"}, {19, "bottom"}, {20, "top"}, {30, "rm-left"},
    };
    char name[48];
    Case *k;
    untexturedMode(&mode);
    const unsigned first = caseCount;
    for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++)
        for (unsigned m = 0; m < 2; m++) {
            snprintf(name, sizeof name, "open-aaxlu1shade14-pa%02x-m%u", alphas[a], m);
            k = addRaw(name, mode.mh, mode.ml, mode.ch, mode.cl);
            k->primitive = (k->primitive & ~255u) | alphas[a];
            if (m) {
                arenaSlope(k);
                k->depth = arenaCrossing(k);
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned v = 0; v < 8; v++) {
        snprintf(name, sizeof name, "open-aaxlu1shade14-v%u", v);
        k = addRaw(name, mode.mh, mode.ml, mode.ch, mode.cl);
        k->primitive = overflowValues[v][0];
        k->environment = overflowValues[v][1];
        k->shade = overflowValues[v][2];
    }
    /* Shade colours past 255 and below 0, flat, over partly covered memory at the crossed depth. */
    static const int32_t shadeAdds[2][3] = {{33, 30, 15}, {-20, -5, -40}};
    for (unsigned i = 0; i < 2; i++) {
        snprintf(name, sizeof name, "open-aaxlu1shade14-shade%s", i ? "lo" : "hi");
        k = addRaw(name, mode.mh, mode.ml, mode.ch, mode.cl);
        k->shade = i ? 0x10102080 : 0xffffffff;
        for (unsigned c = 0; c < 3; c++) k->shadeAdd[c] = shadeAdds[i][c];
        arenaSlope(k);
        k->depth = arenaCrossing(k);
        k->coverage = 1;
        k->color &= ~1u;
    }
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "open-aaxlu1shade14-x-cvg%u", memory);
        k = addRaw(name, mode.mh, mode.ml, mode.ch, mode.cl);
        arenaSlope(k);
        k->depth = arenaCrossing(k);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    for (unsigned g = 0; g < sizeof edges / sizeof edges[0]; g++) {
        snprintf(name, sizeof name, "open-aaxlu1shade14-x-%s", edges[g].name);
        k = addRaw(name, mode.mh, mode.ml, mode.ch, mode.cl);
        k->geometry = edges[g].geometry;
        arenaSlope(k);
        k->depth = arenaCrossing(k);
        k->coverage = 1;
        k->color &= ~1u;
    }
    for (unsigned i = first; i < caseCount; i++) {
        cases[i].untextured = 1;
        cases[i].seed = 0xb100 + (i - first);
    }
}

/* T5 to T10 are this file's names for modes of segment 14. T8 and T6: the end arena's picture tasks 23,624 to
   23,767 (level 64) stop at "triangle cycle or combiner" in the full packet (0xcf, 44 words) of two othermodes with
   the combiner of aaxlu2tlut, ff9880 f514feff: TEXEL0, alpha TEXEL0 * SHADE, then (SHADE - ENVIRONMENT) * COMBINED
   + PRIMITIVE, alpha COMBINED * ENVIRONMENT, two cycles, the TLUT bit and noise dither in both paths. Neither mode
   reads or updates depth memory. T8's coverage blend still uses the packet's depth slopes (its dz). T8 (140 tasks),
   18acaf 0c192048: aaopa2tlutnz, measured in the packet without depth words: clamp coverage, alpha from coverage,
   the coverage blend. T6 (4 tasks), 18acaf 0c1841c8: aaxlu2tlut (0c1849d8) without the depth compare and with the
   opaque depth mode: wrap coverage, colour on coverage, the FORCE_BL alpha blend. A development survey has 4,340
   and 124 triangles: 4-bit and 8-bit indices through a TLUT of 256 entries (tiles of the shape of cogci4 and
   hoverci8), primitive 00000000, environment 000000ff (T8) or environment alphas 32, 4b, 7d and c8 (T6), shade
   alpha 255, start shade colours up to 0x132, depth slopes with dz exponents 0 to 5 and memory coverage below 8
   under most triangles. The cases of each mode: memory coverage 0 to 7, shade alphas over empty and partly covered
   memory, texel alpha 0, five memory colours, depths and dz bits; depth slopes with the dz exponents 0 to 15 over
   partly covered memory with the stored dz 0 and 15; memory nearer than, at, and farther than a sloped triangle,
   and at the far plane; shade colours past 255; environment alphas; four noise seeds; the right-major triangle,
   scissor edges on both majors, triangles wholly outside the scissor, rows that a vertex cuts and apex slivers; and
   on cogci4 and hoverci8 with the game's registers, S and T across the tile and memories. */
/* A tile of the cases on the game's tiles (arenaTlutMode): its layout, its size in texels and the level field of the
   triangle command (3 for the mip chain cogmip, otherwise 0). */
typedef struct {
    const char *name;
    unsigned layout, width, height, levels;
} ArenaTile;

/* A mode of arenaTlutMode: its othermode and combiner words, the prefix of its cases, the seed of its first case, its
   environments (the first is the game's, in the cases on the game's tiles) and the game's tiles. */
typedef struct {
    uint32_t mh, ml, ch, cl;
    const char *prefix;
    uint32_t seed;
    const uint32_t *environments;
    unsigned environmentCount;
    const ArenaTile *tiles;
    unsigned tileCount;
} ArenaMode;

static const ArenaMode *arena;

static Case *arenaTlut(const char *name) {
    return addRaw(name, arena->mh, arena->ml, arena->ch, arena->cl);
}

static void arenaTlutMode(const ArenaMode *mode) {
    static const unsigned alphas[] = {0, 0x40, 0x80, 0xc0, 0xff};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    static const unsigned exponents[] = {0, 1, 2, 3, 4, 5, 6, 8, 11, 12, 13, 14, 15};
    static const uint32_t seeds[] = {0x00000000, 0x12345678, 0x9e3779b9, 0xfffffffe};
    static const char *const memories[] = {"near", "cross", "farther", "farplane"};
    /* The right-major triangle, each scissor edge on both majors, and triangles wholly right, left and above the
       scissor, which draw nothing and clock no noise. */
    static const struct { unsigned geometry; const char *name; } edges[] = {
        {1, "rm"}, {2, "right"}, {3, "left"}, {19, "bottom"}, {20, "top"}, {30, "rm-left"},
        {33, "rm-right"}, {32, "rm-bottom"}, {28, "rm-top"}, {102, "out-right"}, {104, "rm-out-right"},
        {105, "out-left"}, {106, "rm-out-left"}, {107, "out-above"},
    };
    static const unsigned slivers[] = {34, 37, 40, 42, 43, 44, 45};
    static const double starts[] = {-3.3, 0.2, 15.4, 31.6};
    const char *const p = mode->prefix;
    const uint32_t *const environments = mode->environments;
    const unsigned count = mode->environmentCount;
    char name[48];
    Case *k;
    arena = mode;
    const unsigned first = caseCount;
    for (unsigned memory = 0; memory < 8; memory++) {
        snprintf(name, sizeof name, "%s-cvg%u", p, memory);
        k = arenaTlut(name);
        k->color = (uint16_t)((k->color & ~1u) | (memory >> 2));
        k->coverage = (uint8_t)(memory & 3);
    }
    for (unsigned a = 0; a < sizeof alphas / sizeof alphas[0]; a++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "%s-a%u-m%u", p, alphas[a], covered);
            k = arenaTlut(name);
            k->shade = (k->shade & ~255u) | alphas[a];
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    for (unsigned covered = 0; covered < 2; covered++) {
        snprintf(name, sizeof name, "%s-alpha0-m%u", p, covered);
        k = arenaTlut(name);
        k->texels[0] &= (uint16_t)~1u;
        if (covered) {
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
        snprintf(name, sizeof name, "%s-mem%u", p, c);
        k = arenaTlut(name);
        k->color = colors[c];
        k->coverage = (uint8_t)(c & 3);
        k->depth = (uint16_t)(0x1234 * (c + 1)) & ~3u;
        k->delta = (uint8_t)(c & 3);
    }
    /* The depth plane's dz exponent n (a slope of 2^(n-1) along x), over memory coverage 1 and 5 with the stored dz 0,
       and coverage 1 with the stored dz 15 (the dz bits 3 and the delta 3). */
    for (unsigned e = 0; e < sizeof exponents / sizeof exponents[0]; e++)
        for (unsigned m = 0; m < 3; m++) {
            const unsigned n = exponents[e];
            snprintf(name, sizeof name, "%s-zd%u-%s", p, n, m == 0 ? "c1" : m == 1 ? "c5" : "c1dz15");
            k = arenaTlut(name);
            k->z = 0x8000;
            k->dzdx = n ? (1u << (n - 1)) << 16 : 0;
            k->depth = packed(k->z);
            k->color = (uint16_t)((k->color & ~1u) | (m == 1));
            k->coverage = 1;
            if (m == 2) {
                k->depth |= 3;
                k->delta = 3;
            }
        }
    for (unsigned i = 0; i < 4; i++) {
        snprintf(name, sizeof name, "%s-z%s", p, memories[i]);
        k = arenaTlut(name);
        arenaSlope(k);
        k->depth = i == 0 ? packed(0x8000) : i == 1 ? arenaCrossing(k) : i == 2 ? packed(0x3f000) : 0xfffc;
        k->coverage = 1;
        k->color &= ~1u;
    }
    /* Shade colours past 255 (the game's start shades reach 0x132), flat, and with colour steps of -4 and 4 a pixel. */
    for (unsigned i = 0; i < 3; i++) {
        snprintf(name, sizeof name, "%s-shade%s", p, i == 0 ? "288" : i == 1 ? "288dx" : "151dx");
        k = arenaTlut(name);
        k->shade = i == 2 ? 0x97a0cdff : 0xffffffff;
        if (i < 2) {
            k->shadeAdd[0] = 33;
            k->shadeAdd[1] = 30;
            k->shadeAdd[2] = 15;
        }
        if (i) {
            k->shadeDx = (i == 1 ? -4 : 4) * 65536;
            k->shadeDxColor = 1;
        }
        k->coverage = 1;
        k->color &= ~1u;
    }
    for (unsigned e = 0; e < count; e++)
        for (unsigned covered = 0; covered < 2; covered++) {
            snprintf(name, sizeof name, "%s-env%02x-m%u", p, (unsigned)(environments[e] & 255), covered);
            k = arenaTlut(name);
            k->environment = environments[e];
            if (covered) {
                k->coverage = 1;
                k->color &= ~1u;
            }
        }
    const unsigned seeded = caseCount;
    for (unsigned i = 0; i < sizeof seeds / sizeof seeds[0]; i++) {
        snprintf(name, sizeof name, "%s-seed%u", p, i);
        k = arenaTlut(name);
        k->shade = (k->shade & ~255u) | 0x9a;
        k->coverage = 2;
        k->color &= ~1u;
    }
    for (unsigned g = 0; g < sizeof edges / sizeof edges[0]; g++) {
        snprintf(name, sizeof name, "%s-%s", p, edges[g].name);
        k = arenaTlut(name);
        k->geometry = edges[g].geometry;
        k->coverage = 1;
        k->color &= ~1u;
    }
    /* Rows that a vertex cuts (geometries 6 to 18) and apex slivers (as aaSave14Cases), whose clocked pixels move the
       noise word. */
    for (unsigned g = 0; g < CUT_ROW_SHAPES + sizeof slivers / sizeof slivers[0]; g++) {
        const unsigned geometry = g < CUT_ROW_SHAPES ? 6 + g : slivers[g - CUT_ROW_SHAPES];
        snprintf(name, sizeof name, "%s-g%u", p, geometry);
        k = arenaTlut(name);
        k->geometry = geometry;
        k->coverage = 1;
        k->color &= ~1u;
    }
    /* On each game tile: S and T across it and past its edges (the starts scale with the tile's size), and memory
       coverage 0, 3 and 6. On the mip chain also texel steps of 0.75 to 24 texels a pixel, across its levels and past
       the last (the game draws the modes T10 and T7 of arenaRows2Cases at the clamp to level 3 too). */
    const unsigned game = caseCount;
    for (unsigned t = 0; t < mode->tileCount; t++) {
        const ArenaTile *tile = &mode->tiles[t];
        const unsigned layout = tile->layout;
        const double s0 = layouts[layout].originS, t0 = layouts[layout].originT;
        const unsigned fromTile = caseCount;
        for (unsigned axis = 0; axis < 2; axis++)
            for (unsigned i = 0; i < sizeof starts / sizeof starts[0]; i++) {
                const double at = starts[i] * (axis ? tile->height : tile->width) / 32;
                snprintf(name, sizeof name, "%s-%s-%c%d", p, tile->name, axis ? 't' : 's', (int)(at * 10));
                k = arenaTlut(name);
                int32_t start = (int32_t)(((axis ? t0 : s0) + at) * 1048576.0);
                int32_t other = (int32_t)(((axis ? s0 : t0) + 11.8) * 1048576.0);
                k->s = axis ? other : start;
                k->t = axis ? start : other;
                k->dsdx = axis ? 0x40000 : (int32_t)(tile->width / 16.0 * 1048576.0);
                k->dtdy = axis ? 0x200000 : 0x40000;
            }
        for (unsigned memory = 0; memory < 3; memory++) {
            snprintf(name, sizeof name, "%s-%s-cvg%u", p, tile->name, memory * 3);
            k = arenaTlut(name);
            k->color = (uint16_t)((k->color & ~1u) | ((memory * 3) >> 2));
            k->coverage = (uint8_t)((memory * 3) & 3);
            k->s = (int32_t)((s0 + 7.2) * 1048576.0);
            k->t = (int32_t)((t0 + 4.7) * 1048576.0);
            k->dsdx = 0x90000;
            k->dtdy = 0x130000;
        }
        for (unsigned g = 0; tile->levels && g < 6; g++) {
            snprintf(name, sizeof name, "%s-%s-lod%u", p, tile->name, g);
            k = arenaTlut(name);
            k->s = (int32_t)((s0 + 1.3) * 1048576.0);
            k->t = (int32_t)((t0 + 2.1) * 1048576.0);
            k->dsdx = k->dtdy = (int32_t)(0.75 * (1 << g) * 1048576.0);
        }
        for (unsigned i = fromTile; i < caseCount; i++) {
            cases[i].layout = layout + 1;
            cases[i].levels = tile->levels;
        }
    }
    for (unsigned i = game; i < caseCount; i++) {
        k = &cases[i];
        k->primitive = 0x00000000;
        k->primitiveLevel = 0;
        k->environment = environments[0];
        k->fog = 0x000000ff;
        k->blend = 0x00000001;
    }
    for (unsigned i = first; i < caseCount; i++) cases[i].seed = mode->seed + (i - first);
    for (unsigned i = 0; i < sizeof seeds / sizeof seeds[0]; i++) cases[seeded + i].seed = seeds[i];
}

static const uint32_t arenaT8[] = {0x000000ff, 0x00000080, 0x00000000};
static const uint32_t arenaT6[] = {0x00000032, 0x0000004b, 0x0000007d, 0x000000c8, 0x000000ff};
static const ArenaTile arenaTlutTiles[] = {{"ci4", COG_CI4_LAYOUT, 32, 32, 0}, {"ci8", HOVER_CI8_LAYOUT, 64, 32, 0}};

static void arenaTlutCases(void) {
    static const ArenaMode modes[] = {
        {0x18acaf, 0x0c192048, 0xff9880, 0xf514feff, "open-aaopa2tlut14", 0xb200, arenaT8, 3, arenaTlutTiles, 2},
        {0x18acaf, 0x0c1841c8, 0xff9880, 0xf514feff, "open-aaxlu2tlut14", 0xb300, arenaT6, 5, arenaTlutTiles, 2},
    };
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++) arenaTlutMode(&modes[m]);
}

/* The next rows of the end arena, each in the full packet (0xcf, 44 words) with the cases of
   arenaTlutMode. T5: 103 picture tasks of segment 14 from 20,693 (the bank, level 54, and the end
   arena, level 64) stop at "triangle cycle or combiner" in opa2shadeenv with noise dither in both paths
   (othermode high word 182caf for 182c3f): two cycles, TEXEL0 * SHADE with alpha SHADE, then alpha
   COMBINED * ENVIRONMENT; antialiased opaque depth with a compare and an update, clamp coverage, alpha
   from coverage and the coverage blend. A development survey has 8,421 triangles over four I8 tiles,
   each with a clamp: 32 x 64 (i8c, the game's words), 64 x 64, 32 x 32 and 56 x 64 (envi8c, save14i8
   and i8x56: the game's format, line, clamp and masks at the port's own extent), environment 000000ff,
   fog 000000ff and blend colour 00000001. T9, T10 and T7: after T8 and T6, the end arena's tasks 23,624
   to 23,767 draw the hoverboard's three mip rows (hoverCycleCases: opa2miptlut, cvga2miptlut and
   aaxlu2miptlut) without a depth read: T9 (1,120 triangles) and T10 (423) without the compare and the
   update, T10 with coverage times alpha; T7 (42) with neither the compare nor the translucent depth
   mode, as T6 is aaxlu2tlut. Their coverage blend (T9, T10) or alpha blend (T7) has no depth read, so
   the dz rule of raster.c reaches them. The game's chain is cogmip (its words, the level field 3), with
   primitive 00000000, environment 000000ff (T9, T10) or the alphas of T6 (T7), fog 000000ff and blend
   colour 00000001. Last in build(), so no earlier case has a new predecessor. */
static void arenaRows2Cases(void) {
    static const ArenaTile i8Tiles[] = {
        {"t32x64", I8_CLAMP_LAYOUT, 32, 64, 0}, {"t64", ENV_I8_LAYOUT, 64, 64, 0},
        {"t32", SAVE14_I8_LAYOUT, 32, 32, 0}, {"t56", I8X56_LAYOUT, 56, 64, 0},
    };
    static const ArenaTile mipTiles[] = {{"mip", COG_MIP_LAYOUT, 32, 32, 3}};
    static const ArenaMode modes[] = {
        {0x182caf, 0x0c192078, 0x127fff, 0xff17f83f, "open-opa2envnz14", 0xb400, arenaT8, 3, i8Tiles, 4},
        {0x19acaf, 0x0c192048, 0x26a080, 0x151492ff, "open-aaopa2mip14", 0xb500, arenaT8, 3, mipTiles, 1},
        {0x19acaf, 0x0c193048, 0x26a080, 0x151492ff, "open-cvga2mip14", 0xb600, arenaT8, 3, mipTiles, 1},
        {0x19acaf, 0x0c1841c8, 0x26a080, 0x151492ff, "open-aaxlu2mip14", 0xb700, arenaT6, 5, mipTiles, 1},
    };
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++) {
        arenaTlutMode(&modes[m]);
        if (m) continue;
        /* T5 compares depth: its cases "-zd*" mostly fail the compare, so the sloped depth planes again over memory at
           the depth that the plane crosses (arenaCrossing), with the stored dz 0 and 15. The flat plane (exponent 0)
           repeats "-zd0-*", and with exponents 14 and 15 the crossed depth passes the far plane. */
        static const unsigned exponents[] = {1, 2, 3, 4, 5, 6, 8, 11, 12, 13};
        const unsigned first = caseCount;
        char name[48];
        for (unsigned e = 0; e < sizeof exponents / sizeof exponents[0]; e++)
            for (unsigned dz = 0; dz < 2; dz++) {
                const unsigned n = exponents[e];
                snprintf(name, sizeof name, "%s-zx%u%s", modes[m].prefix, n, dz ? "-dz15" : "");
                Case *k = arenaTlut(name);
                k->z = 0x8000;
                k->dzdx = n ? (1u << (n - 1)) << 16 : 0;
                k->depth = arenaCrossing(k);
                k->coverage = 1;
                k->color &= ~1u;
                if (dz) {
                    k->depth |= 3;
                    k->delta = 3;
                }
                k->seed = modes[m].seed + 0xc0 + (caseCount - 1 - first);
            }
    }
}

/* The first of two played multiplayer recordings: from task 1,476, 1,360 picture tasks of a trap-off survey stop
   at "triangle cycle or combiner" in the full packet (0xcf, 44 words) of cvga2noise and aaxlu2cvganoise with
   magic-square RGB dither and no alpha dither (othermode high word 18ac3f for 18acaf): two cycles, TEXEL0 * SHADE
   with alpha TEXEL0, then alpha COMBINED * ENVIRONMENT, the TLUT bit. cvga2mp (1,335 tasks), 18ac3f 0c193078:
   antialiased opaque depth with a compare and an update, clamp coverage, coverage times alpha, alpha from
   coverage and the coverage blend, environment 000000ff. aaxlu2cvgamp (25 tasks), 18ac3f 0c1849d8: antialiased
   translucent depth, wrap coverage, colour on coverage, the FORCE_BL alpha blend, environment alpha 0x05 to 0xf2.
   The game's registers: primitive 000000ff, fog 000000ff (22 tasks white with the alphas 0xbf to 0xf5, which the
   blender does not read) and blend colour 00000001. Three tiles (mpci4c, mpci8w, mpci8c). The cases of
   arenaTlutMode, with the game's environments. Last in build(), so no earlier case has a new predecessor. */
static void mpCvgaCases(void) {
    static const uint32_t opaque[] = {0x000000ff, 0x00000080, 0x00000000};
    static const uint32_t translucent[] = {0x000000b6, 0x00000005, 0x00000057, 0x000000d3, 0x000000f2, 0x000000ff};
    static const ArenaTile tiles[] = {
        {"ci4c", MP_CI4C_LAYOUT, 64, 64, 0}, {"ci8w", MP_CI8W_LAYOUT, 32, 32, 0}, {"ci8c", MP_CI8C_LAYOUT, 16, 32, 0},
    };
    static const ArenaMode modes[] = {
        {0x18ac3f, 0x0c193078, 0x127fff, 0xff17f23f, "open-cvga2mp", 0xc100, opaque, 3, tiles, 3},
        {0x18ac3f, 0x0c1849d8, 0x127fff, 0xff17f23f, "open-aaxlu2cvgamp", 0xc200, translucent, 6, tiles, 3},
    };
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++) {
        arenaTlutMode(&modes[m]);
        if (!m) continue;
        /* aaxlu2cvgamp compares depth with the translucent mode, so its cases "-zd*" with the dz exponents 0 to 12
           fail the compare. The sloped depth planes again, over memory at the depth that the plane crosses
           (arenaCrossing), with the stored dz 0 and 15. */
        static const unsigned exponents[] = {1, 2, 3, 4, 5, 6, 8, 11, 12, 13};
        const unsigned first = caseCount;
        char name[48];
        for (unsigned e = 0; e < sizeof exponents / sizeof exponents[0]; e++)
            for (unsigned dz = 0; dz < 2; dz++) {
                const unsigned n = exponents[e];
                snprintf(name, sizeof name, "%s-zx%u%s", modes[m].prefix, n, dz ? "-dz15" : "");
                Case *k = arenaTlut(name);
                k->z = 0x8000;
                k->dzdx = n ? (1u << (n - 1)) << 16 : 0;
                k->depth = arenaCrossing(k);
                k->coverage = 1;
                k->color &= ~1u;
                if (dz) {
                    k->depth |= 3;
                    k->delta = 3;
                }
                k->seed = modes[m].seed + 0xc0 + (caseCount - 1 - first);
            }
    }
}

/* The tile of the multiplayer Tank match (the second multiplayer recording, picture tasks 13,744 to 13,747,
   layout tankci8clamp) in the game's mode (08ac3f 00552230 / 121824 5531feff: the TLUT on, opaque depth, alpha
   from coverage, (TEXEL0 - ENV) * SHADE + PRIMITIVE), in it with the game's primitive 000000ff and environment
   000000ff, and in TEXEL0 * SHADE with the TLUT on. The tile clamps S to 64 texels and T to 33 rows, so only rows
   0 to 32 are read; the bytes of row 32 pass 2,048. Along S (1.25 texels a pixel) from S -1.1, 30.6 and 50.4
   (across the clamp at 63), at T -1.3, 20.3, 30.6, 31.4 (across the 2,048 seam), 32.3, 33.6 and 40.2 (past the
   clamp) and 70.2 (past the mask at 64); along T (2.5 texels a row) from T -1.1, 14.4, 24.4 and 28.6 (across row
   32 and the clamp), at S 20.3, 47.4 and 63.6; along -S (1.5 texels a pixel) from S 70.7 at T 31.6 and 32.4. The
   starts are relative to the tile's origin 256.5. Last in build(), so no earlier case has a new predecessor. */
static void tankCi8ClampCases(void) {
    static const struct { uint32_t mh, ml, ch, cl, primitive, environment; const char *name; } modes[] = {
        {0x08ac3f, 0x00552230, 0x121824, 0x5531feff, 0, 0, "game"},
        {0x08ac3f, 0x00552230, 0x121824, 0x5531feff, 0x000000ff, 0x000000ff, "gamek"},
        {0x08ac3f, 0x00552078, 0x121824, 0xff33ffff, 0, 0, "tex"},
    };
    static const double sStarts[] = {-1.1, 30.6, 50.4}, sRows[] = {-1.3, 20.3, 30.6, 31.4, 32.3, 33.6, 40.2, 70.2};
    static const double tStarts[] = {-1.1, 14.4, 24.4, 28.6}, tColumns[] = {20.3, 47.4, 63.6};
    static const double rRows[] = {31.6, 32.4};
    char name[48];
    for (unsigned m = 0; m < sizeof modes / sizeof modes[0]; m++) {
        for (unsigned i = 0; i < 24 + 12 + 2; i++) {
            int kind = i < 24 ? 's' : i < 36 ? 't' : 'r';
            double start, across;
            int32_t dsdx, dtdy;
            if (kind == 's') {
                start = sStarts[i % 3], across = sRows[i / 3], dsdx = 0x140000, dtdy = 0x40000;
            } else if (kind == 't') {
                start = tStarts[(i - 24) % 4], across = tColumns[(i - 24) / 4], dsdx = 0x40000, dtdy = 0x280000;
            } else {
                start = 70.7, across = rRows[i - 36], dsdx = -0x180000, dtdy = 0x40000;
            }
            snprintf(name, sizeof name, "layout-tankci8clamp-%s-%c%d-%d", modes[m].name, kind, (int)(start * 10),
                     (int)(across * 10));
            Case *k = addRaw(name, modes[m].mh, modes[m].ml, modes[m].ch, modes[m].cl);
            k->layout = TANK_CI8_CLAMP_LAYOUT + 1;
            k->shade = m < 2 ? 0x9c5a31c0 : 0xffffffff;
            if (modes[m].primitive) {
                k->primitive = modes[m].primitive;
                k->environment = modes[m].environment;
            }
            int32_t first = (int32_t)((start + 256.5) * 1048576.0), other = (int32_t)((across + 256.5) * 1048576.0);
            k->s = kind == 't' ? other : first;
            k->t = kind == 't' ? first : other;
            k->dsdx = dsdx;
            k->dtdy = dtdy;
        }
    }
}

/* The second multiplayer recording: 559 picture tasks of matches 1 and 2 on Main War (4,523 to 4,597 in
   the stretch before match 2 and 6,371 to 11,240 in it) stop at "triangle cycle or combiner" in the mode 192c3f 0c184a50
   / 26a1ff 1f14923f. That is the othermode of mipia8 (two cycles with LOD, the pass blend and then the alpha blend with
   FORCE_BL, translucent depth with a compare and no update, full coverage) with another combiner: (TEXEL1 - TEXEL0) *
   LOD_FRACTION + TEXEL0 on colour and alpha, then COMBINED and alpha COMBINED * ENVIRONMENT. No later read reaches the
   tasks' memory. A log of these tasks gives the full packet (cf) with the level field 3
   over tile 0: the RGBA32 mip chain of the layout rgba32mip4 (32 x 16 to 4 x 2, a clamp).
   The primitive is 000000ff at the minimum level 18, the fog 000000ff and the blend
   colour 00000001; the environment is 000000ff in 531 tasks, and has 27 other alphas from
   0x05 to 0xee. The combiner reads the environment alpha and no shade. The cases:
   - the cases of decalCombinerCases on rgba32mip4 with the level field 3: environment 000000ff (g0) and 00000092 (g1)
   - texel steps from 1/4 to 96 texels a pixel, through magnification and every mip level to the coarsest, two steps
     on one axis only, and five flat texture W values (the steps of mipIa8Cases)
   - the game's environment alphas, over memory behind the triangle
   - the translucent compare: memory nearer than the triangle, and sloped depth planes over memory that they cross
   Last in build(), so no earlier case has a new predecessor. */
static void mipEnv7Cases(void) {
    const uint32_t mh = 0x192c3f, ml = 0x0c184a50, ch = 0x26a1ff, cl = 0x1f14923f;
    char name[64];
    static const DecalMode modes[] = {
        {0x192c3f, 0x0c184a50, "rgba32", RGBA32_MIP4_LAYOUT, 2, 3, {0x000000ff, 0x000000ff}, {18u << 8, 18u << 8},
         {0x000000ff, 0x00000092}, {0x00000001, 0x00000001}, {{-3.3, 0.2, 7.6, 15.4, 20.2, 31.8},
                                                              {-3.3, 0.2, 5.6, 7.4, 12.2, 15.8}}},
    };
    decalCombinerCases("open-mipenv7", modes, 1, 0xc300, ch, cl);
    const unsigned first = caseCount;
    static const int32_t steps[] = {0x40000, 0x80000, 0xc0000, 0x180000, 0x300000, 0x600000, 0xc00000, 0x1800000,
                                    0x3000000, 0x6000000, 0x118000, 0x2b0000, 0x550000, 0xbe0000};
    for (unsigned g = 0; g < sizeof steps / sizeof steps[0]; g++) {
        snprintf(name, sizeof name, "open-mipenv7-rgba32-lod%u", g);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->dsdx = k->dtdy = steps[g];
    }
    static const int32_t axes[][2] = {{0x500000, 0x40000}, {0x40000, 0x500000}};
    for (unsigned g = 0; g < 2; g++) {
        snprintf(name, sizeof name, "open-mipenv7-rgba32-axis%c", g ? 't' : 's');
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->dsdx = axes[g][0];
        k->dtdy = axes[g][1];
    }
    static const int32_t ws[] = {0x01000000, 0x10000000, 0x2c000000, 0x50000000, 0x6d000000};
    for (unsigned i = 0; i < sizeof ws / sizeof ws[0]; i++) {
        snprintf(name, sizeof name, "open-mipenv7-rgba32-w%04x", (unsigned)(ws[i] >> 16));
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->w = ws[i];
        k->dsdx = 0x100000;
        k->dtdy = 0x180000;
    }
    /* The game's environment alphas (the end values and four between), over memory 4,096 behind the triangle. */
    static const uint8_t alphas[] = {0x05, 0x36, 0x68, 0x92, 0xc8, 0xee};
    for (unsigned a = 0; a < sizeof alphas; a++) {
        snprintf(name, sizeof name, "open-mipenv7-rgba32-env%02x", alphas[a]);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->environment = alphas[a];
        k->depth = packed(k->z + 4096);
        k->dsdx = 0x2b0000;
        k->dtdy = 0x2b0000;
    }
    /* The translucent compare: memory nearer than the triangle (no pixel passes), and sloped depth planes over memory
       at the depth that the plane crosses (arenaCrossing), at the dz exponents 1 to 13 with the stored dz 0 and 15. */
    Case *near = addRaw("open-mipenv7-rgba32-near", mh, ml, ch, cl);
    near->depth = packed(near->z - 4096);
    static const unsigned exponents[] = {1, 3, 5, 8, 11, 13};
    for (unsigned e = 0; e < sizeof exponents / sizeof exponents[0]; e++)
        for (unsigned dz = 0; dz < 2; dz++) {
            snprintf(name, sizeof name, "open-mipenv7-rgba32-zx%u%s", exponents[e], dz ? "-dz15" : "");
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->z = 0x8000;
            k->dzdx = (1u << (exponents[e] - 1)) << 16;
            k->depth = arenaCrossing(k);
            if (dz) {
                k->depth |= 3;
                k->delta = 3;
            }
        }
    for (unsigned i = first; i < caseCount; i++) {
        Case *k = &cases[i];
        k->layout = RGBA32_MIP4_LAYOUT + 1;
        k->levels = 3;
        k->primitive = 0x000000ff;
        k->primitiveLevel = 18u << 8;
        if (!strstr(k->name, "-env")) k->environment = 0x000000ff;
        k->fog = 0x000000ff;
        k->blend = 0x00000001;
        k->s = (int32_t)((96.5 + 3.7) * 1048576.0);
        k->t = (int32_t)((96.5 + 5.2) * 1048576.0);
        k->seed = 0xc340 + (i - first);
    }
}

/* The second multiplayer recording, match 4 (Heist): 277 picture tasks (21,152 to 21,424 and 22,143 to
   22,146) stop at "triangle cycle or combiner", and the game reads the camera z row that the rest of
   task 22,146 should have written (STATE 22,162). All draw one mode: the othermode of cutout without
   the TLUT bit (one cycle, perspective, bilinear, magic-square RGB dither, no alpha dither;
   antialiased opaque depth with a compare and an update, full coverage, coverage times alpha and alpha
   from coverage, the blend that passes the pixel), with the combiner of cutout and opa1cut: (TEXEL0 -
   ENVIRONMENT) * SHADE + PRIMITIVE and alpha TEXEL0. A log of these tasks gives the full packet (cf)
   over tile 0 with the level field 0, and one tile: RGBA16 32 x 64 with a clamp (the layout
   rgba16c64). The primitive is 000000ff at the minimum level 18, the environment and fog 000000ff and
   the blend colour 00000001. The first triangles of the 277 stopped tasks are near the far plane (Z
   30,670 to 32,539). With the mode open, the run has 47,216 triangles of the mode: the shade alpha is
   flat 255.5 and the colour 45 to 254 with steep steps, and Z spans 3 to 65,510. The cases:
   - the sweep of openedMode with the extra cases of elevenMode, on the default tile and registers
   - on rgba16c64 with the game's registers (g0) and with the default registers (g1): S and T across the tile and five
     memories; for g0 also memory coverage 0 to 7 at the far plane and at the triangle's own depth, and the span order
     and both scissors
   - on rgba16c64 with the game's registers: texel steps from 1/4 to 8 texels a pixel, two steps on one axis only, five
     flat texture W values and two W steps, shade steps that pass 255 and 0, depth near the far plane over memory just
     nearer and just farther, and sloped depth planes over memory that they cross, at six dz exponents with the stored dz
     0 and 15
   Last in build(), so no earlier case has a new predecessor. */
static void heistCutCases(void) {
    static const ElevenMode entry = {{0x082c3f, 0x0f0a3238, 0x127e24, 0x55fdf2f9, "heistcut", 1, 1, 1, 0, 0, 1}, 0, 0};
    const OpenedMode *mode = &entry.mode;
    const uint32_t mh = mode->mh, ml = mode->ml, ch = mode->ch, cl = mode->cl;
    static const double starts[2][6] = {DECAL_STARTS32, DECAL_STARTS64};
    static const uint16_t colors[] = {0x4211, 0xa52d, 0xfffe, 0x0843, 0x7bdf};
    const double s0 = layouts[RGBA16_C64_LAYOUT].originS, t0 = layouts[RGBA16_C64_LAYOUT].originT;
    char name[64];
    const unsigned first = caseCount;
    elevenMode(&entry, 0);
    const unsigned tiled = caseCount;
    unsigned defaults = 0; /* the first case of g1: g1 keeps the default registers of add() */
    for (unsigned g = 0; g < 2; g++) {
        if (g) defaults = caseCount;
        for (unsigned axis = 0; axis < 2; axis++)
            for (unsigned i = 0; i < 6; i++) {
                snprintf(name, sizeof name, "open-heistcut-g%u-%c%d", g, axis ? 't' : 's', (int)(starts[axis][i] * 10));
                Case *k = addRaw(name, mh, ml, ch, cl);
                int32_t start = (int32_t)((starts[axis][i] + (axis ? t0 : s0)) * 1048576.0);
                int32_t other = (int32_t)((12.3 + (axis ? s0 : t0)) * 1048576.0);
                k->s = axis ? other : start;
                k->t = axis ? start : other;
                k->dsdx = axis ? 0x40000 : 0x100000;
                k->dtdy = axis ? 0x100000 : 0x40000;
            }
        for (unsigned c = 0; c < sizeof colors / sizeof colors[0]; c++) {
            snprintf(name, sizeof name, "open-heistcut-g%u-mem%u", g, c);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->color = colors[c];
            k->coverage = (uint8_t)(c & 3);
            k->depth = (uint16_t)(0x2468 + 0x1234 * c) & ~3u;
            k->delta = (uint8_t)(c & 3);
        }
        for (unsigned memory = 0; g == 0 && memory < 16; memory++) {
            snprintf(name, sizeof name, "open-heistcut-g%u-cvg%u%s", g, memory & 7, memory < 8 ? "" : "z");
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->color = (uint16_t)((k->color & ~1u) | ((memory & 7) >> 2));
            k->coverage = (uint8_t)(memory & 3);
            if (memory >= 8) k->depth = packed(k->z);
        }
        for (unsigned geometry = 1; g == 0 && geometry <= 3; geometry++) {
            snprintf(name, sizeof name, "open-heistcut-g%u-geo%u", g, geometry);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->geometry = geometry;
            k->coverage = 1;
            k->color &= ~1u;
        }
    }
    const unsigned defaultsEnd = caseCount;
    /* Texel steps: magnification, one texel a pixel and minification (the tile has no mip chain). */
    static const double steps[] = {0.25, 0.5, 1, 2.5, 4, 8};
    for (unsigned g = 0; g < sizeof steps / sizeof steps[0]; g++) {
        snprintf(name, sizeof name, "open-heistcut-g0-step%u", g);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->dsdx = k->dtdy = (int32_t)(steps[g] * 1048576.0);
    }
    for (unsigned g = 0; g < 2; g++) {
        snprintf(name, sizeof name, "open-heistcut-g0-axis%c", g ? 't' : 's');
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->dsdx = g ? 0x40000 : 0x500000;
        k->dtdy = g ? 0x500000 : 0x40000;
    }
    /* Texture W: five flat values, and W steps along x and y (perspective). */
    static const double ws[] = {256, 2350, 4096, 11264, 16500};
    for (unsigned i = 0; i < sizeof ws / sizeof ws[0]; i++) {
        snprintf(name, sizeof name, "open-heistcut-g0-w%u", i);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->w = (int32_t)(ws[i] * 65536.0);
        k->dsdx = 0x100000;
        k->dtdy = 0x180000;
    }
    for (unsigned i = 0; i < 2; i++) {
        snprintf(name, sizeof name, "open-heistcut-g0-dw%u", i);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->dwdx = i ? -(40 * 65536) : 85 * 65536;
        k->dwdy = i ? 30 * 65536 : 0;
    }
    /* Shade: the game's flat alpha with colour steps along x, some past 255 and below 0. */
    static const int shadeSteps[] = {2, 9, 40, -40, -120};
    for (unsigned i = 0; i < sizeof shadeSteps / sizeof shadeSteps[0]; i++) {
        snprintf(name, sizeof name, "open-heistcut-g0-shade%u", i);
        Case *k = addRaw(name, mh, ml, ch, cl);
        k->shade = shadeSteps[i] < 0 ? 0xf0d8b4ff : 0x9a7850ff;
        k->shadeDx = shadeSteps[i] * 65536;
        k->shadeDxColor = 1;
    }
    /* Depth near the far plane, where the stored depth is coarse: memory just nearer, equal and just farther. */
    static const unsigned farZ[] = {0x3c000, 0x3f800};
    static const int farOffsets[] = {-256, 0, 256};
    for (unsigned z = 0; z < 2; z++)
        for (unsigned o = 0; o < 3; o++) {
            snprintf(name, sizeof name, "open-heistcut-g0-far%u-o%d", z, farOffsets[o]);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->z = farZ[z];
            k->depth = packed((unsigned)((int)farZ[z] + farOffsets[o]));
        }
    /* Sloped depth planes over memory at the depth that the plane crosses (arenaCrossing), at the dz exponents 1 to 13
       with the stored dz 0 and 15. */
    static const unsigned exponents[] = {1, 3, 5, 8, 11, 13};
    for (unsigned e = 0; e < sizeof exponents / sizeof exponents[0]; e++)
        for (unsigned dz = 0; dz < 2; dz++) {
            snprintf(name, sizeof name, "open-heistcut-g0-zx%u%s", exponents[e], dz ? "-dz15" : "");
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->z = 0x8000;
            k->dzdx = (1u << (exponents[e] - 1)) << 16;
            k->depth = arenaCrossing(k);
            if (dz) {
                k->depth |= 3;
                k->delta = 3;
            }
        }
    for (unsigned i = tiled; i < caseCount; i++) {
        Case *k = &cases[i];
        k->layout = RGBA16_C64_LAYOUT + 1;
        if (i < defaults || i >= defaultsEnd) {
            k->primitive = 0x000000ff;
            k->primitiveLevel = 18u << 8;
            k->environment = 0x000000ff;
            k->fog = 0x000000ff;
            k->blend = 0x00000001;
        }
        if (!k->s && !k->t) {
            k->s = (int32_t)((s0 + 3.7) * 1048576.0);
            k->t = (int32_t)((t0 + 5.2) * 1048576.0);
        }
        if (!k->dsdx && !k->dtdy) {
            k->dsdx = 0x90000;
            k->dtdy = 0x130000;
        }
    }
    for (unsigned i = first; i < caseCount; i++) cases[i].seed = 0xc500 + (i - first);
}

/* The second multiplayer recording: 28 picture tasks, 37,810 to 37,837 (STATE 37,833 to 37,859, the
   beam), stop at "triangle cycle or combiner" in a two-cycle mode with noise RGB and alpha dither. The othermode is
   the one of ovfxlu2envnoise with the coverage save: a depth compare without update, image read, no antialiasing,
   the pass blend and then the alpha blend with FORCE_BL. The combiner is ENVIRONMENT with alpha TEXEL0 * ENVIRONMENT,
   then COMBINED with alpha COMBINED * SHADE. A log with the mode opened gives 334 triangles, each the
   full packet with the level field 0 over the I8 tile of i8w128, environment red with alphas from 0x8d
   to 0xfe. The cases: those of rgba32NoiseCases on i8w128, and the game's environment colour at three
   alphas over three memories. The hash holds the noise word after the draw, so the two-cycle trailing
   pixel of each span is checked. Last in build(), so no earlier case has a new predecessor. */
static void beam46Cases(void) {
    const uint32_t mh = 0x182caf, ml = 0x0c184350, ch = 0xff9bff, cl = 0xff12fe3f;
    rgba32NoiseSet("open-beam46", mh, ml, ch, cl, 0x2c00, I8_W128_LAYOUT);
    static const uint8_t alphas[] = {0x8d, 0xc9, 0xfe};
    static const uint16_t colors[] = {0x4211, 0xfffe, 0x0843};
    const double s0 = layouts[I8_W128_LAYOUT].originS, t0 = layouts[I8_W128_LAYOUT].originT;
    char name[48];
    for (unsigned a = 0; a < sizeof alphas; a++)
        for (unsigned m = 0; m < sizeof colors / sizeof colors[0]; m++) {
            snprintf(name, sizeof name, "open-beam46-env%02x-c%u", alphas[a], m);
            Case *k = addRaw(name, mh, ml, ch, cl);
            k->layout = I8_W128_LAYOUT + 1;
            k->environment = (0xffu << 24) | alphas[a];
            k->shade = 0xffffff00u | (0x40u + 0x50u * m);
            k->seed = 0x2c80 + 3 * a + m;
            k->color = colors[m];
            k->coverage = (uint8_t)(m & 3);
            k->s = (int32_t)((s0 + 101.3) * 1048576.0);
            k->t = (int32_t)((t0 + 17.8) * 1048576.0);
            k->dsdx = 0x90000;
            k->dtdy = 0x130000;
        }
}

/* The player menu of the multiplayer start screen (a scripted four-player start): picture task 1,570 (STATE 1,572)
   stops at "triangle cycle or combiner", at the first of two triangles, so one picture lacks what the display list
   draws after it. The othermode is the one of alphaPrim, shadeBlend and xlu1savepat (one cycle, magic-square and
   pattern dither, translucent depth, coverage save), and the combiner is the one of aadecal1: PRIMITIVE, alpha
   TEXEL0 * PRIMITIVE. A log of these tasks gives two full packets with the level field 0 over tile 0, the tile of
   menu16x64, with primitive 00000080, environment 0, fog 000000ff and blend colour 00000001. The cases:
   - the sweep of openedMode with the extra cases of elevenMode, on the default tile and registers
   - the cases of decalCombinerCases on menu16x64, with the game's registers (g0) and with primitive ffffffff and
     environment ffffffff (g1)
   - on menu16x64 with the game's registers: twelve primitive alphas with the game's black over two memory colours
     (c0, c1) and with white (c2), a flat texture W, and six texel steps from 1/4 to 8 texels a pixel
   Last in build(), so no earlier case has a new predecessor. */
static void menuPrimCases(void) {
    static const ElevenMode entry = {{0x082c0f, 0x00504b50, 0xff97ff, 0xff2dfeff, "menuprim", 0, 1, 0, 0, 0, 1}, 0, 0};
    const OpenedMode *mode = &entry.mode;
    const DecalMode tile = {mode->mh, mode->ml, "t16x64", MENU_RGBA32_LAYOUT, 2, 0, {0x80, 0xffffffff}, {0, 0},
                            {0, 0xffffffff}, {1, 1}, {DECAL_STARTS16, DECAL_STARTS64}};
    static const uint8_t alphas[] = {0, 1, 7, 0x20, 0x3f, 0x60, 0x7f, 0x81, 0xa0, 0xd5, 0xfe, 0xff};
    static const double steps[] = {0.25, 0.5, 1, 2.5, 4, 8};
    const double origin = layouts[MENU_RGBA32_LAYOUT].originS;
    const unsigned salt = 0xc800;
    char name[48];
    const unsigned first = caseCount;
    elevenMode(&entry, 0);
    for (unsigned i = first; i < caseCount; i++) cases[i].seed = salt + (i - first);
    decalCombinerCases("open-menuprim", &tile, 1, salt + 0x80, mode->ch, mode->cl);
    const unsigned game = caseCount;
    for (unsigned a = 0; a < sizeof alphas; a++)
        for (unsigned c = 0; c < 3; c++) {
            snprintf(name, sizeof name, "open-menuprim-p%02x-c%u", alphas[a], c);
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            k->primitive = alphas[a];
            if (c == 1) k->color = 0xfffe;
            if (c == 2) k->primitive |= 0xffffff00;
        }
    const unsigned flat = caseCount; /* the cases from here on have the game's primitive */
    addRaw("open-menuprim-w2c", mode->mh, mode->ml, mode->ch, mode->cl)->w = 0x2c000000;
    for (unsigned i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        snprintf(name, sizeof name, "open-menuprim-step%u", i);
        Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
        k->dsdx = k->dtdy = (int32_t)(steps[i] * 1048576.0);
    }
    for (unsigned i = game; i < caseCount; i++) {
        Case *k = &cases[i];
        k->layout = MENU_RGBA32_LAYOUT + 1;
        if (i >= flat) k->primitive = 0x80;
        k->primitiveLevel = k->environment = 0;
        k->fog = 0xff;
        k->blend = 1;
        k->seed = salt + (i - first);
        k->s = (int32_t)((origin + 3.7) * 1048576.0);
        k->t = (int32_t)((origin + 5.2) * 1048576.0);
        if (!k->dsdx) {
            k->dsdx = 0x90000;
            k->dtdy = 0x130000;
        }
    }
}

/* The seg11 packet without texture words (tasks 132,706 to 132,866 stop at "triangle packet format"): a shade and depth
   triangle (0xcd) whose combiner takes colour and alpha from TEXEL0, over tile 0 with the tile of seg11w64. The other
   mode is the one of xlu1primshade and xlu1shadenoise. The reference reads the tile at S = T = 0x7fff, because W is 0.
   The cases:
   - the sweep of openedMode with the extra cases of elevenMode
   - each layout with five variants (v0 to v4): the default case, a black memory colour, a partly covered memory, and
     two more geometries
   - the noise and depth cases of rgba32NoiseSet on five layouts, the last one seg11w64
   Last in build(), so no earlier case has a new predecessor. */
static void overflowTexelCases(void) {
    static const ElevenMode entry = {{0x082caf, 0x00504a50, 0xffffff, 0xfffcf279, "seg11", 0, 1, 1, 0, 0, 1}, 1, 0};
    static const unsigned tiles[] = {ENV_I8_LAYOUT, I8_CLAMP_LAYOUT, FOG_IA8_LAYOUT, RGBA32_CLAMP_LAYOUT, SEG11_LAYOUT};
    const OpenedMode *mode = &entry.mode;
    const unsigned first = caseCount;
    char name[64];
    elevenMode(&entry, 0);
    for (unsigned l = 0; l < sizeof layouts / sizeof layouts[0]; l++)
        for (unsigned v = 0; v < 5; v++) {
            snprintf(name, sizeof name, "open-seg11-l%02u-%s-v%u", l, layouts[l].name, v);
            Case *k = addRaw(name, mode->mh, mode->ml, mode->ch, mode->cl);
            k->layout = l + 1;
            if (v == 1) k->color = 1;
            if (v == 2) k->coverage = 1;
            if (v == 3) k->geometry = 1;
            if (v == 4) k->geometry = 3;
        }
    for (unsigned i = 0; i < sizeof tiles / sizeof tiles[0]; i++) {
        snprintf(name, sizeof name, "open-seg11-n%u", i);
        rgba32NoiseSet(name, mode->mh, mode->ml, mode->ch, mode->cl, 0, tiles[i]);
    }
    for (unsigned i = first; i < caseCount; i++) {
        cases[i].untextured = 1;
        cases[i].seed = 7 * i;
    }
}

static void build(const char *corpus) {
    combinerCases();
    overflowCases();
    blenderCases();
    coverageCases();
    depthCases();
    alphaCases();
    gameCases(corpus);
    openedCases();
    depthGradientCases(corpus);
    overflowAlphaCases();
    layoutCases();
    detailLevelCases();
    untexturedCases();
    tileLayoutCases();
    lastCycleCases();
    noDepthCases();
    glowTileCases();
    untexturedTwoCycleCases();
    decalFogCases();
    shadow8Cases();
    shadeOnlyCases();
    noDepthFogCases();
    untexturedPrimCases();
    windyGlowCases();
    cogCi4Cases();
    rgba32WrapCases();
    k5TextureCases();
    rgbNoiseCases();
    cogTwoCycleCases();
    ci4MipCases();
    particleTextureCases();
    actorQuadCases();
    rgba32NoiseCases();
    i8LerpCases();
    opaTwoCycleShadeCases();
    elevenCases();
    elevenNoDepthCases();
    elevenFarCases();
    elevenLaterCases();
    elevenDecalCases();
    coordinateOverflowCases();
    shadeRangeCases();
    fullLengthShadeCases();
    carryCases();
    noTlutCases();
    cogCi8GlowCases();
    cogShadeCases();
    ia4MipCutoutCases();
    cogCycleCases();
    barnCycleCases();
    w2CycleCases();
    glow16Cases();
    w2CycleCases2();
    loadTileOffsetCases();
    barnHoldCases();
    cogCi8ClampCases();
    barnEnvTriCases();
    barnXlu2TexCases();
    barnCi8WrapCases();
    brontoShadeCases();
    barnCi4PairCases();
    brontoModelFxCases();
    brontoFogCases();
    clubDecalCases();
    clubBlendCases();
    clubWhiteCases();
    clubEnvDecalCases();
    barnLodShadeCases();
    carryRowCases();
    hoverCycleCases();
    hoverLaterCases(0, 4);
    hoverDecalCases();
    hoverLaterCases(4, 6);
    spinDebrisCases();
    decalRowCases();
    decalSizeCases();
    texOnlyCases();
    hoverWhiteCases();
    cogDecalCases();
    texOnlyEnvCases();
    fogXlu2UpdateCases();
    envXlu1Cases();
    mipIa8Cases();
    decalEnv12Cases();
    envz11Cases();
    fogMip11Cases();
    k5Zap11Cases();
    decalMip13Cases();
    lens13Cases();
    glow32Cases();
    opaMip13Cases();
    decalCi13Cases();
    noise2rgbCases();
    seg12TriCases();
    seg12m3Cases();
    carrySliverCases();
    xluCi12Cases();
    depthWords13Cases();
    fogXlu13Cases();
    det14Cases();
    opaEnv14Cases();
    aaSave14Cases();
    k5Zap14Cases();
    fogCvga14Cases();
    arenaShadeCases();
    arenaTlutCases();
    arenaRows2Cases();
    mpCvgaCases();
    tankCi8ClampCases();
    mipEnv7Cases();
    heistCutCases();
    beam46Cases();
    menuPrimCases();
    overflowTexelCases();
}

static void attribute(uint32_t *words, unsigned index, int32_t base) {
    unsigned shift = index & 1 ? 0 : 16;
    uint32_t *high = &words[index/2], *low = high + 4;
    *high = (*high & ~(0xffffu << shift)) | ((((uint32_t)base) >> 16) << shift);
    *low = (*low & ~(0xffffu << shift)) | ((((uint32_t)base) & 0xffff) << shift);
}

/* Rows 0 to 7. The left edge is at x = 4. The right edge moves from x = 20
   to x = 8, so its pixels are partly covered. Shade, texture and depth are
   flat. Texture W is 0x4000 and S and T are 0. */
static unsigned packet(const Case *k, uint32_t *w) {
    memset(w, 0, 44 * sizeof *w);
    w[0] = 0xcf800020 | (k->levels << 19);
    w[1] = 0x00200000;
    w[4] = 4u << 16;
    w[6] = 20u << 16;
    w[7] = 0xfffe8000;
    for (unsigned i = 0; i < 4; i++) {
        attribute(w + 8, i, (int32_t)(((k->shade >> (24 - 8*i)) & 255) << 16) + k->shadeOffset + k->shadeAdd[i] * 65536);
        if (k->shadeDx && !(i == 3 && k->shadeDxColor)) attribute(w + 10, i, k->shadeDx);
    }
    if (k->gameAlpha) {
        attribute(w + 8, 3, k->alpha16[0]);
        attribute(w + 10, 3, k->alpha16[1]);
        attribute(w + 16, 3, k->alpha16[2]);
        attribute(w + 18, 3, k->alpha16[3]);
    }
    attribute(w + 24, 2, k->w ? k->w : 0x40000000);
    if (k->layout || k->dsdx || k->dtdy || k->dtdx || k->dsdy) {
        /* S and T: the base, the step along x, and the step along the
           vertical major edge and along y. The major edge of every geometry is vertical, so the step along it is the
           step along y. */
        attribute(w + 24, 0, k->s);
        attribute(w + 24, 1, k->t);
        attribute(w + 26, 0, k->dsdx);
        attribute(w + 26, 1, k->dtdx);
        attribute(w + 32, 0, k->dsdy);
        attribute(w + 32, 1, k->dtdy);
        attribute(w + 34, 0, k->dsdy);
        attribute(w + 34, 1, k->dtdy);
    }
    if (k->dwdx || k->dwdy) {
        attribute(w + 26, 2, k->dwdx);
        attribute(w + 32, 2, k->dwdy);
        attribute(w + 34, 2, k->dwdy);
    }
    if (k->shadeWords) memcpy(w + 8, k->shadeWords, 16 * sizeof *w);
    if (k->textureWords) memcpy(w + 24, k->textureWords, 16 * sizeof *w);
    if (k->geometry == 1) {
        w[0] &= ~0x800000u;
        w[4] = 24u << 16;
        w[6] = 8u << 16;
        w[7] = 0x00018000;
    } else if (k->geometry == 2) {
        w[4] = 20u << 16;
        w[6] = 36u << 16;
    } else if (k->geometry == 3) {
        w[4] = (uint32_t)-6 << 16;
        w[6] = 10u << 16;
    } else if (k->geometry == 4 || k->geometry == 5) {
        /* The lower edge ends at x 4 (a vertical left edge from the middle vertex at y 8): row 8 is a sliver of
           zero width, through YL 9 (geometry 4) or YL 8.25 (geometry 5). */
        w[0] = (w[0] & ~0x3fffu) | (k->geometry == 4 ? 0x24u : 0x21u);
        w[2] = 4u << 16;
    } else if (rowGeometry(k->geometry)) {
        const RowGeometry *g = rowGeometry(k->geometry);
        if (g->rightMajor) {
            w[0] &= ~0x800000u;
            w[4] = 24u << 16;
            w[6] = 8u << 16;
            w[7] = 0x00018000;
        }
        if (g->edges[0] || g->edges[2]) {
            w[4] = (uint32_t)g->edges[0];
            w[5] = (uint32_t)g->edges[1];
            w[6] = (uint32_t)g->edges[2];
            w[7] = (uint32_t)g->edges[3];
        }
        w[0] = (w[0] & ~0x3fffu) | g->yl;
        w[1] = (g->ym << 16) | g->yh;
        w[2] = (uint32_t)g->xl;
        w[3] = (uint32_t)g->dxldy;
    } else if (k->geometry == 19) {
        /* YM and YL at 20.0, below the 16 rows of the image, with the minor edge at -0.75 a row. */
        w[0] = (w[0] & ~0x3fffu) | 0x50u;
        w[1] = 0x00500000;
        w[7] = 0xffff4000;
    } else if (k->geometry == 20) {
        /* YH at -2.0, above the image: the edges start two rows before row 0. */
        w[1] = 0x00203ff8;
    } else if (k->geometry == 100 || k->geometry == 101) {
        /* The right-major triangle of geometry 32 (down to YL 20.0, the minor edge at 0.75 a row) moved left by 14
           (100: the bottom and the left, the minor edge from x -6) or right by 12 (101: the bottom and the right, the
           major edge at x 36). */
        const int dx = k->geometry == 100 ? -14 : 12;
        w[0] = (w[0] & ~0x803fffu) | 0x50u;
        w[1] = 0x00500000;
        w[4] = (uint32_t)(24 + dx) << 16;
        w[6] = (uint32_t)(8 + dx) << 16;
        w[7] = 0x0000c000;
    } else if (k->geometry == 102) {
        /* Wholly right of the scissor: the major edge at x 44, the minor edge from x 60. */
        w[4] = 44u << 16;
        w[6] = 60u << 16;
    } else if (k->geometry == 103 || k->geometry == 104) {
        /* Right-major. 103: geometry 101 from YH -2.0 (the top, the bottom and the right). 104: geometry 1 moved right
           by 36, wholly right of the scissor (the major edge at x 60, the minor edge from x 44). */
        w[0] &= ~0x800000u;
        if (k->geometry == 103) {
            w[0] = (w[0] & ~0x3fffu) | 0x50u;
            w[1] = 0x00503ff8;
            w[4] = 36u << 16;
            w[6] = 20u << 16;
            w[7] = 0x0000c000;
        } else {
            w[4] = 60u << 16;
            w[6] = 44u << 16;
            w[7] = 0x00018000;
        }
    } else if (k->geometry == 105 || k->geometry == 106) {
        /* Wholly left of the scissor. 105: geometry 0 moved left by 34 (the major edge at x -30, the minor edge from x
           -14). 106: geometry 1 moved left by 36 (the major edge at x -12, the minor edge from x -28). */
        if (k->geometry == 106) {
            w[0] &= ~0x800000u;
            w[7] = 0x00018000;
        }
        w[4] = (uint32_t)(k->geometry == 105 ? -30 : -12) << 16;
        w[6] = (uint32_t)(k->geometry == 105 ? -14 : -28) << 16;
    } else if (k->geometry == 107 || k->geometry == 108) {
        /* Wholly above the image: from YH -10.0 down to YM and YL -2.0. 107 has the edges of geometry 0, 108 those of
           geometry 1. */
        w[0] = (w[0] & ~0x3fffu) | 0x3ff8u;
        w[1] = 0x3ff83fd8;
        if (k->geometry == 108) {
            w[0] &= ~0x800000u;
            w[4] = 24u << 16;
            w[6] = 8u << 16;
            w[7] = 0x00018000;
        }
    } else if (k->geometry >= 24 && k->geometry <= 27) {
        /* More sets of scissor edges: 24 is geometries 19 and 3 (bottom and left), 25 is 19 and 2 (bottom and right),
           26 is 20 and 2 (top and right), and 27 crosses all four (from YH -2.0 down to YL 20.0, the major edge at x
           -6 and the minor edge from x 36 at -0.75 a row). */
        if (k->geometry != 26) {
            w[0] = (w[0] & ~0x3fffu) | 0x50u;
            w[1] = k->geometry == 27 ? 0x00503ff8 : 0x00500000;
            w[7] = 0xffff4000;
        } else {
            w[1] = 0x00203ff8;
        }
        w[4] = k->geometry == 24 || k->geometry == 27 ? (uint32_t)-6 << 16 : 20u << 16;
        w[6] = k->geometry == 24 ? 10u << 16 : 36u << 16;
    } else if (k->geometry >= 21 && k->geometry <= 23) {
        /* Two or three scissor edges: 21 is geometries 20 and 3 (top and left), 22 is 20, 19 and 3 (top, bottom and
           left), 23 is 20, 19 and 2 (top, bottom and right). */
        w[1] = k->geometry == 21 ? 0x00203ff8 : 0x00503ff8;
        if (k->geometry >= 22) {
            w[0] = (w[0] & ~0x3fffu) | 0x50u;
            w[7] = 0xffff4000;
        }
        w[4] = k->geometry == 23 ? 20u << 16 : (uint32_t)-6 << 16;
        w[6] = k->geometry == 23 ? 36u << 16 : 10u << 16;
    } else if (k->geometry >= 28 && k->geometry <= 33) {
        /* The right-major triangle of geometry 1 across scissor edges: 28 the top (from YH -2.0), 29 the top and the
           right, 30 the left, 31 the top and the left, 32 the bottom (down to YL 20.0, with the minor edge at 0.75 a
           row), 33 the right. For the right, the triangle moves right by 12 (the major edge at x 36). For the left, it
           moves left by 14 (the minor edge from x -6). */
        const int right = k->geometry == 29 || k->geometry == 33, left = k->geometry == 30 || k->geometry == 31;
        const int dx = right ? 12 : left ? -14 : 0;
        w[0] &= ~0x800000u;
        w[4] = (uint32_t)(24 + dx) << 16;
        w[6] = (uint32_t)(8 + dx) << 16;
        w[7] = 0x00018000;
        if (k->geometry == 28 || k->geometry == 29 || k->geometry == 31) w[1] = 0x00203ff8;
        if (k->geometry == 32) {
            w[0] = (w[0] & ~0x3fffu) | 0x50u;
            w[1] = 0x00500000;
            w[7] = 0x0000c000;
        }
    }
    unsigned yl = w[0] & 0x3fff;
    /* An untextured packet has the depth words where the texture words
       start. */
    unsigned z = k->untextured ? 24 : 40;
    if (k->untextured) {
        /* Keep the right-major flag of geometry 1 (no earlier untextured case has geometry 1). */
        w[0] = 0xcd000020 | (w[0] & 0x800000u);
        memset(w + 24, 0, 16 * sizeof *w);
    }
    if (k->noDepth) {
        int rightMajor = k->geometry == 1 || (rowGeometry(k->geometry) && rowGeometry(k->geometry)->rightMajor);
        w[0] = (k->keepMajor && rightMajor ? 0xce000000 : 0xce800000) | yl | (k->levels << 19);
        return 40;
    }
    if (k->shadeOnly) {
        w[0] = 0xcc800020;
        return 24;
    }
    w[z] = k->z << 13;
    /* The left edge is vertical, so the depth step along it is dz/dy. */
    w[z + 1] = k->dzdx;
    w[z + 2] = k->dzdy;
    w[z + 3] = k->dzdy;
    if (k->gameDepth) memcpy(w + z, k->depthWords, sizeof k->depthWords);
    return k->untextured ? 28 : 44;
}

static unsigned rdp(const Case *k, uint32_t *w);

/* The case drawn first by a case with a prior triangle. */
static Case priorCase(const Case *k) {
    Case prior = *k;
    prior.modeHigh = k->priorHigh;
    prior.geometry = k->priorGeometry;
    prior.priorHigh = 0;
    return prior;
}

static unsigned rdp(const Case *k, uint32_t *w) {
    unsigned n = 0;
    if (k->priorHigh) {
        Case prior = priorCase(k);
        n = rdp(&prior, w);
    }
    w[n++] = 0xef000000 | k->modeHigh;
    w[n++] = k->modeLow;
    w[n++] = 0xfc000000 | k->combineHigh;
    w[n++] = k->combineLow;
    w[n++] = 0xfa000000 | k->primitiveLevel;
    w[n++] = k->primitive;
    w[n++] = 0xfb000000;
    w[n++] = k->environment;
    w[n++] = 0xf8000000;
    w[n++] = k->fog;
    w[n++] = 0xf9000000;
    w[n++] = k->blend;
    w[n++] = 0xec000000;
    w[n++] = (k->k4 << 9) | k->k5;
    w[n++] = 0xee000000;
    w[n++] = k->primitiveDepth;
    return n + packet(k, w + n);
}

static uint32_t expand(uint16_t texel) {
    uint32_t value = texel & 1 ? 255 : 0;
    for (unsigned c = 0; c < 3; c++) {
        uint32_t lane = (texel >> (11 - 5*c)) & 31;
        value |= ((lane << 3) | (lane >> 2)) << (24 - 8*c);
    }
    return value;
}

static unsigned sampled; /* the calls of sample */
static int impure; /* a sample changes its view (unknown texture bytes) */

static uint32_t sample(void *context, unsigned tile, int32_t s, int32_t t) {
    __atomic_fetch_add(&sampled, 1, __ATOMIC_RELAXED); /* the threads of one triangle */
    (void)s;
    (void)t;
    const Case *k = context;
    return expand(k->texels[tile & (k->eightTiles ? 7 : 3)]);
}

/* The texture views of a layout case, built from its commands as picture.c
   builds them for a triangle. */
static uint32_t layoutSample(void *context, unsigned tile, int32_t s, int32_t t) {
    PortRGBATile *views = context;
    return port_textureRGBASample(&views[tile & 7], tile, s, t);
}

static const char *layoutViews(const Case *k, const uint32_t *w, PortRGBATile views[8]) {
    static PortTexture texture;
    memset(&texture, 0, sizeof texture);
    const uint8_t *texels = layoutTexels();
    unsigned offset = 0;
    const uint32_t *words = layouts[k->layout - 1].words;
    for (unsigned i = 0; i < layouts[k->layout - 1].count; i += 2) {
        uint32_t w0 = words[i], w1 = words[i + 1];
        const char *error = NULL;
        switch (w0 >> 24) {
        case 0xfd: port_textureImage(&texture, w0, 0); offset = w1 - TEXEL_ADDRESS; break;
        case 0xf5: port_textureTile(&texture, w0, w1); break;
        case 0xf2: port_textureSize(&texture, w0, w1); break;
        case 0xf0: case 0xf3: case 0xf4: error = port_textureLoad(&texture, w0, w1, texels + offset, TEXEL_BYTES - offset, PORT_TEXTURE_RAW); break;
        default: error = "layout command";
        }
        if (error) return error;
    }
    unsigned base = (w[0] >> 16) & 7;
    unsigned levels = port_rasterTextureLevels(k->modeHigh, k->combineHigh, k->combineLow, w[0]);
    if (!port_rasterReadsTexels(k->modeHigh, k->combineHigh, k->combineLow, w[0])) return NULL;
    for (unsigned i = 0; i <= levels; i++) {
        unsigned tile = (base + i) & 7;
        const char *error = port_textureTriangleTile(&texture, tile, (k->modeHigh >> 14) & 3, &views[tile]);
        if (error) return error;
    }
    return NULL;
}

static uint64_t fnv(uint64_t h, uint32_t value, unsigned bytes) {
    for (unsigned i = 0; i < bytes; i++) {
        h ^= (value >> (8 * (bytes - 1 - i))) & 255;
        h *= 0x100000001b3u;
    }
    return h;
}

/* The hash covers the colour and depth words, both hidden bit planes and the
   noise state. raster_table.py computes the same hash on the reference. For
   an 8-bit case it covers the PIXELS colour bytes, but not the hidden bits
   of the colour image: the port keeps none for an 8-bit image, because
   nothing reads them (raster.h). */
static uint16_t color[PIXELS], depth[PIXELS];
static uint8_t coverage[PIXELS], delta[PIXELS], color8[PIXELS];

static uint8_t color8At(const Case *k, unsigned i) {
    return (uint8_t)(i & 1 ? k->color & 255 : k->color >> 8);
}

/* The colour image of a case with pattern set (raster_table.py pattern()). */
static uint16_t patternColor(unsigned i) {
    return (uint16_t)(((i * 40503u + 0x2f1bu) * 0x9e3779b1u) >> 16);
}

static uint16_t colorAt(const Case *k, unsigned i) {
    return k->pattern ? patternColor(i) : k->color;
}

/* A store that used an unknown carried value (raster.h): the native rasterizer drew it with 0, which can match the
   reference by luck only, so the case is pending. */
static int usedUnknownCarry;
static void carriedMemory(void *context, const void *at, unsigned bytes, const PortRasterCarry *carry) {
    (void)context;
    (void)at;
    (void)bytes;
    if (!carry->known) usedUnknownCarry = 1;
}

/* The thread check (checkThreads): the threads of the draw, and a hash of its callbacks in their order. */
static unsigned drawThreads;
static uint64_t callHash;
/* The carried value at the end of the last draw. The thread check compares it, outside the hash of the table. */
static PortRasterCarry drawCarry;
static uint64_t fnv(uint64_t h, uint32_t value, unsigned bytes);
/* Hashes where a pointer of a callback points: which image (1 to 5) and the byte offset within it, or 0 and 0
   for a pointer into no image. The ranges are compared as integers: a subtraction of pointers into two
   different arrays is undefined behaviour. */
static void hashPointer(const void *at) {
    static const struct {
        const void *base;
        size_t bytes;
    } images[] = {{color, sizeof color}, {depth, sizeof depth}, {coverage, sizeof coverage},
                  {delta, sizeof delta}, {color8, sizeof color8}};
    uintptr_t address = (uintptr_t)at;
    uint32_t image = 0, offset = 0;
    for (unsigned i = 0; i < sizeof images / sizeof images[0]; i++) {
        uintptr_t base = (uintptr_t)images[i].base;
        if (address >= base && address - base < images[i].bytes) {
            image = i + 1;
            offset = (uint32_t)(address - base);
            break;
        }
    }
    callHash = fnv(callHash, image, 4);
    callHash = fnv(callHash, offset, 4);
}
static void hashChanged(void *context, unsigned x, unsigned y, uint16_t *pixel, uint16_t oldValue, uint16_t newValue) {
    (void)context;
    uint32_t words[4] = {x, y, oldValue, newValue};
    for (unsigned i = 0; i < 4; i++) callHash = fnv(callHash, words[i], 4);
    hashPointer(pixel);
}
static void hashWritten(const void *at, unsigned bytes) {
    hashPointer(at);
    callHash = fnv(callHash, bytes, 4);
}
static void hashCarried(const void *at, unsigned bytes, const void *colorRead, const void *depthRead) {
    callHash = fnv(callHash, 0xca, 4);
    hashWritten(at, bytes);
    if (colorRead) hashPointer(colorRead);
    else callHash = fnv(callHash, ~0u, 4);
    if (depthRead) hashPointer(depthRead);
    else callHash = fnv(callHash, ~0u, 4);
}

static uint8_t marks[PIXELS], *drawNeed; /* PortRaster.need: marks or NULL */
static const int *drawBox, *drawRows; /* PortRaster.box and rows */
static uint16_t drawOther; /* changes the color of the memory */
static uint32_t noiseLeft; /* the noise word after the case */

static const char *draw(const Case *k, uint64_t *hash, unsigned *changed) {
    for (unsigned i = 0; i < PIXELS; i++) {
        color[i] = colorAt(k, i) ^ drawOther;
        depth[i] = k->depth;
        coverage[i] = k->coverage;
        delta[i] = k->delta;
        color8[i] = color8At(k, i);
    }
    PortRasterNoise noise = {.seed = k->seed, .initialized = 1};
    PortRasterCarry carry = {.color = k->carry, .known = (uint8_t)k->hasCarry};
    PortRaster r = {
        .color = color, .depth = depth, .coverage = coverage, .depthDelta = delta, .noise = &noise,
        .sample = sample, .textureContext = (void *)k, .samplePure = !impure, .stride = WIDTH, .capacity = PIXELS,
        .left = 0, .top = 0, .right = WIDTH, .bottom = HEIGHT,
        .modeHigh = k->modeHigh, .modeLow = k->modeLow, .combineHigh = k->combineHigh,
        .combineLow = k->combineLow, .primitive = k->primitive, .environment = k->environment,
        .blend = k->blend, .fog = k->fog, .convertK5 = (int16_t)((int)(k->k5 ^ 256) - 256),
        .minLevel = (uint8_t)((k->primitiveLevel >> 8) & 31), .development = k->development, .carry = &carry,
        .carriedMemory = carriedMemory, .need = drawNeed, .box = drawBox,
        .rows = drawRows,
    };
    if (drawThreads) {
        r.threads = drawThreads;
        r.threadPixels = 1;
        r.changed = hashChanged;
        r.written = hashWritten;
        r.carried = hashCarried;
    }
    usedUnknownCarry = 0;
    if (k->target8) {
        /* As drawSurface of picture.c for the shadow image. */
        r.color = NULL;
        r.coverage = NULL;
        r.depthDelta = NULL;
        r.color8 = color8;
    }
    uint32_t w[44];
    unsigned count = packet(k, w);
    static PortRGBATile views[8];
    const char *error = NULL;
    if (k->layout) {
        error = layoutViews(k, w, views);
        r.sample = layoutSample;
        r.textureContext = views;
    }
    if (!error && k->priorHigh) {
        /* The prior triangle: the case's words in the othermode high word priorHigh, at priorGeometry. */
        Case prior = priorCase(k);
        uint32_t pw[44];
        unsigned priorCount = packet(&prior, pw);
        r.modeHigh = prior.modeHigh;
        error = port_rasterTriangle(&r, pw, priorCount);
        r.modeHigh = k->modeHigh;
    }
    if (!error) error = port_rasterTriangle(&r, w, count);
    if (!error && usedUnknownCarry) error = "unknown carried memory colour";
    uint64_t h = 0xcbf29ce484222325u;
    *changed = 0;
    for (unsigned i = 0; i < PIXELS; i++) h = k->target8 ? fnv(h, color8[i], 1) : fnv(h, color[i], 2);
    for (unsigned i = 0; i < PIXELS; i++) h = fnv(h, depth[i], 2);
    for (unsigned i = 0; !k->target8 && i < PIXELS; i++) h = fnv(h, coverage[i] & 3, 1);
    for (unsigned i = 0; i < PIXELS; i++) h = fnv(h, delta[i] & 3, 1);
    h = fnv(h, noise.seed, 4);
    for (unsigned i = 0; i < PIXELS; i++)
        *changed += (k->target8 ? color8[i] != color8At(k, i) : color[i] != colorAt(k, i)) || depth[i] != k->depth ||
                    (!k->target8 && (coverage[i] & 3) != k->coverage) ||
                    (delta[i] & 3) != k->delta;
    *hash = h;
    drawCarry = carry;
    noiseLeft = noise.seed;
    return error;
}

/* The primer of a case with a carried value (raster_table.py): a one-cycle shade triangle with image read
   (xlu1shadecc, 082c3f 00504240 / ffffff fffe793c) into the scratch image, which raster_table.py fills with the
   carried value, so the triangle leaves that value whatever pixel it reads.
   Then the colour image is set back. */
enum { SCRATCH_ADDRESS = 0x130000, COLOR_ADDRESS = 0x100000 };

static unsigned primerWords(uint32_t *w) {
    Case primer;
    memset(&primer, 0, sizeof primer);
    primer.shadeOnly = 1;
    primer.shade = 0x80808080;
    unsigned n = 0;
    w[n++] = 0xff100000 | (WIDTH - 1);
    w[n++] = SCRATCH_ADDRESS;
    w[n++] = 0xef082c3f;
    w[n++] = 0x00504240;
    w[n++] = 0xfcffffff;
    w[n++] = 0xfffe793c;
    n += packet(&primer, w + n);
    w[n++] = 0xff100000 | (WIDTH - 1);
    w[n++] = COLOR_ADDRESS;
    return n;
}

static uint64_t describe(const Case *k, char *line, size_t size) {
    uint32_t w[MAX_WORDS];
    unsigned n = rdp(k, w);
    int at = snprintf(line, size, "%s seed=%08x color=%04x coverage=%u depth=%04x delta=%u texels=%04x,%04x,%04x,%04x rdp=",
                      k->name, k->seed, k->color, k->coverage, k->depth, k->delta,
                      k->texels[0], k->texels[1], k->texels[2], k->texels[3]);
    for (unsigned i = 0; i < n && at > 0 && (size_t)at < size; i++)
        at += snprintf(line + at, size - (size_t)at, "%s%08x", i ? "," : "", w[i]);
    /* A case with eight tiles adds the texels of tiles 4 to 7. */
    if (k->eightTiles && at > 0 && (size_t)at < size)
        at += snprintf(line + at, size - (size_t)at, " texels4=%04x,%04x,%04x,%04x",
                       k->texels[4], k->texels[5], k->texels[6], k->texels[7]);
    /* A case with a carried value adds it and the primer's words; a case with the memory pattern says so. */
    if (k->hasCarry && at > 0 && (size_t)at < size) {
        uint32_t primer[64];
        unsigned count = primerWords(primer);
        at += snprintf(line + at, size - (size_t)at, " carry=%04x", k->carry);
        for (unsigned i = 0; i < count && at > 0 && (size_t)at < size; i++)
            at += snprintf(line + at, size - (size_t)at, "%s%08x", i ? "," : " primer=", primer[i]);
    }
    if (k->pattern && at > 0 && (size_t)at < size) at += snprintf(line + at, size - (size_t)at, " pattern=1");
    /* A case with the 8-bit colour image says so. */
    if (k->target8 && at > 0 && (size_t)at < size) at += snprintf(line + at, size - (size_t)at, " image=8");
    /* A layout case adds its texture memory commands, which replace the
       standard texture setup of raster_table.py. */
    for (unsigned i = 0; k->layout && i < layouts[k->layout - 1].count && at > 0 && (size_t)at < size; i++)
        at += snprintf(line + at, size - (size_t)at, "%s%08x", i ? "," : " tmem=", layouts[k->layout - 1].words[i]);
    uint64_t h = 0xcbf29ce484222325u;
    for (const char *p = line; *p; p++) h = fnv(h, (unsigned char)*p, 1);
    return h;
}

/* 1 when two carried values differ in any field: the colour, known, lost or the stale mark. */
static int carryDiffers(const PortRasterCarry *a, const PortRasterCarry *b) {
    return a->color != b->color || a->known != b->known || a->lost != b->lost || a->mark != b->mark;
}

/* Draws every case on one thread and on 2, 3 and 4, with every triangle that may go to several threads sent
   there (raster.h, threads and threadPixels), and compares the images, the noise word, the result, the
   callbacks in their order and the carried value at the end (each of its fields). Returns the number that
   differ. */
static unsigned checkThreads(void) {
    unsigned failed = 0;
    /* First, before a thread logs anything: a decal triangle that fails every depth test, so the logs of
       the threads stay empty (a thread that logged nothing has no event buffer). */
    unsigned decal = 0;
    while (decal < caseCount && (cases[decal].modeHigh != 0x082c3f || cases[decal].modeLow != 0x00504dd8 ||
                                 cases[decal].geometry || cases[decal].layout || cases[decal].priorHigh))
        decal++;
    if (decal == caseCount) {
        fprintf(stderr, "emptylogs: no one-cycle decal case\n");
        return 1;
    }
    Case empty = cases[decal];
    snprintf(empty.name, sizeof empty.name, "%s", "emptylogs");
    empty.depth = 0xfffc;
    uint64_t emptyHash[2], emptyCalls[2];
    PortRasterCarry emptyCarry[2];
    unsigned emptyChanged[2];
    const char *emptyError[2];
    unsigned long jobs = port_rasterPoolJobs();
    for (unsigned pass = 0; pass < 2; pass++) {
        drawThreads = pass ? 4 : 1;
        callHash = 0xcbf29ce484222325u;
        emptyError[pass] = draw(&empty, &emptyHash[pass], &emptyChanged[pass]);
        emptyCalls[pass] = callHash;
        emptyCarry[pass] = drawCarry;
    }
    if (emptyHash[0] != emptyHash[1] || emptyChanged[0] || emptyChanged[1] || emptyCalls[0] != emptyCalls[1] ||
        emptyCalls[1] != 0xcbf29ce484222325u || carryDiffers(&emptyCarry[0], &emptyCarry[1]) || emptyError[0] ||
        emptyError[1] || port_rasterPoolJobs() == jobs) {
        fprintf(stderr,
                "emptylogs: 4 threads differ from one (image, callbacks or carried value), or it made a callback, "
                "or it did not use the pool (%u %u %s %lu)\n",
                emptyChanged[0], emptyChanged[1], emptyError[0] ? emptyError[0] : "-", port_rasterPoolJobs() - jobs);
        failed++;
    }
    for (unsigned i = 0; i < caseCount; i++) {
        uint64_t hash[2], calls[2];
        PortRasterCarry carried[2];
        unsigned changed[2];
        const char *error[2];
        /* 4 first: the first call fixes the pool's size. */
        for (unsigned threads = 4; threads >= 2; threads--) {
            for (unsigned pass = 0; pass < 2; pass++) {
                drawThreads = pass ? threads : 1;
                callHash = 0xcbf29ce484222325u;
                error[pass] = draw(&cases[i], &hash[pass], &changed[pass]);
                calls[pass] = callHash;
                carried[pass] = drawCarry;
            }
            if (hash[0] != hash[1] || changed[0] != changed[1] || calls[0] != calls[1] ||
                carryDiffers(&carried[0], &carried[1]) ||
                (error[0] == NULL) != (error[1] == NULL) || (error[0] && strcmp(error[0], error[1]))) {
                fprintf(stderr, "%s: %u threads differ from one\n", cases[i].name, threads);
                failed++;
            }
        }
    }
    drawThreads = 0;
    return failed;
}

/* The marks of a case (PortRaster.need) and its box. A pixel without DRAWN keeps its color in full, and a COVERED one
   gets the same color over any other. A draw in a box makes the box of the full draw, and leaves the same noise word.
   With rows, it also makes these rows in their whole width.
   Returns whether one of these is wrong. */
static int checkMarks(const Case *k, const uint8_t *marked, const uint16_t *full, const uint16_t *fullZ,
                      const uint8_t *fullHidden, const uint8_t *fullDz, uint32_t noise) {
    static const int box[4] = {9, 3, 21, 11}, rows[4][2] = {{0, 0}, {6, 8}, {0, 5}, {9, 14}};
    uint64_t hash;
    unsigned changed, bad = 0;
    const char *error = NULL;
    for (int i = 0; i < 4 && !error; i++) {
        drawBox = box;
        drawRows = i ? rows[i] : NULL;
        error = draw(k, &hash, &changed);
        drawBox = drawRows = NULL;
        bad += noise != noiseLeft;
        for (unsigned j = 0; j < PIXELS; j++) {
            int x = (int)(j % WIDTH), y = (int)(j / WIDTH);
            if ((x < box[0] || x >= box[2] || y < box[1] || y >= box[3]) && (y < rows[i][0] || y >= rows[i][1])) continue;
            bad += color[j] != full[j] || depth[j] != fullZ[j] || ((coverage[j] ^ fullHidden[j]) & 3) ||
                   ((delta[j] ^ fullDz[j]) & 3);
        }
    }
    if (error || bad) return fprintf(stderr, "%s: the draw in a box differs\n", k->name), 1;
    for (unsigned i = 0; i < 3; i++) {
        const uint16_t other = (uint16_t)((i ? patternColor(i) : ~0u) & ~1u);
        drawOther = other;
        error = draw(k, &hash, &changed);
        drawOther = 0;
        for (unsigned j = 0; j < PIXELS; j++) {
            bad += (marked[j] & PORT_NEED_COVERED) && (color[j] ^ full[j]) >> 1;
            bad += !(marked[j] & PORT_NEED_DRAWN) && (color[j] ^ colorAt(k, j) ^ other) >> 1;
        }
        if (error || bad) return fprintf(stderr, "%s: the marks differ\n", k->name), 1;
    }
    return 0;
}

/* Draws every case in full and without the color (PortRaster.need), and compares what the game state needs: the depth,
   both hidden bit planes, bit 0 of the color word and the noise word. The other color bits stay as they were, or the
   whole picture is the full one (the modes that cannot skip the color). Returns the number that differ. */
static unsigned checkNeed(void) {
    static uint16_t fullColor[PIXELS], fullDepth[PIXELS];
    static uint8_t fullCoverage[PIXELS], fullDelta[PIXELS], fullColor8[PIXELS];
    unsigned failed = 0, skipped = 0, stops = 0, unmarked = 0;
    for (unsigned i = 0; i < 4 * caseCount; i++) {
        /* Each case also over other coverage and over a farther or nearer depth. */
        Case other = cases[i / 4], *k = &other;
        if (i & 1) other.color ^= 1, other.coverage ^= 2;
        if (i & 2) other.depth ^= 1 << 13;
        uint64_t hash;
        unsigned changed;
        const char *fullError = draw(k, &hash, &changed);
        uint32_t noise = noiseLeft;
        memcpy(fullColor, color, sizeof color);
        memcpy(fullDepth, depth, sizeof depth);
        memcpy(fullCoverage, coverage, sizeof coverage);
        memcpy(fullDelta, delta, sizeof delta);
        memcpy(fullColor8, color8, sizeof color8);
        memset(marks, 0, sizeof marks);
        drawNeed = marks;
        const char *error = draw(k, &hash, &changed);
        drawNeed = NULL;
        if (fullError) {
            /* A stop of the full picture that needs the color does not come. */
            stops += !error;
            continue;
        }
        unsigned kept = 0, painted = 0, same = !error && noise == noiseLeft && !memcmp(fullColor8, color8, sizeof color8);
        for (unsigned j = 0; j < PIXELS; j++) {
            same &= depth[j] == fullDepth[j] && (coverage[j] & 3) == (fullCoverage[j] & 3) &&
                    (delta[j] & 3) == (fullDelta[j] & 3) && (color[j] & 1) == (fullColor[j] & 1);
            kept += (color[j] | 1) == (colorAt(k, j) | 1);
            painted += (fullColor[j] | 1) != (colorAt(k, j) | 1);
        }
        if (!same || (kept != PIXELS && memcmp(color, fullColor, sizeof color))) {
            fprintf(stderr, "%s, form %u: the draw without the color differs%s%s\n", k->name, i & 3, error ? ": " : "", error ? error : "");
            failed++;
        }
        skipped += kept == PIXELS && painted;
        failed += (unsigned)(!k->target8 && checkMarks(k, marks, fullColor, fullDepth, fullCoverage, fullDelta, noise));
        if (i & 3) continue;
        /* A sample that marks unknown bytes: the draw without the color makes the same samples. */
        impure = !impure;
        unsigned start = sampled;
        draw(k, &hash, &changed);
        unsigned full = sampled - start;
        drawNeed = marks;
        draw(k, &hash, &changed);
        drawNeed = NULL;
        impure = !impure;
        unmarked += sampled - start - full != full;
    }
    printf("without the color: %u of %u draws differ; %u kept the color, %u stop only in full\n", failed,
           4 * caseCount, skipped, stops);
    if (unmarked) printf("without the color: %u cases with unknown bytes make fewer samples\n", unmarked);
    return failed + stops + unmarked + !skipped;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: test_raster_table CORPUS --emit | CORPUS --dump NAME | CORPUS TABLE [--write]\n");
        return 2;
    }
    build(argv[1]);
    char line[4096];
    if (!strcmp(argv[2], "--emit")) {
        for (unsigned i = 0; i < caseCount; i++) {
            describe(&cases[i], line, sizeof line);
            puts(line);
        }
        return 0;
    }
    if (!strcmp(argv[2], "--dump") && argc == 4) {
        for (unsigned i = 0; i < caseCount; i++) {
            if (strcmp(cases[i].name, argv[3])) continue;
            uint64_t hash;
            unsigned changed;
            const char *error = draw(&cases[i], &hash, &changed);
            printf("%s %016llx %u %s\n", cases[i].name, (unsigned long long)hash, changed, error ? error : "-");
            for (unsigned y = 0; y < HEIGHT; y++)
                for (unsigned x = 0; x < WIDTH; x++) {
                    unsigned j = y * WIDTH + x;
                    if (cases[i].target8) printf("%02x%s", color8[j], x + 1 < WIDTH ? " " : "\n");
                    else printf("%04x/%u%s", color[j], ((color[j] & 1) << 2) | (coverage[j] & 3), x + 1 < WIDTH ? " " : "\n");
                }
            return 0;
        }
        fprintf(stderr, "no case %s\n", argv[3]);
        return 2;
    }
    int write = argc == 4 && !strcmp(argv[3], "--write");
    FILE *file = fopen(argv[2], "r");
    if (!file) {
        perror(argv[2]);
        return 2;
    }
    unsigned index = 0, failed = 0, counts[3] = {0};
    char text[512];
    while (fgets(text, sizeof text, file)) {
        if (text[0] == '#' || text[0] == '\n') {
            if (write) fputs(text, stdout);
            continue;
        }
        char name[64], status[32] = "";
        unsigned long long input, reference;
        unsigned referenceChanged;
        int at = 0;
        int fields = sscanf(text, "%63s %llx %llx %u %31s%n", name, &input, &reference, &referenceChanged, status, &at);
        /* The reason is the rest of the line after the tab that follows the status. */
        char *reason = fields == 5 && text[at] == '\t' ? text + at + 1 : NULL;
        if (reason) reason[strcspn(reason, "\r\n")] = 0;
        if (fields < 4 || index >= caseCount || strcmp(name, cases[index].name)) {
            fprintf(stderr, "%s: case %u is %s, expected %s: run raster_table.py --reference again\n",
                    argv[2], index, fields >= 1 ? name : "?", index < caseCount ? cases[index].name : "none");
            return 2;
        }
        const Case *k = &cases[index++];
        if (describe(k, line, sizeof line) != input) {
            fprintf(stderr, "%s: the inputs of case %s changed: run raster_table.py --reference again\n", argv[2], k->name);
            return 2;
        }
        uint64_t hash;
        unsigned changed;
        const char *error = draw(k, &hash, &changed);
        const char *have = error ? "pending" : hash == reference && changed == referenceChanged ? "exact" : "differs";
        const char *why = error ? error : "-";
        if (k->development && strcmp(have, "exact") && !write) {
            fprintf(stderr, "%s: drawn through the development gate, it must be exact: %s (%s)\n", k->name, have, why);
            failed++;
            counts[have[0] == 'e' ? 0 : have[0] == 'p' ? 1 : 2]++;
            continue;
        }
        counts[have[0] == 'e' ? 0 : have[0] == 'p' ? 1 : 2]++;
        if (write) {
            printf("%s\t%016llx\t%016llx\t%u\t%s\t%s\n", k->name, input, reference, referenceChanged, have, why);
        } else if (strcmp(have, status) || !reason || strcmp(why, reason)) {
            fprintf(stderr, "%s: %s (%s), expected %s (%s) (native %016llx, %u changed; reference %016llx, %u changed)\n",
                    k->name, have, why, status, reason ? reason : "no reason", (unsigned long long)hash, changed,
                    reference, referenceChanged);
            failed++;
        }
    }
    fclose(file);
    if (index != caseCount) {
        fprintf(stderr, "%s has %u cases, the generator %u: run raster_table.py --reference again\n", argv[2], index, caseCount);
        return 2;
    }
    if (!write) printf("%u cases: %u exact, %u pending, %u differ; %u changed status\n",
                       caseCount, counts[0], counts[1], counts[2], failed);
    if (!write) {
        unsigned threadFailed = checkThreads();
        printf("threads: %u cases differ from one thread; %lu triangles went to %u pool threads\n", threadFailed,
               port_rasterPoolJobs(), port_rasterPoolThreads());
        failed += threadFailed + (port_rasterPoolJobs() == 0) + checkNeed();
    }
    return failed ? 1 : 0;
}
