/* The development mode of strict software replay: the
   switch, the rejections that it draws past, the task and field marks and the
   report. The default stays strict. */
#include "../src/replay/devreplay.h"
#include "../src/picture/raster.h"
#include "../src/picture/raster_mode.h"
#include <stdio.h>
#include <string.h>

static int failures;

static void expect(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}

static uint32_t sample(void *context, unsigned tile, int32_t s, int32_t t) {
    (void)context; (void)tile; (void)s; (void)t;
    return 0x806040ffu;
}

enum { W = 16, H = 8 };
static uint16_t color[W * H], depth[W * H];
static uint8_t coverage[W * H], delta[W * H];
static PortRasterNoise noise;

/* A white 8 x 8 triangle pair edge (left major) with a flat depth plane. */
static void triangle(uint32_t words[44], unsigned opcode) {
    memset(words, 0, 44 * sizeof words[0]);
    words[0] = opcode << 24 | 0x800000 | 32;
    words[1] = 32u << 16;
    words[2] = 8u << 16;
    words[6] = 8u << 16;
    words[8] = 0x00ff00ff;
    words[9] = 0x00ff00ff;
    words[25] = 0x7fff0000;
    words[40] = 0x00100000;
}

static PortRaster surface(uint32_t high, uint32_t low, uint32_t combineHigh, uint32_t combineLow, int development) {
    memset(color, 0, sizeof color);
    memset(coverage, 0, sizeof coverage);
    memset(delta, 0, sizeof delta);
    for (unsigned i = 0; i < W * H; i++) depth[i] = 0xfffc;
    noise = (PortRasterNoise){.seed = 1, .initialized = 1};
    return (PortRaster){.color = color, .depth = depth, .coverage = coverage, .depthDelta = delta, .noise = &noise,
                        .sample = sample, .stride = W, .capacity = W * H, .right = W, .bottom = H,
                        .modeHigh = high, .modeLow = low, .combineHigh = combineHigh, .combineLow = combineLow,
                        .development = development};
}

static int drawn(void) {
    for (unsigned i = 0; i < W * H; i++)
        if (color[i]) return 1;
    return 0;
}

static void testSwitch(void) {
    const char *error;
    expect(port_devParse(NULL, "r.orc", "1", &error) == 0 && !error, "unset is off");
    expect(port_devParse("0", "r.orc", "1", &error) == 0 && !error, "0 is off");
    expect(port_devParse("1", "r.orc", "1", &error) == 1 && !error, "1 with a replay and the picture is on");
    expect(port_devParse("yes", "r.orc", "1", &error) == 0 && error, "another value is an error");
    expect(port_devParse("1", NULL, "1", &error) == 0 && error, "1 without a replay is an error");
    expect(port_devParse("1", "r.orc", NULL, &error) == 0 && error, "1 without the picture is an error");
    expect(port_devParse("1", "r.orc", "0", &error) == 0 && error, "1 with PORT_PICTURE=0 is an error");
}

/* A mode that the gate rejects. Strict (the zero default) stops and draws
   nothing. Development draws and names the rejection. */
static void testDefaultStrict(void) {
    uint32_t words[44];
    triangle(words, 0xcf);
    PortRaster r = surface(0x19ac3f, 0x0c184a58, 0x26a004, 0x151092ff, 0);
    const char *error = port_rasterTriangle(&r, words, 44);
    expect(error && !strcmp(error, "triangle cycle or combiner") && !r.unmeasured && !drawn(),
           "the default stops at an unmeasured mode");
    r = surface(0x19ac3f, 0x0c184a58, 0x26a004, 0x151092ff, 1);
    error = port_rasterTriangle(&r, words, 44);
    expect(!error && r.unmeasured && !strcmp(r.unmeasured, "triangle cycle or combiner") && drawn(),
           "development draws an unmeasured mode and names it");
    /* An opened mode is measured: no mark in either mode. */
    r = surface(0x19ac3f, 0x0c184a50, 0x26a004, 0x151092ff, 1);
    error = port_rasterTriangle(&r, words, 44);
    expect(!error && !r.unmeasured && drawn(), "an opened mode is not marked");
}

/* Each feature name that development draws past, from a mode word that
   decodes to it. The draw must stay inside its arrays (the sanitizer builds
   run this test). */
