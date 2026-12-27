/* The steps of sliding textures (play_slides.h). A tile's place counts in quarter texels.

   A step moves only when the same draw had the same texture before: the same object (or the identity matrix of the same
   view), the same place of the command in a fixed list, the same bytes of the texture, and the same size, wrap and mask.
   A wrapped texture looks the same after each period, so the step takes the short way around it. The rest holds.

   A film is a texture with another picture each time, as the stream in Windy. Its place moves only if its pattern does
   not move by itself. If it did, the two movements would not fit together between two pictures. */
#include <ultra64.h>
#include <string.h>
#include "play_slides.h"
#include "play_groups.h"
#include "play_points.h"
#include "port/host.h"

enum {
    TILES = 8, TMEM = 512, DEPTH = 32, NONE = -1,
    PAYLOAD = 0x500000,  /* the address of the packet's bytes */
    TEXEL = 4,
    FASTEST = 4 * TEXEL, /* for each field */
    FREE = TEXEL,        /* a larger step must continue the movement of the picture before */
    FILM = 64            /* the largest width and height of a film */
};

typedef struct { uint32_t index, value; } Mark;
typedef struct { Mark *items; unsigned count, capacity; } Marks;
static Marks images, places; /* the walk's addresses: textures and G_SETTILESIZE */
static uint32_t listBegin, listEnd;

typedef struct {
    uint64_t image;
    uint32_t object, pc, size, form[2], tile;
} Key;
typedef struct {
    Key key;
    uint32_t place;
    int step[2], ticks;
    uint8_t known; /* step is the step since the picture before */
    uint8_t mixed; /* two draws with this key had two places */
    uint8_t cut;   /* the view does not continue the previous picture */
    unsigned next; /* chain of the table, entry plus 1 */
    unsigned load, palette; /* loads */
    unsigned film; /* its brightness in films, plus 1 */
} Entry;
static struct { Entry *entries; unsigned count, capacity, *table, size; } pictures[2];
typedef struct { unsigned place, entry; } Use;
static Use *uses;
static unsigned useCount, useCapacity;
typedef struct { uint8_t used, held; int step[2]; const char *why; } Result; /* one for each G_SETTILESIZE */
static Result *results;
static unsigned resultCapacity;
static ConkerSlide *slides;
static unsigned slideCapacity;
static struct { uint8_t (*items)[FILM*FILM]; unsigned count, capacity; } films[2];
typedef struct {
    uint64_t texture; /* 0: not known */
    unsigned at, length; /* its bytes in the packet */
    int swapped; /* odd rows have their words swapped */
} Load;
static Load *loads;
static unsigned loadCount, loadCapacity;

static void *grow(void *p, unsigned *capacity, unsigned needed, size_t size) {
    if (needed <= *capacity) return p;
    *capacity = needed * 2;
    return host_bufResize(p, *capacity * size);
}

static void mark(Marks *m, uint32_t index, uint32_t value) {
    if (!port_groupsActive()) return;
    m->items = grow(m->items, &m->capacity, m->count + 1, sizeof(Mark));
    m->items[m->count++] = (Mark){index, value};
}

void port_slidesStart(void) {
    images.count = places.count = 0;
    pictures[0].count = pictures[1].count = 0;
}

void port_slidesBegin(uint32_t begin, uint32_t end) {
    images.count = places.count = 0;
    listBegin = begin;
    listEnd = end;
}

void port_slideImage(uint32_t index, uint32_t image) {
    mark(&images, index, image);
}

void port_slideTile(uint32_t index, uint32_t pc) {
    /* The dynamic list is at another place in the next picture. */
    mark(&places, index, pc >= listBegin && pc < listEnd ? 0 : pc);
}

static uint64_t mix(uint64_t h, uint64_t v) {
    h = (h ^ v) * 0x9e3779b97f4a7c15ull;
    return h ^ h >> 29;
}

static int sameDraw(const Key *a, const Key *b) {
    return a->object == b->object && a->pc == b->pc && a->size == b->size &&
           a->form[0] == b->form[0] && a->form[1] == b->form[1] && a->tile == b->tile;
}

/* All pictures of a film have one slot. */
static unsigned slotOf(const Key *k, unsigned size) {
    uint64_t h = mix(mix(k->pc ? 0 : k->image, (uint64_t)k->object << 32 | k->pc), (uint64_t)k->size << 32 | k->form[1]);
    return (unsigned)(h >> 32) & (size - 1);
}

