/* GPU-free tests of the ropes and quads in in-between pictures (src/play/play_points.c). */
#include <ultra64.h>
#include <string.h>
#include "conker/actor.h"
#include "conker/boot.h"
#include "conker/camera.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/particle.h"
#include "conker/rope.h"
#include "conker/sched.h"
#include "conker/view.h"
#include "../src/play/play_groups.h"
#include "../src/play/play_points.h"
#include "port/host.h"
#include "port/memory.h"

#define EXPECT(expr) do { if (!(expr)) port_fatal("points line %d: %s", __LINE__, #expr); } while (0)
enum { TARGET = 0x100000, PAYLOAD = 0x500000, MATRICES = 10, COMMANDS = 512, QUADS = 60 };

static Vtx corners[2][20];
static Gfx list[2][COMMANDS];
static ConkerSideList side;
static ConkerRange ranges[MATRICES];
static ConkerMatrix matrices[MATRICES];
static unsigned words[2 * (COMMANDS + 8)];
static unsigned char payload[0x4000];
static unsigned commands, bytes;
static uint64_t number;
static TiedRope *rope;
static RopeLine *line;
static float lineX;
/* The next picture: its views, the time since the last one, the first view that draws the quads. */
static int views = 1, ticks = 2, quadView, empty;
static float cameraX[2];
static uint64_t actorLife = 13;
static unsigned actorMatrix[2]; /* of each view */

/* As rope_drawLine: the end of the line, then its start. */
Gfx *fixture_rope_drawLine(Gfx *gfx, RopeLine *self, s16 view) {
    static Vtx v[2][4];
    (void)self, (void)view;
    Vtx *out = v[gDrawBufferIndex];
    for (int k = 0; k < 4; k++) {
        out[k].v.ob[0] = lineX + (k < 2 ? 40 : 0);
        out[k].v.ob[1] = k == 0 || k == 3 ? 2 : -2;
    }
    gSPVertex(gfx++, (u32)(uintptr_t)out, 4, 0);
    gSP2Triangles(gfx++, 0, 1, 2, 0, 0, 2, 3, 0);
    return gfx;
}
static Vtx quadCorners[2][QUADS][4], secondCorners[2][QUADS][4];
static DefParticleHead *quads[QUADS];
static float shapes[QUADS][4][3];
static unsigned quadCount, quadLoad = 4;

/* As particle_drawQuadParticle: four corners in world space, then two triangles. A quad faces the camera of its view, so
   the second view has corners of its own. */
Gfx *fixture_particle_drawQuadParticle(Gfx *gfx, DefParticleHead *particle, s16 view) {
    static Vtx (*const all[2][2])[4] = {{quadCorners[0], quadCorners[1]}, {secondCorners[0], secondCorners[1]}};
    unsigned n = 0;
    while (quads[n] != particle) n++;
    Vtx *v = all[view][gDrawBufferIndex][n];
    for (int k = 0; k < 4; k++)
        for (int a = 0; a < 3; a++) v[k].v.ob[a] = shapes[n][k][a] + (a ? 0 : 1000 * view);
    gSPVertex(gfx++, (u32)(uintptr_t)v, quadLoad, 0);
    gSP2Triangles(gfx++, 0, 1, 2, 0, 0, 2, 3, 0);
    return gfx;
}
/* A trail of `width` corners a row: each point of the ring from the newest to the oldest, before them the live end. */
static EffectObj *trail;
static float trailX[8], trailHead, trailSide;
static int trailWidth(void) { /* surface and character trails have a middle corner */
    return trail->head.drawKind == 5 || trail->head.drawKind == 13 ? 3 : 2;
}
void *fixture_effect_drawEffectObj(void *list_, EffectObj *obj, s16 view) {
    static Vtx v[2][9][3];
    (void)view;
    Gfx *gfx = list_;
    const EffectObjHead *h = &obj->head;
    const int width = trailWidth(), live = h->tmpl.flags >> 1 & 1;
    Vtx *out = &v[gDrawBufferIndex][0][0];
    for (int n = 0; n < h->count + live; n++) {
        const int i = (h->end - 1 - (n - live) + 2 * h->tmpl.itemCount) % h->tmpl.itemCount;
        for (int k = 0; k < width; k++, out++) {
            out->v.ob[0] = n < live ? trailHead : trailX[i];
            out->v.ob[1] = trailSide * (1 - 2.0f * k / (width - 1));
        }
        if (!n) continue;
        gSPVertex(gfx++, (u32)(uintptr_t)(out - 2 * width), 2 * width, 0);
        gSP1Triangle(gfx++, 0, 1, 2, 0);
    }
    return gfx;
}