static void testFeatures(void) {
    static const struct {
        uint32_t high, low, combineHigh, combineLow;
        const char *name;
    } cases[] = {
        {0x082c3f, 0x0c184a50, 0x26a004, 0x151092ff, "one-cycle combiner halves differ"},
        {0x19ac3f, 0x0c184a50, 0x76a004, 0x151092ff, "combiner input noise"},
        {0x19ac3f, 0x0c184a50, 0x26a004, 0x651092ff, "combiner input key center"},
        {0x19ac3f, 0x0c184a50, 0x26a004, 0x751092ff, "combiner input K4"},
        {0x19ac3f, 0x0c184a50, 0x233004, 0x151092ff, "combiner input key scale"},
        {0x19ac3f, 0x0c184a50, 0x26ac04, 0x151092ff, "combiner input primitive LOD fraction"},
        {0x19ac3f, 0x8c184a50, 0x26a004, 0x151092ff, "blender selectors"},
        {0x19ac3f, 0x0d384a50, 0x26a004, 0x151092ff, "blender fog in the second cycle"},
        {0x19ac3f, 0x0c180a50, 0x26a004, 0x151092ff, "blender alpha form without FORCE_BL"},
        {0x19ac3f, 0x0c194a50, 0x26a004, 0x151092ff, "blender coverage form with FORCE_BL"},
        /* The coverage form in the first cycle (the alpha form with FORCE_BL there reads the carried value). */
        {0x19ac3f, 0x00544a50, 0x26a004, 0x151092ff, "blender memory form in the first cycle"},
        {0x19ac7f, 0x0c184a50, 0x26a004, 0x151092ff, "RGB dither Bayer"},
        {0x19acff, 0x0c184a50, 0x26a004, 0x151092ff, "RGB dither off"},
        {0x19ac1f, 0x0c184a50, 0x26a004, 0x151092ff, "alpha dither not pattern"},
        /* Noise RGB dither with pattern alpha dither (noise RGB with alpha dither off is measured in both cycle
           types, the cases layout-rgbnoise-* and noise2rgb-*). */
        {0x19ac8f, 0x0c184a50, 0x26a004, 0x151092ff, "dither noise in one path"},
        {0x19ac3f, 0x0c184a51, 0x26a004, 0x151092ff, "alpha compare"},
        {0x19ac3f, 0x0c184a54, 0x26a004, 0x151092ff, "primitive depth"},
        {0x19ac3f, 0x0c184650, 0x26a004, 0x151092ff, "interpenetrating depth mode"},
        {0x19ac3f, 0x0c186a50, 0x26a004, 0x151092ff, "alpha from coverage"},
    };
    uint32_t words[44];
    triangle(words, 0xcf);
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        PortRaster r = surface(cases[i].high, cases[i].low, cases[i].combineHigh, cases[i].combineLow, 0);
        RasterMode m;
        port_rasterDecode(&m, &r, words[0]);
        const char *name = port_rasterUnsupported(&m);
        char what[160];
        snprintf(what, sizeof what, "case %u decodes to \"%s\", got \"%s\"", i, cases[i].name, name ? name : "none");
        expect(name && !strcmp(name, cases[i].name), what);
        expect(port_rasterDevelopmentFeature(cases[i].name), cases[i].name);
        expect(port_rasterTriangle(&r, words, 44) != NULL, "strict stops at a feature");
        r = surface(cases[i].high, cases[i].low, cases[i].combineHigh, cases[i].combineLow, 1);
        const char *error = port_rasterTriangle(&r, words, 44);
        snprintf(what, sizeof what, "development draws past \"%s\": %s", cases[i].name, error ? error : "ok");
        expect(!error && r.unmeasured, what);
    }
    /* Noise RGB dither with alpha dither off is measured in one cycle (layout-rgbnoise-*) and in two (noise2rgb-*):
       no feature. */
    static const uint32_t rgbNoise[2][4] = {{0x082cbf, 0x00504dd8, 0xffb3ff, 0xff64fe7f},
                                            {0x182cbf, 0x0c184dd8, 0x30b5ff, 0xfffffe38}};
    for (unsigned i = 0; i < 2; i++) {
        PortRaster n = surface(rgbNoise[i][0], rgbNoise[i][1], rgbNoise[i][2], rgbNoise[i][3], 0);
        RasterMode m;
        port_rasterDecode(&m, &n, words[0]);
        const char *name = port_rasterUnsupported(&m);
        expect(!name, i ? "two-cycle noise RGB dither with alpha dither off is measured"
                        : "one-cycle noise RGB dither with alpha dither off is measured");
    }
    /* The K5 combiner with a low word that is not measured. */
    PortRaster r = surface(0x182c3f, 0x04d04a50, 0xfffe8f, 0xf517f8ff, 0);
    const char *error = port_rasterTriangle(&r, words, 44);
    expect(error && !strcmp(error, "triangle K5 othermode"), "strict stops at the K5 othermode");
    r = surface(0x182c3f, 0x04d04a50, 0xfffe8f, 0xf517f8ff, 1);
    error = port_rasterTriangle(&r, words, 44);
    expect(!error && r.unmeasured && !strcmp(r.unmeasured, "triangle K5 othermode"), "development draws K5");
}

