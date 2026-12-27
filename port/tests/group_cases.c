/* GPU-free tests of the matcher used by the play walker. */
#include "../src/play/play_groups.h"
#include "port/host.h"
#include <math.h>
#include <string.h>

#define EXPECT(expr) do { if (!(expr)) port_fatal("groups line %d: %s", __LINE__, #expr); } while (0)
#define REASON(i, name) EXPECT(!strcmp(side.groups[i].reason, name))
enum { TARGET = 0x100000, LIMIT = 32 };
static ConkerSideList side;
static ConkerRange ranges[LIMIT];
static ConkerMatrix matrices[LIMIT];
static unsigned words[2*LIMIT+64];
static unsigned char payload[LIMIT*64];
static unsigned images; /* color images after the first one */

static void add(int view, ConkerSource source, int owner, int bone, unsigned flags) {
    unsigned i = side.matrixCount++;
    unsigned index = i + 1;
    ranges[i] = (ConkerRange){.source = source, .lifetime = 13, .owner = owner, .count = 10};
    matrices[i] = (ConkerMatrix){.command = {index, 0, view}, .range = (int)i, .source = source,
                                 .reason = SIDE_RESOLVED, .bone = bone, .part = 1};
    words[index*2] = 0xda380000 | flags;
    words[index*2+1] = 0x500000 + i*64;
    for (int j = 0; j < 4; j++) payload[i*64 + 10*j + 1] = 1;
    side.rangeCount = i+1;
}

static void setup(int views) {
    port_groupsStart(1, 0);
    images = 0;
    memset(payload, 0, sizeof(payload));
    side = (ConkerSideList){.submission = {.slot = 0, .swap = 1, .layout = views-1, .levelSerial = 1, .ticks = 2},
                            .matrices = matrices, .ranges = ranges};
    words[0] = 0xff000000;
    words[1] = TARGET;
    for (int v = 0; v < views; v++) {
        side.submission.cameras[v] = (ConkerCamera){.valid = 1, .target = -1, .lookAt = {0, 0, 1}, .fovX = 60};
        side.submission.actors[v].lifetime = 13;
        side.submission.players[v] = v;
        add(v, SIDE_PROJECTION, v, 0, 7);
        add(v, SIDE_VIEW, v, 0, 5);
        add(v, SIDE_ACTOR, v, 4, 3);
    }
}

static void submit(void) {
    side.submission.number++;
    port_groupsTask(&side, words, side.matrixCount+1+images, payload, sizeof(payload), TARGET, 0);
    if (side.submission.swap) port_groupsShown(TARGET, 0, 1, 0);
}

/* Set one 16.16 entry of the first view matrix in the copied packet. */
static void viewEntry(unsigned i, uint32_t value) {
    unsigned char *p = payload + 64 + 2*i;
    p[0] = value >> 24;
    p[1] = value >> 16;
    p[32] = value >> 8;
    p[33] = value;
}

/* The reads of a screen picture (port/rt64/feedback.h). hold submits two ordinary pictures and then one that ends with
   these commands. It gives the reason of the first model in that picture. */
static const char *hold(unsigned target, const unsigned *list, unsigned count) {
    setup(1);
    submit();
    submit();
    REASON(2, "match");
    unsigned start = side.matrixCount + 1;
    memcpy(words + 2*start, list, count * 8);
    side.submission.number++;
    port_groupsTask(&side, words, start + count, payload, sizeof(payload), target, 0);
    return side.groups[2].reason;
}

