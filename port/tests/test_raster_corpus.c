/* The regression corpus of the triangle rasterizer.

   raster_corpus.tsv lists each triangle mode that a passing replay or a
   test gives to port_rasterTriangle. For each mode, this test draws a fixed
   set of generated triangles over generated memory and hashes every output:
   colour, depth, both hidden bit planes, the 8-bit target, the noise state
   and the returned error. The expected hashes are the output of the
   rasterizer at the commit that wrote the file. A change of the rasterizer
   that changes no output keeps every hash.

   test_raster_corpus FILE          compare with the file
   test_raster_corpus FILE --write  print the file with new hashes */
#include "../src/picture/raster.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { STRIDE = 48, ROWS = 24, PIXELS = STRIDE*ROWS, CASES = 12, DRAWS = 5 };

static uint64_t state;

static uint32_t next(void) {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return (uint32_t)(state >> 16);
}

static int32_t range(int32_t low, int32_t high) {
    return low + (int32_t)(next() % (uint32_t)(high - low + 1));
}

/* A fixed texture: each tile and texel has its own RGBA value. The low five
   bits of S and T select a blend between texel rows, so filtered values vary. */
static uint32_t sample(void *context, unsigned tile, int32_t s, int32_t t) {
    (void)context;
    uint32_t x = (uint32_t)(s >> 5), y = (uint32_t)(t >> 5);
    uint32_t h = (x * 0x9e3779b1u) ^ (y * 0x85ebca77u) ^ (tile * 0xc2b2ae3du);
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    uint32_t alpha = (h & 3) == 0 ? 0 : (h & 3) == 1 ? 255 : (h >> 8) & 255;
    return (h & 0xffffff00u) | (((alpha + (uint32_t)(s & 31)) & 255));
}

/* FNV-1a over the bytes of one value, most significant byte first, so the
   hash does not depend on the byte order of the host. */
static uint64_t hash(uint64_t h, uint32_t value, unsigned bytes) {
    for (unsigned i = 0; i < bytes; i++) {
        h ^= (value >> (8 * (bytes - 1 - i))) & 255;
        h *= 0x100000001b3u;
    }
    return h;
}

static uint64_t hashText(uint64_t h, const char *text) {
    for (; *text; text++) h = hash(h, (unsigned char)*text, 1);
    return h;
}

/* One attribute: base, X step, major-edge step and Y step, split into the
   high and low halves of the packet as the RDP stores them. */
static void attribute(uint32_t *words, unsigned index, int32_t base, int32_t dx, int32_t de, int32_t dy) {
    int32_t values[4] = {base, dx, de, dy};
    unsigned offsets[4] = {0, 2, 8, 10};
    unsigned shift = index & 1 ? 0 : 16;
    for (unsigned k = 0; k < 4; k++) {
        uint32_t *high = &words[offsets[k] + index/2], *low = high + 4;
        *high = (*high & ~(0xffffu << shift)) | ((((uint32_t)values[k]) >> 16) << shift);
        *low = (*low & ~(0xffffu << shift)) | ((((uint32_t)values[k]) & 0xffff) << shift);
    }
}

/* Three vertices in quarter pixels, sorted by Y. The major edge joins the top
   and bottom vertices. */
static void edges(uint32_t *w, unsigned opcode, unsigned tile, unsigned levels) {
    int x[3], y[3];
    for (unsigned i = 0; i < 3; i++) {
        x[i] = range(-8, STRIDE*4 + 8);
        y[i] = range(-8, ROWS*4 + 8);
    }
    for (unsigned i = 0; i < 3; i++)
        for (unsigned j = i + 1; j < 3; j++)
            if (y[j] < y[i]) {
                int a = x[i], b = y[i];
                x[i] = x[j]; y[i] = y[j]; x[j] = a; y[j] = b;
            }
    if (y[2] == y[0]) y[2] += 4;
    int64_t major = ((int64_t)(x[2] - x[0]) * 65536) / (y[2] - y[0]);
    int64_t upper = y[1] > y[0] ? ((int64_t)(x[1] - x[0]) * 65536) / (y[1] - y[0]) : 0;
    int64_t lower = y[2] > y[1] ? ((int64_t)(x[2] - x[1]) * 65536) / (y[2] - y[1]) : 0;
    /* The middle vertex is right of the major edge when the major edge is on the left. */
    int64_t crossing = ((int64_t)x[0] * 65536) + major * (y[1] - y[0]);
    unsigned left = ((int64_t)x[1] * 65536) > crossing;
    w[0] = (opcode << 24) | (left << 23) | ((levels & 7) << 19) | ((tile & 7) << 16) | ((uint32_t)y[2] & 0x3fff);
    w[1] = (((uint32_t)y[1] & 0x3fff) << 16) | ((uint32_t)y[0] & 0x3fff);
    /* X values are pixels in s15.16; slopes are pixels per scanline. */
    w[2] = (uint32_t)((int64_t)x[1] * 16384);
    w[3] = (uint32_t)lower & ~1u;
    w[4] = (uint32_t)((int64_t)x[0] * 16384);
    w[5] = (uint32_t)major & ~1u;
    w[6] = (uint32_t)((int64_t)x[0] * 16384);
    w[7] = (uint32_t)upper & ~1u;
}

