/* Drive the same send, start, walker and task handoff as RT64 play.
   All display lists and game objects here are synthetic. */
#include <ultra64.h>
#include <string.h>
#include "conker/actor.h"
#include "conker/attach.h"
#include "conker/boot.h"
#include "conker/camera.h"
#include "conker/cutscene.h"
#include "conker/effect.h"
#include "conker/env.h"
#include "conker/game.h"
#include "conker/gfx.h"
#include "conker/heap.h"
#include "conker/hud.h"
#include "conker/level.h"
#include "conker/model.h"
#include "conker/sched.h"
#include "conker/swarm.h"
#include "conker/view.h"
#include "port/host.h"
#include "port/memory.h"
#include "../rt64/inproc.h"
#include "../rt64/matrix_log.h"
#include "../src/play/play_ranges.h"
#include "../src/play/play_side.h"

#define EXPECT(expr) do { if (!(expr)) port_fatal("play_side line %d: %s", __LINE__, #expr); } while (0)

extern OSScTask gGfxTasks[2];
extern Mtx *gHudClockMtx;
static unsigned received;
static uint64_t actorLife, effectLife;
static Gfx *root[2], *part, *nested;
static u32 *parts;
static PuffQuadEffect *puff;
static ActorCtl control;

static u32 word(const void *p) {
    return (u32)(uintptr_t)p;
}

void conker_gpu_vi(const uint32_t regs[14], const uint16_t *pixels, const uint32_t *comparison) {
    (void)regs;
    (void)pixels;
    (void)comparison;
    port_fatal("unexpected VI");
}

/* A CPU write of a framebuffer before a task (live_rdp.c): nothing to check here. */
void conker_gpu_write(uint32_t address, const uint16_t *pixels, uint32_t count) {
    (void)address;
    (void)pixels;
    (void)count;
}

