/* ADR 0023, step 4. A submission is a candidate until its framebuffer
   latches. No game pointers, graphics commands or clocks are changed. */
#include "play_groups.h"
#include "../../rt64/feedback.h"
#include "play_points.h"
#include "play_slides.h"
#include "port/host.h"
#include <math.h>
#include <string.h>

enum { VIEWS = 4, ACTORS = 26, BUCKETS = 1024, PAYLOAD = 0x500000 };

/* Compare the fields, never the hash alone. All eligible targets are
   the swap image. Its two physical slots name the same logical target. */
typedef struct {
    uint64_t level, lifetime, matrixLifetime, chain, actor;
    uint32_t player, viewport, pass, source, owner, parent, model, lod, piece;
    uint32_t list, type, callback, function, part, bone, offset, baseId, plane[5];
} Key;

typedef struct Entry {
    Key key;
    unsigned next, index, id, first, tail;
    struct Entry *base, *prior;
    int ambiguous, family, recut;
    int16_t floor[9];
    uint16_t floorIndex;
    float height; /* of a level mirror */
    uint8_t matrix[64];
} Entry;

typedef struct { unsigned command, next; } Use;

/* The skeleton of one actor in one picture. */
typedef struct { unsigned count, capacity; uint8_t *bytes; } Pose;

typedef struct {
    ConkerSubmission submission;
    uint32_t target;
    Entry *entries;
    Use *uses;
    unsigned capacity, count, buckets[BUCKETS], visible[VIEWS];
    unsigned shadows[ACTORS]; /* of each actor: one for each light */
    Pose poses[ACTORS];
    uint8_t view[VIEWS][64], hasView[VIEWS];
} Picture;

static Picture pictures[2], *last, *next;
static int running, logging, pending, blacked, gap, paused;
static unsigned nextId, capacity;
static ConkerGroup *groups;
static Entry **bindings;
static uint8_t *views; /* see port_pointsTask */

int port_groupsActive(void) {
    return running;
}

void port_groupsStart(int enabled, int trace) {
    running = enabled || trace;
    logging = trace;
    last = &pictures[0];
    next = &pictures[1];
    last->submission = (ConkerSubmission){0};
    memset(last->hasView, 0, sizeof(last->hasView));
    last->count = 0;
    memset(last->buckets, 0, sizeof(last->buckets));
    memset(last->visible, 0, sizeof(last->visible));
    memset(last->shadows, 0, sizeof(last->shadows));
    pending = gap = blacked = paused = 0;
    nextId = 1;
    port_pointsStart();
    port_slidesStart();
}

void port_groupsShown(uint32_t target, int black, int changed, int cpu) {
    if (!running || !changed) return;
    if (!black && pending && next->target == target) paused = next->submission.paused;
    if (!black && pending < 0 && next->target == target) {
        pending = 0; /* already reported the skipped task */
        return;
    }
    if (black || cpu || pending <= 0 || next->target != target) {
        if (logging && (black || pending || last->submission.number))
            port_log("group-cut task=%llu view=all reason=%s",
                     (unsigned long long)(pending ? next : last)->submission.number,
                     black ? "black" : cpu ? "cpu-shown" : "missing-swap");
        blacked = black;
        gap = 1;
    } else {
        Picture *temp = last;
        last = next;
        next = temp;
        blacked = gap = 0;
    }
    pending = 0;
}

static unsigned bucket(const Key *k) {
    return (unsigned)(k->lifetime * 31 + k->owner * 17 + k->bone * 79 +
                      k->offset + k->part * 11 + k->source) % BUCKETS;
}

static Entry *lookup(Picture *p, const Key *key) {
    for (unsigned i = p->buckets[bucket(key)]; i; i = p->entries[i - 1].next) {
        Entry *e = &p->entries[i - 1];
        const Key *k = &e->key;
        if (k->level == key->level && k->lifetime == key->lifetime &&
            k->matrixLifetime == key->matrixLifetime && k->chain == key->chain && k->actor == key->actor &&
            k->player == key->player && k->viewport == key->viewport && k->pass == key->pass &&
            k->source == key->source && k->owner == key->owner && k->parent == key->parent &&
            k->model == key->model && k->lod == key->lod && k->piece == key->piece &&
            k->list == key->list && k->type == key->type && k->callback == key->callback &&
            k->function == key->function && k->part == key->part && k->bone == key->bone &&
            k->offset == key->offset && k->baseId == key->baseId &&
            !memcmp(k->plane, key->plane, sizeof(k->plane))) return e;
    }
    return NULL;
}

