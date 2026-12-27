/* ADR 0023, smooth corner points (see play_points.h). The game's memory is only read. */
#include <ultra64.h>
#include <string.h>
#include "conker/actor.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/particle.h"
#include "conker/rope.h"
#include "play_groups.h"
#include "play_points.h"
#include "play_sprites.h"
#include "port/host.h"

/* rope_drawEffect draws 10 points as a strip: one pair of corners a point, one load of two pairs a segment. */
enum { PAIRS = 10, ROPE_LOADS = PAIRS - 1, ACTORS = 26, PAYLOAD = 0x500000 };

typedef struct { u32 pc, w0, operand, index; unsigned matrices, seen; } Load;
typedef struct { int actor, bone; float offset[3]; } Tie;
/* A trail is a ring of points, drawn from the newest to the oldest: one row of 2 or 3 corners a point, one load of two
   rows a segment. With head there is one more row before them, at the live end of the trail. */
typedef struct { int width, count, start, slots, head; } Ring;
typedef struct {
    uint64_t lifetime;
    int view, rope, fromEnd; /* fromEnd: the first point is the end of the rope, not its start */
    Tie ties[2];             /* of the first and the last point of a rope, actor -1 without one */
    Ring ring;               /* of a trail, width 0 without one */
    unsigned first, count;   /* loads */
} Drawn;
typedef struct {
    uint64_t lifetime;
    int view, fromEnd;
    Ring ring;
    unsigned first, count; /* corners, POINT_CORNERS a load */
    unsigned next;         /* 1 + the next object with the same hash */
} Placed;
typedef float Corner[3];

/* The objects that the game drew into each of its two display lists, and those of the last two pictures. */
static struct { Drawn *objects; Load *loads; unsigned count, capacity, loadCount, loadCapacity; int sent; } drawn[2];
static struct { Placed *objects; Corner *corners; unsigned *table, count, capacity, cornerCapacity, size; } pictures[2];
static ConkerPoints *points;
static ConkerPointStrip *strips;
static unsigned pointCount, pointCapacity, stripCapacity;

static u32 word(const void *p) {
    return (u32)(uintptr_t)p;
}

static void *grow(void *p, unsigned *capacity, unsigned needed, size_t size) {
    if (needed <= *capacity) return p;
    *capacity = needed < 32 ? 64 : 2 * needed;
    return host_bufResize(p, *capacity * size);
}

static void clear(int slot) {
    drawn[slot].count = drawn[slot].loadCount = 0;
}

void port_pointsStart(void) {
    pictures[0].count = pictures[1].count = 0;
    clear(0);
    clear(1);
}

static double distance2(const float a[3], const float b[3]) {
    double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x*x + y*y + z*z;
}

static Tie tie(const RopeAnchor *anchor) {
    Tie t = {.actor = -1, .bone = anchor->bone, .offset = {anchor->offset.x, anchor->offset.y, anchor->offset.z}};
    u32 at = word(anchor->target) - word(movement_obj);
    if (at < ACTORS * sizeof(Actor) && !(at % sizeof(Actor)) && anchor->target->unique_id == anchor->targetId)
        t.actor = (int)(at / sizeof(Actor));
    return t;
}

/* Records the vertex loads that an object wrote from gfx to end, all below the identity matrix. */
static Drawn *record(const void *object, const Gfx *gfx, const Gfx *end, int view) {
    unsigned b = gDrawBufferIndex, n = 0;
    if (!port_groupsActive() || b > 1 || end <= gfx) return NULL;
    if (drawn[b].sent) {
        drawn[b].sent = 0;
        clear(b);
    }
    Drawn d = {.lifetime = port_sideLifetime(object), .view = view, .ties = {{.actor = -1}, {.actor = -1}}};
    if (!d.lifetime) return NULL;
    /* The game rewound the list, so the later commands are gone. The loads stay in the order of their addresses. */
    while (drawn[b].count && drawn[b].loads[drawn[b].loadCount - 1].pc >= word(gfx))
        drawn[b].loadCount = drawn[b].objects[--drawn[b].count].first;
    d.first = drawn[b].loadCount;
    for (const Gfx *g = gfx; g < end; g++) {
        if (g->words.w0 >> 24 != G_VTX) continue;
        if ((g->words.w0 >> 12 & 255) > POINT_CORNERS) return NULL;
        drawn[b].loads = grow(drawn[b].loads, &drawn[b].loadCapacity, d.first + n + 1, sizeof(Load));
        drawn[b].loads[d.first + n++] = (Load){.pc = word(g), .w0 = g->words.w0, .operand = g->words.w1};
    }
    if (!n) return NULL;
    d.count = n;
    drawn[b].loadCount += n;
    drawn[b].objects = grow(drawn[b].objects, &drawn[b].capacity, drawn[b].count + 1, sizeof(Drawn));
    drawn[b].objects[drawn[b].count] = d;
    return &drawn[b].objects[drawn[b].count++];
}