/* The rejections that still stop in development mode. */
static void testHardStops(void) {
    uint32_t words[44];
    triangle(words, 0xcf);
    PortRaster r = surface(0x29ac3f, 0x0c184a50, 0x26a004, 0x151092ff, 1);
    const char *error = port_rasterTriangle(&r, words, 44);
    expect(error && !strcmp(error, "triangle copy or fill cycle") && !drawn(), "a copy cycle stops");
    triangle(words, 0xce);
    r = surface(0x19ac3f, 0x0c184a58, 0x26a004, 0x151092ff, 1);
    error = port_rasterTriangle(&r, words, 40);
    expect(error && !strcmp(error, "triangle packet format"), "a packet format stops");
    triangle(words, 0xcf);
    r = surface(0x19ac3f, 0x0c184a58, 0x26a004, 0x151092ff, 1);
    r.depth = NULL;
    error = port_rasterTriangle(&r, words, 44);
    expect(error && !strcmp(error, "triangle surface") && !drawn(), "a missing depth image stops");
    r = surface(0x19acbf, 0x0c184a50, 0x26a004, 0x151092ff, 1);
    r.noise = NULL;
    error = port_rasterTriangle(&r, words, 44);
    expect(error && !strcmp(error, "triangle noise state"), "a noise mode without noise state stops");
    expect(!port_rasterDevelopmentGate("triangle packet format") && !port_rasterDevelopmentGate("triangle surface") &&
           !port_rasterDevelopmentGate("triangle noise state") &&
           !port_rasterDevelopmentFeature("triangle without shade coefficients") &&
           !port_rasterDevelopmentFeature("8-bit target with depth"), "the structural names stay stops");
}

/* The neighbors of accepted rows. The K5 mode 182c3f 04d12048 is open only in the packet
   without depth words: an 0xcf packet in it still stops on the K5 othermode. An 0xce packet
   in a mode that updates depth stops on the packet format, and if a gate row ever opened one,
   the decoded mode stops by name, also in development, so that no depth 0 is written. */