static double distance2(const float a[3], const float b[3]) {
    double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x*x + y*y + z*z;
}

/* The degrees that the look input explains (ConkerSubmission.turned), up to the largest turn of a view that is no cut.
   The picture in between looks at a side that the game did not draw any more, so more is a cut, also with the input: at
   24 degrees up to 3 percent of a picture was missing, at 30 degrees 5 and at 60 degrees 14 (level 41). */
static double asked(const ConkerSubmission *s, int v, double dt) {
    double right = s->turned[v][0], up = s->turned[v][1], angle = sqrt(right*right + up*up);
    return angle <= 12*dt ? angle : 0;
}

static double turnLimit(double dt) {
    return cos(dt * 12 * 3.141592653589793 / 180);
}

/* The eye, the look-at point and the lens are unchanged. */
static int sameCamera(const ConkerCamera *c, const ConkerCamera *b) {
    return !memcmp(c->eye, b->eye, sizeof(c->eye)) && !memcmp(c->lookAt, b->lookAt, sizeof(c->lookAt)) &&
           c->fovX == b->fovX && c->fovY == b->fovY;
}

/* Bounds per raw game field. See the US motion traces in the renderer
   notes. Cap the interval so that a stall cannot hide a jump. */
static const char *cameraCut(const ConkerSubmission *s, const ConkerSubmission *p, int v, double dt) {
    const ConkerCamera *c = &s->cameras[v], *b = &p->cameras[v];
    if (!p->number) return "first";
    if (s->levelSerial != p->levelSerial || s->level != p->level) return "level";
    if (s->layout != p->layout) return "layout";
    if (memcmp(c->rectangle, b->rectangle, sizeof(c->rectangle))) return "viewport";
    if (s->paused) return NULL;
    if (s->cameraSerial != p->cameraSerial || b->reset != c->reset) return "camera-reset";
    if (b->valid != c->valid) return "camera-change";
    if (s->cut[v]) return "side";
    if (!v) {
        if ((s->scene == 1) != (p->scene == 1)) return s->scene == 1 ? "scene-entry" : "scene-exit";
        if (s->scene == 1) {
            if (s->sceneId != p->sceneId || s->sceneTime < p->sceneTime) return "scene-restart";
            if (s->track != p->track) return "track";
            if (s->sceneTime != p->sceneTime &&
                (s->prevTime != p->sceneTime || s->sceneTime - s->prevTime > s->ticks)) return "scene-time";
        }
    }
    int target = c->target;
    if (target != b->target || target < -1 || target >= ACTORS ||
        (target >= 0 && s->actors[target].lifetime != p->actors[target].lifetime)) return "target";
    if (c->mode != b->mode) return "mode";
    if ((c->flags & ~b->flags) & 4) return "special-snap";
    /* A raised timer is a snap. A timer that keeps its value while the
       camera does not move shows no jump, so it is no reason to cut. */
    if (c->snapTimer && (c->snapTimer > b->snapTimer || (c->snapTimer == b->snapTimer && !sameCamera(c, b))))
        return "snap-timer";
    /* A scripted shot can keep Snap set throughout the track. */
    if (c->buildSnap > b->buildSnap || c->snap > b->snap) return "snap";
    double ab = 0, aa = 0, bb = 0;
    for (int i = 0; i < 3; i++) {
        double a = c->lookAt[i] - c->eye[i], d = b->lookAt[i] - b->eye[i];
        ab += a*d;
        aa += a*a;
        bb += d*d;
    }
    /* The look input turns the last eye around its look-at point, toward the new direction. Only this part of the way is
       explained by it. A shorter arm or a step of the look-at point counts as without input. */
    double angle = asked(s, v, dt) * 3.141592653589793 / 180, across = sqrt(fmax(aa*bb - ab*ab, 0)), rest = 0;
    double part = angle > 0 && across > 0 ? fmin(angle, atan2(across, ab)) : 0;
    for (int i = 0; i < 3; i++) {
        double a = c->eye[i] - c->lookAt[i], d = b->eye[i] - b->lookAt[i], turned = d;
        if (part > 0) turned = d*cos(part) + (a*bb - d*ab) / across * sin(part);
        rest += (c->eye[i] - b->lookAt[i] - turned) * (c->eye[i] - b->lookAt[i] - turned);
    }
    if (!(fmin(rest, distance2(c->eye, b->eye)) <= 64*64*dt*dt)) return "eye"; /* the eye can also stand still in a turn */
    if (!(aa*bb > 0 && ab >= turnLimit(dt) * sqrt(aa*bb))) return "turn";
    if (!(fabs(c->fovX - b->fovX) <= 1.25*dt && fabs(c->fovY - b->fovY) <= 1.25*dt)) return "lens";
    return NULL;
}