Gfx *__real_rope_drawEffect(Gfx *, HoltenRopeEffect *, s16);
Gfx *__wrap_rope_drawEffect(Gfx *gfx, HoltenRopeEffect *rope, s16 view) {
    Gfx *end = __real_rope_drawEffect(gfx, rope, view);
    Drawn *r = record(rope, gfx, end, view);
    if (!r) return end;
    if (r->count != ROPE_LOADS) {
        r->lifetime = 0;
        return end;
    }
    r->rope = 1;
    /* The straight form lays the points from the start of the rope, the ellipse lays them from its end. */
    const float first[3] = {rope->points[0].pos.x, rope->points[0].pos.y, rope->points[0].pos.z};
    const float ends[2][3] = {{rope->start.x, rope->start.y, rope->start.z}, {rope->end.x, rope->end.y, rope->end.z}};
    r->fromEnd = distance2(first, ends[1]) < distance2(first, ends[0]);
    if (rope->startCallback == 1 && rope->endCallback == 1) { /* rope_tiedRopeEndpoint */
        RopeTieLink link;
        memcpy(&link, &((const TiedRope *)rope)->link, sizeof(link));
        r->ties[r->fromEnd] = tie(&link.start);
        r->ties[!r->fromEnd] = tie(&link.end);
    }
    return end;
}

/* The straight line between two points on one bone of the raptor: the last two corners are its start. */
Gfx *__real_rope_drawLine(Gfx *, RopeLine *, s16);
Gfx *__wrap_rope_drawLine(Gfx *gfx, RopeLine *self, s16 view) {
    Gfx *end = __real_rope_drawLine(gfx, self, view);
    Drawn *r = record(self, gfx, end, view);
    if (!r) return end;
    r->rope = 1;
    RopeAnchor anchor = self->line.anchor;
    r->ties[1] = tie(&anchor);
    anchor.offset = self->line.endOffset;
    r->ties[0] = tie(&anchor);
    return end;
}

/* Objects of one small polygon. The CPU places its corners in world space for each picture. */
void port_pointsQuadFx(const void *fx, const Gfx *gfx, const Gfx *end, int view) {
    record(fx, gfx, end, view);
}
#define DRAW(function, Type, View) \
    Gfx *__real_##function(Gfx *, Type *, View); \
    Gfx *__wrap_##function(Gfx *gfx, Type *object, View view) { \
        Gfx *end = __real_##function(gfx, object, view); \
        record(object, gfx, end, view); \
        return end; \
    }
DRAW(particle_drawQuadParticle, DefParticleHead, s16)
DRAW(particle_drawQuadSprite, QuadSprite, s16)
DRAW(particle_drawStreakParticle, StreakParticle, s16)
DRAW(effect_drawQuadEffect, QuadEffect, s32)
DRAW(beam_drawTracer, Tracer, s16)

void *__real_effect_drawEffectObj(void *, EffectObj *, s16);
void *__wrap_effect_drawEffectObj(void *gfx, EffectObj *obj, s16 view) {
    void *end = __real_effect_drawEffectObj(gfx, obj, view);
    const EffectObjHead *h = &obj->head;
    /* gEffectObjDrawFuncs: motion, surface, falling, ribbon, follow, character and anchored trails. */
    enum { RINGS = 1 << 1 | 1 << 5 | 1 << 8 | 1 << 10 | 1 << 11 | 1 << 13 | 1 << 16 };
    if (h->drawKind > 31 || !(RINGS >> h->drawKind & 1)) return end;
    Drawn *r = record(obj, gfx, end, view);
    if (!r) return end;
    r->ring = (Ring){.width = h->drawKind == 5 || h->drawKind == 13 ? 3 : 2, .count = h->count, .start = h->start,
                     .slots = h->tmpl.itemCount, .head = (int)r->count + 1 - h->count};
    if (h->count < 1 || h->tmpl.itemCount < h->count || (r->ring.head != 0 && r->ring.head != 1)) r->lifetime = 0;
    return end;
}