static Entry *find(int picture, const Key *k) {
    if (!pictures[picture].count) return NULL;
    for (unsigned n = pictures[picture].table[slotOf(k, pictures[picture].size)]; n;) {
        Entry *e = &pictures[picture].entries[n-1];
        if (e->key.image == k->image && sameDraw(&e->key, k)) return e;
        n = e->next;
    }
    return NULL;
}

/* The only draw of a picture that differs from k at most in the texture, or NULL. */
static Entry *findDraw(int picture, const Key *k) {
    Entry *found = NULL;
    if (!k->pc || !pictures[picture].count) return NULL;
    for (unsigned n = pictures[picture].table[slotOf(k, pictures[picture].size)]; n;) {
        Entry *e = &pictures[picture].entries[n-1];
        if (sameDraw(&e->key, k)) {
            if (found) return NULL;
            found = e;
        }
        n = e->next;
    }
    return found;
}

/* The entries of a picture, with a table that has space for one more. */
static Entry *append(int picture, const Key *k) {
    const unsigned n = pictures[picture].count;
    pictures[picture].entries = grow(pictures[picture].entries, &pictures[picture].capacity, n + 1, sizeof(Entry));
    if (!n || pictures[picture].size < 2 * (n + 1)) {
        if (pictures[picture].size < 2 * (n + 1)) {
            pictures[picture].size = pictures[picture].size ? 2 * pictures[picture].size : 256;
            pictures[picture].table = host_bufResize(pictures[picture].table, pictures[picture].size * sizeof(unsigned));
        }
        memset(pictures[picture].table, 0, pictures[picture].size * sizeof(unsigned));
        for (unsigned i = 0; i < n; i++) {
            Entry *e = &pictures[picture].entries[i];
            unsigned *head = &pictures[picture].table[slotOf(&e->key, pictures[picture].size)];
            e->next = *head;
            *head = i + 1;
        }
    }
    Entry *e = &pictures[picture].entries[n];
    unsigned *head = &pictures[picture].table[slotOf(k, pictures[picture].size)];
    *e = (Entry){.key = *k, .next = *head};
    *head = ++pictures[picture].count;
    return e;
}

/* The texture that a G_LOADBLOCK reads: its address and its bytes. Two textures can have equal bytes and slide
   differently, and the game puts another picture of a film at the same address. */
static uint64_t textureOf(uint32_t address, uint32_t image, unsigned length, const uint8_t *payload, unsigned bytes) {
    if (!image || length > bytes || address - PAYLOAD > bytes - length) return 0;
    const uint8_t *p = payload + (address - PAYLOAD);
    uint64_t lanes[4] = {mix(length, image), 1, 2, 3}; /* four at a time: a picture can load a megabyte */
    for (unsigned i = 0; i < length; i += sizeof(lanes)) {
        uint64_t v[4] = {0};
        memcpy(v, p + i, length - i < sizeof(v) ? length - i : sizeof(v));
        for (int k = 0; k < 4; k++) lanes[k] = mix(lanes[k], v[k]);
    }
    return mix(mix(lanes[0], lanes[1]), mix(lanes[2], lanes[3])) | 1;
}

/* The quarter texels after which the texture repeats, or 0. */
static int periodOf(const Key *k, int axis) {
    const unsigned mode = k->form[1] >> (axis ? 18 : 8) & 3, mask = k->form[1] >> (axis ? 14 : 4) & 15;
    return mode & 2 || !mask || mask > 10 ? 0 : (TEXEL << mask) << (mode & 1);
}

static int distance(int a) {
    return a < 0 ? -a : a;
}

/* Reads the brightness of a texture of 16 colors. Returns its place in films plus 1, or 0 for another kind of texture. */
static unsigned readFilm(int picture, const Entry *e, const uint8_t *payload) {
    const Load *t = &loads[e->load], *p = &loads[e->palette];
    const unsigned width = 1u << (e->key.form[1] >> 4 & 15), height = 1u << (e->key.form[1] >> 14 & 15);
    const unsigned line = (e->key.form[0] >> 9 & 511) * 8;
    uint8_t light[16];
    if ((e->key.form[0] >> 19 & 31) != 8 || width < 8 || width > FILM || height < 8 || height > FILM ||
        line != width / 2 || t->length < line * height || !p->texture || p->length < 32) return 0;
    for (int i = 0; i < 16; i++) {
        const unsigned c = (unsigned)payload[p->at + 2*i] << 8 | payload[p->at + 2*i + 1];
        light[i] = (uint8_t)(2 * (c >> 11) + 4 * (c >> 6 & 31) + (c >> 1 & 31));
    }
    films[picture].items = grow(films[picture].items, &films[picture].capacity, films[picture].count + 1, sizeof(*films[picture].items));
    uint8_t *to = films[picture].items[films[picture].count];
    for (unsigned y = 0; y < height; y++) {
        for (unsigned x = 0; x < width; x++) {
            const uint8_t two = payload[t->at + line*y + (x / 2 ^ (t->swapped && y & 1 ? 4 : 0))];
            to[FILM*y + x] = light[x & 1 ? two & 15 : two >> 4];
        }
    }
    return ++films[picture].count;
}