static void feedback(void) {
    enum { ECHO = 4, SAVE = 9, TINT = 4 };
    /* The words of the hangover scene: a strip of the last picture over this one, then this picture into the copy. */
    static const unsigned echo[][2] = {
        {0xfc11fe23, 0xfffff7fb}, {0xef000cff, 0x00504340}, {0xfd100000, 0x1000}, {0xfd100000, 0x1000 + 53*4*584},
        {0xff100123, 0x1000}, {0xfcffffff, 0xfffcf279}, {0xef000cff, 0x0f0a4000}, {0xfd100123, TARGET},
        {0xff100123, TARGET},
    };
    static const unsigned tint[][2] = {
        {0xff100123, TARGET}, {0xfc119623, 0xff2fffff}, {0xef000c0f, 0x0f0a4004}, {0xfd100123, TARGET},
    };
    unsigned list[2*SAVE][2], *flat = list[0];
#define HOLD(target, count) hold(target, flat, count)
#define SAME(a, b) EXPECT(!strcmp(a, b))
    /* setup gives the color image without a format. */
    list[0][0] = 0xff100123;
    list[0][1] = TARGET;
    memcpy(list + 1, echo, sizeof(echo));
    SAME(HOLD(TARGET, 1 + SAVE), "match");
    SAME(hold(TARGET, tint[0], TINT), "match");
    /* Both in one picture. */
    memcpy(list + 1 + SAVE, tint, sizeof(tint));
    SAME(HOLD(TARGET, 1 + SAVE + TINT), "match");
    /* Another target, or a second echo after the copy was written. */
    SAME(HOLD(2*TARGET, 1 + SAVE), "feedback");
    memcpy(list + 1 + SAVE, echo, ECHO * 8);
    SAME(HOLD(TARGET, 1 + SAVE + ECHO), "feedback");
    /* Each word is a part of the rule. A partial mode after the full one makes it unknown. */
    for (unsigned i = 0; i < 2*(1 + SAVE); i++) {
        if (i / 2 == SAVE) continue; /* no read follows */
        /* An echo strip can start anywhere in the copy, so move these two out of it. */
        unsigned flip = i == 7 ? 0x40000 : i == 9 ? 0x100000 : 4;
        flat[i] ^= flip;
        const char *reason = HOLD(TARGET, 1 + SAVE);
        if (strcmp(reason, "feedback")) port_fatal("groups: word %u: %s", i, reason);
        flat[i] ^= flip;
    }
    for (unsigned i = 0; i < 2*TINT; i++) {
        memcpy(list, tint, sizeof(tint));
        flat[i] ^= 4;
        SAME(HOLD(TARGET, TINT), "feedback");
    }
    memcpy(list, tint, sizeof(tint));
    memcpy(list + TINT, tint + TINT - 1, 8);
    list[TINT - 1][0] = 0xe3000a01;
    SAME(HOLD(TARGET, TINT + 1), "feedback");
    /* The other slot, as the pause picture reads it, and an own strip into a small image (visprobe.c). */
    memcpy(list, tint, sizeof(tint));
    list[3][1] = 2*TARGET;
    SAME(HOLD(TARGET, TINT), "feedback");
    list[3][1] = TARGET;
    list[0][1] = 0x500000;
    SAME(HOLD(TARGET, TINT), "feedback");
#undef HOLD
#undef SAME
}

static unsigned char skeleton[2][8*64];

/* Two pictures of actor 0 with a skeleton of 8 bones at detail level 0. */
static void levelStart(void) {
    side.poses = skeleton[0];
    side.submission.actors[0].bones = 8;
    side.submission.actors[0].skeleton = 5;
    submit();
    submit();
}

/* The next detail level of each model range of actor 0, with its pose. */
static void levelChange(void) {
    side.poses = skeleton[1];
    side.submission.actors[0].lod = 1;
    for (unsigned i = 0; i < side.matrixCount; i++)
        if (ranges[i].source != SIDE_PROJECTION && ranges[i].source != SIDE_VIEW) ranges[i].lod = 1;
}

static double arm = 420;
/* A camera that turns around the look-at point, 420 units away: DEGREES to the right in this picture, and the look input
   asked for RIGHT and UP. */
static void orbit(double degrees, float right, float up) {
    static double angle;
    ConkerSubmission *s = &side.submission;
    angle += degrees * 3.141592653589793 / 180;
    s->cameras[0].lookAt[2] = 0;
    s->cameras[0].eye[0] = (float)(arm*sin(angle));
    s->cameras[0].eye[2] = (float)(arm*cos(angle));
    viewEntry(0, (uint32_t)(int32_t)(65536*cos(angle)));
    viewEntry(10, (uint32_t)(int32_t)(65536*cos(angle)));
    viewEntry(2, (uint32_t)(int32_t)(65536*sin(angle)));
    viewEntry(8, (uint32_t)(int32_t)(-65536*sin(angle)));
    s->turned[0][0] = right;
    s->turned[0][1] = up;
    submit();
}

