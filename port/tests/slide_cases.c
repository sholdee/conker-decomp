/* GPU-free tests of the sliding textures (play_slides.c). */
#include "../src/play/play_groups.h"
#include "../src/play/play_slides.h"
#include "port/host.h"
#include <string.h>

#define EXPECT(expr) do { if (!(expr)) port_fatal("slides line %d: %s", __LINE__, #expr); } while (0)
enum { TARGET = 0x100000, PAYLOAD = 0x500000, TEXTURES = 0x2000, WORDS = 512, MATRICES = 16 };
#define LIST 0x80200000u
#define DYNAMIC 0x80280000u /* the list that the game writes for each picture */
#define IMAGE 0x80300000u
enum { WRAP = 0, MIRROR = 1, CLAMP = 2 };
static ConkerSideList side;
static ConkerRange ranges[MATRICES];
static ConkerMatrix matrices[MATRICES];
static unsigned words[WORDS], at; /* at: commands of the packet */
static unsigned char payload[TEXTURES + 0x1000];
static unsigned slot[MATRICES]; /* the commands of the matrices */

static unsigned put(unsigned w0, unsigned w1) {
    words[2*at] = w0;
    words[2*at+1] = w1;
    return at++;
}

static void matrix(int view, ConkerSource source, int owner, unsigned flags) {
    const unsigned i = side.matrixCount++;
    ranges[i] = (ConkerRange){.source = source, .lifetime = 13 + (unsigned)i, .owner = owner, .count = 10};
    matrices[i] = (ConkerMatrix){.command = {at, 0, view}, .range = (int)i, .source = source, .part = 1,
                                 .reason = source == SIDE_IDENTITY ? SIDE_FIXED : SIDE_RESOLVED};
    for (int j = 0; j < 4; j++) payload[i*64 + 10*j + 1] = 1;
    slot[i] = at;
    put(0xda380000 | flags, PAYLOAD + i*64);
    side.rangeCount = i + 1;
}

/* A picture with one view. The world's matrix is the identity unless model is set. */
static void begin(int model) {
    at = 0;
    side.matrixCount = 0;
    port_slidesBegin(DYNAMIC, DYNAMIC + 0x1000);
    put(0xff000000, TARGET);
    matrix(0, SIDE_PROJECTION, 0, 7);
    matrix(0, SIDE_VIEW, 0, 5);
    matrix(0, model ? SIDE_WORLD : SIDE_IDENTITY, 0, 3);
    put(0xef100000, 0); /* two cycles: tiles 0 and 1 */
    put(0xd7000002, 0xffffffff);
}

/* Loads a 32 x 32 texture of 16 bits for tile 0 at the given place of the texture memory. */
static void load(unsigned image, unsigned tmem) {
    port_slideImage(at, image);
    put(0xfd100000, PAYLOAD + TEXTURES);
    put(0xf5100000 | tmem, 0x07000000);
    put(0xf3000000, 0x073ff000);
}

static unsigned form(unsigned tile, unsigned tmem, unsigned mode, unsigned mask) {
    return put(0xf5101000 | tmem, tile << 24 | mode << 18 | mask << 14 | mode << 8 | mask << 4);
}

static unsigned lower = 126; /* the right and lower end of the tiles */
static unsigned size(unsigned tile, unsigned pc, int s, int t) {
    port_slideTile(at, pc);
    return put(0xf2000000 | ((unsigned)s & 4095) << 12 | ((unsigned)t & 4095), tile << 24 | lower << 12 | lower);
}

static void triangle(void) {
    put(0x05000204, 0);
}

static void end(void) {
    put(0xe9000000, 0);
    put(0xdf000000, 0);
    side.submission.number++;
    port_groupsTask(&side, words, at, payload, sizeof(payload), TARGET, 0);
    port_groupsShown(TARGET, 0, 1, 0);
}

static void start(void) {
    port_groupsStart(1, 0);
    side = (ConkerSideList){.submission = {.slot = 0, .swap = 1, .levelSerial = 1, .ticks = 2},
                            .matrices = matrices, .ranges = ranges};
    side.submission.cameras[0] = (ConkerCamera){.valid = 1, .target = -1, .lookAt = {0, 0, 1}, .fovX = 60};
}