/* The next draw into this display list starts a new picture. */
void port_pointsSent(int slot) {
    if (slot < 0 || slot > 1) return;
    if (drawn[slot].sent) clear(slot); /* a list without an object */
    drawn[slot].sent = 1;
}

/* A rewound display list leaves records of commands that no longer exist. Only an equal command counts. */
void port_pointsVertex(int slot, uint32_t index, uint32_t pc, uint32_t w0, uint32_t operand, unsigned matrices) {
    if (slot < 0 || slot > 1) return;
    unsigned low = 0, high = drawn[slot].loadCount;
    while (low < high) {
        unsigned middle = (low + high) / 2;
        if (drawn[slot].loads[middle].pc < pc) low = middle + 1;
        else high = middle;
    }
    Load *l = &drawn[slot].loads[low];
    if (low == drawn[slot].loadCount || l->pc != pc || l->w0 != w0 || l->operand != operand) return;
    l->index = index;
    l->matrices = matrices;
    l->seen++;
}

/* The last matrix pop before a command. The commands of the objects come in rising order. */
static struct { const uint32_t *words; unsigned at, pop; } scan;
static unsigned popBefore(const uint32_t *words, unsigned index) {
    if (scan.words != words || index < scan.at) {
        scan.words = words;
        scan.at = scan.pop = 0;
    }
    for (; scan.at < index; scan.at++)
        if (words[2*scan.at] >> 24 == 0xd8) scan.pop = scan.at + 1;
    return scan.pop;
}

/* The corners of an object in this picture's packet, or the reason why they are not known. */
static const char *place(const Drawn *d, const Load *loads, const uint32_t *words, unsigned commands,
                         const uint8_t *payload, unsigned bytes, const uint8_t *views, const ConkerSideList *side,
                         Corner *out) {
    const unsigned m = loads[0].matrices;
    if (!d->lifetime) return "shape";
    if (!m || m > side->matrixCount) return "matrix";
    for (unsigned i = 0; i < d->count; i++) {
        const Load *l = &loads[i];
        if (l->seen != 1 || l->index >= commands || words[2*l->index] != l->w0 ||
            (i && l->index <= loads[i-1].index)) return "rewound";
        if (l->matrices != m) return "matrix";
        const unsigned at = words[2*l->index+1] - PAYLOAD, corners = l->w0 >> 12 & 255;
        if (bytes < 16*corners || at > bytes - 16*corners) return "address";
        for (unsigned k = 0; k < POINT_CORNERS; k++) {
            float *corner = out[POINT_CORNERS*i + k];
            const uint8_t *p = payload + at + 16*k;
            for (int a = 0; a < 3; a++) corner[a] = k < corners ? (int16_t)(p[2*a] << 8 | p[2*a+1]) : 0;
        }
        /* Two loads of a rope or a trail share the row between their segments. */
        const unsigned width = d->rope ? 2 : (unsigned)d->ring.width, at0 = POINT_CORNERS*i;
        if (width && (corners != 2*width ||
                      (i && memcmp(out[at0], out[at0 - POINT_CORNERS + width], width * sizeof(Corner))))) return "strip";
    }
    if ((views[m - 1] & ~POINTS_CUT) != d->view + 1) return "view";
    /* A pop would bring back a matrix that is not the identity. */
    if (popBefore(words, loads[d->count-1].index) > side->matrices[m-1].command.index) return "matrix";
    return NULL;
}

/* The matrix of this picture that draws the bone, in the same view. */
static ConkerPointTie bone(const Tie *t, int view, const ConkerSideList *side, const uint32_t *words, unsigned commands) {
    ConkerPointTie out = {.id = 0, .offset = {t->offset[0], t->offset[1], t->offset[2]}};
    if (t->actor < 0) return out;
    for (unsigned i = 0; i < side->matrixCount; i++) {
        const ConkerMatrix *m = &side->matrices[i];
        const ConkerGroup *g = &side->groups[i];
        if (m->source != SIDE_ACTOR || m->reason != SIDE_RESOLVED || m->bone != t->bone || m->command.view != view ||
            (unsigned)m->range >= side->rangeCount || side->ranges[m->range].owner != t->actor || !g->id ||
            m->command.index >= commands || !(words[2*m->command.index] & 2)) continue;
        out.id = g->id;
        out.held = g->previous == UINT32_MAX && !g->posed;
        break;
    }
    return out;
}