/* A turn that the look input explains is no cut, up to 12 degrees for each field. */
static void testTurns(void) {
    setup(1);
    orbit(0, 0, 0);
    orbit(17, 0, 0);
    REASON(2, "match");
    orbit(18, 0, 0); /* 131 units, and the limit is 128 */
    REASON(2, "eye");
    orbit(18, 18, 0);
    REASON(2, "match");
    orbit(-23, -23, 0);
    REASON(2, "match");
    orbit(23, 0, 23);
    REASON(2, "match");
    orbit(25, 25, 0); /* more than 12 degrees for each of the two fields */
    REASON(2, "eye");
    orbit(20, 18, 18); /* 25 degrees in all */
    REASON(2, "eye");
    orbit(50, 20, 0); /* the game turned more than the input explains */
    REASON(2, "eye");
    orbit(23, NAN, 0);
    REASON(2, "eye");
    arm = 180;
    orbit(18, 18, 0); /* a turn does not explain a shorter arm */
    REASON(2, "eye");
    arm = 300;
    orbit(18, 18, 0); /* but 120 units are a motion also without input */
    REASON(2, "match");
    arm = 420;
    orbit(0, 0, 0);
    REASON(2, "match");
    /* The free camera changed the side of a wall. That is a cut, however small the step is. */
    side.submission.cut[0] = 1;
    orbit(5, 0, 0);
    REASON(2, "side");
    side.submission.cut[0] = 0;
    orbit(5, 0, 0);
    REASON(2, "match");
    /* The eye stands still, and the view turns. The input does not change this limit. */
    ConkerCamera *c = &side.submission.cameras[0];
    memcpy(c->lookAt, c->eye, sizeof(c->eye));
    memset(c->eye, 0, sizeof(c->eye));
    side.submission.turned[0][0] = 0;
    submit();
    submit();
    REASON(2, "match");
    for (int i = 0; i < 4; i++) {
        double turn = (i < 2 ? 23 : 25) * 3.141592653589793 / 180;
        float x = c->lookAt[0], z = c->lookAt[2];
        c->lookAt[0] = (float)(x*cos(turn) + z*sin(turn));
        c->lookAt[2] = (float)(z*cos(turn) - x*sin(turn));
        side.submission.turned[0][0] = i & 1 ? 23 : 0;
        submit();
        REASON(2, i < 2 ? "match" : "turn");
    }
    side.submission.turned[0][0] = 0;
    /* Only the final view turns. */
    submit();
    viewEntry(0, (uint32_t)(int32_t)(65536*cos(1)));
    REASON(2, "match");
    memcpy(payload + 64, payload, 64);
    submit();
    viewEntry(0, 43412), viewEntry(5, 43412), viewEntry(1, 49097), viewEntry(4, (uint32_t)-49097); /* 48.5 degrees */
    submit();
    REASON(2, "view-turn");
}

static void mirror(uint32_t mode, float height) {
    ranges[3].plane[0] = mode;
    memcpy(&ranges[3].plane[1], &height, sizeof(height));
    submit();
}

/* A level mirror follows the ground under its actor and the surface of the water. */
static void testMirror(void) {
    setup(1);
    add(0, SIDE_REFLECTION, 0, 4, 3);
    mirror(2, 20);
    mirror(2, 21);
    REASON(3, "match");
    EXPECT(side.groups[3].previous == 4);
    const uint32_t id = side.groups[3].id;
    mirror(2, 5); /* 8 units a field */
    REASON(3, "match");
    EXPECT(side.groups[3].id == id);
    mirror(2, 21.5f);
    REASON(3, "mirror-height");
    REASON(2, "match");
    EXPECT(side.groups[3].previous == UINT32_MAX && side.groups[3].id != id);
    mirror(2, 21.5f);
    REASON(3, "match");
    side.submission.ticks = 1;
    mirror(2, 30);
    REASON(3, "mirror-height");
    mirror(2, __builtin_nanf(""));
    REASON(3, "mirror-height");
    /* Another kind of mirror, and a mirror with a place of its own. */
    mirror(1, 38);
    REASON(3, "new-or-gap");
    mirror(1, 38.5f);
    REASON(3, "new-or-gap");
    mirror(3, 38.5f);
    REASON(3, "new-or-gap");
    mirror(3, 39);
    REASON(3, "new-or-gap");
    mirror(3, 39);
    REASON(3, "match");
    /* The place of a level mirror stays in its key, and a new actor has a new mirror. */
    mirror(2, 39);
    ranges[3].plane[2]++;
    mirror(2, 39);
    REASON(3, "new-or-gap");
    side.submission.actors[0].lifetime++;
    mirror(2, 39);
    REASON(3, "spawn");
}

/* The matrices from here on draw into another image. */
static void target(uint32_t image) {
    unsigned index = side.matrixCount + 1 + images++;
    words[2*index] = 0xff000000;
    words[2*index+1] = image;
}

static void addInto(int view, ConkerSource source, int owner, int bone, unsigned flags) {
    unsigned from = side.matrixCount + 1, to = from + images, w[2] = {words[2*from], words[2*from+1]};
    add(view, source, owner, bone, flags);
    unsigned added[2] = {words[2*from], words[2*from+1]};
    memcpy(&words[2*from], w, sizeof(w));
    memcpy(&words[2*to], added, sizeof(added));
    matrices[side.matrixCount-1].command.index = to;
}

/* A light at this place that looks down: x and z of a point over its distance below the light. */
static void light(unsigned i, int x, int y, int z) {
    const int entries[16] = {[0] = 1, [7] = -1, [9] = 1, [12] = -x, [13] = -z, [15] = y};
    unsigned char *m = payload + 64*i;
    memset(m, 0, 64);
    for (int k = 0; k < 16; k++) {
        m[2*k] = (unsigned)entries[k] >> 8;
        m[2*k+1] = (unsigned)entries[k];
    }
}