static void testDepthWords(void) {
    uint32_t words[44];
    triangle(words, 0xcf);
    PortRaster r = surface(0x182c3f, 0x04d12048, 0xfffe8f, 0xf517f8ff, 0);
    const char *error = port_rasterTriangle(&r, words, 44);
    expect(error && !strcmp(error, "triangle K5 othermode") && !drawn(), "an 0xcf packet in 182c3f 04d12048 stops");
    triangle(words, 0xce);
    static const uint32_t updates[][4] = {
        {0x08ac3f, 0x00552078, 0x121824, 0xff33ffff}, /* the opaque row of noDepthModes, with depth compare and update */
        {0x192c3f, 0x04d049f8, 0x26a080, 0x151492ff}, /* the depth-compare row, with depth update */
    };
    for (unsigned i = 0; i < 2; i++)
        for (int development = 0; development < 2; development++) {
            r = surface(updates[i][0], updates[i][1], updates[i][2], updates[i][3], development);
            error = port_rasterTriangle(&r, words, 40);
            expect(error && !strcmp(error, "triangle packet format") && !drawn(),
                   "an 0xce packet in a mode that updates depth stops on the packet format");
            RasterMode m;
            port_rasterDecode(&m, &r, words[0]);
            const char *name = port_rasterUnsupported(&m);
            expect(name && !strcmp(name, "depth update without depth words") &&
                   !port_rasterDevelopmentFeature(name), "a depth update without depth words stops by name");
        }
    /* A reason that development mode draws past and that the old order checked first ("RGB dither off",
       "alpha dither not pattern" or "blender selectors") does not hide a structural stop: the structural name
       comes first. */
    static const uint32_t hidden[][4] = {
        {0x08acff, 0x00552078, 0x121824, 0xff33ffff}, /* RGB and alpha dither off */
        {0x08ac1f, 0x00552078, 0x121824, 0xff33ffff}, /* alpha dither not pattern */
        {0x08ac3f, 0xc0552078, 0x121824, 0xff33ffff}, /* blender P = FOG, M = FOG */
    };
    for (unsigned i = 0; i < sizeof hidden / sizeof hidden[0]; i++) {
        r = surface(hidden[i][0], hidden[i][1], hidden[i][2], hidden[i][3], 1);
        RasterMode m;
        port_rasterDecode(&m, &r, words[0]);
        const char *name = port_rasterUnsupported(&m);
        expect(name && !strcmp(name, "depth update without depth words"),
               "a depth update without depth words comes before a reason that development draws past");
        uint8_t image8[W * H];
        r.color8 = image8;
        uint32_t depthWords[44];
        triangle(depthWords, 0xcf);
        port_rasterDecode(&m, &r, depthWords[0]);
        name = port_rasterUnsupported(&m);
        expect(name && !strcmp(name, "8-bit target with depth"),
               "an 8-bit target with depth comes before a reason that development draws past");
    }
}

/* Noise RGB dither with alpha dither off draws from the generator, so the gate asks for its state. */
/* Without a generator (a NULL state), a noisy mode stops by one name, with noise in both paths or in RGB only. This
   checks a pointer only: whether the port knows the reference's word is testNoiseUnknown's. */
static void testRgbNoiseState(void) {
    static const uint32_t modes[][4] = {
        {0x082cbf, 0x00504dd8, 0xffb3ff, 0xff64fe7f}, /* noise RGB dither, alpha dither off */
        {0x082caf, 0x00504350, 0x121824, 0xff33ffff}, /* noise in both paths */
    };
    for (unsigned i = 0; i < 2; i++) {
        uint32_t words[44];
        triangle(words, 0xcf);
        PortRaster r = surface(modes[i][0], modes[i][1], modes[i][2], modes[i][3], 0);
        r.noise = NULL;
        const char *error = port_rasterTriangle(&r, words, 44);
        expect(error && !strcmp(error, "triangle noise state") && !drawn(), "a noisy mode without a noise state stops");
    }
}

/* While the generator word is unknown, each color store whose value used it calls
   unknownNoise; while it is known, none does. A mode without noise never calls it. */
static unsigned guessedStores, guessedOutside, colorStores;

static void countStore(const void *at, unsigned bytes) {
    const uint16_t *pixel = at;
    colorStores += bytes == 2 && pixel >= color && pixel < color + W * H;
}

static void countGuessed(void *context, const void *at, unsigned bytes) {
    const uint16_t *pixel = at;
    (void)context;
    guessedStores++;
    guessedOutside += bytes != 2 || pixel < color || pixel >= color + W * H;
}

static void testNoiseUnknown(void) {
    static const uint32_t modes[][4] = {
        {0x082cbf, 0x00504dd8, 0xffb3ff, 0xff64fe7f}, /* noise RGB dither, alpha dither off */
        {0x082caf, 0x00504350, 0x121824, 0xff33ffff}, /* noise in both paths */
        {0x19ac3f, 0x0c184a50, 0x26a004, 0x151092ff}, /* no noise */
    };
    for (unsigned i = 0; i < 3; i++) {
        for (int unknown = 0; unknown < 2; unknown++) {
            uint32_t words[44];
            triangle(words, 0xcf);
            PortRaster r = surface(modes[i][0], modes[i][1], modes[i][2], modes[i][3], 0);
            /* The decal mode draws where memory holds the triangle's depth: 0x80, from words[40]. */
            for (unsigned k = 0; i == 0 && k < W * H; k++) depth[k] = (uint16_t)port_rasterCompressZ(0x80);
            noise.unknown = unknown;
            r.written = countStore;
            r.unknownNoise = countGuessed;
            guessedStores = guessedOutside = colorStores = 0;
            const char *error = port_rasterTriangle(&r, words, 44);
            expect(!error && colorStores > 0, error ? error : "the triangle draws");
            if (i < 2 && unknown)
                expect(guessedStores == colorStores && !guessedOutside, "an unknown word marks each color store");
            else expect(guessedStores == 0, "a known word, or a mode without noise, marks nothing");
            expect(noise.unknown == unknown, "a draw does not change whether the word is known");
        }
    }
}