void conker_gpu_task(const uint32_t header[6], const uint32_t *commands, const uint8_t *payload,
                     const uint16_t *colors[2], uint32_t pixels, const ConkerSideList *side) {
    extern int pointHooksTask(const uint32_t *, const ConkerSideList *);
    (void)colors;
    if (pointHooksTask(commands, side)) return;
    EXPECT(side && pixels == 16 && header[1] == ++received);
    const ConkerSubmission *s = &side->submission;
    /* The turns by the player belong to the first task alone: the next one starts at 0. */
    const float want[4][2] = {{4.0f, -1.0f}, {7.0f, 0.0f}};
    for (int player = 0; player < 4; player++)
        for (int axis = 0; axis < 2; axis++)
            EXPECT(s->turned[player][axis] == (received == 1 ? want[player][axis] : 0.0f));
    for (int player = 0; player < 4; player++) EXPECT(s->cut[player] == (received == 1 && player == 1));
    const ConkerMatrix *m = side->matrices;
    unsigned loads = 0;
    for (unsigned i = 0; i < header[2] / 2; i++) {
        if (commands[2 * i] >> 24 != G_MTX) continue;
        EXPECT(loads < side->matrixCount && m[loads].command.index == i);
        u32 dest = commands[2 * i + 1];
        EXPECT(dest >= 0x500000 && dest - 0x500000 + 64 <= header[3]);
        EXPECT(dest != m[loads].address);
        if (loads == 2) EXPECT(payload[dest - 0x500000 + 3] == 0x5a);
        loads++;
    }
    EXPECT(loads == side->matrixCount && loads == 15);
    EXPECT(side->drawCount == 4);
    EXPECT(side->draws[0].command.index == 1 && side->draws[1].command.index == 3);
    EXPECT(side->draws[2].command.index == m[0].command.index && side->draws[2].matrix == m[0].address);
    EXPECT(side->draws[3].command.index == m[1].command.index && side->draws[3].matrix == m[1].address);
    if (host_getenv("CONKER_MATRIX_LOG")) logMatrices(received, side);
    if (received == 5) {
        EXPECT(!s->number && s->slot == -1);
        for (unsigned i = 0; i < loads; i++) EXPECT(m[i].reason == SIDE_NO_SUBMISSION);
        return;
    }
    int b = received == 2;
    EXPECT(s->number == received && s->slot == b && s->buffer == b && s->swap == !b);
    EXPECT(s->begin == word(root[b]) && s->end == s->begin + gGfxTasks[b].list.t.data_size);
    EXPECT(s->target == word(gFramebuffers[b]) && s->level == 30 + b);
    EXPECT(s->layout == 1 && s->players[0] == 1 && s->players[1] == 0);
    EXPECT(s->cameras[1].valid && s->cameras[1].mode == 8 && s->cameras[1].snap == 2 + b);
    EXPECT(s->cameras[0].snapTimer == 3 && s->track == 9);
    EXPECT(m[0].source == SIDE_PROJECTION && m[1].source == SIDE_VIEW);
    EXPECT(m[0].command.index == 5 && m[1].command.index == 6);
    EXPECT(m[0].command.view == 1 && m[1].command.view == 1);
    EXPECT(m[2].command.index == 7 && m[3].command.index == 8 && m[4].command.index == 10);
    EXPECT(m[2].command.view == 1 && m[3].command.view == 1 && m[4].command.view == 0);
    for (int i = 2; i <= 4; i++) {
        EXPECT(m[i].command.pc == word(nested) && m[i].list == word(nested));
        EXPECT(m[i].operand == 0x03000000 && m[i].address == word(gBonePools[b]) + (b + 1) * 64);
        EXPECT(m[i].source == SIDE_ACTOR && m[i].reason == SIDE_RESOLVED);
        EXPECT(m[i].part == 1 && m[i].bone == 0 && m[i].range >= 0);
        EXPECT(side->ranges[m[i].range].owner == (received == 4));
    }
    uint64_t life = side->ranges[m[2].range].lifetime;
    EXPECT(life && (received == 2 ? life == actorLife : life != actorLife));
    actorLife = life;
    EXPECT(m[5].source == SIDE_ATTACHMENT && m[5].address == m[2].address && m[5].part == 0);
    EXPECT(m[6].source == SIDE_WORLD && side->ranges[m[6].range].owner == 1);
    EXPECT(m[7].source == SIDE_EFFECT && m[7].bone == 2);
    life = side->ranges[m[7].range].lifetime;
    EXPECT(life && (received == 1 || received == 3 ? life != effectLife : life == effectLife));
    effectLife = life;
    EXPECT(m[8].source == SIDE_UNKNOWN && m[8].reason == SIDE_BINDING && m[8].range == -1);
    if (b) EXPECT(m[8].segment3 == m[7].address && m[8].address == m[7].address);
    for (int i = 9; i <= 10; i++) {
        EXPECT(m[i].source == SIDE_HUD && m[i].reason == SIDE_SCREEN);
        EXPECT(side->ranges[m[i].range].lifetime != 0);
    }
    EXPECT(m[11].source == SIDE_REFLECTION && m[11].reason == SIDE_RESOLVED && m[11].part == 0);
    const ConkerRange *mirror = &side->ranges[m[11].range];
    EXPECT(mirror->lifetime == side->ranges[m[5].range].lifetime);
    EXPECT(mirror->matrixLifetime && mirror->matrixLifetime != mirror->lifetime);
    EXPECT(m[12].source == SIDE_HUD && m[12].reason == SIDE_SCREEN && m[12].part == 0);
    EXPECT(m[13].source == SIDE_IDENTITY && m[13].reason == SIDE_FIXED);
    EXPECT(m[14].address == m[7].address && m[14].operand == 0x10000);
    EXPECT(m[14].reason == SIDE_BINDING && m[14].range == -1);
}