#define NOT_DRAWN(function, Type, View) \
    Gfx *fixture_##function(Gfx *gfx, Type *object, View view) { \
        (void)object, (void)view; \
        return gfx; \
    }
NOT_DRAWN(particle_drawQuadSprite, QuadSprite, s16)
NOT_DRAWN(particle_drawStreakParticle, StreakParticle, s16)
NOT_DRAWN(effect_drawQuadEffect, QuadEffect, s32)
NOT_DRAWN(beam_drawTracer, Tracer, s16)

static void quad(unsigned n, float x, float y, float width, float height) {
    const float corner[4][3] = {{x - width, y - height, n}, {x + width, y - height, n},
                                {x + width, y + height, n}, {x - width, y + height, n}};
    memcpy(shapes[n], corner, sizeof(corner));
}

/* As the end of rope_drawEffect: a pair of corners a point, a load of two pairs a segment. */
Gfx *fixture_rope_drawEffect(Gfx *gfx, HoltenRopeEffect *r, s16 view) {
    (void)view;
    Vtx *v = corners[gDrawBufferIndex];
    for (int i = 0; i < 20; i++) {
        v[i].v.ob[0] = r->points[i / 2].pos.x + (i & 1 ? -5 : 5);
        v[i].v.ob[1] = r->points[i / 2].pos.y;
        v[i].v.ob[2] = r->points[i / 2].pos.z;
    }
    for (int i = 0; i < 9; i++) {
        gSPVertex(gfx++, (u32)(uintptr_t)(v + 2 * i), 4, 0);
        gSP1Triangle(gfx++, 0, 1, 2, 0);
        gSP1Triangle(gfx++, 1, 3, 2, 0);
    }
    return gfx;
}

static void hang(float x, float y) {
    for (int i = 0; i < 10; i++) rope->effect.points[i].pos = (Vec3f){x + 10 * i, y, 0};
    rope->effect.start = rope->effect.points[0].pos;
    rope->effect.end = rope->effect.points[9].pos;
}

static void half(unsigned at, int value) {
    payload[at] = value >> 8;
    payload[at + 1] = value;
}

static void matrix(ConkerSource source, ConkerReason reason, unsigned flags, int x, int view) {
    unsigned i = side.matrixCount++;
    ranges[i] = (ConkerRange){.source = source, .count = 26,
                              .lifetime = source == SIDE_IDENTITY ? 0 : source == SIDE_ACTOR ? actorLife : 13,
                              .owner = source == SIDE_PROJECTION || source == SIDE_VIEW ? view : 0};
    matrices[i] = (ConkerMatrix){.command = {commands, 0, view}, .range = (int)i, .source = source, .reason = reason,
                                 .bone = source == SIDE_ACTOR ? 5 : 0, .part = 1};
    words[2 * commands] = 0xda380000 | flags;
    words[2 * commands++ + 1] = PAYLOAD + bytes;
    for (int k = 0; k < 4; k++) half(bytes + 10 * k, 1);
    half(bytes + 24, x);
    bytes += 64;
    side.rangeCount = i + 1;
}

/* One picture as the game thread and the walker make it. A change edits the lists between them. */
enum { NOTHING, REWIND, POP, SCREEN, SPLIT, OFFSCREEN, STRIP, TWICE, AGAIN, OTHER, ORDER, SHORT, REWOUND };
enum { ROPE = 27 }; /* commands of the rope */

/* The commands from first to end, as the walker sees them. The vertices go to the payload. */
static void walk(int b, const Gfx *first, const Gfx *end, int change) {
    for (const Gfx *g = first; g < end; g++) {
        unsigned w0 = g->words.w0, w1 = g->words.w1;
        if (change == SPLIT && g == list[b] + 12) matrix(SIDE_IDENTITY, SIDE_FIXED, 3, 0, 0);
        words[2 * commands] = w0;
        words[2 * commands + 1] = w1;
        if (w0 >> 24 == G_VTX) {
            port_pointsVertex(b, commands, (u32)(uintptr_t)g, w0, w1, side.matrixCount);
            const Vtx *v = port_hostPtr(w1);
            words[2 * commands + 1] = PAYLOAD + bytes;
            for (unsigned k = 0; k < (w0 >> 12 & 255); k++, bytes += 16)
                for (int a = 0; a < 3; a++) half(bytes + 2 * a, v[k].v.ob[a]);
        }
        commands++;
    }
}

static Gfx *drawQuads(Gfx *end, int view) {
    extern Gfx *__wrap_particle_drawQuadParticle(Gfx *, DefParticleHead *, s16);
    for (unsigned i = 0; i < quadCount; i++) end = __wrap_particle_drawQuadParticle(end, quads[i], view);
    return end;
}