/* One picture with one textured triangle. */
static struct { int model, wrap, mask, modeT, maskT, owner; unsigned image, pc; } scene;
static const ConkerSlide *picture(int s, int t) {
    begin(scene.model);
    ranges[2].owner = scene.owner;
    if (scene.owner) ranges[2].lifetime = 99;
    load(scene.image, 0);
    if (scene.modeT < 0) form(0, 0, (unsigned)scene.wrap, (unsigned)scene.mask);
    else put(0xf5101000, (unsigned)scene.modeT << 18 | (unsigned)scene.maskT << 14 | (unsigned)scene.wrap << 8 | (unsigned)scene.mask << 4);
    const unsigned index = size(0, scene.pc, s, t);
    triangle();
    end();
    EXPECT(side.slideCount <= 1 && !side.slideCount == !side.slides);
    if (side.slideCount) EXPECT(side.slides[0].index == index);
    return side.slides;
}
#define MOVES(s, t, ds, dt) do { const ConkerSlide *m = picture(s, t); EXPECT(m && m->step[0] == (ds) && m->step[1] == (dt)); } while (0)
#define HOLDS(s, t) EXPECT(!picture(s, t))

static void fresh(int model, int wrap, int mask) {
    start();
    scene.model = model;
    scene.wrap = wrap;
    scene.mask = mask;
    scene.image = IMAGE;
    scene.owner = 0;
    scene.modeT = -1;
    lower = 126;
    scene.pc = LIST;
}

static void testSteps(void) {
    for (int model = 0; model < 2; model++) {
        fresh(model, WRAP, 5);
        HOLDS(2, 2);
        MOVES(5, 2, 3, 0);
        MOVES(5, 0, 0, -2);
        HOLDS(5, 0); /* it stands still */
        MOVES(6, 1, 1, 1);
        /* The period is 128 quarter texels: the short way over its end, forward and back. */
        HOLDS(126, 1);
        MOVES(1, 1, 3, 0);
        MOVES(126, 1, -3, 0);
        MOVES(126, 128 - 2, 0, -3);
    }
    /* A mirrored texture has twice the period. */
    fresh(1, MIRROR, 5);
    HOLDS(254, 0);
    MOVES(1, 0, 3, 0);
    fresh(1, WRAP, 5);
    HOLDS(254, 0);
    MOVES(1, 0, 3, 0); /* 254 is 126 */
    /* A texture without a period does not pass its end. */
    fresh(1, CLAMP, 5);
    HOLDS(254, 0);
    HOLDS(1, 0);
    MOVES(3, 0, 2, 0);
    fresh(1, WRAP, 0);
    HOLDS(254, 0);
    HOLDS(1, 0);
    MOVES(3, 0, 2, 0);
}