static void sendTask(int b, Actor *a) {
    gDrawBufferIndex = b;
    level = 30 + b;
    camera_global_Cameras[1].Snap = 2 + b;
    actor_resetBonePool();
    gBonePoolCursor += (b + 1) * 64;
    u32 bones = word(gBonePoolCursor);
    a->ob_matrix_ptr = (MtxF *)gBonePoolCursor;
    *gBonePoolCursor = 0x5a;
    gBonePoolCursor += 64;
    gBoneMatricesUsed = b + 2;
    a->type = ACTOR_TYPE_PLAYER;
    a->unique_id = (a - movement_obj) + 1;
    /* actor_swapSlots moves both attachments to the new owner. */
    EXPECT(gAttachments->ownerId == a->unique_id && gAttachments->next->ownerId == a->unique_id);
    a->character_type = 2;
    a->hiddenParts = 1;
    a->modelData[0][b] = (u8 *)part + 0x38;
    parts[0] = parts[1] = word(part);

    Gfx *p = root[b];
    gSPSegment(p++, 0, 0);
    gDPSetColorImage(p++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 4, word(gFramebuffers[b]));
    gDPSetScissor(p++, G_SC_NON_INTERLACE, 0, 0, 4, 4);
    gDPSetOtherMode(p++, 0x300000, 0);
    gDPFillRectangle(p++, 0, 0, 1, 1); /* no fill color, so software stops */
    gSPViewport(p++, word(&gViews[1].viewports[b]));
    gSPMatrix(p++, word(&gViews[1].projectionMtx[b]), G_MTX_PROJECTION | G_MTX_LOAD);
    gSPMatrix(p++, word(&gViewMtxBuffers[b][1]), G_MTX_PROJECTION | G_MTX_MUL);
    gSPSegment(p++, 3, bones);
    gSPSegment(p++, 1, word(part));
    gSPDisplayList(p++, word(part));
    gSPDisplayList(p++, word(part));
    gSPViewport(p++, word(&gViews[0].viewports[b]));
    gSPDisplayList(p++, word(part));
    gSPSegment(p++, 1, word(gAttachments->vtx[b]));
    gSPDisplayList(p++, word(part));
    gSPMatrix(p++, word(&(*gObjectMtxBuffers[b])[1]), G_MTX_LOAD);
    gSPMatrix(p++, word(&puff->mtx[2]), G_MTX_LOAD);
    if (b) {
        /* The same address is valid for a direct load, but not for this model. */
        gSPSegment(p++, 3, word(&puff->mtx[2]));
    } else {
        gSPSegment(p++, 1, word(part) + 8);
    }
    gSPDisplayList(p++, word(part)); /* wrong binding */
    gSPMatrix(p++, word(&gHudBlockDebris->mtx[b]), G_MTX_LOAD);
    gSPMatrix(p++, word(&gHudClockMtx[b]), G_MTX_LOAD);
    gSPSegment(p++, 1, word(gAttachments->vtx[b]));
    gSPSegment(p++, 3, word(gAttachments->next->reflMtx[b]));
    gSPDisplayList(p++, word(part));
    gSPSegment(p++, 1, word(gHudCashModel->segment1Base));
    gSPSegment(p++, 3, word(gHudCashModel->anim->partMtx[b]));
    gSPDisplayList(p++, word(part));
    gSPBranchList(p++, word(nested + 2));
    gSPMatrix(p++, bones, G_MTX_LOAD); /* the branch discards this */
    gSPEndDisplayList(p++);
    gSPMatrix(p, bones, G_MTX_LOAD); /* beyond the submitted extent */

    OSScTask *task = &gGfxTasks[b];
    task->flags = b ? 0 : OS_SC_SWAPBUFFER;
    task->framebuffer = gFramebuffers[b];
    task->list.t.type = M_GFXTASK;
    task->list.t.data_ptr = (u64 *)root[b];
    task->list.t.data_size = (p - root[b]) * sizeof(Gfx);
    task->list.t.ucode = gUcodeText;
    task->list.t.ucode_data = gUcodeData;
    task->list.t.ucode_data_size = 0x800;
    EXPECT(osSendMesg(&gSchedTaskQueue, task, OS_MESG_BLOCK) == 0);
    parts[1] = 0; /* only the send-time snapshot can resolve the part */
    camera_global_Cameras[1].Snap = 0;
    level = -1;
}

static void startTask(void) {
    OSMesg msg;
    EXPECT(osRecvMesg(&gSchedTaskQueue, &msg, OS_MESG_NOBLOCK) == 0);
    osSpTaskStartGo(&((OSScTask *)msg)->list);
}

static SideSlot snapshot;

static void capture(void) {
    snapshot.side = (ConkerSideList){.submission = {.begin = word(root[0])}};
    snapshot.partCount = 0;
    port_sideSnapshot(&snapshot);
}

static const ConkerRange *rangeAt(ConkerSource source, const void *base) {
    for (unsigned i = 0; i < snapshot.side.rangeCount; i++) {
        const ConkerRange *r = &snapshot.ranges[i];
        if (r->source == source && r->base == word(base)) return r;
    }
    return NULL;
}

static int swarmModel(const SwarmActor *member) {
    capture();
    const ConkerRange *r = rangeAt(SIDE_EFFECT, member->mtx);
    EXPECT(r);
    return r->model;
}