/* The carried memory colour (raster.h). The two-cycle mode of target 2 reads it at the draw's first
   pixel and the memory colour of the pixel before at each other pixel. While it is unknown, the store
   that used it calls carriedMemory with it unknown; a known value read from a marked pixel calls it with
   that mark (carryRead gives it at the read, the new load path); a clean known value calls nothing. */
static unsigned carryCalls, carryUnknownCalls, carryMarkCalls, carryFirst;
static unsigned carryReadPixel;

static void countCarried(void *context, const void *at, unsigned bytes, const PortRasterCarry *carry) {
    (void)context;
    carryCalls++;
    carryUnknownCalls += !carry->known;
    carryMarkCalls += carry->known && carry->mark == 9;
    if (carryCalls == 1) carryFirst = (unsigned)((const uint16_t *)at - color) + 1000u * (bytes != 2);
}

static unsigned markPixel(void *context, const void *at) {
    (void)context;
    return (unsigned)((const uint16_t *)at - color) == carryReadPixel ? 9 : 0;
}

static void testCarryUnknown(void) {
    const uint32_t MH = 0x18ac3f, ML = 0x005041c8, CH = 0x12fe25, CL = 0xfffffbfd;
    for (unsigned form = 0; form < 3; form++) {
        uint32_t words[44];
        triangle(words, 0xce);
        PortRaster r = surface(MH, ML, CH, CL, 0);
        r.environment = 0xffffff80;
        PortRasterCarry carry = {.color = 0x1234, .known = form != 0};
        r.carry = &carry;
        r.carriedMemory = countCarried;
        r.carryRead = form == 2 ? markPixel : NULL;
        carryReadPixel = 3; /* row 0, pixel 3: pixel 4 reads it */
        carryCalls = carryUnknownCalls = carryMarkCalls = 0;
        carryFirst = ~0u;
        const char *error = port_rasterTriangle(&r, words, 40);
        expect(!error && drawn(), error ? error : "the target 2 triangle draws");
        if (form == 0)
            expect(carryCalls == 1 && carryUnknownCalls == 1 && carryFirst == 0,
                   "an unknown carried value marks the draw's first store only");
        else if (form == 1) expect(carryCalls == 0, "a clean known value marks nothing");
        else expect(carryCalls == 1 && carryMarkCalls == 1 && carryFirst == 4,
                    "a value read from a marked pixel carries its mark to the next store");
        expect(carry.known, "a draw with image read leaves a known value");
    }
    /* Without a carried state, the mode stops by name. */
    uint32_t words[44];
    triangle(words, 0xce);
    PortRaster r = surface(MH, ML, CH, CL, 0);
    const char *error = port_rasterTriangle(&r, words, 40);
    expect(error && !strcmp(error, "triangle carried memory colour") && !drawn(), "no carried state stops");
    /* What other draws leave: a one-cycle draw without image read leaves it; one with image read sets it; a two-cycle
       draw without image read makes it unknown (the reference gives it the second value, which the port does not
       keep). */
    static const uint32_t others[][4] = {
        {0x082c3f, 0x0f0a4000, 0x121824, 0xff33ffff}, /* one cycle, no image read */
        {0x08ac3f, 0x005041c8, 0x12fe25, 0xfffffbfd}, /* one cycle, image read: the measured one-cycle form */
        {0x08ac3f, 0x00552048, 0x121824, 0xff33ffff}, /* one cycle, image read, not measured as a setter */
        {0x19ac3f, 0x0c192230, 0x26a004, 0x151092ff}, /* two cycles, no image read (game-19ac3f-0c192230-*) */
    };
    for (unsigned i = 0; i < 4; i++) {
        triangle(words, i == 3 ? 0xcf : 0xce);
        PortRaster o = surface(others[i][0], others[i][1], others[i][2], others[i][3], 0);
        for (unsigned k = 0; k < W * H; k++) color[k] = 0x4321;
        PortRasterCarry carry = {.color = 0x1234, .known = 1};
        o.carry = &carry;
        error = port_rasterTriangle(&o, words, i == 3 ? 44 : 40);
        expect(!error, error ? error : "the other triangle draws");
        if (i == 0) expect(carry.known && carry.color == 0x1234, "a one-cycle draw without image read leaves it");
        else if (i == 1) expect(carry.known && carry.color == 0x4321, "the measured setter sets it from memory");
        else if (i == 2) expect(!carry.known && carry.lost, "a setter whose pixel is not measured leaves it unknown, "
                                                             "lost by this draw");
        else expect(!carry.known, "a two-cycle draw without image read leaves it unknown");
    }
    /* A draw with image read that never knew the value does not lose it: the cause stays the one before. */
    {
        triangle(words, 0xce);
        PortRaster o = surface(others[2][0], others[2][1], others[2][2], others[2][3], 0);
        PortRasterCarry carry = {0};
        o.carry = &carry;
        error = port_rasterTriangle(&o, words, 40);
        expect(!error && !carry.known && !carry.lost, "a draw that never knew the value does not lose it");
    }
    /* Any triangle on the 8-bit target makes it unknown, also one cycle without image read (the shadow8-unt mode,
       a shade-only packet). */
    {
        triangle(words, 0xcc);
        PortRaster o = surface(0x082c3f, 0x00000000, 0xffe9ff, 0xffd21f0f, 0);
        uint8_t image8[W * H] = {0};
        o.color = NULL;
        o.coverage = NULL;
        o.depthDelta = NULL;
        o.color8 = image8;
        PortRasterCarry carry = {.color = 0x1234, .known = 1};
        o.carry = &carry;
        error = port_rasterTriangle(&o, words, 24);
        expect(!error, error ? error : "the 8-bit triangle draws");
        expect(!carry.known, "a one-cycle 8-bit triangle without image read makes it unknown");
    }
    /* Rectangles: fill and copy cycles and one cycle without image read leave it; any other makes it unknown. */
    static const uint32_t rects[][3] = {
        {0x302c3f, 0x00000000, 1}, {0x202cff, 0x00000000, 1}, {0x002c3f, 0x0f0a4000, 1},
        {0x002caf, 0x005041c8, 0}, {0x102c0f, 0x0c184244, 0}, {0x102c3f, 0x0f0a4000, 0},
    };
    for (unsigned i = 0; i < sizeof rects / sizeof rects[0]; i++) {
        PortRasterCarry carry = {.color = 0x1234, .known = 1};
        port_rasterCarryRectangle(&carry, rects[i][0], rects[i][1], 0);
        expect(carry.known == rects[i][2], "a rectangle leaves the carried value or makes it unknown");
        carry.known = 1;
        port_rasterCarryRectangle(&carry, rects[i][0], rects[i][1], 1);
        expect(!carry.known, "an 8-bit rectangle makes it unknown");
    }
}