/* Only the detail level can change the model and keep the skeleton. */
static int sameSkeleton(const ConkerActor *a, const ConkerActor *b) {
    return a->bones && a->bones == b->bones && a->skeleton == b->skeleton && a->lod != b->lod;
}

static const char *actorCut(const ConkerActor *a, const ConkerActor *b, double dt) {
    if (!a->lifetime) return b->lifetime ? "removal" : NULL;
    if (a->lifetime != b->lifetime) return a->event ? a->event : "spawn";
    if (a->teleport != b->teleport) return a->event ? a->event : "teleport";
    if (a->parent != b->parent || a->parentBone != b->parentBone) return "parent";
    if ((a->model != b->model || a->lod != b->lod) && !sameSkeleton(a, b)) return "model";
    if (!(distance2(a->root, b->root) <= 64*64*dt*dt)) return "root";
    /* theta can cross zero and can also lie outside one revolution.
       Subtract the nearest whole turn before applying the yaw limit. */
    double degrees = fabs((double)a->angle - b->angle);
    double turns = degrees / 360 + 0.5;
    if (!(turns < UINT32_MAX) || fabs(degrees - 360.0 * (uint32_t)turns) > 22.5*dt) return "root-turn";
    return NULL;
}

static double fixed(const uint8_t *p, int i) {
    p += 2*i;
    uint32_t bits = (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[32]<<8 | p[33];
    return (int32_t)bits / 65536.0;
}

static double determinant(const uint8_t *m) {
    double a = fixed(m, 0), b = fixed(m, 1), c = fixed(m, 2);
    double d = fixed(m, 4), e = fixed(m, 5), f = fixed(m, 6);
    double g = fixed(m, 8), h = fixed(m, 9), i = fixed(m, 10);
    return a*(e*i-f*h) - b*(d*i-f*g) + c*(d*h-e*g);
}

/* The look vector misses roll and the shake applied after guLookAtReflect.
   Compare all three final axes, allowing breathing to change their lengths. */
static int viewJump(const uint8_t *now, const uint8_t *before, double dt) {
    double limit = turnLimit(dt);
    for (int axis = 0; axis < 3; axis++) {
        double ab = 0, aa = 0, bb = 0;
        for (int i = axis; i < 12; i += 4) {
            double a = fixed(now, i), b = fixed(before, i);
            ab += a*b;
            aa += a*a;
            bb += b*b;
        }
        if (!(aa*bb > 0 && ab >= limit * sqrt(aa*bb))) return 1;
    }
    return 0;
}

/* sky.c and skygradient.c store rotation times perspective. Recover
   rotation from columns X, Y and W, then check all 16 product entries
   against the fixed matrix. No general inverse or texture scroll. */
static int skyRotation(const uint8_t *sky, const uint8_t *lens, float *rotation) {
    if (!lens) return 0;
    double x = fixed(lens, 0), y = fixed(lens, 5), w = fixed(lens, 11);
    if (!x || !y || !w || !fixed(lens, 14)) return 0;
    for (int i = 0; i < 3; i++) {
        rotation[3*i] = (float)(fixed(sky, 4*i) / x);
        rotation[3*i+1] = (float)(fixed(sky, 4*i+1) / y);
        rotation[3*i+2] = (float)(fixed(sky, 4*i+3) / w);
    }
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            double product = i == 3 ? fixed(lens, 12+j) : 0, dot = 0;
            for (int k = 0; k < 3 && i < 3; k++) {
                product += rotation[3*i+k] * fixed(lens, 4*k+j);
                if (j < 3) dot += rotation[3*i+k] * rotation[3*j+k];
            }
            if (fabs(product - fixed(sky, 4*i+j)) > 0.001) return 0;
            if (i < 3 && j < 3 && fabs(dot - (i == j)) > 0.001) return 0;
        }
    }
    return 1;
}