static unsigned hash(uint64_t lifetime, int view, unsigned size) {
    return (unsigned)((lifetime * 4 + (unsigned)view) * 0x9e3779b97f4a7c15u >> 40) & (size - 1);
}

static const Placed *find(int picture, uint64_t lifetime, int view) {
    if (!pictures[picture].count) return NULL;
    for (unsigned n = pictures[picture].table[hash(lifetime, view, pictures[picture].size)]; n;) {
        const Placed *p = &pictures[picture].objects[n - 1];
        if (p->lifetime == lifetime && p->view == view) return p;
        n = p->next;
    }
    return NULL;
}

/* A quad that turns by more than 45 degrees gets smaller on the lines between its corners, and a side that changes its
   direction folds it. Such a quad keeps its shape and moves with its centre. */
static int turned(Corner *now, Corner *old, unsigned corners) {
    for (unsigned k = 1; k < corners; k += corners - 2) {
        double dot = 0, a = 0, b = 0;
        for (int x = 0; x < 3; x++) {
            const double p = now[k][x] - now[0][x], q = old[k][x] - old[0][x];
            dot += p*q;
            a += p*p;
            b += q*q;
        }
        if (dot < 0 || 2*dot*dot < a*b) return 1;
        if (corners < 3) break;
    }
    return 0;
}

/* The corners of a row: the first row is in the first load, each other row is the second row of a load. */
static Corner *row(Corner *corners, int width, int n) {
    return corners + (n ? POINT_CORNERS * (n - 1) + width : 0);
}

/* The previous corners of each row of a trail. A point keeps its slot in the ring, so the start and the count tell how
   many points are new. A new point comes out of the old first row. */
static const char *moveTrail(const Placed *now, const Placed *old, Corner *to, Corner *from, double dt) {
    const Ring *a = &now->ring, *b = &old->ring;
    const int width = a->width, rows = a->count + a->head;
    if (width != b->width || a->slots != b->slots || a->head != b->head) return "form";
    const int added = a->count - b->count + (a->start - b->start + a->slots) % a->slots;
    int kept = 0, still = 1;
    for (int n = 0; n < rows; n++) {
        int m = n < a->head ? n : n - added;
        if (n >= a->head) {
            if (m >= b->count + b->head) return "form";
            if (m >= b->head) kept++;
            else m = 0;
        }
        Corner *p = row(to, width, n), *q = row(from, width, m);
        double turn = 0;
        float shift[3], start[3][3];
        for (int x = 0; x < 3; x++) {
            turn += (double)(p[width-1][x] - p[0][x]) * (q[width-1][x] - q[0][x]);
            shift[x] = (p[0][x] + p[width-1][x] - q[0][x] - q[width-1][x]) / 2;
        }
        for (int k = 0; k < width; k++) {
            /* The sides change places when the camera passes the trail. Then the row moves with its centre. */
            for (int x = 0; x < 3; x++) start[k][x] = turn < 0 ? p[k][x] - shift[x] : q[k][x];
            const double moved = distance2(p[k], start[k]);
            if (!(moved <= 64*64*dt*dt)) return "jump";
            if (moved) still = 0;
            if (n) memcpy(points[pointCount + n - 1].from[width + k], start[k], sizeof(Corner));
            if (n < rows - 1) memcpy(points[pointCount + n].from[k], start[k], sizeof(Corner));
        }
    }
    return !kept ? "new" : still ? "still" : NULL;
}

/* Fills from with the previous corners, or gives the reason why the object holds. */
static const char *move(const Drawn *d, const Load *loads, const Placed *now, const Placed *old, int picture, int before,
                        double dt) {
    if (!old) return "new";
    if (now->fromEnd != old->fromEnd || (now->count != old->count && !d->ring.width)) return "form";
    Corner *to = pictures[picture].corners + now->first, *from = pictures[before].corners + old->first;
    if (d->ring.width) return moveTrail(now, old, to, from, dt);
    int still = !d->rope;
    for (unsigned i = 0; i < now->count; i += POINT_CORNERS) {
        const unsigned corners = loads[i / POINT_CORNERS].w0 >> 12 & 255;
        const int centre = !d->rope && turned(to + i, from + i, corners);
        float shift[3] = {0};
        for (unsigned k = 0; k < corners; k++)
            for (int a = 0; a < 3; a++) shift[a] += (to[i+k][a] - from[i+k][a]) / corners;
        for (unsigned k = 0; k < corners; k++) {
            float *corner = points[pointCount + i / POINT_CORNERS].from[k];
            for (int a = 0; a < 3; a++) corner[a] = centre ? to[i+k][a] - shift[a] : from[i+k][a];
            /* The limit of the models (play_groups.c). */
            const double moved = distance2(to[i+k], corner);
            if (!(moved <= 64*64*dt*dt)) return "jump";
            if (moved) still = 0;
        }
    }
    return still ? "still" : NULL;
}