static void picture(int change) {
    static Vtx other[4];
    int b = number & 1;
    memset(payload, 0, sizeof(payload));
    side = (ConkerSideList){.submission = {.number = ++number, .slot = b, .buffer = b, .swap = 1, .levelSerial = 1, .ticks = ticks},
                            .matrices = matrices, .ranges = ranges};
    /* The cameras move with each picture. The corners are in world space, so their old places stay the same. */
    for (int v = 0; v < views; v++) {
        const float x = cameraX[v] += 7;
        side.submission.cameras[v] = (ConkerCamera){.valid = 1, .target = -1, .eye = {x, 0, v}, .lookAt = {x, 0, v + 1}, .fovX = 60};
        side.submission.players[v] = v;
    }
    side.submission.layout = views - 1;
    side.submission.actors[0].lifetime = actorLife;
    commands = bytes = 0;
    gDrawBufferIndex = b;
    extern Gfx *__wrap_rope_drawEffect(Gfx *, HoltenRopeEffect *, s16);
    extern Gfx *__wrap_rope_drawLine(Gfx *, RopeLine *, s16);
    extern void *__wrap_effect_drawEffectObj(void *, EffectObj *, s16);
    Gfx *ends[3] = {list[b]};
    if (change == REWOUND) drawQuads(list[b] + ROPE, 0); /* the game rewinds its list and draws again */
    for (int v = 0; v < views; v++) {
        Gfx *end = ends[v];
        if (!empty) end = __wrap_rope_drawEffect(end, &rope->effect, v);
        if (line) end = __wrap_rope_drawLine(end, line, v);
        if (trail) end = __wrap_effect_drawEffectObj(end, trail, v);
        end = drawQuads(end, quadView + v);
        if (change == AGAIN) end = drawQuads(end, v);
        ends[v + 1] = end;
    }
    port_pointsSent(b);
    if (change == REWIND) gSP1Triangle(list[b] + 3, 0, 1, 2, 0); /* another object used the place */
    if (change == OTHER) {
        for (int k = 0; k < 4; k++) other[k] = quadCorners[b][0][k], other[k].v.ob[0]++;
        gSPVertex(list[b] + ROPE, (u32)(uintptr_t)other, 4, 0);
    }
    for (int v = 0; v < views; v++) {
        words[2 * commands] = 0xff000000;
        words[2 * commands++ + 1] = TARGET;
        matrix(SIDE_PROJECTION, SIDE_RESOLVED, 7, 0, v);
        if (change != SCREEN) matrix(SIDE_VIEW, SIDE_RESOLVED, 5, -(int)cameraX[v], v);
        actorMatrix[v] = side.matrixCount;
        matrix(SIDE_ACTOR, SIDE_RESOLVED, 3, 10 * (int)number, v);
        if (change == OFFSCREEN) {
            words[2 * commands] = 0xff000000;
            words[2 * commands++ + 1] = 2 * TARGET;
        }
        matrix(SIDE_IDENTITY, SIDE_FIXED, 3, 0, v);
        if (change == POP) {
            words[2 * commands] = 0xd8000000;
            words[2 * commands++ + 1] = 64;
        }
        if (change == ORDER) { /* a list that calls the quads before the rope */
            walk(b, list[b] + ROPE, ends[1], change);
            walk(b, list[b], list[b] + ROPE, change);
        } else walk(b, ends[v], ends[v + 1], change);
        if (change == TWICE) walk(b, ends[v], ends[v + 1], change);
    }
    if (change == STRIP) { /* the second segment does not begin where the first one ends */
        unsigned loads = 0, i = 0;
        for (; loads < 2; i++) loads += words[2 * i] >> 24 == G_VTX;
        half(words[2 * i - 1] - PAYLOAD + 2, 50);
    }
    EXPECT(bytes <= sizeof(payload) && commands <= COMMANDS + 8 && side.matrixCount <= MATRICES);
    EXPECT(ends[views] <= list[b] + COMMANDS);
    port_groupsTask(&side, words, commands, payload, bytes - (change == SHORT ? 16 : 0), TARGET, 0);
    port_groupsShown(TARGET, 0, 1, 0);
}

static TiedRope *newRope(void) {
    TiedRope *r = allocate_memory(sizeof(*r), 1, 2, 0);
    memset(r, 0, sizeof(*r));
    r->effect.startCallback = r->effect.endCallback = 1;
    r->link.start = (RopeAnchor){.target = &movement_obj[0], .bone = 5, .offset = {3, 4, 5}};
    r->link.end = (RopeAnchor){.target = &movement_obj[1], .bone = 2};
    return r;
}