/* Matrix 3 is the light of the silhouette and matrix 4 its bone. */
static void shadowSetup(void) {
    setup(1);
    target(LIVE_SHADOW);
    addInto(-1, SIDE_SHADOW, 0, 0, 7);
    matrices[3].reason = SIDE_SAVED;
    addInto(-1, SIDE_ACTOR, 0, 4, 3);
    light(3, 100, 600, -200);
}

/* A shadow moves with its actor, in the picture that its light sees. */
static void testShadow(void) {
    ConkerSubmission *s = &side.submission;
    shadowSetup();
    submit();
    REASON(3, "silhouette");
    REASON(4, "first");
    submit();
    REASON(3, "silhouette");
    REASON(4, "match");
    EXPECT(!side.groups[3].id && side.groups[3].previous == UINT32_MAX);
    EXPECT(side.groups[4].id && side.groups[4].id != side.groups[2].id && side.groups[4].previous == 6);
    /* A light that moves fast or changes to another one: the shadow still moves with its actor. */
    light(3, 1100, 600, 800);
    submit();
    REASON(4, "match");
    EXPECT(side.groups[4].previous == 6);
    light(3, -900, 900, -1200);
    submit();
    REASON(4, "match");
    light(3, 228, 600, -71);
    submit();
    REASON(4, "match");
    /* The light is 600 units above the feet: 12 of 32 texels are 225 units. */
    s->ticks = 4;
    s->actors[0].root[0] += 224;
    submit();
    REASON(4, "match");
    s->actors[0].root[0] += 226;
    submit();
    REASON(4, "shadow-edge");
    REASON(2, "match");
    s->actors[0].root[2] -= 226;
    submit();
    REASON(4, "shadow-edge");
    s->actors[0].root[1] = 600; /* at the light */
    s->actors[0].root[2] += 100;
    s->ticks = 6;
    submit();
    REASON(4, "root");
    submit();
    REASON(4, "shadow-edge");
    s->actors[0].root[1] = 700; /* above the light */
    submit();
    submit();
    REASON(4, "shadow-edge");
    s->actors[0].root[1] = 300;
    submit();
    submit();
    REASON(4, "match");
    s->ticks = 2;
    memset(payload + 64*3, 0, 64); /* no light */
    submit();
    REASON(4, "shadow-edge");
    light(3, 228, 600, -71);
    submit();
    REASON(4, "match");
    /* It holds with its actor: another actor in the slot, another place, a cut of the camera. */
    s->actors[0].lifetime++;
    submit();
    REASON(4, "spawn");
    s->actors[0].teleport++;
    submit();
    REASON(4, "teleport");
    s->actors[0].root[0] += 129;
    submit();
    REASON(4, "root");
    s->cameras[0].eye[0] += 129;
    submit();
    REASON(4, "eye");
    s->paused = 1;
    submit();
    REASON(4, "paused");
    s->paused = 0;
    submit();
    submit();
    REASON(4, "match");

    /* An actor that comes into view stands still in the in-between pictures, and so does its shadow. */
    side.matrixCount = 5;
    const ConkerMatrix body = matrices[2];
    matrices[2].source = SIDE_IDENTITY;
    matrices[2].reason = SIDE_FIXED;
    submit();
    REASON(4, "match"); /* only the shadow is in view */
    matrices[2] = body;
    submit();
    REASON(2, "visibility");
    REASON(4, "standing");
    EXPECT(side.groups[4].previous == UINT32_MAX && !side.groups[4].posed);
    submit();
    REASON(4, "match");

    /* A second light of the same actor has a shadow of its own. */
    target(LIVE_SHADOW);
    addInto(-1, SIDE_SHADOW, 1, 0, 7);
    matrices[5].reason = SIDE_SAVED;
    addInto(-1, SIDE_ACTOR, 0, 4, 3);
    ranges[6] = ranges[4];
    light(5, -900, 600, 0);
    submit();
    REASON(4, "match");
    REASON(6, "new-or-gap");
    submit();
    REASON(4, "match");
    REASON(6, "match");
    EXPECT(side.groups[4].id != side.groups[6].id && side.groups[4].previous != side.groups[6].previous);

    /* The shadow of another actor comes and goes: this one keeps its number. */
    shadowSetup();
    s->actors[1].lifetime = 13;
    target(LIVE_SHADOW);
    addInto(-1, SIDE_SHADOW, 1, 0, 7);
    matrices[5].reason = SIDE_SAVED;
    addInto(-1, SIDE_ACTOR, 1, 4, 3);
    light(5, 100, 600, 0);
    submit();
    submit();
    REASON(4, "match");
    REASON(6, "match");
    matrices[3].source = SIDE_UNKNOWN;
    submit();
    REASON(4, "offscreen");
    REASON(6, "match");
    submit(); /* the last picture had one shadow of this actor and none of the other */
    REASON(6, "match");

    /* The detail level changes: the bones of the skeleton take over, as for the actor. */
    shadowSetup();
    levelStart();
    levelChange();
    submit();
    REASON(4, "detail-level");
    EXPECT(side.groups[4].posed && side.groups[2].posed);
    /* A part of the actor without a pose holds the actor, and its shadow with it. */
    shadowSetup();
    addInto(-1, SIDE_ACTOR, 0, 8, 3); /* the skeleton has 8 bones */
    levelStart();
    levelChange();
    submit();
    EXPECT(side.groups[2].posed && side.groups[4].posed);
    REASON(5, "new-or-gap");
    /* A shadow that is new in this picture has no earlier picture, so it holds and does not take the bones. */
    shadowSetup();
    matrices[3].source = SIDE_UNKNOWN; /* no shadow yet */
    levelStart();
    matrices[3].source = SIDE_SHADOW;
    levelChange();
    submit();
    REASON(2, "detail-level");
    REASON(4, "new-or-gap");
    EXPECT(side.groups[2].posed && !side.groups[4].posed && side.groups[4].previous == UINT32_MAX);
    /* The same for the shadow of a second light. The first shadow takes the bones. */
    shadowSetup();
    target(LIVE_SHADOW);
    addInto(-1, SIDE_SHADOW, 1, 0, 7);
    matrices[5].reason = SIDE_SAVED;
    addInto(-1, SIDE_ACTOR, 0, 4, 3);
    light(5, -900, 600, 0);
    matrices[5].source = SIDE_UNKNOWN;
    levelStart();
    matrices[5].source = SIDE_SHADOW;
    levelChange();
    submit();
    REASON(4, "detail-level");
    REASON(6, "new-or-gap");
    EXPECT(side.groups[4].posed && !side.groups[6].posed && side.groups[6].previous == UINT32_MAX);

    /* Split screen, another image, another projection and a second actor hold as before. */
    shadowSetup();
    s->layout = s->players[1] = 1;
    submit();
    submit();
    REASON(4, "split");
    REASON(2, "match");
    shadowSetup();
    words[2*4+1] = 0x300000;
    submit();
    submit();
    REASON(4, "offscreen");
    shadowSetup();
    matrices[3].source = SIDE_UNKNOWN;
    submit();
    submit();
    REASON(4, "offscreen");
    shadowSetup();
    s->actors[1].lifetime = 13;
    addInto(-1, SIDE_ACTOR, 1, 4, 3);
    submit();
    submit();
    REASON(4, "match");
    REASON(5, "silhouette");
}