static void packet(uint32_t *w, unsigned opcode, unsigned count) {
    memset(w, 0, 44 * sizeof *w);
    unsigned tile = (unsigned)range(0, 3);
    unsigned levels = (unsigned)range(0, 3);
    edges(w, opcode, tile, levels);
    unsigned at = 8;
    if (opcode & 4) {
        for (unsigned k = 0; k < 4; k++) {
            int32_t base = range(-16, 271) * 65536;
            base += range(0, 65535);
            int32_t dx = range(-(6 << 16), 6 << 16);
            int32_t de = range(-(6 << 16), 6 << 16);
            int32_t dy = range(-(6 << 16), 6 << 16);
            attribute(w + at, k, base, dx, de, dy);
        }
        at += 16;
    }
    if (opcode & 2) {
        int32_t wbase = range(0x1000, 0x7fff) * 65536;
        for (unsigned k = 0; k < 2; k++) {
            int32_t base = range(-0x4000, 0x4000) * 65536;
            int32_t dx = range(-0x200, 0x200) * 65536;
            int32_t de = range(-0x200, 0x200) * 65536;
            int32_t dy = range(-0x200, 0x200) * 65536;
            attribute(w + at, k, base, dx, de, dy);
        }
        int32_t wdx = range(-0x80, 0x80) * 65536;
        int32_t wde = range(-0x80, 0x80) * 65536;
        int32_t wdy = range(-0x80, 0x80) * 65536;
        attribute(w + at, 2, wbase, wdx, wde, wdy);
        at += 16;
    }
    if (opcode & 1) {
        w[at] = (uint32_t)range(0, 0x7ffe0000);
        w[at+1] = (uint32_t)range(-(1 << 22), 1 << 22);
        w[at+2] = (uint32_t)range(-(1 << 22), 1 << 22);
        w[at+3] = (uint32_t)range(-(1 << 22), 1 << 22);
    }
    (void)count;
}

typedef struct {
    unsigned opcode, count, bits;
    uint32_t modeHigh, modeLow, combineHigh, combineLow;
} Mode;