/* The largest step, and steps that are not one steady movement. */
static void testLimits(void) {
    /* More than one texel needs the same movement in the picture before. */
    fresh(1, WRAP, 7);
    HOLDS(0, 0);
    HOLDS(12, 0);
    MOVES(24, 0, 12, 0);
    MOVES(40, 0, 16, 0);
    HOLDS(28, 0);
    MOVES(16, 0, -12, 0);
    HOLDS(48, 0); /* 32 after -12 */
    MOVES(80, 0, 32, 0); /* the most: 4 texels a field */
    MOVES(112, 0, 32, 0);
    HOLDS(145, 0);
    HOLDS(178, 0);
    side.submission.ticks = 4;
    HOLDS(178 + 66, 0); /* 33 for 2 fields before, and 66 for 4 now, but both too fast */
    MOVES(178 + 66 + 64, 0, 64, 0);
    side.submission.ticks = 2;
    MOVES(178 + 66 + 96, 0, 32, 0);
    /* Below a quarter of the period: a film strip of 4 or fewer pictures holds. */
    fresh(1, WRAP, 5);
    HOLDS(0, 0);
    HOLDS(31, 0);
    MOVES(62, 0, 31, 0);
    HOLDS(94, 0);
    HOLDS(126, 0);
    HOLDS(158, 0);
    /* The speed counts, not the step: the same speed in a picture of two and of four fields. */
    fresh(1, WRAP, 7);
    HOLDS(0, 0);
    HOLDS(12, 0);
    side.submission.ticks = 4;
    MOVES(36, 0, 24, 0);
    side.submission.ticks = 2;
    MOVES(48, 0, 12, 0);
    HOLDS(74, 0); /* more than two times as fast */
    /* A step over a cut proves nothing. */
    fresh(0, WRAP, 7);
    HOLDS(0, 0);
    HOLDS(12, 0);
    MOVES(24, 0, 12, 0);
    side.submission.cameras[0].snapTimer = 3;
    HOLDS(36, 0);
    side.submission.cameras[0].snapTimer = 0;
    HOLDS(48, 0);
    MOVES(60, 0, 12, 0);
    /* The same when the free camera changes the side of a wall. */
    fresh(0, WRAP, 7);
    HOLDS(0, 0);
    HOLDS(12, 0);
    MOVES(24, 0, 12, 0);
    side.submission.cut[0] = 1;
    HOLDS(36, 0);
    side.submission.cut[0] = 0;
    HOLDS(48, 0);
    MOVES(60, 0, 12, 0);
    /* A mirrored texture has the longer period for this limit too. */
    for (int wrap = WRAP; wrap <= MIRROR; wrap++) {
        fresh(1, wrap, 5);
        side.submission.ticks = 4;
        HOLDS(0, 0);
        HOLDS(40, 0);
        if (wrap == MIRROR) MOVES(80, 0, 40, 0);
        else HOLDS(80, 0);
    }
    /* The two directions have their own periods and each needs its own proof. */
    fresh(1, WRAP, 5);
    scene.mask = 4;
    scene.modeT = MIRROR;
    scene.maskT = 7;
    side.submission.ticks = 4;
    HOLDS(0, 0);
    HOLDS(0, 60);
    MOVES(0, 120, 0, 60);
    HOLDS(40, 120);
    HOLDS(80, 120);
    fresh(1, CLAMP, 5);
    scene.modeT = WRAP;
    scene.maskT = 5;
    HOLDS(254, 126);
    MOVES(254, 1, 0, 3);
    HOLDS(1, 1);
    fresh(1, WRAP, 5);
    HOLDS(0, 0);
    HOLDS(0, 40);
    HOLDS(2, 80);
    MOVES(4, 80, 2, 0);
}

static void testIdentity(void) {
    /* The same draw: another place of the command, another texture, another picture in the texture, another size. */
    fresh(0, WRAP, 5);
    HOLDS(2, 2);
    scene.pc += 8;
    HOLDS(4, 2);
    MOVES(6, 2, 2, 0);
    scene.image += 0x800;
    HOLDS(8, 2);
    MOVES(10, 2, 2, 0);
    payload[TEXTURES + 0x7ff] ^= 1; /* the end of the texture */
    HOLDS(12, 2);
    MOVES(14, 2, 2, 0);
    scene.mask = 4;
    HOLDS(16, 2);
    MOVES(18, 2, 2, 0);
    scene.wrap = MIRROR;
    HOLDS(20, 2);
    MOVES(22, 2, 2, 0);
    side.submission.cameras[0].snapTimer = 3; /* a cut of the camera */
    HOLDS(24, 2);
    side.submission.cameras[0].snapTimer = 0;
    MOVES(26, 2, 2, 0);
    side.submission.paused = 1;
    HOLDS(28, 2);
    side.submission.paused = 0;
    HOLDS(28, 2);
    MOVES(30, 2, 2, 0);
    lower = 122; /* another size */
    HOLDS(32, 2);
    MOVES(34, 2, 2, 0);
    lower = 126;
    /* A command of the dynamic list has no fixed place. */
    scene.pc = DYNAMIC + 8;
    HOLDS(32, 2);
    scene.pc = DYNAMIC + 0xff8;
    MOVES(34, 2, 2, 0);
    scene.pc = DYNAMIC + 0x1000; /* behind the list */
    HOLDS(36, 2);
    /* Another model with the same texture and the same command. */
    fresh(1, WRAP, 5);
    HOLDS(2, 2);
    MOVES(4, 2, 2, 0);
    scene.owner = 1;
    HOLDS(6, 2);
    MOVES(8, 2, 2, 0);
}