void port_pointsTask(ConkerSideList *side, const uint32_t *words, unsigned commands, const uint8_t *payload,
                     unsigned bytes, const uint8_t *views, int now, int before, int logging) {
    int slot = side->submission.slot;
    unsigned count = slot >= 0 && slot < 2 ? drawn[slot].count : 0, stripCount = 0, corners = 0;
    pictures[now].count = pointCount = 0;
    scan.words = NULL;
    if (count) {
        pictures[now].objects = grow(pictures[now].objects, &pictures[now].capacity, count, sizeof(Placed));
        pictures[now].corners = grow(pictures[now].corners, &pictures[now].cornerCapacity,
                                     drawn[slot].loadCount * POINT_CORNERS, sizeof(Corner));
        points = grow(points, &pointCapacity, drawn[slot].loadCount, sizeof(*points));
        strips = grow(strips, &stripCapacity, count, sizeof(*strips));
        if (pictures[now].size < 2 * count) {
            for (pictures[now].size = 64; pictures[now].size < 2 * count;) pictures[now].size *= 2;
            pictures[now].table = host_bufResize(pictures[now].table, pictures[now].size * sizeof(unsigned));
        }
        memset(pictures[now].table, 0, pictures[now].size * sizeof(unsigned));
    }
    for (unsigned i = 0; i < count; i++) {
        const Drawn *d = &drawn[slot].objects[i];
        const Load *loads = &drawn[slot].loads[d->first];
        Placed p = {.lifetime = d->lifetime, .view = d->view, .fromEnd = d->fromEnd, .ring = d->ring, .first = corners,
                    .count = d->count * POINT_CORNERS};
        const char *why = place(d, loads, words, commands, payload, bytes, views, side, pictures[now].corners + corners);
        if (!why && find(now, d->lifetime, d->view)) why = "duplicate";
        const Placed *old = why ? NULL : find(before, d->lifetime, d->view);
        if (!why) {
            unsigned *head = &pictures[now].table[hash(d->lifetime, d->view, pictures[now].size)];
            p.next = *head;
            pictures[now].objects[pictures[now].count] = p;
            *head = ++pictures[now].count;
            corners += p.count;
        }
        /* After a cut the object is recorded, so that it moves again with the next picture, as a model does. */
        if (!why && views[loads[0].matrices - 1] & POINTS_CUT) why = "cut";
        if (!why) why = move(d, loads, &p, old, now, before, side->submission.ticks);
        /* The list of the renderer is in command order. The game draws the objects in that order. */
        if (!why && pointCount && points[pointCount - 1].index >= loads[0].index) why = "order";
        if (logging) port_log("points task=%llu object=%llu kind=%s view=%d index=%u reason=%s",
                              (unsigned long long)side->submission.number, (unsigned long long)d->lifetime,
                              d->rope ? "rope" : d->ring.width ? "trail" : "quad", d->view, loads[0].index, why ? why : "match");
        if (why) continue;
        for (unsigned j = 0; j < d->count; j++) {
            ConkerPoints *out = &points[pointCount + j];
            out->index = loads[j].index;
            out->strip = d->rope ? stripCount : POINTS_FREE;
            out->count = loads[j].w0 >> 12 & 255;
            for (unsigned k = 0; k < POINT_CORNERS; k++) out->along[k] = d->rope ? (float)(j + k / 2) / d->count : 0;
        }
        pointCount += d->count;
        if (!d->rope) continue;
        ConkerPointStrip *s = &strips[stripCount++];
        for (int e = 0; e < 2; e++) {
            const unsigned c = e ? p.count - POINT_CORNERS + 2 : 0;
            Corner *to = pictures[now].corners + p.first + c, *from = pictures[before].corners + old->first + c;
            s->ties[e] = bone(&d->ties[e], d->view, side, words, commands);
            for (int a = 0; a < 3; a++) s->ties[e].step[a] = (to[0][a] + to[1][a] - from[0][a] - from[1][a]) / 2;
        }
    }
    side->points = pointCount ? points : NULL;
    side->pointCount = pointCount;
    side->pointStrips = stripCount ? strips : NULL;
    side->pointStripCount = stripCount;
}