static const ConkerPoints *quadPoints(unsigned n) {
    for (unsigned i = 0; i < side.pointCount; i++)
        if (side.points[i].strip == POINTS_FREE && side.points[i].from[0][2] == n) return &side.points[i];
    return NULL;
}

/* The straight line of the reins: both ends on bone 5, the end first. */
static void testLine(void) {
    line = allocate_memory(sizeof(*line), 1, 2, 0);
    memset(line, 0, sizeof(*line));
    line->line.anchor = (RopeAnchor){.target = &movement_obj[0], .targetId = 7, .bone = 5, .offset = {1, 2, 3}};
    line->line.endOffset = (Vec3f){6, 5, 4};
    lineX = 50;
    picture(NOTHING);
    lineX = 60;
    picture(NOTHING);
    EXPECT(side.pointCount == 10 && side.pointStripCount == 2);
    const ConkerPoints *p = &side.points[9];
    const ConkerPointTie *t = side.pointStrips[1].ties;
    EXPECT(p->strip == 1 && p->from[0][0] == 90 && p->from[2][0] == 50 && !p->along[1] && p->along[2] == 1);
    EXPECT(t[0].id == side.groups[2].id && t[0].offset[0] == 6 && t[0].step[0] == 10 && t[1].id == t[0].id &&
           t[1].offset[0] == 1 && t[1].step[0] == 10);
    heap_free(line);
    line = NULL;
}

/* A point at x becomes the newest one of the ring. */
static void append(float x) {
    EffectObjHead *h = &trail->head;
    trailX[(int)h->end] = x;
    h->end = (h->end + 1) % h->tmpl.itemCount;
    h->count++;
}

static void dropOldest(void) {
    trail->head.start = (trail->head.start + 1) % trail->head.tmpl.itemCount;
    trail->head.count--;
}

/* The rows of the trail in the last picture: where each one came from. The rope has the first 9 loads. */
static void rows(int count, const float *from, float side_) {
    const int width = trailWidth();
    EXPECT(side.pointCount == 9u + count - 1);
    for (int n = 0; n < count; n++) {
        const ConkerPoints *p = &side.points[9 + (n ? n - 1 : 0)];
        const int k = n ? width : 0;
        EXPECT(p->strip == POINTS_FREE && p->count == 2u * width && p->from[k][0] == from[n] &&
               p->from[k][1] == side_ && p->from[k + width - 1][1] == -side_);
        /* The next load has the same row. */
        if (n && n < count - 1) EXPECT(!memcmp(p[1].from[0], p->from[width], width * sizeof(p->from[0])));
    }
}

static void testTrail(int kind) {
    trail = allocate_memory(sizeof(*trail), 1, 2, 0);
    memset(trail, 0, sizeof(*trail));
    trail->head.drawKind = kind;
    trail->head.tmpl.itemCount = 5;
    trailSide = 3;
    append(10);
    append(20);
    picture(NOTHING);
    picture(NOTHING);
    EXPECT(side.pointCount == 9); /* it stands still */
    /* Two new points come out of the old newest point. */
    append(30);
    append(41);
    picture(NOTHING);
    rows(4, (float[]){20, 20, 20, 10}, 3);
    /* The ring is full: one point leaves, and the slots begin again. Each point also moves by 1. */
    dropOldest();
    for (int i = 0; i < 5; i++) trailX[i] += 1;
    append(52);
    picture(NOTHING);
    rows(4, (float[]){41, 41, 30, 20}, 3);
    /* The camera passes, so the sides change places. The rows keep the shape of this picture. */
    trailSide = -3;
    dropOldest();
    append(60);
    picture(NOTHING);
    rows(4, (float[]){52, 52, 42, 31}, -3);
    /* The newest point goes. */
    trail->head.end = (trail->head.end + 4) % 5;
    trail->head.count--;
    for (int i = 0; i < 5; i++) trailX[i] += 1;
    picture(NOTHING);
    rows(3, (float[]){52, 42, 31}, -3);
    /* The live end becomes a row of its own. */
    trail->head.tmpl.flags = 2;
    trailHead = 60;
    picture(NOTHING);
    EXPECT(side.pointCount == 9);
    trailHead = 70;
    append(66);
    picture(NOTHING);
    rows(5, (float[]){60, 60, 53, 43, 32}, -3);
    /* A trail that starts anew at a place near by has no old point, so it holds. */
    trail->head.start = trail->head.end;
    trail->head.count = 0;
    append(100);
    append(110);
    picture(NOTHING);
    EXPECT(side.pointCount == 9);
    /* A jump holds the trail. */
    picture(NOTHING);
    trailHead += 200;
    picture(NOTHING);
    EXPECT(side.pointCount == 9);
    /* The live end goes away, so the first row is another one. Then the ring gets another size. */
    for (int i = 0; i < 6; i++) trailX[i] = trailHead + i;
    trail->head.tmpl.flags = 0;
    picture(NOTHING);
    for (int i = 0; i < 6; i++) trailX[i]++;
    picture(NOTHING);
    EXPECT(side.pointCount == 10);
    trail->head.tmpl.flags = 2;
    picture(NOTHING);
    trail->head.tmpl.flags = 0;
    picture(NOTHING);
    EXPECT(side.pointCount == 9);
    trail->head.tmpl.itemCount = 6;
    for (int i = 0; i < 6; i++) trailX[i]++;
    picture(NOTHING);
    EXPECT(side.pointCount == 9);
    heap_free(trail);
    trail = NULL;
}