static void testSnapshots(void) {
    Camera *cam = camera_global_Cameras;
    Actor *actor = movement_obj + 1;
    cam->mv = &control;
    cam->CharPtr = movement_obj;
    cam->CharIndex = 0;
    camera_attachToObject(cam, 1);
    capture();
    EXPECT(cam->CharIndex == 0 && snapshot.side.submission.cameras[0].target == 1);
    EXPECT(snapshot.side.submission.actors[1].lifetime == actorLife);

    actor->langle = 0;
    actor->theta = 180;
    capture();
    EXPECT(snapshot.side.submission.actors[1].angle == 180);

    /* Put the next payload 36 bytes after an eight-byte boundary. Match
       hud_loadModel's class 0 and anim_createInstance's separate class 2. */
    typedef HudModel HeapHudModel __attribute__((aligned(4)));
    allocate_memory(36 - sizeof(AllocatorBlock), 1, 1, 0);
    HeapHudModel *hud = allocate_memory(sizeof(*hud), 1, 0, 0);
    AnimInstance *pose = allocate_memory(sizeof(*pose), 1, 2, 0);
    EXPECT(word(hud) % 8 == 4 && word(pose) % 16 == 0);
    *hud = *gHudCashModel;
    hud->anim = pose;
    pose->matrices[0] = hud->matrices[0];
    pose->numParts = 1;
    pose->partMtx[0] = allocate_memory(sizeof(Mtx), 1, 2, 0);
    D_8009005C = hud;
    capture();
    EXPECT(rangeAt(SIDE_HUD, pose->partMtx[0]));
    D_8009005C = NULL;

    /* Only the sibling supplies the reflection matrices. Keep its block
       and the vertex owner fixed through an animation and a parent swap. */
    ModelAttachment *child = gAttachments, *parent = child->next;
    AnimInstance *anim = gHudCashModel->anim;
    anim->partMtxReady = 1;
    child->mtx = allocate_memory(2 * sizeof(Mtx), 1, 2, 0);
    parent->anim = anim;
    uint64_t previous = 0;
    for (int i = 0; i < 4; i++) {
        if (i == 1) {
            parent->anim = allocate_memory(sizeof(*anim), 1, 2, 0);
            *parent->anim = *anim;
        }
        if (i >= 2) {
            parent->parentSet = 66;
            parent->next = allocate_memory(sizeof(*parent), 1, 2, 0);
            *parent->next = (ModelAttachment){.ownerId = parent->ownerId, .setId = 66};
        }
        capture();
        const ConkerRange *r = rangeAt(SIDE_REFLECTION, parent->reflMtx[0]);
        EXPECT(r && r->vertices == word(child->vtx[0]) && r->chain && r->chain != previous);
        previous = r->chain;
        capture();
        r = rangeAt(SIDE_REFLECTION, parent->reflMtx[0]);
        EXPECT(r && r->chain == previous);
    }
    parent->anim = NULL;

    /* Keep the child's storage and both set numbers. Replace only the grandparent. */
    child->parentSet = parent->setId = 65;
    parent->parentSet = 66;
    parent->mtx = allocate_memory(2 * sizeof(Mtx), 1, 2, 0);
    for (int animated = 0; animated <= 1; animated++) {
        child->anim = animated ? anim : NULL;
        const void *base = animated ? anim->partMtx[0] : child->mtx;
        uint64_t chain = 0;
        for (int i = 0; i < 2; i++) {
            parent->next = allocate_memory(sizeof(*parent), 1, 2, 0);
            *parent->next = (ModelAttachment){.ownerId = parent->ownerId, .setId = 66, .loaded = 1};
            capture();
            const ConkerRange *r = rangeAt(SIDE_ATTACHMENT, base);
            EXPECT(r && r->chain && r->chain != chain);
            chain = r->chain;
            capture();
            r = rangeAt(SIDE_ATTACHMENT, base);
            EXPECT(r && r->chain == chain);
        }
        parent->next = NULL;
        capture();
        EXPECT(!rangeAt(SIDE_ATTACHMENT, base));
    }

    SwarmActor *member = allocate_memory(sizeof(*member), 1, 2, 0);
    *member = (SwarmActor){.header.type = 19, .modelIndex = 7};
    gObjectLists[0][19] = &member->header;
    EXPECT(swarmModel(member) == 10);
    member->state = 1;
    EXPECT(swarmModel(member) == 7);
    gObjectLists[0][19] = NULL;
    member->header.type = 10;
    member->state = 0;
    gObjectLists[0][10] = &member->header;
    EXPECT(swarmModel(member) == 7);
}