/* Pictures that are not neighbors, and two players. */
static void testPictures(void) {
    for (int model = 0; model < 2; model++) {
        fresh(model, WRAP, 5);
        HOLDS(2, 2);
        MOVES(4, 2, 2, 0);
        begin(model); /* the draw is absent in one picture */
        end();
        EXPECT(!side.slideCount);
        HOLDS(8, 2);
        MOVES(10, 2, 2, 0);
        side.submission.number++; /* a task is missing */
        HOLDS(12, 2);
        MOVES(14, 2, 2, 0);
        side.submission.ticks = 0;
        HOLDS(16, 2);
        side.submission.ticks = 2;
        MOVES(18, 2, 2, 0);
    }
    /* Two views draw the same list. Only the second one has a cut. */
    start();
    side.submission.layout = 1;
    side.submission.players[1] = 1;
    side.submission.cameras[1] = side.submission.cameras[0];
    for (int i = 0; i < 4; i++) {
        unsigned index[2] = {0, 0};
        side.submission.cameras[1].snapTimer = i == 2 ? 3 : 0;
        begin(0);
        for (int v = 0; v < 2; v++) {
            if (v) {
                matrix(1, SIDE_PROJECTION, 1, 7);
                matrix(1, SIDE_VIEW, 1, 5);
                matrix(1, SIDE_IDENTITY, 1, 3);
            }
            load(IMAGE, 0);
            form(0, 0, WRAP, 5);
            index[v] = size(0, LIST, 2*i, 0);
            triangle();
        }
        end();
        EXPECT(side.slideCount == (i == 0 ? 0u : i == 2 ? 1u : 2u));
        for (unsigned k = 0; k < side.slideCount; k++) EXPECT(side.slides[k].index == index[k] && side.slides[k].step[0] == 2);
    }
}

/* Two textures in one draw, each with its own step, and what makes the use of a tile unclear. */
static void testTiles(void) {
    int s = 0;
    for (int n = 0; n < 9; n++, s += 3) {
        start();
        unsigned first = 0, second = 0;
        for (int i = 0; i < 2; i++) {
            begin(1);
            load(IMAGE, 0);
            load(IMAGE + 0x800, 256);
            form(0, 0, WRAP, 5);
            form(1, 256, WRAP, 5);
            first = size(0, LIST, s + 3*i, 0);
            second = size(1, LIST + 8, 0, 60 - i);
            if (n == 1) { /* a rectangle of one cycle takes tile 0 too */
                put(0xef000000, 0);
                put(0xe4000000, 0);
                put(0xe1000000, 0);
                put(0xf1000000, 0);
                put(0xef100000, 0);
            }
            triangle();
            if (n == 2) load(IMAGE + 0x1000, 0), triangle(); /* both textures of the place have the same step */
            if (n == 3) form(0, 0, WRAP, 4), triangle();
            if (n == 4) size(0, LIST, s + 3*i + (i ? 0 : 1), 0), triangle(); /* the same draw in two places */
            if (n == 5) size(0, LIST, s + 3*i, 0), triangle();
            if (n == 6) matrix(0, SIDE_UNKNOWN, 0, 3), triangle(); /* a second object that is not known */
            if (n == 7) put(0xf4000000, 0x0007c07c), triangle();   /* after it the place of tile 0 comes from the load */
            if (n == 8) size(1, LIST + 8, 0, 100 + 2*i);           /* no draw uses the last place of tile 1 */
            end();
        }
        const int one = n == 1 || n == 4;
        const ConkerSlide *m = side.slides;
        if (n == 5) {
            EXPECT(side.slideCount == 3 && m[0].index == first && m[1].index == second && m[2].step[0] == 3);
            continue;
        }
        if (n == 6) {
            EXPECT(!side.slideCount);
            continue;
        }
        EXPECT(side.slideCount == (one ? 1u : 2u));
        if (!one) EXPECT(m[0].index == first && m[0].step[0] == 3 && m[0].step[1] == 0);
        m += !one;
        EXPECT(m[0].index == second && m[0].step[0] == 0 && m[0].step[1] == -1);
    }
}