/* Whether the pattern of a film stays at its place from one picture to the next. The two pictures must fit clearly better
   at the same place than one texel beside it, and equally well on both sides. Without a difference beside it there is
   no pattern to see: two colors can have the same brightness. */
static int patternStays(const uint8_t *a, const uint8_t *b, const Entry *e) {
    const int width = 1 << (e->key.form[1] >> 4 & 15), height = 1 << (e->key.form[1] >> 14 & 15);
    unsigned sum[3][3] = {{0}}, beside = ~0u;
    for (int v = 0; v < 3; v++) {
        for (int u = 0; u < 3; u++) {
            for (int y = 1; y < height - 1; y++) {
                const uint8_t *p = a + FILM*y + 1, *q = b + FILM*(y + v - 1) + u;
                unsigned row = 0;
                for (int x = 0; x < width - 2; x++) row += (unsigned)distance(p[x] - q[x]);
                sum[v][u] += row;
            }
            if ((v != 1 || u != 1) && sum[v][u] < beside) beside = sum[v][u];
        }
    }
    return beside && 4*sum[1][1] <= 3*beside &&
           8*distance((int)sum[1][0] - (int)sum[1][2]) <= (int)(sum[1][0] + sum[1][2]) &&
           8*distance((int)sum[0][1] - (int)sum[2][1]) <= (int)(sum[0][1] + sum[2][1]);
}

/* The step since the picture before, or the reason to hold. */
static const char *stepOf(Entry *e, const Entry *old, int ticks) {
    e->ticks = ticks;
    if (e->mixed) return "two places";
    if (!old) return "new";
    if (old->mixed) return "two places before";
    for (int a = 0; a < 2; a++) {
        const int shift = a ? 0 : 12, period = periodOf(&e->key, a);
        int d = (int)(e->place >> shift & 4095) - (int)(old->place >> shift & 4095);
        if (period) {
            d %= period;
            if (2*d > period) d -= period;
            if (2*d < -period) d += period;
        }
        e->step[a] = d;
    }
    if (e->cut) return "cut";
    e->known = 1;
    if (!e->step[0] && !e->step[1]) return "still";
    if (ticks <= 0) return "time";
    for (int a = 0; a < 2; a++) {
        const int d = distance(e->step[a]), period = periodOf(&e->key, a);
        if (d > FASTEST * ticks) return "fast";
        if (period && 4*d >= period) return "period";
        if (d <= FREE) continue;
        if (!old->known || old->ticks <= 0) return "first";
        /* Within half of the speed. Both speeds are multiplied by the two times. */
        const int change = distance(e->step[a] * old->ticks - old->step[a] * ticks);
        if (2*change > d * old->ticks) return "unsteady";
    }
    return NULL;
}

/* Whether a draw of two cycles reads its second tile. Conker's eyes have a tile each, and the draw of the first eye names
   the tile of the second one without reading it. In the second cycle the two textures change their places: there the
   first texture is the second tile. */
static int readsSecond(uint32_t w0, uint32_t w1) {
    static const struct { uint8_t word, shift, bits; } fields[16] = {
        {0, 20, 4}, {1, 28, 4}, {0, 15, 5}, {1, 15, 3}, {0, 12, 3}, {1, 12, 3}, {0, 9, 3}, {1, 9, 3},
        {0, 5, 4}, {1, 24, 4}, {0, 0, 5}, {1, 6, 3}, {1, 21, 3}, {1, 3, 3}, {1, 18, 3}, {1, 0, 3}
    };
    for (int i = 0; i < 16; i++) {
        unsigned v = (fields[i].word ? w1 : w0) >> fields[i].shift & ((1u << fields[i].bits) - 1);
        if (fields[i].bits == 5 && (v == 8 || v == 9)) v -= 7; /* the alpha of a texture */
        if (v == (i < 8 ? 2 : 1)) return 1;
    }
    return 0;
}

typedef struct {
    uint32_t form[2], size, place; /* the last commands of the tile */
    int mark;     /* the G_SETTILESIZE of its place, or NONE */
    uint8_t fresh; /* not recorded for this matrix, texture and place */
} Tile;