/* An object of this type that is no ring of points. */
static void testOtherKind(void) {
    trail = allocate_memory(sizeof(*trail), 1, 2, 0);
    memset(trail, 0, sizeof(*trail));
    trail->head.drawKind = 3;
    trail->head.tmpl.itemCount = 5;
    append(10);
    append(20);
    for (int i = 0; i < 3; i++) {
        trailX[0]++, trailX[1]++;
        picture(NOTHING);
        EXPECT(side.pointCount == 9);
    }
    heap_free(trail);
    trail = NULL;
}

/* The rope of the caller hangs still in each picture. */
static void testQuads(void) {
    quadCount = 3;
    for (unsigned i = 0; i < quadCount; i++) {
        quads[i] = allocate_memory(sizeof(DefParticleHead), 1, 2, 0);
        quad(i, 100, 0, 10, 10);
    }
    picture(NOTHING);
    picture(NOTHING);
    EXPECT(side.pointCount == 9);
    quad(1, 120, 6, 12, 10);                         /* moves and grows */
    quad(2, 104, 0, -10, 10);                        /* moves and changes its sides */
    picture(NOTHING);
    EXPECT(side.pointCount == 11 && side.pointStripCount == 1 && !quadPoints(0)); /* the first one stands still */
    const ConkerPoints *p = quadPoints(1);
    EXPECT(p && p->count == 4 && p->from[0][0] == 90 && p->from[0][1] == -10 && p->from[2][0] == 110);
    p = quadPoints(2);
    EXPECT(p && p->from[0][0] == 110 && p->from[1][0] == 90 && p->from[2][1] == 10); /* the shape of this picture */
    /* The game sorts the quads anew. The object, not the place in the list, names the pair. */
    DefParticleHead *first = quads[1];
    quads[1] = quads[2];
    quads[2] = first;
    quad(1, 107, 0, -10, 10);
    quad(2, 130, 6, 12, 10);
    picture(NOTHING);
    EXPECT(side.pointCount == 11 && side.points[9].from[0][0] == 114 && side.points[10].from[0][0] == 108);
    /* A quad that jumps, a new quad in old memory, and a quad of only one picture. */
    quad(1, 107, 200, -10, 10);
    heap_free(quads[2]);
    quads[2] = allocate_memory(sizeof(DefParticleHead), 1, 2, 0);
    EXPECT(quads[2] == first);
    quad(2, 131, 6, 12, 10);
    picture(NOTHING);
    EXPECT(side.pointCount == 9);
    /* Many quads. Every second one disappears. */
    for (unsigned i = quadCount; i < QUADS; i++) quads[i] = allocate_memory(sizeof(DefParticleHead), 1, 2, 0);
    quadCount = QUADS;
    for (unsigned i = 0; i < QUADS; i++) quad(i, 10 * i, 0, 4, 4);
    picture(NOTHING);
    for (unsigned i = 0; i < QUADS / 2; i++) {
        DefParticleHead *kept = quads[2*i];
        quads[2*i] = quads[i];
        quads[i] = kept;
        quad(i, 20 * i + 1, 0, 4, 4);
        for (int k = 0; k < 4; k++) shapes[i][k][2] = 2*i;
    }
    quadCount = QUADS / 2;
    picture(NOTHING);
    EXPECT(side.pointCount == 9 + QUADS / 2);
    for (int i = 0; i < QUADS / 2; i++)
        EXPECT(side.points[9 + i].from[0][0] == 20 * i - 4 && side.points[9 + i].from[0][2] == 2 * i);
    quadCount = 0;
    picture(NOTHING);
    for (unsigned i = 0; i < QUADS; i++) heap_free(quads[i]);
}

/* The quad goes on by x. Returns how many loads of it move. The rope has 9. */
static unsigned step(float x, int change) {
    static float at;
    quad(0, at += x, 0, 10, 10);
    picture(change);
    EXPECT(side.pointCount >= 9);
    return side.pointCount - 9;
}