static const uint8_t *matrixBytes(const uint32_t *words, unsigned commands, const uint8_t *payload,
                                  unsigned bytes, unsigned index) {
    if (index >= commands || words[2*index] >> 24 != 0xda) return NULL;
    unsigned pos = words[2*index+1] - PAYLOAD;
    return bytes >= 64 && pos <= bytes - 64 ? payload + pos : NULL;
}

/* A shadow is the silhouette of its actor as the light sees it. An in-between picture draws the silhouette again, with the
   bones of that picture, so the shadow moves with the actor. Light and ground are those of the current picture, so the
   light of the previous picture does not matter. The game leaves a margin around the actor in the shadow map. After a very
   large step the older place is outside the map, which would cut off the rear of the shadow: hold if the feet move by more
   than 12 of its 64 texels. */
static const char *shadowCut(int actor, const uint8_t *light) {
    double at[2][3];
    for (int i = 0; i < 2; i++) {
        const float *root = (i ? last : next)->submission.actors[actor].root;
        for (int k = 0; k < 3; k++) {
            const int column = k < 2 ? k : 3;
            at[i][k] = root[0]*fixed(light, column) + root[1]*fixed(light, 4 + column) +
                       root[2]*fixed(light, 8 + column) + fixed(light, 12 + column);
        }
        if (!(at[i][2] > 0)) return "shadow-edge";
    }
    for (int k = 0; k < 2; k++)
        if (!(fabs(at[0][k] / at[0][2] - at[1][k] / at[1][2]) <= 12 / 32.0)) return "shadow-edge";
    return NULL;
}

static const char *held(const ConkerMatrix *m) {
    static const char *const reasons[] = {
        NULL, "identity", "screen", "saved", "missing", "no-range", "alignment",
        "binding", "part", "ambiguous", "lifetime"
    };
    if (m->mixedQuad) return "mixed-quad";
    if (m->source == SIDE_SHADOW) return "silhouette";
    return reasons[m->reason];
}

/* Another detail level draws other parts of the same skeleton, so no
   command of the previous picture belongs to this one. Take the bone. */
static const uint8_t *previousBone(const ConkerMatrix *m, const ConkerRange *r, const Key *key) {
    /* A reflection or a multiplied child is not a bone of the skeleton. */
    if (m->source != SIDE_ACTOR || key->baseId || (unsigned)r->owner >= ACTORS || m->bone < 0) return NULL;
    const ConkerActor *a = &next->submission.actors[r->owner], *b = &last->submission.actors[r->owner];
    const Pose *pose = &last->poses[r->owner];
    /* actorCut already cut a new lifetime, so the family has no cut here. */
    if (!sameSkeleton(a, b) || (unsigned)m->bone >= pose->count) return NULL;
    return pose->bytes + 64 * m->bone;
}

/* zone_updateReflections mirrors an actor at the height of the ground below it, and the water does so at its surface. So
   the height of a level mirror moves with the actor and the water. It does not name the mirror. */
static int levelMirror(const ConkerMatrix *m, const ConkerRange *r) {
    return m->source == SIDE_REFLECTION && r->plane[0] == 2;
}

static Entry *bindGroup(unsigned n, const ConkerMatrix *m, const ConkerRange *r, Key key,
                        const uint8_t *data, int family, const char *cut) {
    ConkerGroup *g = &groups[n];
    Entry *e = lookup(next, &key);
    if (e) {
        if (memcmp(e->matrix, data, 64)) e->ambiguous = 1;
        *g = groups[e->index];
        next->uses[e->tail].next = n;
    } else {
        unsigned h = bucket(&key);
        e = &next->entries[next->count++];
        *e = (Entry){.key = key, .index = n, .first = n, .next = next->buckets[h], .family = family};
        next->buckets[h] = next->count;
        memcpy(e->matrix, data, 64);
        memcpy(e->floor, r->floor, sizeof(e->floor));
        e->floorIndex = r->floorIndex;
        if (levelMirror(m, r)) memcpy(&e->height, &r->plane[1], sizeof(e->height));
        Entry *old = lookup(last, &key);
        const uint8_t *bone = !cut && !old ? previousBone(m, r, &key) : NULL;
        if (bone) {
            cut = "detail-level";
            g->posed = 1;
            memcpy(g->pose, bone, 64);
        }
        if (!cut && (!old || old->ambiguous)) cut = "new-or-gap";
        if (!cut && (old->floorIndex != r->floorIndex || memcmp(old->floor, r->floor, sizeof(e->floor))))
            cut = "floor";
        if (!cut && m->source == SIDE_REFLECTION && determinant(old->matrix)*determinant(data) <= 0)
            cut = "handedness";
        if (!cut && levelMirror(m, r) && !(fabs(e->height - old->height) <= 8*next->submission.ticks))
            cut = "mirror-height";
        if (!cut && (m->source == SIDE_WORLD || (m->source == SIDE_EFFECT && !family))) {
            double travel = 0;
            for (int j = 12; j < 15; j++) {
                double d = fixed(old->matrix, j) - fixed(data, j);
                travel += d*d;
            }
            double dt = next->submission.ticks;
            if (travel > 64*64*dt*dt) cut = "model-jump";
        }
        g->reason = cut ? cut : "match";
        g->id = e->id = cut ? nextId++ : old->id;
        if (!cut) e->prior = old;
    }
    /* Use the same order as RT64's multimap. A repeated identical load
       can have fewer occurrences in the previous picture. */
    if (e->prior) {
        Entry *old = e->prior;
        if (old->first == UINT32_MAX) {
            g->previous = UINT32_MAX;
            g->reason = "extra-use";
        } else {
            Use use = last->uses[old->first];
            g->previous = use.command;
            /* matchScene shares the first previous projection. */
            if (key.source != SIDE_PROJECTION && key.source != SIDE_VIEW && key.source != SIDE_SKY)
                old->first = use.next;
        }
    }
    e->tail = n;
    next->uses[n] = (Use){m->command.index, UINT32_MAX};
    bindings[n] = e;
    return e;
}