/* The state that a draw takes: the matrix stack, the levels of detail and the switch of the texture. */
static void testState(void) {
    enum { STACK, REUSED, LEVELS, OFF, SURFACE, PACKET, END, BEHIND, SHIFTED, STEPS, CASES };
    for (int n = 0; n < CASES; n++) {
        start();
        unsigned index[4] = {0};
        for (int i = 0; i < 2; i++) {
            begin(1);
            if (n == SURFACE) port_slideImage(at, IMAGE), put(0xfd100000, PAYLOAD + TEXTURES), put(0xf5101000, 0), put(0xf4000000, 0x0007c07c);
            else if (n >= PACKET && n <= BEHIND) {
                /* Not in the packet, the last 2,048 bytes of the packet, and 8 bytes too far. */
                const unsigned last = PAYLOAD + sizeof(payload) - 0x800;
                port_slideImage(at, IMAGE);
                put(0xfd100000, n == PACKET ? 0x1000 : n == END ? last : last + 8);
                put(0xf5100000, 0x07000000);
                put(0xf3000000, 0x073ff000);
            }
            else load(IMAGE, n == SHIFTED ? (unsigned)i * 8 : 0); /* the tile reads another part of the texture */
            for (unsigned t = 0; t < 4; t++) form(t, 16 + t * 16, WRAP, 5);
            if (n == LEVELS) put(0xef010000, 0), put(0xd7001002, 0xffffffff); /* tiles 0, 1 and 2 */
            if (n == OFF) put(0xd7000000, 0xffffffff);
            for (unsigned t = 0; t < 4; t++) index[t] = size(t, LIST + 8*t, i * (int)(t + 1), 0);
            if (n == STACK) {
                /* The second matrix is new in each picture. After the pop, the draw is below the first one again. */
                matrix(0, SIDE_WORLD, 0, 2);
                ranges[3].lifetime = 50 + (unsigned)i;
                put(0xd8380002, 64);
            }
            if (n == REUSED) {
                /* The place of the tile stays, and a new object draws with it. */
                triangle();
                matrix(0, SIDE_WORLD, 0, 3);
                ranges[3].lifetime = 50 + (unsigned)i;
            }
            if (n == STEPS) {
                /* Two objects had two places, and now they have one. */
                triangle();
                matrix(0, SIDE_WORLD, 1, 3);
                if (!i) size(0, LIST, 3, 0);
            }
            triangle();
            end();
        }
        const unsigned count = n == STACK || n == END ? 2 : n == LEVELS ? 3 : n == STEPS ? 1 : 0;
        const unsigned first = n == STEPS; /* the two objects have different steps of tile 0 */
        EXPECT(side.slideCount == count);
        for (unsigned t = 0; t < count; t++)
            EXPECT(side.slides[t].index == index[first + t] && side.slides[t].step[0] == (int)(first + t) + 1);
    }
}

/* Two eyes: a tile each, and both places come before the draws. The draw of the first eye names both tiles, and the second
   tile still has an old form. The combiner tells whether the draw reads it: each input, in both cycles. In the first
   cycle the second texture is the second tile. In the second cycle the first texture is the second tile, and the second
   texture is the first tile. */
static void testCombiner(void) {
    static const struct { int word, shift, bits; } inputs[16] = {
        {0, 20, 4}, {1, 28, 4}, {0, 15, 5}, {1, 15, 3}, {0, 12, 3}, {1, 12, 3}, {0, 9, 3}, {1, 9, 3},
        {0, 5, 4}, {1, 24, 4}, {0, 0, 5}, {1, 6, 3}, {1, 21, 3}, {1, 3, 3}, {1, 18, 3}, {1, 0, 3}
    };
    for (int n = -1; n < 16; n++) {
        for (unsigned v = 0; v < (n < 0 ? 1u : 1u << inputs[n].bits); v++) {
            unsigned combine[2] = {0xfcff9880, 0xf514feff}, index[2] = {0, 0}; /* only the first texture, in the first cycle */
            if (n >= 0) {
                combine[inputs[n].word] &= ~(((1u << inputs[n].bits) - 1) << inputs[n].shift);
                combine[inputs[n].word] |= v << inputs[n].shift;
            }
            start();
            for (int i = 0; i < 2; i++) {
                begin(1);
                load(IMAGE, 0);
                load(IMAGE + 0x800, 256);
                put(combine[0], combine[1]);
                form(0, 0, WRAP, 5);
                form(1, 0, WRAP, 1);
                index[0] = size(0, LIST, 3*i, 0);
                index[1] = size(1, LIST + 8, 3*i, 0); /* the old form has a short period */
                triangle();
                form(1, 256, WRAP, 7);
                put(0xd7000102, 0xffffffff); /* the second eye */
                triangle();
                end();
            }
            const int color = n >= 0 && inputs[n].bits == 5, first = v == 1 || (color && v == 8), other = v == 2 || (color && v == 9);
            const int reads = n >= 0 && (n < 8 ? other : first);
            EXPECT(side.slideCount == 1 + !reads);
            EXPECT(side.slides[0].index == index[0] && side.slides[0].step[0] == 3);
            if (!reads) EXPECT(side.slides[1].index == index[1] && side.slides[1].step[0] == 3);
        }
    }
}