static void testQuadRules(void) {
    quadCount = 1;
    quads[0] = allocate_memory(sizeof(DefParticleHead), 1, 2, 0);
    step(100, NOTHING);
    EXPECT(step(5, NOTHING) == 1);
    /* The limit is 64 units for each unit of the game's time. */
    EXPECT(step(100, NOTHING) == 1);
    ticks = 1;
    EXPECT(step(100, NOTHING) == 0 && step(60, NOTHING) == 1);
    ticks = 2;
    /* The object draws two times in one view: the first draw moves. */
    EXPECT(step(5, AGAIN) == 1);
    unsigned last = 0;
    for (unsigned i = 0; i < commands; i++) if (words[2 * i] >> 24 == G_VTX) last = i;
    EXPECT(side.points[9].index < last && side.points[9].from[0][0] == 365 - 10);
    /* Another command in its place, a list in another order, and corners behind the end of the payload. */
    for (int change = OTHER; change <= SHORT; change++) {
        EXPECT(step(5, NOTHING) + step(5, NOTHING) >= 1);
        EXPECT(step(5, change) == 0);
    }
    EXPECT(step(5, NOTHING) + step(5, NOTHING) >= 1);
    EXPECT(step(5, REWOUND) == 1 && side.points[0].index < side.points[9].index);
    /* A load with more corners than a record holds, and a quad of a view that this list does not draw. */
    quadLoad = 8;
    quadCount = 2;
    quads[1] = allocate_memory(sizeof(DefParticleHead), 1, 2, 0);
    quad(1, shapes[0][0][0] + 10, 0, 10, 10);
    for (int i = 0; i < 5; i++) EXPECT(step(5, NOTHING) == 0);
    heap_free(quads[1]);
    quadLoad = 4;
    quadCount = 1;
    quadView = 1;
    EXPECT(step(5, NOTHING) == 0 && step(5, NOTHING) == 0);
    quadView = 0;
    step(5, NOTHING);
    /* A turn of 60 degrees: the shape of this picture, at the old centre. */
    quad(0, 100, 0, 10, 10);
    picture(NOTHING);
    picture(NOTHING);
    memcpy(shapes[0], (const float[4][3]){{120, 0, 0}, {130, 17, 0}, {113, 27, 0}, {103, 10, 0}}, sizeof(shapes[0]));
    picture(NOTHING);
    EXPECT(side.pointCount == 10 && side.points[9].from[0][0] == 103.5f && side.points[9].from[0][1] == -13.5f &&
           side.points[9].from[1][0] == 113.5f && side.points[9].from[1][1] == 3.5f);
    quad(0, 100, 0, 10, 10);
    picture(NOTHING);
}

/* Two players. Each view has its own camera, its own matrix of the bone and its own corners of a quad. */
static void testViews(void) {
    views = 2;
    picture(NOTHING);
    EXPECT(!side.pointCount); /* another layout */
    quad(0, 105, 0, 10, 10);
    picture(NOTHING);
    EXPECT(side.pointCount == 20 && side.pointStripCount == 2);
    EXPECT(side.points[9].from[0][0] == 90 && side.points[19].from[0][0] == 1090 && side.points[10].strip == 1);
    const uint32_t first = side.pointStrips[0].ties[0].id, second = side.pointStrips[1].ties[0].id;
    EXPECT(first && second && first != second && first == side.groups[actorMatrix[0]].id &&
           second == side.groups[actorMatrix[1]].id);
    /* The camera of the second player jumps. The first view goes on. */
    cameraX[1] += 500;
    quad(0, 110, 0, 10, 10);
    picture(NOTHING);
    EXPECT(side.pointCount == 10 && side.points[9].from[0][0] == 95);
    quad(0, 115, 0, 10, 10);
    picture(NOTHING);
    EXPECT(side.pointCount == 20 && side.points[19].from[0][0] == 1100);
    views = 1;
    quadCount = 0;
    heap_free(quads[0]);
    picture(NOTHING);
    picture(NOTHING);
    EXPECT(side.pointCount == 9);
}

/* A rope whose bone is new, and one that is tied to an actor that is gone. */
static void testTies(void) {
    EXPECT(side.pointStrips[0].ties[0].id && !side.pointStrips[0].ties[0].held);
    actorLife++;
    picture(NOTHING);
    EXPECT(side.pointCount == 9 && side.pointStrips[0].ties[0].id && side.pointStrips[0].ties[0].held);
    picture(NOTHING);
    rope->link.start.targetId++;
    picture(NOTHING);
    EXPECT(side.pointCount == 9 && !side.pointStrips[0].ties[0].id);
    rope->link.start.targetId--;
    /* A picture without the rope: the next one has nothing to come from. */
    empty = 1;
    picture(NOTHING);
    EXPECT(!side.pointCount);
    empty = 0;
    picture(NOTHING);
    EXPECT(!side.pointCount);
    picture(NOTHING);
    EXPECT(side.pointCount == 9);
}