static void testMarks(void) {
    static const uint32_t a[4] = {0x19ac3f, 0x0c184dd8, 0x26a004, 0x151092ff};
    static const uint32_t b[4] = {0x18ac3f, 0x0c192078, 0x1219ff, 0x5f15fe3f};
    DevReplay d = {.on = 1};
    char line[640];
    /* Task 1 draws frame 1 into framebuffer 0 with two unmeasured modes. */
    port_devTarget(&d, 0);
    port_devTriangle(&d, "triangle cycle or combiner", a, 0);
    port_devTriangle(&d, "triangle cycle or combiner", a, 0);
    port_devTriangle(&d, "triangle cycle or combiner", b, 0);
    expect(port_devTaskEnd(&d, 1, NULL, line, sizeof line), "task 1 is marked");
    expect(!strcmp(line, "task 1: 3 triangles in unmeasured modes: triangle cycle or combiner 19ac3f 0c184dd8 / "
                         "26a004 151092ff (2); triangle cycle or combiner 18ac3f 0c192078 / 1219ff 5f15fe3f (1); "
                         "framebuffers 0"), line);
    expect(port_devField(&d, 0) == 1, "a field of framebuffer 0 is marked");
    expect(port_devField(&d, -1) == 0, "a black field is not marked");
    /* Task 2 draws frame 2 into framebuffer 1, measured only. */
    port_devTarget(&d, 1);
    expect(!port_devTaskEnd(&d, 2, NULL, line, sizeof line), "task 2 is not marked");
    expect(port_devField(&d, 1) == 0, "a field of framebuffer 1 is not marked");
    expect(port_devField(&d, 0) == 1, "framebuffer 0 keeps its mark while it is shown");
    /* Task 3 draws frame 3 into framebuffer 0 again: its old mark goes. */
    port_devTarget(&d, 0);
    expect(!port_devTaskEnd(&d, 3, NULL, line, sizeof line), "task 3 is not marked");
    expect(port_devField(&d, 0) == 0, "framebuffer 0 is redrawn without marks");
    /* Task 4 draws a marked triangle into another image only. */
    port_devTarget(&d, -1);
    port_devTriangle(&d, "alpha compare", a, -1);
    expect(port_devTaskEnd(&d, 4, NULL, line, sizeof line), "task 4 is marked");
    expect(strstr(line, "framebuffers none, another target") != NULL, line);
    expect(port_devField(&d, 0) == 0, "an offscreen draw marks no field");
    /* Task 5 draws a covered mode into framebuffer 1, then stops at a
       picture.c stop: it is not marked, and its framebuffer is not marked. */
    port_devTarget(&d, 1);
    port_devTriangle(&d, "triangle cycle or combiner", a, 1);
    expect(port_devTaskEnd(&d, 5, "color tile layout", line, sizeof line), "task 5 writes a line");
    expect(!strncmp(line, "task 5: stopped at color tile layout, so not marked: 1 triangles", 64), line);
    expect(port_devField(&d, 1) == 0, "the field of a stopped task is not marked");
    /* Task 6 is marked into framebuffer 1; the frame is dropped (no swap), and
       task 7 draws the next frame into the same framebuffer without marks. */
    port_devTarget(&d, 1);
    port_devTriangle(&d, "alpha compare", a, 1);
    expect(port_devTaskEnd(&d, 6, NULL, line, sizeof line), "task 6 is marked");
    port_devTarget(&d, 1);
    expect(!port_devTaskEnd(&d, 7, NULL, line, sizeof line), "task 7 is not marked");
    expect(port_devField(&d, 1) == 0, "a dropped marked frame leaves no mark");
    /* Task 8 is marked into framebuffer 0, then the CPU clears both framebuffers. */
    port_devTarget(&d, 0);
    port_devTriangle(&d, "alpha compare", a, 0);
    expect(port_devTaskEnd(&d, 8, NULL, line, sizeof line), "task 8 is marked");
    port_devClear(&d, 3);
    expect(port_devField(&d, 0) == 0, "a CPU clear removes the mark");
    /* Ten modes: the eighth is the last listed, the rest are counted. */
    port_devTarget(&d, 0);
    for (unsigned i = 0; i < 10; i++) {
        uint32_t w[4] = {i, 0, 0, 0};
        port_devTriangle(&d, "alpha compare", w, 0);
    }
    expect(port_devTaskEnd(&d, 9, NULL, line, sizeof line) && strstr(line, "; 2 more triangles in other modes"), line);
    port_devSummary(&d, line, sizeof line);
    expect(!strcmp(line, "5 of 9 graphics tasks marked (17 triangles in unmeasured modes, 1 tasks with a marked "
                         "draw into another target), 1 tasks with unmeasured draws stopped and not marked, "
                         "2 of 9 VI fields marked"), line);
}

int main(void) {
    testSwitch();
    testDefaultStrict();
    testFeatures();
    testHardStops();
    testDepthWords();
    testRgbNoiseState();
    testNoiseUnknown();
    testCarryUnknown();
    testMarks();
    if (failures) fprintf(stderr, "%d failures\n", failures);
    return failures != 0;
}