static int viewport(const ConkerSubmission *s, int player) {
    if ((unsigned)s->layout >= VIEWS || (unsigned)player >= VIEWS) return -1;
    int result = -1;
    for (int i = 0; i <= s->layout; i++) {
        if (s->players[i] != player) continue;
        if (result >= 0) return -1;
        result = i;
    }
    return result;
}

void port_groupsTask(ConkerSideList *side, const uint32_t *words, unsigned commands,
                     const uint8_t *payload, unsigned bytes, uint32_t target, int feedback) {
    side->groups = NULL;
    side->restartIds = 0;
    if (!running) return;
    const ConkerSubmission *s = &side->submission, *p = &last->submission;
    unsigned count = side->matrixCount;
    if (count > capacity) {
        capacity = count * 2;
        groups = host_bufResize(groups, capacity * sizeof(*groups));
        bindings = host_bufResize(bindings, capacity * sizeof(*bindings));
        views = host_bufResize(views, capacity);
    }
    side->groups = groups;
    side->restartIds = count >= UINT32_MAX - nextId;
    if (side->restartIds) nextId = 1;
    const char *skip = NULL;
    if (!s->number) skip = "missing-submission";
    else if (!s->swap) skip = "no-swap";
    else if (!target || s->slot < 0 || s->buffer != s->slot) skip = "task-conflict";
    else if (commands <= 2) skip = "dropped";
    else if (feedback) skip = "cpu-surface";
    /* Texture uploads start at 0x500000. Slots 1 and 2 and the
       0x1000 screen copy can refer to a previous real picture.
       The renderer draws only the known effects in between. */
    FeedbackScan scan = {0};
    for (unsigned i = 0; !skip && i < commands; i++) {
        FeedbackKind kind = port_feedbackRead(&scan, words[2*i], words[2*i+1]);
        if (kind == FEEDBACK_HOLD || (kind != FEEDBACK_NONE && scan.slot != target)) skip = "feedback";
    }
    if (skip) {
        gap = 1;
        if (s->swap) {
            pending = -1;
            next->submission = *s;
            next->target = target;
        }
    }
    const char *reset = skip;
    if (!reset) {
        if (side->restartIds) reset = "id-restart";
        else if (blacked) reset = "black";
        else if (pending || (p->number && (gap || p->number + 1 != s->number))) reset = "task-gap";
        pending = 1;
        next->submission = *s;
        next->target = target;
        next->count = 0;
        memset(next->buckets, 0, sizeof(next->buckets));
        memset(next->visible, 0, sizeof(next->visible));
        memset(next->shadows, 0, sizeof(next->shadows));
        memset(next->hasView, 0, sizeof(next->hasView));
        if (count > next->capacity) {
            next->capacity = count * 2;
            next->entries = host_bufResize(next->entries, next->capacity * sizeof(*next->entries));
            next->uses = host_bufResize(next->uses, next->capacity * sizeof(*next->uses));
        }
    }

    unsigned long long task = (unsigned long long)s->number;
    double dt = s->ticks;
    if (p->number && s->swap && s->paused != paused) reset = s->paused ? "pause" : "resume";
    if (!reset && !s->paused && p->number && !(dt > 0 && dt <= 6)) reset = "field-gap";
    if (logging && reset && !s->number) port_log("group-cut task=0 view=all reason=%s", reset);
    const char *cuts[VIEWS] = {0}, *actors[ACTORS] = {0};
    const uint8_t *lens[VIEWS] = {0}, *pose[VIEWS] = {0};
    int conflict[VIEWS] = {0};
    for (int i = 0; i < ACTORS; i++) {
        actors[i] = actorCut(&s->actors[i], &p->actors[i], dt);
        if (logging && !skip && actors[i])
            port_log("group-family task=%llu actor=%d reason=%s", task, i, actors[i]);
    }
    for (unsigned i = 0; i < count; i++) {
        const ConkerMatrix *m = &side->matrices[i];
        if (m->reason != SIDE_RESOLVED || (m->source != SIDE_PROJECTION && m->source != SIDE_VIEW) ||
            (unsigned)m->range >= side->rangeCount) continue;
        int v = side->ranges[m->range].owner;
        if ((unsigned)v >= VIEWS) continue;
        const uint8_t *data = matrixBytes(words, commands, payload, bytes, m->command.index);
        const uint8_t **record = m->source == SIDE_PROJECTION ? &lens[v] : &pose[v];
        if (!data || (*record && memcmp(*record, data, 64))) conflict[v] = 1;
        *record = data;
    }
    for (int v = 0; v < VIEWS; v++) {
        int vp = viewport(s, v);
        if (vp < 0) continue;
        const char *cut = reset ? reset : cameraCut(s, p, v, dt);
        if (!cut && vp != viewport(p, v)) cut = "player";
        if (!skip && pose[v] && !s->paused && !conflict[v]) {
            if (!cut && last->hasView[v] && viewJump(pose[v], last->view[v], dt)) cut = "view-turn";
            memcpy(next->view[v], pose[v], 64);
            next->hasView[v] = 1;
        }
        cuts[v] = cut;
        if (logging && cut) port_log("group-cut task=%llu view=%d reason=%s", task, v, cut);
    }

    /* A skipped picture never becomes the previous one. The test of skip only saves the copy. */
    for (int i = 0; i < ACTORS && !skip; i++) {
        const ConkerActor *a = &s->actors[i];
        Pose *pose = &next->poses[i];
        pose->count = side->poses ? a->bones : 0;
        if (!pose->count) continue;
        if (pose->count > pose->capacity) {
            pose->capacity = pose->count;
            pose->bytes = host_bufResize(pose->bytes, pose->capacity * 64);
        }
        memcpy(pose->bytes, side->poses + 64 * a->pose, pose->count * 64);
    }

    unsigned cursor = 0, image = 0, depth = 0;
    Entry *stack[11] = {0};
    int world = -1;
    /* The silhouette that the loop is in: its projection, its actor and the reason to hold it. */
    struct { const uint8_t *light; int actor; unsigned number; const char *cut; } shadow = {0};
    for (unsigned i = 0; i < count; i++) {
        const ConkerMatrix *m = &side->matrices[i];
        unsigned index = m->command.index;
        ConkerGroup *g = &groups[i];
        *g = (ConkerGroup){.previous = UINT32_MAX, .reason = skip};
        bindings[i] = NULL;
        views[i] = 0;
        if (skip) continue;
        const uint8_t *data = matrixBytes(words, commands, payload, bytes, index);
        if (!data || index < cursor) {
            g->reason = "bad-command";
            world = -1;
            continue;
        }
        /* G_LOAD_UCODE keeps both stacks. Only G_POPMTX unwinds a model. */
        while (cursor < index) {
            unsigned op = words[2*cursor] >> 24, arg = words[2*cursor+1];
            if (op == 0xff) image = arg;
            if (op == 0xd8) depth = arg / 64 > depth ? 0 : depth - arg / 64;
            cursor++;
        }
        unsigned w = words[2*cursor++];
        int projection = w & 4, load = w & 2;
        Entry *base = stack[depth];
        if (projection) {
            world = -1;
            shadow.light = m->source == SIDE_SHADOW && load && image == LIVE_SHADOW ? data : NULL;
            shadow.actor = -1;
        } else {
            if (!(w & 1) && depth < 10) depth++;
            stack[depth] = NULL;
        }
        if (m->source == SIDE_IDENTITY && world >= 0 && image == target && !s->paused)
            views[i] = (uint8_t)(world + 1) | (cuts[world] ? POINTS_CUT : 0);
        g->reason = held(m);
        if (g->reason) continue;
        if (m->reason != SIDE_RESOLVED || (unsigned)m->range >= side->rangeCount) {
            g->reason = "unresolved";
            continue;
        }
        const ConkerRange *r = &side->ranges[m->range];
        const int silhouette = shadow.light && m->source == SIDE_ACTOR && (unsigned)r->owner < ACTORS;
        /* The game draws these shadows for the first view only. */
        int v = silhouette ? s->players[0] : projection ? r->owner : m->command.view;
        int vp = viewport(s, v);
        if (silhouette && s->layout) g->reason = "split";
        else if (image != target && !silhouette) g->reason = "offscreen";
        else if (vp < 0 || !s->cameras[v].valid) g->reason = "no-view";
        else if (s->paused) g->reason = "paused";
        else if (conflict[v]) g->reason = "duplicate-camera";
        else if (!r->lifetime || r->source != m->source) g->reason = "lifetime";
        if (g->reason) continue;

        Key key = {.level = s->levelSerial, .player = v, .viewport = vp, .pass = SIDE_VIEW,
                   .lifetime = r->lifetime, .matrixLifetime = r->matrixLifetime, .chain = r->chain,
                   .source = r->source, .owner = r->owner, .parent = r->parent, .model = r->model,
                   .lod = r->lod, .piece = r->piece, .list = r->effectList, .type = r->effectType,
                   .callback = r->callback, .function = r->matrixFn, .part = m->part,
                   .bone = m->bone, .offset = m->offset};
        const char *cut = cuts[v];
        if (projection) {
            /* Projection alone starts group 5's screen span. Only the
               immediate view multiply completes a world projection. */
            if (load && r->source == SIDE_PROJECTION) {
                const ConkerMatrix *pair = &side->matrices[i+1];
                if (i+1 == count || pair->source != SIDE_VIEW || pair->reason != SIDE_RESOLVED ||
                    (unsigned)pair->range >= side->rangeCount || side->ranges[pair->range].owner != v ||
                    pair->command.index != index+1 || !matrixBytes(words, commands, payload, bytes, index+1) ||
                    (words[2*index+2] & 6) != 4) g->reason = "screen-projection";
                else bindGroup(i, m, r, key, data, 0, cut);
            } else if (!load && r->source == SIDE_VIEW && i && bindings[i-1] &&
                       bindings[i-1]->key.source == SIDE_PROJECTION && bindings[i-1]->key.player == (unsigned)v) {
                world = v;
                Entry *e = bindGroup(i, m, r, key, data, 0, cut);
                g->id = e->id = groups[i-1].id;
            } else if (load && r->source == SIDE_SKY) {
                key.pass = SIDE_SKY;
                key.model = s->skyMode;
                if ((s->skyMode != 2 && s->skyMode != 4) || !skyRotation(data, lens[v], g->rotation))
                    g->reason = "sky-split";
                else bindGroup(i, m, r, key, data, 0, cut);
            } else g->reason = "projection-order";
            continue;
        }
        if (silhouette) {
            if (shadow.actor < 0) {
                shadow.actor = r->owner;
                shadow.number = next->shadows[r->owner]++;
                /* A new shadow holds, also when the pose of the actor's skeleton is known. */
                shadow.cut = shadow.number >= last->shadows[r->owner] ? "new-or-gap" : shadowCut(r->owner, shadow.light);
            }
            if (shadow.actor != r->owner) {
                g->reason = "silhouette";
                continue;
            }
            key.pass = SIDE_SHADOW;
            key.piece = shadow.number;
        } else if (world != v) {
            g->reason = "screen-pass";
            continue;
        }
        int family = r->family;
        switch (r->source) {
        case SIDE_REFLECTION:
            if (!r->plane[0] || r->plane[0] > 3) g->reason = "mirror-plane";
            memcpy(key.plane, r->plane, sizeof(key.plane));
            if (levelMirror(m, r)) key.plane[1] = 0;
            family = r->owner + 1;
            break;
        case SIDE_ATTACHMENT: case SIDE_ACTOR:
            family = r->owner + 1;
            break;
        case SIDE_EFFECT:
            if (r->effectType == 75 && !r->floorKnown) g->reason = "floor-unknown";
            break;
        case SIDE_WORLD: break;
        default: g->reason = "unknown-model"; break;
        }
        if (!load) {
            if (!base || base->ambiguous || base->key.player != (unsigned)v) g->reason = "multiply-base";
            else key.baseId = base->id;
        }
        unsigned visited = 0;
        for (int a = family; a; a = s->actors[a-1].parent) {
            if ((unsigned)a > ACTORS || (visited & (1u << a)) || !s->actors[a-1].lifetime) {
                g->reason = "unproved-parent";
                break;
            }
            visited |= 1u << a;
            if (!cut) cut = actors[a-1];
        }
        if (g->reason) continue;
        if (family) {
            key.actor = s->actors[family-1].lifetime;
            if (silhouette) {
                if (!cut) cut = shadow.cut;
            } else {
                if (!cut && !(last->visible[v] & (1u << family))) cut = "visibility";
                next->visible[v] |= 1u << family;
            }
        }
        stack[depth] = bindGroup(i, m, r, key, data, family, cut);
        if (!load) stack[depth]->base = base;
    }

    unsigned posedFamilies = 0, heldFamilies = 0, movedFamilies = 0;
    for (unsigned i = 0; i < count; i++) {
        ConkerGroup *g = &groups[i];
        Entry *e = bindings[i];
        if (e && e->base && e->base->ambiguous) e->ambiguous = 1;
        if (e && e->ambiguous) {
            g->id = 0;
            g->previous = UINT32_MAX;
            g->posed = 0;
            g->reason = "duplicate";
        }
        /* A silhouette never holds its actor. */
        if (!e || !e->family || e->key.pass == SIDE_SHADOW) continue;
        if (g->posed) posedFamilies |= 1u << e->family;
        else if (g->previous == UINT32_MAX) heldFamilies |= 1u << e->family;
        else movedFamilies |= 1u << e->family;
    }
    /* A shown part without a pose, such as a reflection or a multiplied
       child, would stay still while the bones move. Hold the whole actor. */
    unsigned detached = posedFamilies & heldFamilies, matches = 0;
    /* A child actor moves with its parent, so it is held with it, as the
       family cut of the parent chain does. */
    const unsigned roots = detached;
    for (int f = 1; roots && f <= ACTORS; f++) {
        unsigned visited = 0;
        for (int a = s->actors[f-1].parent; a > 0 && a <= ACTORS && !(visited >> a & 1); a = s->actors[a-1].parent) {
            visited |= 1u << a;
            if (roots >> a & 1) {
                detached |= 1u << f;
                break;
            }
        }
    }
    /* An actor that stands still in the in-between pictures keeps its shadow under its feet. */
    const unsigned standing = heldFamilies & ~(movedFamilies | posedFamilies);
    for (unsigned i = 0; i < count; i++) {
        ConkerGroup *g = &groups[i];
        const ConkerMatrix *m = &side->matrices[i];
        Entry *e = bindings[i];
        const int stands = e && e->key.pass == SIDE_SHADOW && standing >> e->family & 1;
        /* Cut each moving group of the family, attachments included. RT64
           maps groups by id, so a matched group takes a new id, once for
           each entry. A multiplied child keys on the id of its base. */
        if (e && e->base && !e->base->ambiguous) e->key.baseId = e->base->id;
        if (e && !e->ambiguous && (stands || detached >> e->family & 1) && (g->posed || g->previous != UINT32_MAX)) {
            if (!e->recut && e->prior) e->id = nextId++;
            e->recut = 1;
            e->prior = NULL;
            g->id = e->id;
            g->previous = UINT32_MAX;
            g->posed = 0;
            g->reason = stands ? "standing" : "detail-part";
        }
        if (g->previous != UINT32_MAX || g->posed) matches++;
        if (logging) port_log("group task=%llu index=%u view=%d source=%d id=%u prev=%u reason=%s pc=%08x part=%d bone=%d",
                              task, m->command.index, e ? (int)e->key.player : m->command.view, m->source,
                              g->id, g->previous, g->reason, m->command.pc, m->part, m->bone);
    }
    if (skip) return;
    const int now = (int)(next - pictures), before = (int)(last - pictures);
    port_pointsTask(side, words, commands, payload, bytes, views, now, before, logging);
    port_slidesTask(side, words, commands, payload, bytes, views, now, before, logging);
    if (logging) port_log("groups task=%llu matched=%u held=%u", task, matches, count - matches);
}