/* The hooks in the game's own path: the wrapper of effect_drawQuadFx, the send of the list and the walker. */
extern OSScTask gGfxTasks[2];
extern uint32_t port_liveSurface(uint32_t, uint32_t);
static Vtx *hookCorners[2], *otherCorners;
static float hookX;
static int hooking;
static struct { unsigned count, load; float x; } hooked;

Gfx *fixture_effect_drawQuadFx(Gfx *gfx, QuadFx *fx, s16 view) {
    (void)fx, (void)view;
    Vtx *v = hookCorners[gDrawBufferIndex];
    for (int k = 0; k < 4; k++) {
        v[k].v.ob[0] = hookX + (k == 1 || k == 2 ? 10 : 0);
        v[k].v.ob[1] = k < 2 ? 0 : 10;
        v[k].v.ob[2] = 0; /* allocate_memory does not clear */
    }
    gSPVertex(gfx++, (u32)(uintptr_t)v, 4, 0);
    return gfx;
}

/* The receiver of test_play_side.c gives each task here first. */
int pointHooksTask(const uint32_t *received, const ConkerSideList *task) {
    if (!hooking) return 0;
    hooked.count = task->pointCount;
    hooked.load = 0;
    if (!task->pointCount) return 1;
    for (unsigned i = 0; i < task->points[0].index; i++) hooked.load += received[2 * i] >> 24 == G_VTX;
    hooked.x = task->points[0].from[0][0];
    return 1;
}

void fixture_view_allocViews(s32 layout, s32 mode) {
    (void)layout, (void)mode;
}

/* One picture. With other set, a load that no object owns comes first, at the place that the quad had in this list two
   pictures ago. It lies near by, so an old record that was not cleared takes it for the quad. */
static void hookPicture(int b, QuadFx *fx, int other) {
    Gfx *__wrap_effect_drawQuadFx(Gfx *, QuadFx *, s16);
    gDrawBufferIndex = b;
    gRawFrameTicks = 2;
    Gfx *p = gDisplayListBuffers[b];
    gSPSegment(p++, 0, 0);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 4, (u32)(uintptr_t)gFramebuffers[b]);
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, 4, 4);
    gDPSetOtherMode(p++, 0x300000, 0);
    gDPFillRectangle(p++, 0, 0, 1, 1); /* no fill color, so software stops */
    gSPViewport(p++, (u32)(uintptr_t)&gViews[1].viewports[b]);
    gSPMatrix(p++, (u32)(uintptr_t)&gViews[1].projectionMtx[b], G_MTX_PROJECTION | G_MTX_LOAD);
    gSPMatrix(p++, (u32)(uintptr_t)&gViewMtxBuffers[b][1], G_MTX_PROJECTION | G_MTX_MUL);
    gSPMatrix(p++, (u32)(uintptr_t)&gIdentityMtx - PORT_RAM_BASE, G_MTX_LOAD);
    if (other) {
        for (int k = 0; k < 4; k++) otherCorners[k] = hookCorners[b][k], otherCorners[k].v.ob[2]++;
        gSPVertex(p++, (u32)(uintptr_t)otherCorners, 4, 0);
    }
    p = __wrap_effect_drawQuadFx(p, fx, 1);
    gSPEndDisplayList(p++);
    OSScTask *task = &gGfxTasks[b];
    task->framebuffer = gFramebuffers[b];
    task->flags = OS_SC_SWAPBUFFER;
    task->list.t.data_ptr = (u64 *)gDisplayListBuffers[b];
    task->list.t.data_size = (p - gDisplayListBuffers[b]) * sizeof(Gfx);
    EXPECT(osSendMesg(&gSchedTaskQueue, task, OS_MESG_BLOCK) == 0);
    OSMesg msg;
    EXPECT(osRecvMesg(&gSchedTaskQueue, &msg, OS_MESG_NOBLOCK) == 0);
    osSpTaskStartGo(&((OSScTask *)msg)->list);
    port_groupsShown(port_liveSurface((u32)(uintptr_t)gFramebuffers[b], 32), 0, 1, 0);
}