void port_slidesTask(ConkerSideList *side, const uint32_t *words, unsigned commands, const uint8_t *payload,
                     unsigned bytes, const uint8_t *views, int now, int before, int logging) {
    Tile tiles[TILES] = {{{0}, 0, 0, 0, 0}};
    uint16_t memory[TMEM] = {0}, start[TMEM] = {0}; /* the load of each word, and where it starts */
    unsigned stack[DEPTH] = {0}, depth = 0; /* matrices plus 1 */
    unsigned matrix = 0, image = 0, place = 0, base = 0, count = 1, levels = 1, cycles = 0, lod = 0, colors = 0, on = 0, second = 1, slideCount = 0;
    uint32_t texture = 0, host = 0;
    side->slides = NULL;
    side->slideCount = 0;
    pictures[now].count = films[now].count = useCount = 0;
    loads = grow(loads, &loadCapacity, 1, sizeof(*loads));
    loads[0] = (Load){0};
    loadCount = 1;
    if (!places.count) return;
    results = grow(results, &resultCapacity, places.count, sizeof(*results));
    memset(results, 0, places.count * sizeof(*results));
    for (int t = 0; t < TILES; t++) tiles[t].mark = NONE;

    for (unsigned i = 0; i < commands; i++) {
        const uint32_t w0 = words[2*i], w1 = words[2*i+1];
        const unsigned op = w0 >> 24;
        int changed = 0;
        switch (op) {
        case G_MTX:
            while (matrix < side->matrixCount && side->matrices[matrix].command.index < i) matrix++;
            if (w0 & 4) break;
            if (!(w0 & 1) && depth + 1 < DEPTH) depth++;
            stack[depth] = matrix < side->matrixCount && side->matrices[matrix].command.index == i ? matrix + 1 : 0;
            changed = 1;
            break;
        case G_POPMTX:
            depth = w1 / 64 > depth ? 0 : depth - w1 / 64;
            changed = 1;
            break;
        case G_TEXTURE:
            on = w0 >> 1 & 127;
            base = w0 >> 8 & 7;
            levels = (w0 >> 11 & 7) + 1;
            break;
        case G_RDPSETOTHERMODE:
            cycles = w0 >> 20 & 3;
            lod = w0 >> 16 & 1;
            colors = (w0 >> 14 & 3) == 2;
            break;
        case G_SETCOMBINE:
            second = (unsigned)readsSecond(w0, w1);
            break;
        case G_SETTIMG:
            while (image < images.count && images.items[image].index < i) image++;
            host = image < images.count && images.items[image].index == i ? images.items[image].value : 0;
            texture = w1;
            break;
        case G_SETTILE: {
            Tile *t = &tiles[w1 >> 24 & 7];
            t->form[0] = w0;
            t->form[1] = w1 & 0xffffff;
            t->fresh = 1;
            break;
        }
        case G_SETTILESIZE: {
            Tile *t = &tiles[w1 >> 24 & 7];
            while (place < places.count && places.items[place].index < i) place++;
            t->mark = place < places.count && places.items[place].index == i ? (int)place : NONE;
            t->place = w0 & 0xffffff;
            t->size = w1 & 0xffffff;
            t->fresh = 1;
            break;
        }
        case G_LOADBLOCK: case G_LOADTLUT: case G_LOADTILE: {
            Tile *t = &tiles[w1 >> 24 & 7];
            const unsigned size = t->form[0] >> 19 & 3, at = t->form[0] & 511;
            unsigned length = op == G_LOADTLUT ? ((w1 >> 14 & 1023) + 1) * 2 : (((w1 >> 12 & 4095) + 1) << size) / 2, n;
            if (op == G_LOADTLUT) n = (w1 >> 14 & 1023) + 1;
            else if (op == G_LOADTILE) n = (t->form[0] >> 9 & 511) * (((w1 & 4095) - (w0 & 4095)) / 4 % 1024 + 1);
            else n = (length + 7) / 8;
            loads = grow(loads, &loadCapacity, loadCount + 1, sizeof(*loads));
            loads[loadCount] = (Load){op == G_LOADTILE ? 0 : textureOf(texture, host, length, payload, bytes),
                                      texture - PAYLOAD, length, op == G_LOADBLOCK && !(w1 & 4095)};
            for (unsigned k = at; k < TMEM && k < at + n; k++) {
                memory[k] = (uint16_t)loadCount;
                start[k] = (uint16_t)at;
            }
            loadCount++;
            t->mark = NONE; /* the load sets the place of its tile */
            changed = 1;
            break;
        }
        case G_TEXRECT: case G_TEXRECTFLIP:
            /* A rectangle keeps its texture, so its tiles hold. */
            for (unsigned k = 0; k < 2; k++) {
                const int m = tiles[((w1 >> 24) + k) & 7].mark;
                if (m >= 0 && (!k || lod || cycles == 1)) results[m].held = 1, results[m].why = "rectangle";
            }
            break;
        default:
            if (!((op >= G_TRI1 && op <= G_QUAD) || (op >= 16 && op < 32)) || !on) break;
            count = lod ? levels : cycles == 1 && second ? 2 : 1;
            for (unsigned k = 0; k < count; k++) {
                const unsigned n = (base + k) & 7;
                Tile *t = &tiles[n];
                if (!t->fresh || t->mark < 0) continue;
                t->fresh = 0;
                Result *r = &results[t->mark];
                const unsigned m = stack[depth], at = t->form[0] & 511;
                const uint64_t loaded = loads[memory[at]].texture;
                const ConkerGroup *g = m && side->groups ? &side->groups[m-1] : NULL;
                const int fixed = m && side->matrices[m-1].source == SIDE_IDENTITY;
                const uint32_t object = fixed ? (views[m-1] ? 0x80000000u | (views[m-1] & ~POINTS_CUT) : 0) : g ? g->id : 0;
                if (!loaded || !object) {
                    r->held = 1;
                    r->why = loaded ? "object" : "texture";
                    continue;
                }
                const Key key = {.image = mix(loaded, at - start[at]), .object = object, .pc = places.items[t->mark].value,
                                 .size = t->size, .form = {t->form[0], t->form[1]}, .tile = n};
                Entry *e = find(now, &key);
                if (!e) {
                    e = append(now, &key);
                    const unsigned palette = 256 + 16 * (t->form[1] >> 20 & 15);
                    e->place = t->place;
                    e->load = start[at] == at ? memory[at] : 0;
                    e->palette = colors && start[palette] == palette ? memory[palette] : 0;
                } else if (e->place != t->place) e->mixed = 1;
                /* A model takes a new id after a cut. */
                if (fixed && views[m-1] & POINTS_CUT) e->cut = 1;
                uses = grow(uses, &useCapacity, useCount + 1, sizeof(*uses));
                uses[useCount++] = (Use){(unsigned)t->mark, (unsigned)(e - pictures[now].entries)};
            }
            break;
        }
        for (int t = 0; changed && t < TILES; t++) tiles[t].fresh = 1;
    }

    unsigned done = 0; /* entries with a step */
    for (unsigned i = 0; i < useCount; i++) {
        Entry *e = &pictures[now].entries[uses[i].entry];
        static const char **reasons;
        static unsigned reasonCapacity;
        if (uses[i].entry >= done) { /* entries appear in the order of their first use */
            reasons = grow(reasons, &reasonCapacity, uses[i].entry + 1, sizeof(*reasons));
            const Entry *old = find(before, &e->key), *last = old;
            if (!old && findDraw(now, &e->key)) last = findDraw(before, &e->key);
            /* A film can show the same picture two times, and it stays a film. */
            if (last && (last->film || !old)) e->film = readFilm(now, e, payload);
            if (last && !old && (!last->film || !e->film ||
                                 !patternStays(films[before].items[last->film-1], films[now].items[e->film-1], e))) last = NULL;
            reasons[uses[i].entry] = stepOf(e, last, side->submission.ticks);
            done = uses[i].entry + 1;
        }
        Result *r = &results[uses[i].place];
        const char *why = reasons[uses[i].entry];
        if (why && strcmp(why, "still")) {
            r->held = 1;
            r->why = why;
        } else if (r->used && (r->step[0] != e->step[0] || r->step[1] != e->step[1])) {
            r->held = 1;
            r->why = "two steps";
        }
        r->used = 1;
        r->step[0] = e->step[0];
        r->step[1] = e->step[1];
    }
    for (unsigned i = 0; i < places.count; i++) {
        const Result *r = &results[i];
        if (logging && (r->used || r->held) && (r->held || r->step[0] || r->step[1]))
            port_log("slide task=%llu index=%u pc=%08x s=%d t=%d reason=%s", (unsigned long long)side->submission.number,
                     places.items[i].index, places.items[i].value, r->step[0], r->step[1], r->held ? r->why : "match");
        if (r->held || !r->used || (!r->step[0] && !r->step[1])) continue;
        slides = grow(slides, &slideCapacity, slideCount + 1, sizeof(*slides));
        slides[slideCount++] = (ConkerSlide){.index = places.items[i].index, .step = {(int16_t)r->step[0], (int16_t)r->step[1]}};
    }
    side->slides = slideCount ? slides : NULL;
    side->slideCount = slideCount;
}