void testGroups(void) {
    ConkerSubmission *s = &side.submission;
    testShadow();
    setup(4);
    submit();
    REASON(0, "first");
    EXPECT(side.groups[0].id == side.groups[1].id && side.groups[0].id != side.groups[3].id);
    EXPECT(side.groups[0].previous == UINT32_MAX);
    s->cameras[2].buildSnap = 1;
    submit();
    for (int i = 0; i < 12; i++) {
        EXPECT(side.groups[i].previous == (i/3 == 2 ? UINT32_MAX : (unsigned)i + 1));
    }
    REASON(8, "snap");
    s->players[0] = 1;
    s->players[1] = 0;
    submit();
    REASON(0, "player");
    REASON(6, "match");
    s->cameras[3].snapTimer = 3;
    submit();
    REASON(9, "snap-timer");
    /* The timer keeps its value: a cut only if the camera moves. */
    submit();
    REASON(9, "match");
    s->cameras[3].eye[0] += 1;
    submit();
    REASON(9, "snap-timer");
    s->cameras[3].lookAt[1] += 1;
    submit();
    REASON(9, "snap-timer");
    s->cameras[3].fovY += 1;
    submit();
    REASON(9, "snap-timer");
    s->cameras[3].fovX += 1;
    submit();
    REASON(9, "snap-timer");
    s->cameras[3].eye[1] += 1;
    submit();
    REASON(9, "snap-timer");
    s->cameras[3].eye[2] += 1;
    submit();
    REASON(9, "snap-timer");
    s->cameras[3].snapTimer--;
    submit();
    REASON(9, "match");
    s->cameras[3].snapTimer++;
    submit();
    REASON(9, "snap-timer");
    s->cameras[3].snapTimer = 0;
    submit();
    REASON(9, "match");
    s->cameras[1].rectangle[0]++;
    submit();
    REASON(4, "viewport");
    REASON(1, "match");
    s->cameras[1].reset++;
    submit();
    REASON(3, "camera-reset");
    s->cameras[1].flags |= 4;
    submit();
    REASON(4, "special-snap");
    s->layout = 2;
    submit();
    REASON(0, "layout");
    REASON(9, "no-view");

    setup(1);
    s->ticks = 1;
    submit();
    /* Shake the final view by ten degrees and back without moving the
       look vector. A half-turn on the same axis must cut. */
    viewEntry(0, 64540); /* cos(10 degrees) */
    viewEntry(5, 64540);
    viewEntry(1, 11380); /* sin(10 degrees) */
    viewEntry(4, -11380);
    submit();
    REASON(2, "match");
    memcpy(payload + 64, payload, 64);
    submit();
    REASON(2, "match");
    viewEntry(0, -65536);
    viewEntry(5, -65536);
    submit();
    REASON(2, "view-turn");
    add(0, SIDE_PROJECTION, 0, 0, 7);
    add(0, SIDE_VIEW, 0, 0, 5);
    submit();
    REASON(0, "duplicate-camera");
    REASON(2, "duplicate-camera");

    setup(1);
    add(0, SIDE_ACTOR, 0, 3, 3);
    add(0, SIDE_ATTACHMENT, 0, 0, 3);
    add(0, SIDE_EFFECT, 0, 1, 3);
    ranges[5].effectType = 80;
    ranges[5].family = 1;
    add(0, SIDE_WORLD, 0, 0, 3);
    add(0, SIDE_EFFECT, 0, 0, 3);
    ranges[7].effectType = 75;
    ranges[7].floorKnown = 1;
    ranges[7].family = 1;
    add(0, SIDE_REFLECTION, 0, 4, 3);
    ranges[8].plane[0] = 1;
    submit();
    matrices[2].bone = 3;
    matrices[3].bone = 4;
    ranges[2].base += 128;
    s->slot = s->buffer = 1;
    submit();
    EXPECT(side.groups[2].previous == 4 && side.groups[3].previous == 3);
    EXPECT(side.groups[3].id != side.groups[8].id);
    ranges[7].floor[0]++;
    submit();
    REASON(7, "floor");
    REASON(3, "match");
    payload[8*64] = payload[8*64+1] = 255;
    submit();
    REASON(8, "handedness");
    s->actors[0].root[0] = 1000;
    submit();
    for (int i = 2; i < 9; i++) EXPECT((side.groups[i].previous == UINT32_MAX) == (i != 6));
    REASON(2, "root");
    REASON(1, "match");
    /* Wrap through zero, then turn exactly 22.5 degrees per field. */
    s->actors[0].angle = 359;
    submit();
    REASON(2, "match");
    s->actors[0].angle = 44;
    submit();
    REASON(2, "match");
    s->actors[0].angle += 180;
    submit();
    REASON(2, "root-turn");
    REASON(4, "root-turn");
    REASON(1, "match");
    s->actors[0].lifetime++;
    submit();
    REASON(4, "spawn");
    s->actors[0].parentBone++;
    submit();
    REASON(5, "parent");
    s->actors[0].model++;
    submit();
    REASON(8, "model");
    s->actors[0].teleport++;
    submit();
    REASON(3, "teleport");
    ranges[5].lifetime++;
    ranges[8].plane[0] = UINT32_MAX;
    submit();
    REASON(5, "new-or-gap");
    REASON(8, "mirror-plane");
    matrices[2].reason = SIDE_LIFETIME; /* a valid range is insufficient */
    matrices[3].mixedQuad = 1;
    submit();
    EXPECT(side.groups[2].id == 0 && side.groups[3].id == 0);
    REASON(2, "lifetime");
    REASON(3, "mixed-quad");

    setup(1);
    add(0, SIDE_EFFECT, 0, 0, 3);
    add(0, SIDE_EFFECT, 0, 0, 1);
    ranges[3].effectType = ranges[4].effectType = 6;
    ranges[4].piece = 1;
    submit();
    submit();
    EXPECT(side.groups[4].previous == 5);
    ranges[3].lifetime++;
    submit();
    REASON(4, "new-or-gap");
    matrices[3].reason = SIDE_LIFETIME;
    submit();
    REASON(4, "multiply-base");
    matrices[1].reason = SIDE_LIFETIME;
    submit();
    REASON(0, "screen-projection");
    REASON(1, "lifetime");
    REASON(2, "screen-pass");

    setup(1);
    add(0, SIDE_ACTOR, 0, 4, 3);
    submit();
    EXPECT(side.groups[2].id && side.groups[2].id == side.groups[3].id);
    submit();
    EXPECT(side.groups[2].previous == 3 && side.groups[3].previous == 4);
    payload[3*64+25] = 2;
    submit();
    EXPECT(!side.groups[2].id && !side.groups[3].id);
    REASON(2, "duplicate");
    matrices[3].offset = 16;
    submit();
    EXPECT(side.groups[2].id && side.groups[2].id != side.groups[3].id);
    side.matrixCount = 2;
    submit();
    side.matrixCount = 4;
    submit();
    REASON(2, "visibility");
    s->levelSerial++;
    submit();
    REASON(2, "level");
    s->paused = 1;
    submit();
    REASON(1, "paused");
    s->paused = 0;
    submit();
    REASON(0, "resume");
    port_groupsShown(TARGET, 0, 0, 0);
    submit();
    REASON(0, "match");
    port_groupsShown(TARGET, 1, 1, 0);
    submit();
    REASON(0, "black");
    s->swap = 0;
    submit();
    REASON(0, "no-swap");
    s->swap = 1;
    submit();
    REASON(0, "task-gap");
    s->number++;
    submit();
    REASON(2, "task-gap");
    s->scene = 1;
    submit();
    REASON(0, "scene-entry");
    s->track++;
    submit();
    REASON(2, "track");
    s->sceneTime += 2;
    submit();
    REASON(0, "match");
    submit(); /* no scene update, both time values unchanged */
    REASON(0, "match");
    s->sceneTime += 30;
    submit();
    REASON(0, "scene-time");
    s->sceneTime = 0;
    submit();
    REASON(1, "scene-restart");
    s->scene = 0;
    submit();
    REASON(0, "scene-exit");
    s->cameras[0].mode++;
    submit();
    REASON(2, "mode");
    s->cameras[0].target++;
    submit();
    REASON(2, "target");
    s->actors[0].lifetime++;
    submit();
    REASON(0, "target");
    REASON(2, "target");
    submit();
    REASON(0, "match");
    s->cameras[0].eye[1] = 400;
    submit();
    REASON(2, "eye");
    s->cameras[0].lookAt[1] = 800;
    submit();
    REASON(2, "turn");
    s->cameras[0].fovX += 2.5f;
    submit();
    REASON(2, "match");
    s->cameras[0].fovX += 20;
    submit();
    REASON(2, "lens");

    setup(1);
    add(0, SIDE_IDENTITY, 0, 0, 3);
    matrices[3].reason = SIDE_FIXED;
    add(0, SIDE_TRAIL, 0, 0, 3);
    matrices[4].reason = SIDE_SAVED;
    add(0, SIDE_HUD, 0, 0, 7);
    matrices[5].reason = SIDE_SCREEN;
    add(0, SIDE_EFFECT, 0, 0, 3);
    add(0, SIDE_PROJECTION, 0, 0, 7);
    add(0, SIDE_ACTOR, 0, 0, 3);
    submit();
    for (int i = 3; i <= 8; i++) EXPECT(!side.groups[i].id);
    REASON(6, "screen-pass");
    REASON(7, "screen-projection");
    words[0] = 0xfd000000;
    submit();
    REASON(2, "feedback");
    words[0] = 0xff000000;
    submit();
    REASON(2, "task-gap");
    s->ticks = 7;
    submit();
    REASON(2, "field-gap");
    /* A new detail level draws the same skeleton with other commands.
       Each bone takes its own pose of the previous picture. */
    for (int k = 0; k < 2; k++)
        for (int b = 0; b < 8; b++) skeleton[k][b*64 + 3] = (unsigned char)(16*k + b + 1);
    setup(1);
    side.poses = skeleton[0];
    s->actors[0].bones = 8;
    s->actors[0].skeleton = 5;
    submit();
    submit();
    REASON(2, "match");
    EXPECT(!side.groups[2].posed);
    side.poses = skeleton[1];
    s->actors[0].lod = ranges[2].lod = 1;
    submit();
    REASON(2, "detail-level");
    EXPECT(side.groups[2].posed && side.groups[2].id && side.groups[2].previous == UINT32_MAX);
    EXPECT(!memcmp(side.groups[2].pose, skeleton[0] + 4*64, 64));
    REASON(1, "match");
    submit();
    REASON(2, "match");
    EXPECT(!side.groups[2].posed);
    /* Another skeleton, or no copy of it, still cuts. */
    s->actors[0].lod = ranges[2].lod = 2;
    s->actors[0].skeleton = 6;
    submit();
    REASON(2, "model");
    EXPECT(!side.groups[2].posed);
    s->actors[0].lod = ranges[2].lod = 1;
    s->actors[0].bones = 0;
    submit();
    REASON(2, "model");
    /* A bone outside the copied skeleton cuts as a new group. */
    s->actors[0].bones = 4;
    submit();
    s->actors[0].lod = ranges[2].lod = 0;
    submit();
    REASON(2, "new-or-gap");
    EXPECT(!side.groups[2].posed);
    /* Another number of bones is another skeleton. */
    setup(1);
    levelStart();
    levelChange();
    s->actors[0].bones = 6;
    submit();
    REASON(2, "model");
    EXPECT(!side.groups[2].posed);
    /* A cut of the actor or of the view comes before the pose. */
    setup(1);
    levelStart();
    levelChange();
    s->actors[0].teleport++;
    submit();
    REASON(2, "teleport");
    EXPECT(!side.groups[2].posed);
    setup(1);
    levelStart();
    levelChange();
    s->actors[0].lifetime++;
    submit();
    REASON(2, "spawn");
    EXPECT(!side.groups[2].posed);
    setup(1);
    levelStart();
    levelChange();
    s->number++;
    submit();
    REASON(2, "task-gap");
    EXPECT(!side.groups[2].posed);
    /* A part without a pose holds the whole actor, so that no part
       stays still while the bones move: a reflection, */
    setup(1);
    add(0, SIDE_REFLECTION, 0, 4, 3);
    ranges[3].plane[0] = 1;
    levelStart();
    REASON(3, "match");
    levelChange();
    submit();
    REASON(3, "new-or-gap");
    REASON(2, "detail-part");
    EXPECT(!side.groups[2].posed && !side.groups[3].posed);
    /* The attachments keep detail level 0, so they would still match: they
       are cut too, with a new id. Their multiplied child matches again in
       the next picture. */
    setup(1);
    add(0, SIDE_ATTACHMENT, 0, 0, 3);
    add(0, SIDE_ATTACHMENT, 0, 1, 1);
    add(0, SIDE_REFLECTION, 0, 4, 3);
    ranges[5].plane[0] = 1;
    levelStart();
    REASON(3, "match");
    REASON(4, "match");
    const uint32_t attached = side.groups[3].id, child = side.groups[4].id;
    levelChange();
    ranges[3].lod = ranges[4].lod = 0;
    submit();
    REASON(2, "detail-part");
    REASON(3, "detail-part");
    REASON(4, "detail-part");
    REASON(5, "new-or-gap");
    for (int i = 2; i < 6; i++) EXPECT(side.groups[i].previous == UINT32_MAX && !side.groups[i].posed);
    EXPECT(side.groups[3].id && side.groups[3].id != attached && side.groups[4].id && side.groups[4].id != child);
    submit();
    REASON(2, "match");
    REASON(3, "match");
    REASON(4, "match");
    REASON(5, "match");
    /* A child actor of a held actor is held too, with a new id. */
    setup(1);
    add(0, SIDE_ACTOR, 1, 3, 3);
    add(0, SIDE_REFLECTION, 0, 4, 3);
    ranges[4].plane[0] = 1;
    s->actors[1].lifetime = 13;
    s->actors[1].parent = 1;
    levelStart();
    REASON(3, "match");
    const uint32_t rider = side.groups[3].id;
    levelChange();
    ranges[3].lod = 0;
    submit();
    REASON(2, "detail-part");
    REASON(3, "detail-part");
    REASON(4, "new-or-gap");
    EXPECT(side.groups[3].previous == UINT32_MAX && side.groups[3].id && side.groups[3].id != rider);
    submit();
    REASON(3, "match");
    s->actors[1] = (ConkerActor){0};
    /* A cycle of parent links, and a parent out of range, never reach the
       held actor. Their own groups have no proved parent. */
    setup(1);
    add(0, SIDE_ACTOR, 1, 3, 3);
    add(0, SIDE_ACTOR, 3, 3, 3);
    add(0, SIDE_REFLECTION, 0, 4, 3);
    ranges[5].plane[0] = 1;
    s->actors[1] = (ConkerActor){.lifetime = 13, .parent = 3};
    s->actors[2] = (ConkerActor){.lifetime = 14, .parent = 2};
    s->actors[3] = (ConkerActor){.lifetime = 15, .parent = 200};
    levelStart();
    levelChange();
    submit();
    REASON(2, "detail-part");
    REASON(3, "unproved-parent");
    REASON(4, "unproved-parent");
    REASON(5, "new-or-gap");
    for (int i = 1; i < 4; i++) s->actors[i] = (ConkerActor){0};
    /* a multiplied child of a posed bone, */
    setup(1);
    add(0, SIDE_ACTOR, 0, 5, 1);
    levelStart();
    REASON(3, "match");
    levelChange();
    submit();
    REASON(3, "new-or-gap");
    REASON(2, "detail-part");
    EXPECT(!side.groups[2].posed && !side.groups[3].posed);
    /* and a bone that the picture loads twice with other values. */
    setup(1);
    add(0, SIDE_ACTOR, 0, 5, 3);
    add(0, SIDE_ACTOR, 0, 5, 3);
    payload[4*64] = 1;
    levelStart();
    REASON(2, "match");
    REASON(4, "duplicate");
    levelChange();
    submit();
    REASON(2, "detail-part");
    REASON(3, "duplicate");
    EXPECT(!side.groups[2].posed && !side.groups[3].posed);

    setup(1);
    add(0, SIDE_SKY, 0, 0, 7);
    s->skyMode = 2;
    payload[23] = payload[29] = 1;
    payload[31] = 0;
    memcpy(payload + 3*64, payload, 64);
    submit();
    submit();
    REASON(3, "match");
    EXPECT(side.groups[3].rotation[4] == 1);
    payload[3*64+1] = 2;
    submit();
    REASON(3, "sky-split");
    testTurns();
    feedback();
    testMirror();
    port_groupsStart(0, 0);
}