static void testHooks(void) {
    hooking = 1;
    port_groupsStart(1, 0);
    QuadFx *fx = allocate_memory(sizeof(*fx), 1, 2, 0);
    memset(fx, 0, sizeof(*fx));
    void __wrap_view_allocViews(s32, s32);
    __wrap_view_allocViews(1, 0); /* the views of the caller get their number */
    camera_global_Cameras[1].target = (Vec3f){0, 0, 1};
    otherCorners = allocate_memory(4 * sizeof(Vtx), 1, 2, 0);
    for (int b = 0; b < 2; b++) {
        hookCorners[b] = allocate_memory(4 * sizeof(Vtx), 1, 2, 0);
        gViews[1].projectionMtx[b] = gIdentityMtx;
        gViewMtxBuffers[b][1] = gIdentityMtx;
    }
    hookX = 90;
    hookPicture(1, fx, 0); /* the first picture after the start */
    hookX = 100;
    hookPicture(0, fx, 0);
    hookX = 110;
    hookPicture(1, fx, 0);
    EXPECT(hooked.count == 1 && hooked.x == 100);
    hookX = 120;
    hookPicture(0, fx, 1);
    EXPECT(hooked.count == 1 && hooked.load == 1 && hooked.x == 110);
    port_groupsStart(0, 0);
    hooking = 0;
}

void testPoints(void) {
    port_groupsStart(1, 0);
    movement_obj[0].unique_id = 7;
    rope = newRope();
    rope->link.start.targetId = 7;
    rope->link.end.targetId = movement_obj[1].unique_id;
    hang(100, 0);
    picture(NOTHING);
    EXPECT(!side.pointCount); /* the first picture */
    hang(108, -4);
    picture(NOTHING);
    EXPECT(side.pointCount == 9 && side.pointStripCount == 1);
    for (int i = 0; i < 9; i++) {
        const ConkerPoints *p = &side.points[i];
        EXPECT(p->count == 4 && !p->strip && words[2 * p->index] >> 24 == G_VTX && (!i || p->index > p[-1].index));
        EXPECT(p->from[0][0] == 105 + 10 * i && p->from[1][0] == 95 + 10 * i && p->from[3][0] == 105 + 10 * i &&
               p->from[0][1] == 0);
        EXPECT(p->along[0] == i / 9.0f && p->along[3] == (i + 1) / 9.0f);
    }
    /* The start hangs on bone 5 of the actor. The end's actor is not drawn. */
    const ConkerPointTie *t = side.pointStrips[0].ties;
    EXPECT(t[0].id && t[0].id == side.groups[2].id && !t[0].held && t[0].offset[1] == 4 && t[0].step[0] == 8 &&
           t[0].step[1] == -4 && !t[1].id);
    /* The game lays the ellipse from the other end: the texture and the ends change places. */
    hang(108, -4);
    rope->effect.start = rope->effect.points[9].pos;
    rope->effect.end = rope->effect.points[0].pos;
    picture(NOTHING);
    EXPECT(!side.pointCount);
    picture(NOTHING);
    EXPECT(side.pointCount == 9 && !side.pointStrips[0].ties[0].id && side.pointStrips[0].ties[1].id);
    hang(108, -4);
    picture(NOTHING);
    /* A jump, then a rope that uses the memory of the old one. */
    hang(300, -4);
    picture(NOTHING);
    EXPECT(!side.pointCount);
    picture(NOTHING);
    EXPECT(side.pointCount == 9);
    TiedRope *old = rope;
    heap_free(old);
    rope = newRope();
    EXPECT(rope == old);
    rope->link.start.targetId = 7;
    hang(300, -4);
    picture(NOTHING);
    EXPECT(!side.pointCount);
    /* Lists that do not hold the rope as it was drawn. */
    for (int change = REWIND; change <= TWICE; change++) {
        picture(NOTHING);
        picture(NOTHING);
        EXPECT(side.pointCount == 9);
        picture(change);
        EXPECT(!side.pointCount);
    }
    testLine();
    /* The motion, surface, falling, ribbon, follow, character and anchored trails. */
    static const int kinds[] = {1, 5, 8, 10, 11, 13, 16};
    for (unsigned i = 0; i < sizeof(kinds) / sizeof(*kinds); i++) testTrail(kinds[i]);
    testOtherKind();
    testQuads();
    testTies();
    testQuadRules();
    testViews();
    /* A camera cut, a pause and matching that is off. */
    picture(NOTHING);
    picture(NOTHING);
    EXPECT(side.pointCount == 9);
    port_groupsShown(TARGET, 1, 1, 0);
    picture(NOTHING);
    EXPECT(!side.pointCount);
    port_groupsStart(0, 0);
    picture(NOTHING);
    EXPECT(!side.pointCount && !side.points && !side.groups);
    heap_free(rope);
    testHooks();
}