/* Scene keys as sequence.c stores them. */
typedef struct {
    f32 value;
    u8 interp;
    u8 channel;
    s16 time;
} SeqChannelKey;
extern u16 *gSeqChannelKeyCounts[2];
extern SeqChannelKey *gSeqChannelKeys[2][30];

/* The number of new starts of the actor of track 1, for pictures at from, from + ticks and so on. The actor goes by
   stepSize on one axis at the time of the last key. */
static f32 stepSize = 50, stepSpeed;
static int stepAxis = 1, stepLast = 3;

static void place(int scene) {
    Actor *a = movement_obj + 1;
    const SeqChannelKey *keys = gSeqChannelKeys[scene][1];
    f32 *axis = stepAxis == 0 ? &a->xpos : stepAxis == 1 ? &a->ypos : &a->zpos;
    a->xpos = a->ypos = a->zpos = 7;
    if (keys && gCutsceneTimes[scene] < keys[stepLast].time) *axis -= stepSize;
    a->zpos += stepSpeed * gCutsceneTimes[scene];
}

static int starts(int scene, int from, int to, int ticks, int *at) {
    int count = 0;
    gCutscenePrevTimes[scene] = -100;
    gCutsceneTimes[scene] = from;
    place(scene);
    capture(); /* The actor comes from the last case and rests now. */
    for (uint64_t last = 0;; last = snapshot.side.submission.actors[1].teleport) {
        place(scene);
        capture();
        const ConkerActor *a = &snapshot.side.submission.actors[1];
        if (gCutscenePrevTimes[scene] != -100 && a->teleport != last) {
            EXPECT(!strcmp(a->event, "scene-step"));
            count++;
            *at = gCutsceneTimes[scene];
        }
        if (gCutsceneTimes[scene] >= to) return count;
        gCutscenePrevTimes[scene] = gCutsceneTimes[scene];
        gCutsceneTimes[scene] += ticks;
    }
}