static uint64_t run(const Mode *m, char *result, size_t size, unsigned *changed) {
    static uint16_t color[PIXELS], depth[PIXELS];
    static uint8_t coverage[PIXELS], delta[PIXELS], color8[PIXELS];
    uint64_t h = 0xcbf29ce484222325u;
    unsigned accepted = 0, rejected = 0;
    *changed = 0;
    const char *firstError = NULL;
    state = 0x9e3779b97f4a7c15u ^ ((uint64_t)m->modeHigh << 40) ^ ((uint64_t)m->modeLow << 8) ^
            ((uint64_t)m->combineHigh << 32) ^ m->combineLow ^ ((uint64_t)m->opcode << 56) ^ m->bits;
    for (unsigned c = 0; c < CASES; c++) {
        for (unsigned i = 0; i < PIXELS; i++) {
            color[i] = (uint16_t)next();
            /* A quarter of the depth image is the far plane. */
            uint32_t far = next() & 3;
            uint32_t value = next();
            depth[i] = far == 0 ? 0xfffc : (uint16_t)value;
            coverage[i] = (uint8_t)(next() & 3);
            delta[i] = (uint8_t)(next() & 3);
            color8[i] = (uint8_t)next();
        }
        /* Each random value has its own statement: the evaluation order of
           arguments and initializers differs between compilers. */
        PortRasterNoise noise = {.initialized = 1};
        noise.seed = next();
        unsigned left = (unsigned)range(0, 3);
        unsigned top = (unsigned)range(0, 2);
        unsigned right = (unsigned)range(STRIDE - 3, STRIDE);
        unsigned bottom = (unsigned)range(ROWS - 2, ROWS);
        uint32_t primitive = next();
        uint32_t environment = next();
        uint32_t blend = next();
        uint32_t fog = next();
        int16_t k5 = (int16_t)range(-256, 255);
        uint8_t minLevel = (uint8_t)next();
        PortRaster r = {
            .color = color, .depth = depth, .coverage = coverage, .depthDelta = delta, .noise = &noise,
            .color8 = m->bits == 8 ? color8 : NULL, .sample = sample, .stride = STRIDE, .capacity = PIXELS,
            .left = left, .top = top, .right = right, .bottom = bottom,
            .modeHigh = m->modeHigh, .modeLow = m->modeLow, .combineHigh = m->combineHigh,
            .combineLow = m->combineLow, .primitive = primitive, .environment = environment,
            .blend = blend, .fog = fog, .convertK5 = k5, .minLevel = minLevel,
        };
        /* Some cases use the extreme constant colours. */
        if (c % 4 == 1) r.fog &= 0xffffff07;
        if (c % 4 == 2) { r.primitive |= 255; r.environment |= 255; }
        for (unsigned d = 0; d < DRAWS; d++) {
            uint32_t w[44];
            packet(w, m->opcode, m->count);
            static uint16_t oldColor[PIXELS], oldDepth[PIXELS];
            static uint8_t old8[PIXELS];
            memcpy(oldColor, color, sizeof color);
            memcpy(oldDepth, depth, sizeof depth);
            memcpy(old8, color8, sizeof color8);
            const char *error = port_rasterTriangle(&r, w, m->count);
            for (unsigned i = 0; i < PIXELS; i++)
                *changed += oldColor[i] != color[i] || oldDepth[i] != depth[i] || old8[i] != color8[i];
            if (error) {
                rejected++;
                if (!firstError) firstError = error;
                h = hashText(h, error);
            } else accepted++;
            for (unsigned i = 0; i < PIXELS; i++) h = hash(h, color[i], 2);
            for (unsigned i = 0; i < PIXELS; i++) h = hash(h, depth[i], 2);
            for (unsigned i = 0; i < PIXELS; i++) h = hash(h, coverage[i], 1);
            for (unsigned i = 0; i < PIXELS; i++) h = hash(h, delta[i], 1);
            for (unsigned i = 0; i < PIXELS; i++) h = hash(h, color8[i], 1);
            h = hash(h, noise.seed, 4);
        }
    }
    if (!rejected) snprintf(result, size, "drawn");
    else if (!accepted) snprintf(result, size, "%s", firstError);
    else snprintf(result, size, "mixed");
    return h;
}

int main(int argc, char **argv) {
    if (argc < 2 || argc > 3 || (argc == 3 && strcmp(argv[2], "--write"))) {
        fprintf(stderr, "usage: test_raster_corpus FILE [--write]\n");
        return 2;
    }
    int write = argc == 3;
    FILE *file = fopen(argv[1], "r");
    if (!file) {
        perror(argv[1]);
        return 2;
    }
    char line[512];
    unsigned modes = 0, failed = 0, number = 0;
    while (fgets(line, sizeof line, file)) {
        number++;
        if (line[0] == '#' || line[0] == '\n') {
            if (write) fputs(line, stdout);
            continue;
        }
        Mode m;
        unsigned long long want = 0;
        unsigned wantChanged = 0;
        char source[128] = "", expected[128] = "";
        int fields = sscanf(line, "%x %u %u %x %x %x %x %127s %llx %u %127[^\n]", &m.opcode, &m.count, &m.bits,
                            &m.modeHigh, &m.modeLow, &m.combineHigh, &m.combineLow, source, &want, &wantChanged,
                            expected);
        if (fields < 8 || m.count > 44 || (m.bits != 8 && m.bits != 16)) {
            fprintf(stderr, "%s:%u: bad line\n", argv[1], number);
            return 2;
        }
        char result[128];
        unsigned changed;
        uint64_t have = run(&m, result, sizeof result, &changed);
        modes++;
        if (write) {
            printf("%02x\t%u\t%u\t%06x\t%08x\t%06x\t%08x\t%s\t%016llx\t%u\t%s\n", m.opcode, m.count, m.bits,
                   m.modeHigh, m.modeLow, m.combineHigh, m.combineLow, source, (unsigned long long)have, changed,
                   result);
        } else if (fields < 11 || have != want || changed != wantChanged || strcmp(result, expected)) {
            fprintf(stderr, "%s:%u: mode %02x %06x/%08x %06x/%08x: %016llx %u %s, expected %016llx %u %s\n",
                    argv[1], number, m.opcode, m.modeHigh, m.modeLow, m.combineHigh, m.combineLow,
                    (unsigned long long)have, changed, result, want, wantChanged, expected);
            failed++;
        }
    }
    fclose(file);
    if (!write) printf("%u modes, %u differ\n", modes, failed);
    return failed ? 1 : 0;
}