/* A film: a 64 x 64 texture of 16 colors that is another picture each time. The pattern of film.x and film.y can move by itself. */
static struct { int x, y, rows, columns, blink, tone, even, count, line, colors, straight, bits, other, palettes; unsigned pc; } film;

static int wave(int v) {
    return (v & 15) < 8 ? v & 15 : 15 - (v & 15);
}

static void frame(int image) {
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++) {
            const int moved = y % 4 < film.rows && x % 4 < film.columns;
            int v = wave(x + moved * film.x * image) + wave(y + moved * film.y * image);
            if (film.blink && (x + 2*y + image) % 5 == 0) v = v + film.blink > 15 ? 15 : v + film.blink;
            unsigned char *p = &payload[TEXTURES + 32*y + ((x >> 1) ^ (y & 1 && !film.straight ? 4 : 0))]; /* odd rows have their words swapped */
            *p = (unsigned char)(x & 1 ? (*p & 0xf0) | v : (*p & 15) | v << 4);
        }
    }
    for (int i = 0; i < 16; i++) {
        const int gray = 8 + i, color = film.even ? (i & 1 ? 2 << 11 : 1 << 6) : (gray << 11 | gray << 6 | gray << 1 | 1) + (image & 1 ? film.tone : 0);
        payload[TEXTURES + 0x800 + 2*i] = (unsigned char)(color >> 8);
        payload[TEXTURES + 0x801 + 2*i] = (unsigned char)color;
    }
}

static void strip(int image, int s) {
    const unsigned tile = image & 1 ? (unsigned)film.other : 0;
    port_slideImage(at, IMAGE + 0x800);
    put(0xfd100000, PAYLOAD + TEXTURES + 0x800);
    put(0xf5000100, 0x07000000);
    put(0xf0000000, 0x07000000 | (unsigned)(film.colors - 1) << 14);
    port_slideImage(at, IMAGE + 0x1000u * (unsigned)image);
    put(0xfd500000, PAYLOAD + TEXTURES);
    put(0xf5500000, 0x07000000);
    put(0xf3000000, film.straight ? 0x073ff200 : 0x073ff000);
    put(0xf5400000 | (unsigned)film.bits << 19 | (unsigned)film.line << 9, tile << 24 | MIRROR << 18 | 6 << 14 | MIRROR << 8 | 6 << 4);
    size(tile, film.pc, s, 0);
    triangle();
}

/* Draws a picture of the film. Returns the step, or 0. */
static int play(int image, int s) {
    frame(image);
    begin(1);
    put(0xef100000 | (unsigned)film.palettes << 14, 0);
    for (int i = 0; i < film.count; i++) strip(image + 4*i, s);
    end();
    if (!side.slideCount) return 0;
    EXPECT(side.slideCount == (unsigned)film.count && !side.slides[0].step[1]);
    return side.slides[0].step[0];
}

static void newFilm(void) {
    fresh(1, WRAP, 6);
    memset(&film, 0, sizeof(film));
    film.rows = film.columns = 4;
    film.blink = 1;
    film.count = 1;
    film.line = 4;
    film.colors = 16;
    film.palettes = 2; /* 16 bit colors */
    film.pc = LIST;
}