static void testSceneSteps(void) {
    SeqTrackInfo *info = allocate_memory(31 * sizeof(*info), 1, 2, 0);
    SeqChannelKey *keys = allocate_memory(5 * sizeof(*keys), 1, 2, 0);
    static const SeqChannelKey step[4] = {{-50, 1, 11, 0}, {3, 1, 7, 20}, {-50, 1, 11, 29}, {0, 1, 11, 30}};
    Actor *a = movement_obj + 1;
    u8 id = a->unique_id;
    int at;
    EXPECT(a->type && id);
    memset(info, 0, 31 * sizeof(*info));
    info[0] = (SeqTrackInfo){.type = 1, .targetId = id};
    info[1] = (SeqTrackInfo){.type = 2, .targetId = id};
    for (int scene = 0; scene < 2; scene++) {
        gSeqTrackInfos[scene] = info;
        gSeqTrackCounts[scene] = 2;
        gSeqChannelKeyCounts[scene] = allocate_memory(31 * sizeof(u16), 1, 2, 0);
        memset(gSeqChannelKeyCounts[scene], 0, 31 * sizeof(u16));
        gSeqChannelKeyCounts[scene][1] = 4;
        gSeqChannelKeys[scene][1] = keys;
        memcpy(keys, step, sizeof(step));
        EXPECT(starts(scene, 0, 60, 2, &at) == 0); /* no scene plays */
        gCutsceneStates[scene] = 1;
        /* One start at every length of a picture and from every first time, in the first picture with the new height. */
        for (int ticks = 1; ticks <= 6; ticks++) {
            for (int first = 0; first < ticks; first++) {
                EXPECT(starts(scene, first, 60, ticks, &at) == 1);
                EXPECT(at >= 30 && at - ticks < 30);
            }
        }
        EXPECT(starts(scene, 0, 29, 1, &at) == 0);
        EXPECT(starts(scene, 0, 30, 2, &at) == 1); /* the last time of the scene */
        /* Every axis counts. An object that goes 32 units or less keeps its movement. */
        for (stepAxis = 0; stepAxis < 3; stepAxis++) {
            for (int size = -33; size <= 33; size++) {
                stepSize = size;
                EXPECT(starts(scene, 0, 60, 2, &at) == (size * size > 32 * 32));
            }
        }
        /* A step of a fast movement keeps the movement. The height goes 80 units, and the actor goes 2 * stepSpeed on the
           ground in each picture. */
        stepSize = 80;
        stepAxis = 1;
        for (stepSpeed = 1; stepSpeed <= 9; stepSpeed += 0.25f) {
            const f32 step = 80 * 80 + 4 * stepSpeed * stepSpeed;
            EXPECT(starts(scene, 0, 60, 2, &at) == (step >= 64 * 4 * stepSpeed * stepSpeed));
        }
        /* Exactly 8 times as far is a step. The actor goes 8 units in each picture, and 8 + 56 units with the step. */
        stepAxis = 2;
        stepSpeed = 4;
        for (int size = 55; size <= 57; size++) {
            stepSize = size;
            EXPECT(starts(scene, 0, 60, 2, &at) == (size >= 56));
        }
        stepAxis = 1;
        /* A new actor in the slot, one picture before the step, starts without a speed. */
        stepSpeed = 0;
        starts(scene, 0, 24, 2, &at);
        movement_obj[1].xpos = 900;
        capture();
        for (int fresh = 0; fresh < 2; fresh++) {
            gCutscenePrevTimes[scene] = 26;
            gCutsceneTimes[scene] = 28;
            movement_obj[1].ypos = fresh ? 900 : 400;
            if (fresh) {
                Actor keep = *a;
                actor_clearSlot(a);
                *a = keep;
            }
            capture();
            uint64_t before = snapshot.side.submission.actors[1].teleport;
            gCutscenePrevTimes[scene] = 28;
            gCutsceneTimes[scene] = 30;
            movement_obj[1].ypos += 80;
            capture();
            EXPECT((snapshot.side.submission.actors[1].teleport != before) == fresh);
            gCutsceneTimes[scene] = 20;
            capture();
        }
        stepSize = 50;
        /* An actor that is attached to another one also starts anew if it goes that far. */
        a->attach_char = 1;
        EXPECT(starts(scene, 0, 60, 2, &at) == 1 && snapshot.side.submission.actors[1].parent == 1);
        a->attach_char = 0;
        /* The way along the path. */
        keys[2].channel = keys[3].channel = 10;
        EXPECT(starts(scene, 0, 60, 2, &at) == 1);
        /* Each channel has its own neighbors. The angle has no such step. */
        keys[2].channel = 11;
        EXPECT(starts(scene, 0, 60, 2, &at) == 0);
        keys[2].channel = keys[3].channel = 7;
        EXPECT(starts(scene, 0, 60, 2, &at) == 0);
        /* Two ticks or more are a movement, also when no picture falls between them. Equal keys are a rest. */
        memcpy(keys, step, sizeof(step));
        keys[2].time = 28;
        EXPECT(starts(scene, 0, 60, 2, &at) == 0);
        keys[2] = (SeqChannelKey){0, 1, 11, 29};
        EXPECT(starts(scene, 0, 60, 2, &at) == 0);
        memcpy(keys, step, sizeof(step));
        /* A step at the start of the scene. */
        keys[0].time = keys[1].time = keys[2].time = 0;
        keys[3].time = 1;
        EXPECT(starts(scene, 0, 20, 2, &at) == 1 && at == 2);
        memcpy(keys, step, sizeof(step));
        /* A pause, and one picture for a jump over many ticks. */
        starts(scene, 0, 30, 2, &at);
        uint64_t last = snapshot.side.submission.actors[1].teleport;
        capture();
        EXPECT(snapshot.side.submission.actors[1].teleport == last);
        starts(scene, 0, 20, 2, &at);
        last = snapshot.side.submission.actors[1].teleport;
        gCutscenePrevTimes[scene] = 38; /* The game ran the scene from 20 to 40 without a picture. */
        gCutsceneTimes[scene] = 40;
        place(scene);
        capture();
        EXPECT(snapshot.side.submission.actors[1].teleport != last);
        /* The next scene starts at an earlier time with other keys. The key after the last one does not count. */
        keys[2] = (SeqChannelKey){-50, 1, 11, 9};
        keys[3] = (SeqChannelKey){0, 1, 11, 10};
        EXPECT(starts(scene, 0, 60, 2, &at) == 1 && at == 10);
        gSeqChannelKeyCounts[scene][1] = 3;
        EXPECT(starts(scene, 0, 60, 2, &at) == 0);
        /* A track without keys, with the keys of an earlier scene at its address or with no address. */
        gSeqChannelKeyCounts[scene][1] = 0;
        EXPECT(starts(scene, 0, 60, 2, &at) == 0);
        gSeqChannelKeys[scene][1] = NULL;
        EXPECT(starts(scene, 0, 60, 2, &at) == 0);
        gSeqChannelKeys[scene][1] = keys;
        gSeqChannelKeyCounts[scene][1] = 4;
        /* No read outside a live block, with a wrong count, a wrong address or too many tracks. */
        gSeqChannelKeyCounts[scene][1] = 0xffff;
        EXPECT(starts(scene, 0, 60, 2, &at) == 0);
        gSeqChannelKeyCounts[scene][1] = 4;
        gSeqChannelKeys[scene][1] = NULL;
        EXPECT(starts(scene, 0, 60, 2, &at) == 0);
        gSeqChannelKeys[scene][1] = keys;
        gSeqTrackInfos[scene] = NULL;
        EXPECT(starts(scene, 0, 60, 2, &at) == 0);
        gSeqTrackInfos[scene] = info;
        u16 *counts = gSeqChannelKeyCounts[scene];
        gSeqChannelKeyCounts[scene] = NULL;
        EXPECT(starts(scene, 0, 60, 2, &at) == 0);
        gSeqChannelKeyCounts[scene] = counts;
        gSeqTrackCounts[scene] = 30; /* the most that the game can hold */
        EXPECT(starts(scene, 0, 60, 2, &at) == 1);
        gSeqTrackCounts[scene] = 31;
        EXPECT(starts(scene, 0, 60, 2, &at) == 0);
        gSeqTrackCounts[scene] = 2;
        /* A track of the camera, and an object that is gone. */
        info[1].type = 1;
        EXPECT(starts(scene, 0, 60, 2, &at) == 0);
        info[1].type = 2;
        info[1].targetId = id + 1;
        EXPECT(starts(scene, 0, 60, 2, &at) == 0);
        info[1].targetId = id;
        EXPECT(starts(scene, 0, 60, 2, &at) == 1);
        gCutsceneStates[scene] = 0;
    }
    for (int i = 0; i < 26; i++) EXPECT(i == 1 || !snapshot.side.submission.actors[i].teleport);
}

/* A level without a sky keeps the pointer of an earlier level, and the heap
   gives the memory to an effect (level 30, an effect of type 75). */
static void testSky(void) {
    gLevelHeader = allocate_memory(sizeof(*gLevelHeader), 1, 2, 0);
    memset(gLevelHeader, 0, sizeof(*gLevelHeader));
    gSkyMatrices = allocate_memory(4 * sizeof(Mtx), 1, 2, 0);
    for (int mode = 0; mode <= 4; mode++) {
        gLevelHeader->skyMode = mode;
        capture();
        EXPECT(snapshot.side.submission.skyMode == mode);
        EXPECT(!rangeAt(SIDE_SKY, &gSkyMatrices[2]) == (mode != 2 && mode != 4));
    }
    gSkyMatrices = NULL;
}

static void installPuff(PuffQuadEffect *p) {
    puff = p;
    memset(p, 0, sizeof(*p));
    p->header.type = 13;
    gObjectLists[0][13] = &p->header;
}

int main(void) {
    extern void testGroups(void);
    testGroups();
    OSMesg queue[2];
    host_mapFixed(PORT_RAM_BASE, PORT_RAM_SIZE, 3, "side list RAM");
    osCreateMesgQueue(&gSchedTaskQueue, queue, 2);
    gHeapEnd = PORT_RAM_BASE + 0x400000;
    heap_init();
    gLoadedUcode = 4;
    gUcodeData = gUcodeText + 1;
    gScreenWidth = gScreenHeight = 4;
    gScreenLayout = 1;
    gViewPlayers[0] = 1;
    gSeqCameraTrack = 9;
    gCameraSnapTimers[0] = 3;
    camera_global_Cameras = allocate_memory(2 * sizeof(Camera), 1, 2, 0);
    camera_global_Cameras[1].Mode = 8;
    gViews = allocate_memory(2 * sizeof(RenderView), 1, 2, 0);
    gHudBlockDebris = allocate_memory(sizeof(*gHudBlockDebris), 1, 1, 0);
    gHudClockShown = 1;
    gHudClockMtx = allocate_memory(2 * sizeof(Mtx), 1, 1, 0);
    gWorldObjectCount = 2;
    db_Object_array = allocate_memory(2 * sizeof(WorldObject), 1, 2, 0);
    gBonePoolSize = 8;
    for (int b = 0; b < 2; b++) {
        root[b] = allocate_memory(40 * sizeof(Gfx), 1, 2, 0);
        gDisplayListBuffers[b] = root[b];
        gFramebuffers[b] = allocate_memory(32, 1, 2, 0);
        gBonePools[b] = allocate_memory(8 * sizeof(Mtx), 1, 2, 0);
        gViewMtxBuffers[b] = allocate_memory(2 * sizeof(Mtx), 1, 2, 0);
        *gObjectMtxBuffers[b] = allocate_memory(2 * sizeof(Mtx), 1, 2, 0);
    }
    nested = allocate_memory(6 * sizeof(Gfx), 1, 2, 0);
    part = allocate_memory(16 * sizeof(Gfx), 1, 2, 0);
    gSPDisplayList(part, word(nested));
    gSPEndDisplayList(part + 1);
    gSPMatrix(nested, 0x03000000, G_MTX_LOAD);
    gSPEndDisplayList(nested + 1);
    gSPMatrix(nested + 2, word(&gIdentityMtx) - PORT_RAM_BASE, G_MTX_LOAD);
    gSPMatrix(nested + 4, 0x10000, G_MTX_LOAD);
    gSPEndDisplayList(nested + 5);
    parts = allocate_memory(8, 1, 2, 0);
    gModelDlParts[2] = (void *)parts;
    gModelDlPartCounts[2] = 2;
    gAttachments = allocate_memory(sizeof(*gAttachments), 1, 2, 0);
    gAttachments->ownerId = 1;
    gAttachments->loaded = gAttachments->updated = gAttachments->numDLists = 1;
    gAttachments->dlists = (void *)parts;
    gAttachments->vtx[0] = gAttachments->vtx[1] = nested;
    gAttachments->next = allocate_memory(sizeof(*gAttachments), 1, 2, 0);
    *gAttachments->next = (ModelAttachment){.ownerId = 1, .loaded = 1, .vtx = {part + 2, part + 2}};
    gHudCashModel = allocate_memory(sizeof(*gHudCashModel), 1, 2, 0);
    gHudCashModel->displayLists[0] = part;
    gHudCashModel->displayListCount = 1;
    gHudCashModel->segment1Base = (u8 *)part + 24;
    gHudCashModel->anim = allocate_memory(sizeof(AnimInstance), 1, 2, 0);
    gHudCashModel->anim->numParts = 1;
    for (int b = 0; b < 2; b++) {
        gAttachments->next->reflMtx[b] = allocate_memory(sizeof(Mtx), 1, 2, 0);
        gHudCashModel->anim->matrices[b] = gHudCashModel->matrices[b];
        gHudCashModel->anim->partMtx[b] = allocate_memory(sizeof(Mtx), 1, 2, 0);
    }
    installPuff(heap_alloc(sizeof(*puff), 1, 2, 0, 0));
    gSPSegment(nested + 3, 0, word(&puff->mtx[2]) - 0x10000);
    Actor *a = actor_alloc();
    EXPECT(a == movement_obj);
    port_sideTurned(0, 3.0f, -2.0f);
    port_sideTurned(0, 1.0f, 1.0f);
    port_sideTurned(1, 7.0f, 0.0f);
    port_sideTurned(4, 9.0f, 9.0f); /* no such player */
    port_sideTurned(-1, 9.0f, 9.0f);
    port_sideCut(1);
    port_sideCut(4);
    port_sideCut(-1);
    sendTask(0, a);
    sendTask(1, a);
    startTask();
    startTask();
    /* Reach the same matrix without pushing a return address. */
    gSPBranchList(part, word(nested));
    heap_free(puff);
    PuffQuadEffect *next = allocate_memory(sizeof(*puff), 1, 2, 0);
    EXPECT(next == puff);
    installPuff(next);
    actor_clearSlot(a);
    sendTask(0, a);
    startTask();
    a->mv = &control;
    actor_swapSlots(a, a + 1);
    sendTask(0, a + 1);
    startTask();
    osSpTaskStartGo(&gGfxTasks[0].list); /* no fresh send */
    EXPECT(received == 5);
    testSnapshots();
    testSky();
    testSceneSteps();
    extern void testSprites(void);
    testSprites();
    extern void testPoints(void);
    testPoints();
    extern void testSlides(void);
    testSlides();
    return 0;
}