static void testFilms(void) {
    /* The pattern stays and only blinks, so the slide moves. The first new picture has nothing to compare with. */
    newFilm();
    EXPECT(!play(0, 0) && !play(1, 2) && play(2, 4) == 2 && play(3, 6) == 2);
    EXPECT(play(3, 8) == 2 && play(2, 10) == 2 && play(1, 12) == 2); /* the film stops for one picture and runs back */
    EXPECT(!play(0, 32) && play(1, 52) == 20); /* a large step needs the movement of the picture before */
    EXPECT(!play(2, 508) && play(3, 510) == 2 && play(2, 0) == 2); /* mirrored: the period has 512 quarter texels */
    side.submission.cameras[0].snapTimer = 3;
    EXPECT(!play(1, 2));
    side.submission.cameras[0].snapTimer = 0;
    EXPECT(!play(2, 4) && play(3, 6) == 2); /* after a cut it is a new film */
    /* All colors blink: about as much as the pattern one texel beside, a little less, and a third of it. */
    for (int n = 0; n < 3; n++) {
        newFilm();
        film.blink = 0;
        film.tone = n == 0 ? 2 << 6 : n == 1 ? 1 << 11 | 1 << 6 : 1 << 11;
        for (int i = 0; i < 5; i++) EXPECT(play(i, 2*i) == (n == 2 && i > 1 ? 2 : 0));
    }
    /* The pattern moves by itself: one texel, or a quarter of one. */
    for (int n = 0; n < 16; n++) {
        newFilm();
        film.straight = n & 8;
        *(n & 1 ? &film.y : &film.x) = n & 2 ? -1 : 1;
        if (n & 4) *(n & 1 ? &film.columns : &film.rows) = 1;
        for (int i = 0; i < 5; i++) EXPECT(!play(i, 2*i));
    }
    /* It moves, and all colors have the same brightness, so the brightness shows no pattern. */
    newFilm();
    film.even = film.x = 1;
    for (int i = 0; i < 5; i++) EXPECT(!play(i, 2*i));
    /* No pattern in common. */
    newFilm();
    film.x = film.y = 5;
    for (int i = 0; i < 5; i++) EXPECT(!play(i, 2*i));
    /* A command of the dynamic list, two pictures at one place, and textures that the matcher does not read. */
    for (int n = 0; n < 8; n++) {
        newFilm();
        if (!n) film.pc = DYNAMIC;
        if (n == 1) film.count = 2;
        if (n == 2) film.line = 5;
        if (n == 3) film.colors = 15;
        if (n == 4) film.line = 3;
        if (n == 5) film.bits = 1;
        if (n == 6) film.other = 1;
        if (n == 7) film.palettes = 3;
        for (int i = 0; i < 4; i++) EXPECT(!play(i, 2*i));
    }
    /* One place had two pictures before. */
    newFilm();
    EXPECT(!play(0, 0) && !play(1, 2) && play(2, 4) == 2);
    film.count = 2;
    EXPECT(!play(3, 6));
    film.count = 1;
    EXPECT(!play(5, 8) && !play(6, 10) && play(7, 12) == 2);
    film.count = 2; /* picture 7 again, and picture 11 */
    EXPECT(!play(7, 12));
    film.count = 1;
    EXPECT(!play(8, 14));
}

static void testOff(void) {
    /* No in-between pictures, no slides. */
    fresh(1, WRAP, 5);
    port_groupsStart(0, 0);
    HOLDS(0, 0);
    HOLDS(2, 0);
    HOLDS(4, 0);
    /* The walk of the commands collects nothing. */
    for (int i = 0; i < 2; i++) {
        const unsigned char views[MATRICES] = {1, 1, 1};
        begin(0);
        load(IMAGE, 0);
        form(0, 0, WRAP, 5);
        size(0, LIST, 2*i, 0);
        triangle();
        port_slidesTask(&side, words, at, payload, sizeof(payload), views, i, !i, 0);
        EXPECT(!side.slideCount);
    }
    port_groupsStart(1, 0);
}

void testSlides(void) {
    testSteps();
    testLimits();
    testIdentity();
    testPictures();
    testTiles();
    testState();
    testCombiner();
    testFilms();
    testOff();
}
