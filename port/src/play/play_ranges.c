/* Read game data only on the game thread. The side list owns copies of
   every value that the walker or the renderer will need after the send. */
#include <ultra64.h>
#include <stddef.h>
#include <string.h>
#include "conker/actor.h"
#include "conker/attach.h"
#include "conker/camera.h"
#include "conker/collision.h"
#include "conker/cutscene.h"
#include "conker/effect.h"
#include "conker/env.h"
#include "conker/game.h"
#include "conker/gfx.h"
#include "conker/heap.h"
#include "conker/hud.h"
#include "conker/level.h"
#include "conker/model.h"
#include "conker/script.h"
#include "conker/swarm.h"
#include "conker/view.h"
#include "play_groups.h"
#include "play_ranges.h"
#include "play_sprites.h"
#include "play_points.h"
#ifdef PORT_WIDE_VIEWS
#include "widescreen_hud.h"
#endif
#include "port/host.h"
#include "port/memory.h"

extern Mtx gHudBlockMtx[6][2], gShadowProjMtxs[8][2];
extern Mtx *gHudClockMtx;
extern Vp gShadowViewports[4];
static uint64_t serial, levelSerial, cameraSerial, actorSerial[26];
static uint64_t resetSerial[4], teleport[26];
static const char *event[26];
static u32 planes[2][26][5];
static struct { u32 pc; Gfx commands[6]; } quad[2][4];
typedef struct { uint64_t previous, lifetime, animation, id; int model, bone; } Link;
static Link *links;
static unsigned linkCount, linkCapacity;
typedef struct { u32 base, count; } BoneOutput;
static BoneOutput outputs[26];
static struct { u8 built, snap; } cameras[2][4];
typedef struct { u32 begin, end, base; int actor; uint64_t lifetime; } Reflection;
static struct { Reflection *draws; unsigned count, capacity; } reflections[2];

/* One key of a scene track. This is the type in sequence.c. Channel 10 is the way along the path and channel 11 is the
   height above it. */
typedef struct {
    f32 value;
    u8 interp;
    u8 channel;
    s16 time;
} SeqChannelKey;
extern u16 *gSeqChannelKeyCounts[2];
extern SeqChannelKey *gSeqChannelKeys[2][30];
/* At the last picture. */
static s32 sceneTime[2];
static struct { uint64_t life; f32 root[3], went; } places[26]; /* went is squared, as in wentTo */

static u32 word(const void *p) {
    return (u32)(uintptr_t)p;
}

/* Record both entry points. allocate_memory calls heap_alloc within
   allocator.c, so that call does not reach the linker wrapper. */
static uint64_t *allocations;
static void *allocated(void *p) {
    if (p && word(p) - PORT_RAM_BASE < PORT_RAM_SIZE) {
        if (!allocations) allocations = host_bufAlloc(PORT_RAM_SIZE / 4 * sizeof(*allocations));
        allocations[(word(p) - PORT_RAM_BASE) / 4] = ++serial;
    }
    return p;
}

void *__real_heap_alloc(s32, s32, s32, s32, s32);
void *__wrap_heap_alloc(s32 size, s32 tag, s32 align, s32 end, s32 mode) {
    return allocated(__real_heap_alloc(size, tag, align, end, mode));
}

void *__real_allocate_memory(s32, s32, s32, s32);
void *(*port_borrowed)(s32 size);
void *__wrap_allocate_memory(s32 size, s32 tag, s32 align, s32 mode) {
    if (port_borrowed != NULL) return port_borrowed(size);
    void *ptr = allocated(__real_allocate_memory(size, tag, align, mode));
#ifdef PORT_WIDE_VIEWS
    wide_hudAllocation(ptr, size);
#endif
    return ptr;
}

/* Use the allocator's live, address-ordered blocks. A free wrapper alone
   misses the internal frees in heap_expireBlocks and heap_freeTaggedBlocks.
   Some tables (e.g. model display lists) start inside an allocation. */
typedef struct { u32 base, bytes; } Block;
static Block *blocks;
static unsigned blockCount, blockCapacity;

/* heap_alloc rounds sizes to four bytes. Headers and class 0 allocations
   can start at 4 mod 8 even when they contain 64-bit pointers. The list
   walks below read these objects with the alignment the heap gives them.
   HUD models, attachments and model effects all get their AnimInstance
   separately from anim_createInstance (class 2, aligned to 16 bytes). */
typedef AllocatorBlock HeapHeader __attribute__((aligned(4)));
typedef ModelAttachment HeapAttachment __attribute__((aligned(4)));
typedef EffectHeader HeapEffectHeader __attribute__((aligned(4)));
typedef BoneTrail HeapBoneTrail __attribute__((aligned(4)));
typedef HudModel HeapHudModel __attribute__((aligned(4)));

static void scanHeap(void) {
    blockCount = 0;
    if (!allocations) return;
    for (const HeapHeader *b = gHeapFirstBlock; b; b = b->next) {
        if (word(b) - PORT_RAM_BASE > PORT_RAM_SIZE - sizeof(*b) ||
            (b->next && word(b->next) <= word(b))) break;
        if (!(b->taggedSize >> 24)) continue;
        u32 size = b->taggedSize & 0xffffff;
        if (!size || size > PORT_RAM_BASE + PORT_RAM_SIZE - word(b + 1)) break;
        if (blockCount == blockCapacity) {
            blockCapacity = blockCapacity ? blockCapacity * 2 : 256;
            blocks = host_bufResize(blocks, blockCapacity * sizeof(*blocks));
        }
        blocks[blockCount++] = (Block){word(b + 1), size};
    }
}

static uint64_t live(const void *ptr, size_t bytes) {
    u32 addr = word(ptr);
    unsigned lo = 0, hi = blockCount;
    if (!ptr || !port_inWindow(ptr)) return 0;
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        if (blocks[mid].base <= addr) lo = mid + 1;
        else hi = mid;
    }
    if (!lo) return 0;
    Block b = blocks[lo - 1];
    if (bytes > b.bytes || addr - b.base > b.bytes - bytes) return 0;
    return allocations[(b.base - PORT_RAM_BASE) / 4];
}

uint64_t port_sideLifetime(const void *object) {
    u32 offset = word(object) - PORT_RAM_BASE;
    return object && allocations && offset < PORT_RAM_SIZE ? allocations[offset / 4] : 0;
}

uint64_t port_sideActor(int slot, uint64_t *moved) {
    if ((unsigned)slot >= 26) return 0;
    *moved = teleport[slot];
    return actorSerial[slot];
}

void __real_game_loadLevel(void);
void __wrap_game_loadLevel(void) {
    levelSerial = ++serial;
    linkCount = 0;
    memset(actorSerial, 0, sizeof(actorSerial));
    memset(outputs, 0, sizeof(outputs));
    memset(teleport, 0, sizeof(teleport));
    __real_game_loadLevel();
}

void __real_camera_reset(Camera *);
void __wrap_camera_reset(Camera *c) {
    __real_camera_reset(c);
    if (c->CNumber < 4) resetSerial[c->CNumber] = ++serial;
}

void __real_camera_resetView(Camera *, s32, s16, s32);
void __wrap_camera_resetView(Camera *c, s32 i, s16 resource, s32 mode) {
    __real_camera_resetView(c, i, resource, mode);
    if ((unsigned)i < 4) resetSerial[i] = ++serial;
}

static void resetViews(void) {
    cameraSerial = ++serial;
    memset(cameras, 0, sizeof(cameras));
}

void __real_view_allocViews(s32, s32);
void __wrap_view_allocViews(s32 layout, s32 mode) {
    /* A screen-mode change can reuse the old addresses without a level load.
       Submitted slots already own their previous mapping. */
    resetViews();
    __real_view_allocViews(layout, mode);
}

void __real_camera_initViews(s32, s32);
void __wrap_camera_initViews(s32 resource, s32 mode) {
    resetViews();
    __real_camera_initViews(resource, mode);
}

void __real_camera_buildViewMatrix(Camera *);
void __wrap_camera_buildViewMatrix(Camera *camera) {
    /* camera_endUpdate can decrement Snap before the send. */
    if (gDrawBufferIndex < 2 && camera->CNumber < 4) {
        cameras[gDrawBufferIndex][camera->CNumber].built = 1;
        cameras[gDrawBufferIndex][camera->CNumber].snap = camera->Snap;
    }
    __real_camera_buildViewMatrix(camera);
}

static int actorIndex(const Actor *actor) {
    uintptr_t offset = (uintptr_t)actor - (uintptr_t)movement_obj;
    if (offset >= sizeof(movement_obj) || offset % sizeof(Actor)) return -1;
    return (int)(offset / sizeof(Actor));
}

static void newActor(Actor *a) {
    int i = actorIndex(a);
    if (i >= 0) {
        actorSerial[i] = ++serial;
        event[i] = "spawn";
        teleport[i] = 0;
        outputs[i] = (BoneOutput){0};
    }
}

static void moved(Actor *a, const char *reason) {
    int i = actorIndex(a);
    if (i < 0) return;
    event[i] = reason;
    teleport[i] = ++serial;
}

/* A scene puts an object at another place with two neighbor keys one tick apart, for example height -50 at 529 and 0 at
   530. The game never shows a place between them. All 280 such pairs of the game are single steps. */
static int stepKeys(const SeqChannelKey *key, unsigned count, s32 from, s32 to) {
    const SeqChannelKey *before[2] = {0};
    for (; count--; key++) {
        unsigned c = key->channel - 10u;
        if (c > 1) continue;
        const SeqChannelKey *b = before[c];
        if (b && b->time >= from && key->time <= to && key->time - b->time <= 1 && key->value != b->value) return 1;
        before[c] = key;
    }
    return 0;
}

static f32 wentTo(const Actor *a, const f32 *root) {
    f32 x = a->xpos - root[0], y = a->ypos - root[1], z = a->zpos - root[2];
    return x * x + y * y + z * z;
}

/* scanHeap comes first. An object keeps its movement if it goes 32 units or less: it is attached to another object, or the
   scene only puts it on the ground. It also does so if it goes less than 8 times as far as in the picture before: then
   the step is a part of a fast movement. */
static void sceneSteps(void) {
    for (int scene = 0; scene < 2; scene++) {
        s32 from = gCutscenePrevTimes[scene], to = gCutsceneTimes[scene];
        if (gCutsceneStates[scene] != 1) continue;
        if (sceneTime[scene] < to && sceneTime[scene] < from) from = sceneTime[scene]; /* The game left out a picture. */
        sceneTime[scene] = to;
        int tracks = gSeqTrackCounts[scene];
        const SeqTrackInfo *info = gSeqTrackInfos[scene];
        if (tracks > 30 || !live(info, tracks * sizeof(*info)) ||
            !live(gSeqChannelKeyCounts[scene], tracks * sizeof(u16))) continue;
        for (int i = 0; i < tracks; i++) {
            const SeqChannelKey *keys = gSeqChannelKeys[scene][i];
            unsigned count = gSeqChannelKeyCounts[scene][i];
            if (info[i].type != 2 || !count || !live(keys, count * sizeof(*keys)) || !stepKeys(keys, count, from, to)) continue;
            Actor *a = collision_findObjectById(info[i].targetId);
            if (!a) continue;
            int slot = a - movement_obj;
            f32 went = wentTo(a, places[slot].root);
            if (went > 32 * 32 && went >= 8 * 8 * places[slot].went) moved(a, "scene-step");
        }
    }
}

/* collision_spawnObject always goes through actor_clearSlot or actor_alloc,
   even when its caller is in spawn.c. Observe the two respawn paths too. */
void __real_actor_respawn(Actor *);
void __wrap_actor_respawn(Actor *a) {
    __real_actor_respawn(a);
    moved(a, "respawn");
}

void __real_player_moveToSpawn(Actor *, s32, s32);
void __wrap_player_moveToSpawn(Actor *a, s32 index, s32 unused) {
    __real_player_moveToSpawn(a, index, unused);
    moved(a, "move-to-spawn");
}

s32 __real_script_actorCommand(s32, s32, ScriptCmd *);
/* The interpreter calls the wrapper through QueryHandler (scriptinterp.c).
   It passes a game word unless the address window has a nonzero base. */
#if PORT_H
s32 __wrap_script_actorCommand(u32 id, s32 op, void *cmd) {
#else
s32 __wrap_script_actorCommand(u32 id, s32 op, u32 address) {
    ScriptCmd *cmd = port_hostPtr(address);
#endif
    if (op == ACTOR_CMD_SET_POSITION || op == ACTOR_CMD_SET_POSITION_TO_NODE ||
        op == ACTOR_CMD_PLACE_NEAR_CAMERA || op == ACTOR_CMD_PLACE_RANDOMLY_AROUND)
        moved(actor_findOnPath(id), "script-position");
    return __real_script_actorCommand(id, op, cmd);
}

Actor *__real_actor_alloc(void);
Actor *__wrap_actor_alloc(void) {
    Actor *a = __real_actor_alloc();
    newActor(a); /* includes the internal actor_clearSlot in actormotion.c */
    return a;
}

void __real_actor_clearSlot(Actor *);
void __wrap_actor_clearSlot(Actor *a) {
    newActor(a);
    __real_actor_clearSlot(a);
}

void __real_actor_swapSlots(Actor *, Actor *);
void __wrap_actor_swapSlots(Actor *a, Actor *b) {
    __real_actor_swapSlots(a, b);
    int i = actorIndex(a), j = actorIndex(b);
    if (i >= 0 && j >= 0) {
        BoneOutput temp = outputs[i];
        outputs[i] = outputs[j];
        outputs[j] = temp;
        actorSerial[i] = ++serial;
        actorSerial[j] = ++serial;
        event[i] = event[j] = "slot-swap";
    }
}

void __real_actor_resetBonePool(void);
void __wrap_actor_resetBonePool(void) {
    memset(outputs, 0, sizeof(outputs));
    if (gDrawBufferIndex < 2) {
        reflections[gDrawBufferIndex].count = 0;
        memset(planes[gDrawBufferIndex], 0, sizeof(planes[0]));
        memset(quad[gDrawBufferIndex], 0, sizeof(quad[0]));
    }
    __real_actor_resetBonePool();
}

void port_sideQuad(Gfx *gfx, Gfx *end, int view) {
    /* actorquad.c ends with load, VTX, load, VTX and two triangles. */
    if (gDrawBufferIndex < 2 && (unsigned)view < 4 && end - gfx >= 6) {
        quad[gDrawBufferIndex][view].pc = word(end - 6);
        memcpy(quad[gDrawBufferIndex][view].commands, end - 6, 6 * sizeof(Gfx));
    }
}

static void plane(int i, int mode, float x, float y, float z, float angle) {
    if ((unsigned)i >= 26 || gDrawBufferIndex >= 2) return;
    u32 *p = planes[gDrawBufferIndex][i];
    if (p[0]) {
        p[0] = UINT32_MAX; /* attachment output may have been overwritten */
        return;
    }
    p[0] = mode + 1;
    memcpy(p + 1, &y, sizeof(y));
    if (mode == 2) {
        memcpy(p + 2, &x, sizeof(x));
        memcpy(p + 3, &z, sizeof(z));
        memcpy(p + 4, &angle, sizeof(angle));
    }
}

void __real_model_queueReflection(s32, s32, f32, f32, f32, f32, f32, f32, f32, f32);
void __wrap_model_queueReflection(s32 mode, s32 i, f32 x, f32 y, f32 z, f32 unused, f32 angle,
                                  f32 start, f32 end, f32 alpha) {
    u8 *before = gBonePoolCursor;
    __real_model_queueReflection(mode, i, x, y, z, unused, angle, start, end, alpha);
    if (before != gBonePoolCursor) plane(i, mode, x, y, z, angle);
}

/* Water queues its horizontal mirrors inside reflection.c. */
void __real_model_queueWaterReflections(void);
void __wrap_model_queueWaterReflections(void) {
    u8 *before = gBonePoolCursor;
    __real_model_queueWaterReflections();
    if (before == gBonePoolCursor) return;
    for (int i = 0; i < 25; i++) {
        const Actor *a = &movement_obj[i];
        if (a->type && a->drawtype <= 1 && a->waterHeight != -10000.0f && a->waterHeight < a->ypos &&
            a->floorY < a->waterHeight && a->shad > 5.0f)
            plane(i, 1, 0, a->waterHeight, 0, 0);
    }
}

/* reflection.c calls actor_emitModel with its own pool range. Direct
   draws are local to objectupdate.c. The external shadow call uses mode 3. */
Gfx *__real_actor_emitModel(Gfx *, s32, s32, void *, s32, s32 *, s32, s32);
Gfx *__wrap_actor_emitModel(Gfx *gfx, s32 i, s32 player, void *model, s32 alpha, s32 *color, s32 mode, s32 wrap) {
    Gfx *end = __real_actor_emitModel(gfx, i, player, model, alpha, color, mode, wrap);
    unsigned b = gDrawBufferIndex;
    if (b < 2 && mode == 0 && i >= 0 && i < 26 && word(end) > word(gfx) && model != movement_obj[i].ob_matrix_ptr) {
        unsigned n = reflections[b].count++;
        if (n == reflections[b].capacity) {
            reflections[b].capacity = n ? 2 * n : 16;
            reflections[b].draws = host_bufResize(reflections[b].draws, reflections[b].capacity * sizeof(Reflection));
        }
        reflections[b].draws[n] = (Reflection){word(gfx), word(end), word(model), i, actorSerial[i]};
    }
    return end;
}

/* The same-file calls to actor_buildRootMatrix cannot be wrapped. A root
   alone occupies one slot. For a skeleton observe the actual output span
   at the external call in actor_computeBones, before later pool users. */
void __real_anim_buildBoneMatrices(void *, MtxF, AnimInstance *, void *, s32, s16 *, u8 *, s32);
void __wrap_anim_buildBoneMatrices(void *cursor, MtxF m, AnimInstance *anim, void *bones, s32 count,
                                   s16 *cmd, u8 *remap, s32 scale) {
    u32 start = word(gBonePoolCursor);
    __real_anim_buildBoneMatrices(cursor, m, anim, bones, count, cmd, remap, scale);
    if (cursor != &gBonePoolCursor || count <= 0 || word(gBonePoolCursor) - start != count * sizeof(Mtx)) return;
    for (int i = 0; i < 26; i++) {
        if (word(movement_obj[i].ob_matrix_ptr) == start && movement_obj[i].anim == anim) {
            outputs[i].base = start;
            outputs[i].count = count;
        }
    }
}

static unsigned add(SideSlot *slot, ConkerRange range) {
    unsigned i = slot->side.rangeCount++;
    if (i == slot->rangeCapacity) {
        slot->rangeCapacity = i ? i * 2 : 128;
        slot->ranges = host_bufResize(slot->ranges, slot->rangeCapacity * sizeof(*slot->ranges));
    }
    slot->ranges[i] = range;
    return i;
}

static void addPart(SideSlot *slot, unsigned range, u32 list, unsigned index) {
    if (!list) return;
    if (slot->partCount == slot->partCapacity) {
        slot->partCapacity = slot->partCapacity ? slot->partCapacity * 2 : 128;
        slot->parts = host_bufResize(slot->parts, slot->partCapacity * sizeof(*slot->parts));
    }
    slot->parts[slot->partCount++] = (SidePart){range, list, index};
}

static void parts(SideSlot *slot, unsigned range, const void *table, unsigned count, u32 hidden) {
    if (!count || !live(table, count * sizeof(u32))) return;
    for (unsigned i = 0; i < count; i++) {
        if (i < 32 && (hidden & (1u << i))) continue;
        u32 list;
        memcpy(&list, (const u8 *)table + i * sizeof(list), sizeof(list));
        addPart(slot, range, list, i);
    }
}

static void views(SideSlot *slot, int buffer) {
    ConkerSubmission *s = &slot->side.submission;
    /* view_allocViews adds one RenderView, without a player camera. */
    if (s->layout > 0 && s->layout < 4 && live(gViews, (s->layout + 2) * sizeof(RenderView))) {
        int i = s->layout + 1;
        s->overlayViewport = word(gViews[i].viewports);
        add(slot, (ConkerRange){.source = SIDE_PROJECTION, .owner = i, .lifetime = cameraSerial,
                                .base = word(&gViews[i].projectionMtx[buffer]), .count = 1});
    }
    /* Both the main pass and group 5 visit gViewPlayers in draw order.
       Only player indices own cameras, regardless of the overlay slot. */
    unsigned seen = 0;
    for (int draw = 0; draw <= s->layout && draw < 4; draw++) {
        int i = s->players[draw];
        if (i > s->layout || i >= 4 || (seen & (1u << i))) continue;
        seen |= 1u << i;
        ConkerCamera *c = &s->cameras[i];
        c->target = -1;
        c->reset = resetSerial[i];
        c->shadowViewport = word(&gShadowViewports[i]);
        c->built = cameras[buffer][i].built;
        c->buildSnap = cameras[buffer][i].snap;
        c->snapTimer = gCameraSnapTimers[i];
        if (live(camera_global_Cameras, (i + 1) * sizeof(Camera))) {
            const Camera *cam = &camera_global_Cameras[i];
            c->valid = 1;
            c->mode = cam->Mode;
            c->flags = cam->SpecialFlags;
            c->snap = cam->Snap;
            /* camera_attachToObject changes CharPtr alone. The submission
               already carries the lifetime for each occupied slot. */
            if (cam->CharPtr) {
                int target = actorIndex(cam->CharPtr);
                c->target = target >= 0 && s->actors[target].lifetime ? target : -2;
            }
            memcpy(c->eye, &cam->eye, sizeof(c->eye));
            memcpy(c->lookAt, cam->Mode & (0x40000 | 0x20) ? &cam->focus : &cam->target, sizeof(c->lookAt));
        }
        ConkerRange r = {.owner = i, .count = 1, .lifetime = cameraSerial};
        if (live(gViews, (i + 1) * sizeof(RenderView))) {
            const Vp *vp = &gViews[i].viewports[buffer];
            c->viewport = word(gViews[i].viewports);
            memcpy(c->rectangle, vp->vp.vscale, 2 * sizeof(s16));
            memcpy(c->rectangle + 2, vp->vp.vtrans, 2 * sizeof(s16));
            c->fovX = gViews[i].frustumFovX;
            c->fovY = gViews[i].frustumFovY;
            r.source = SIDE_PROJECTION;
            r.base = word(&gViews[i].projectionMtx[buffer]);
            add(slot, r);
        }
        if (live(gViewMtxBuffers[buffer], (i + 1) * sizeof(Mtx))) {
            r.source = SIDE_VIEW;
            r.base = word(&gViewMtxBuffers[buffer][i]);
            add(slot, r);
        }
        /* Only these two modes allocate and draw a sky (mapbackground.c). In a
           level with another mode, the pointer is still that of an earlier
           level, and an effect can own the same memory. */
        if ((s->skyMode == 2 || s->skyMode == 4) && live(gSkyMatrices, (i + 1) * 2 * sizeof(Mtx))) {
            r.source = SIDE_SKY;
            r.base = word(&gSkyMatrices[2 * i + buffer]);
            add(slot, r);
        }
    }
    memset(cameras[buffer], 0, sizeof(cameras[buffer]));
}

static unsigned boneCount(int i, int buffer) {
    u32 pool = word(gBonePools[buffer]);
    u32 used = gBoneMatricesUsed * sizeof(Mtx);
    u32 base = word(movement_obj[i].ob_matrix_ptr);
    u32 count = outputs[i].base == base ? outputs[i].count : 1;
    if (!used || gBoneMatricesUsed > gBonePoolSize || pool != word(gBonePoolStart) ||
        word(gBonePoolCursor) - pool != used || !live(gBonePoolStart, used) ||
        base - pool >= used || (base - pool) % sizeof(Mtx) ||
        count > (used - (base - pool)) / sizeof(Mtx)) return 0;
    return count;
}

/* The game computes the whole skeleton at each detail level, but a level
   loads only the bones that it draws. Copy them all for the next picture. */
static void pose(SideSlot *slot, int i, u32 base, u32 count) {
    const Actor *a = &movement_obj[i];
    ConkerActor *out = &slot->side.submission.actors[i];
    int levels = a->modelIds && a->current_lod < a->lodCount && a->modelIds[a->current_lod] == a->character_type;
    unsigned bytes = count * sizeof(Mtx), first = slot->poseCount;
    slot->poseCount += count;
    if (slot->poseCount > slot->poseCapacity) {
        slot->poseCapacity = slot->poseCount * 2;
        slot->poses = host_bufResize(slot->poses, slot->poseCapacity * sizeof(Mtx));
    }
    const u8 *src = port_hostPtr(base);
    u8 *dest = slot->poses + first * sizeof(Mtx);
    for (unsigned k = 0; k < bytes; k++) dest[k] = src[k ^ 3];
    out->skeleton = levels ? a->modelIds[0] : a->character_type;
    out->bones = count;
    out->pose = first;
}

static void actors(SideSlot *slot, int buffer) {
    slot->poseCount = 0;
    for (int i = 0; i < 26; i++) {
        const Actor *a = &movement_obj[i];
        u32 base = word(a->ob_matrix_ptr);
        u32 count = boneCount(i, buffer);
        if (!a->type || !count) continue;
        /* Only the matcher reads the copy, and it runs only with interpolation. */
        if (port_groupsActive()) pose(slot, i, base, count);
        for (int lod = 0; lod < a->modelCount && lod < 7; lod++) {
            if (!a->modelData[lod][buffer]) continue;
            int id = a->character_type;
            if (lod != a->current_lod) {
                if (!a->modelIds || a->modelIds == &a->character_type) continue;
                id = a->modelIds[lod];
            }
            if (id >= 187) continue;
            unsigned range = add(slot, (ConkerRange){
                .source = SIDE_ACTOR, .owner = i, .lifetime = actorSerial[i], .parent = a->attach_char,
                .base = base, .count = count, .model = id, .lod = lod,
                .vertices = word(a->modelData[lod][buffer]) - 0x38
            });
            parts(slot, range, gModelDlParts[id], gModelDlPartCounts[id], a->hiddenParts);
            parts(slot, range, gModelShadowDlParts[id], gModelDlPartCounts[id], a->hiddenParts);
            if (lod != a->current_lod) continue;
            for (unsigned j = 0; j < reflections[buffer].count; j++) {
                Reflection d = reflections[buffer].draws[j];
                if (d.actor != i || d.lifetime != actorSerial[i] || d.begin < slot->side.submission.begin ||
                    d.end > slot->side.submission.end || d.base < word(gBonePoolStart) ||
                    d.base >= word(gBonePoolCursor)) continue;
                ConkerRange mirror = slot->ranges[range];
                mirror.source = SIDE_REFLECTION;
                memcpy(mirror.plane, planes[buffer][i], sizeof(mirror.plane));
                mirror.base = d.base;
                mirror.count = actor_getBoneMatrixCount(id);
                if (!mirror.count || mirror.count > (word(gBonePoolCursor) - d.base) / sizeof(Mtx)) continue;
                /* A second view can emit the same reflection again. */
                unsigned k = range + 1;
                while (k < slot->side.rangeCount && slot->ranges[k].base != d.base) k++;
                if (k == slot->side.rangeCount)
                    parts(slot, add(slot, mirror), gModelDlParts[id], gModelDlPartCounts[id], a->hiddenParts);
            }
        }
    }
}

/* Follow the same choices as attach_getMatrices. Parent sets use the
   first matching entry. A child can share an actor's bone or a parent's
   matrix, so the range alone never establishes the draw owner. */
/* Intern each complete parent path. A parent set can get a new occupant
   without changing the child's set, model or matrix address. */
static uint64_t linkId(uint64_t previous, const HeapAttachment *a) {
    uint64_t lifetime = live(a, sizeof(*a));
    uint64_t animation = live(a->anim, sizeof(*a->anim));
    int bone = a->parentSet ? a->parentMtx : a->bone;
    for (unsigned i = 0; i < linkCount; i++) {
        const Link *p = &links[i];
        if (p->previous == previous && p->lifetime == lifetime && p->animation == animation &&
            p->model == a->model && p->bone == bone)
            return p->id;
    }
    if (linkCount == linkCapacity) {
        linkCapacity = linkCount ? linkCount * 2 : 64;
        links = host_bufResize(links, linkCapacity * sizeof(*links));
    }
    links[linkCount++] = (Link){previous, lifetime, animation, ++serial, a->model, bone};
    return serial;
}

static BoneOutput attachmentOutput(const HeapAttachment *a, int owner, int buffer, uint64_t *chain) {
    unsigned offset = 0;
    BoneOutput out = {0};
    unsigned remaining = blockCount;
    for (;;) {
        if (!remaining--) return (BoneOutput){0}; /* cyclic parent sets */
        if (a->anim && !live(a->anim, sizeof(*a->anim))) return (BoneOutput){0};
        *chain = linkId(*chain, a);
        /* attach_getMatrices stops at the first storage. attach_updateAll
           still uses the ancestors to build that pose. */
        if (!out.count) {
            if (a->anim) {
                if (!a->anim->partMtxReady || !a->anim->numParts) return (BoneOutput){0};
                out.base = word(a->anim->partMtx[buffer]);
                out.count = a->anim->numParts;
            } else if (a->mtx) {
                out.base = word(a->mtx) + buffer * sizeof(Mtx);
                out.count = 1;
            } else if (a->parentSet) {
                offset += a->parentMtx;
            } else {
                out.base = word(movement_obj[owner].ob_matrix_ptr);
                out.count = boneCount(owner, buffer);
                offset += a->bone;
            }
        }
        if (!a->parentSet) break;
        const HeapAttachment *parent = gAttachments;
        unsigned n = blockCount;
        while (parent && n-- && live(parent, sizeof(*parent))) {
            if (parent->ownerId == a->ownerId && parent->setId == a->parentSet) break;
            parent = parent->next;
        }
        if (!live(parent, sizeof(*parent)) || parent->ownerId != a->ownerId ||
            parent->setId != a->parentSet) return (BoneOutput){0};
        a = parent;
    }
    if (offset >= out.count || !live(port_hostPtr(out.base), out.count * sizeof(Mtx))) return (BoneOutput){0};
    if (offset) return (BoneOutput){out.base + offset * sizeof(Mtx), 1};
    return out;
}

static void attachments(SideSlot *slot, int buffer) {
    unsigned remaining = blockCount;
    for (const HeapAttachment *a = gAttachments; a && remaining--; a = a->next) {
        uint64_t lifetime = live(a, sizeof(*a));
        if (!lifetime) break;
        if (!a->ownerId || !a->loaded || !a->vtx[buffer]) continue;
        int owner = -1;
        for (int i = 0; i < 26; i++) {
            if (!movement_obj[i].type || movement_obj[i].unique_id != a->ownerId) continue;
            if (owner >= 0) { owner = -1; break; }
            owner = i;
        }
        if (owner < 0) continue;
        uint64_t chain = 0;
        BoneOutput out = attachmentOutput(a, owner, buffer, &chain);
        if (!out.count) continue;
        ConkerRange r = {.base = out.base, .count = out.count, .source = SIDE_ATTACHMENT, .lifetime = lifetime,
                         .owner = owner, .parent = a->parentSet, .model = a->model, .piece = a->setId,
                         .vertices = word(a->vtx[buffer]), .chain = chain};
        parts(slot, add(slot, r), a->dlists, a->numDLists, a->hiddenDLists);
        /* model_drawAttachmentReflections draws this model for every
           reflection with the same owner and set, even a sibling's.
           Keep the vertex owner and matrix owner separate. */
        r.source = SIDE_REFLECTION;
        memcpy(r.plane, planes[buffer][owner], sizeof(r.plane));
        unsigned left = blockCount;
        for (const HeapAttachment *b = gAttachments; b && left--; b = b->next) {
            r.matrixLifetime = live(b, sizeof(*b));
            if (!r.matrixLifetime) break;
            if (a->ownerId != b->ownerId || a->setId != b->setId || !b->reflMtx[buffer]) continue;
            /* Start again at the vertex owner's path for each sibling.
               Append the matrix owner's animation and all its parents. */
            r.chain = chain;
            if (a != b && !attachmentOutput(b, owner, buffer, &r.chain).count) continue;
            r.base = word(b->reflMtx[buffer]);
            r.count = b->anim ? b->anim->numParts : 1;
            if (r.count && live(b->reflMtx[buffer], r.count * sizeof(Mtx)))
                parts(slot, add(slot, r), a->dlists, a->numDLists, a->hiddenDLists);
        }
    }
}

/* The draw callbacks in objectlist.c select these layouts. ModelFx,
   Shadow and FadeBurstEffect are private and start with the same header
   and matrix pair as SpinDebrisParticle. */
static void effect(SideSlot *slot, const HeapEffectHeader *h, int buffer, uint64_t lifetime) {
    ConkerRange r = {.source = SIDE_EFFECT, .owner = h->owner, .lifetime = lifetime, .count = 1,
                     .effectType = h->type, .effectList = h->kind, .piece = -1};
    unsigned offset;
    switch (h->type) {
    case 6: { /* fadeburst.c, the piece pointer follows the position and two scales */
        struct Burst { EffectHeader header; Mtx pair[2]; float values[5]; void *pieces; };
        void *pieces;
        if (!live(h, offsetof(struct Burst, pieces) + sizeof(pieces))) return;
        memcpy(&pieces, (const u8 *)h + offsetof(struct Burst, pieces), sizeof(pieces));
        if (live(pieces, 12 * 0xa0)) {
            for (int i = 0; i < 12; i++) {
                r.base = word(pieces) + i * 0xa0 + buffer * sizeof(Mtx);
                r.piece = i;
                add(slot, r);
            }
        }
        r.piece = -1;
        offset = offsetof(struct Burst, pair);
        break;
    }
    case 8: case 9: case 12: case 89:
        offset = offsetof(SpinDebrisParticle, mtx);
        break;
    case 16: {
        struct Fx { EffectHeader header; Mtx pair[2]; ModelFxData data; };
        ModelFxData data;
        if (!live(h, offsetof(struct Fx, data) + sizeof(data))) return;
        memcpy(&data, (const u8 *)h + offsetof(struct Fx, data), sizeof(data));
        r.model = data.modelId;
        r.callback = data.callback;
        offset = offsetof(struct Fx, pair);
        break;
    }
    case 75: {
        /* Private prefix of Shadow (blobshadow.c). Only world shadows
           allocate the optional cached floor after this prefix. */
        struct Blob {
            EffectHeader header;
            Mtx pair[2];
            Vtx vertices[2][4];
            void *owner;
            float x, z, y;
            u8 type, texture, alpha, visible, flags, pad[3];
            Vec3s floor[3];
        };
        struct Blob b;
        size_t bytes = offsetof(struct Blob, floor);
        if (!live(h, bytes)) return;
        memcpy(&b, h, bytes);
        if (!b.type) {
            int i = actorIndex(b.owner);
            if (i >= 0) {
                r.family = i + 1;
                r.floorIndex = movement_obj[i].floorTriIndex;
                memcpy(r.floor, &movement_obj[i].floorTri, sizeof(r.floor));
                r.floorKnown = 1;
            }
        } else if (b.type == 1 && live(h, bytes + sizeof(r.floor))) {
            u32 delta = word(b.owner) - word(db_Object_array);
            if (!(delta % sizeof(WorldObject)) && gWorldObjectCount > 0 &&
                delta / sizeof(WorldObject) < (unsigned)gWorldObjectCount) {
                r.model = (int)(delta / sizeof(WorldObject));
                memcpy(r.floor, (const u8 *)h + bytes, sizeof(r.floor));
                r.floorKnown = 1;
            }
        }
        offset = offsetof(struct Blob, pair);
        break;
    }
    case 10: case 19: case 20: case 21: case 22: case 23: case 24: case 68: case 69: {
        const SwarmActor *member = (const SwarmActor *)h;
        if (!live(h, offsetof(SwarmActor, modelIndex) + 1)) return;
        /* Only type 19 uses swarm_drawActor's perched pose. */
        r.model = h->type == 19 && !member->state ? 10 : member->modelIndex;
        offset = offsetof(SwarmActor, mtx);
        break;
    }
    case 13:
        r.base = word(h) + offsetof(PuffQuadEffect, mtx);
        r.count = 3;
        if (live(h, offsetof(PuffQuadEffect, mtx) + 3 * sizeof(Mtx))) add(slot, r);
        return;
    case 25: case 72: {
        const ModelParticle *p = (const ModelParticle *)h;
        offset = offsetof(ModelParticle, mtx);
        if (!live(h, offset)) return;
        r.model = p->model;
        r.lod = p->variant;
        r.callback = p->drawFn;
        r.matrixFn = p->matrixFn;
        r.family = actorIndex(p->owner) + 1;
        break;
    }
    case 54: case 76: case 91: {
        const ModelEffect *fx = (const ModelEffect *)h;
        if (!live(fx, offsetof(ModelEffect, mtx)) || !live(fx->model, sizeof(*fx->model)) ||
            !fx->model->partMtxReady || !fx->segment1) return;
        r.count = fx->model->numParts;
        r.model = fx->params.model;
        r.lod = fx->params.bank;
        r.callback = fx->params.preDrawFunc;
        r.family = actorIndex(fx->params.owner) + 1;
        r.matrixLifetime = live(fx->model, sizeof(*fx->model));
        r.base = word(fx->model->partMtx[buffer]);
        r.vertices = word(fx->segment1);
        if (r.count && live(fx->model->partMtx[buffer], r.count * sizeof(Mtx)))
            parts(slot, add(slot, r), fx->displayLists, fx->displayListCount, 0);
        return;
    }
    case 55: case 85: {
        const EffectActor *fx = (const EffectActor *)h;
        offset = offsetof(EffectActor, mtx);
        if (!live(h, offset)) return;
        r.model = fx->tmpl.displayList;
        r.matrixFn = fx->tmpl.drawCallback;
        if (fx->tmpl.flags & 2) r.family = actorIndex(fx->tmpl.owner) + 1;
        break;
    }
    case 56: case 84: {
        const DynModel *fx = (const DynModel *)h;
        offset = offsetof(DynModel, mtx);
        if (!live(h, offset)) return;
        r.model = fx->desc.assetIndex;
        r.lod = fx->desc.assetTable;
        r.callback = fx->desc.drawFunc;
        break;
    }
    case 80:
        offset = offsetof(PlayerMarker, mtx);
        if (!live(h, offset)) return;
        r.family = ((const PlayerMarker *)h)->playerId + 1;
        break;
    default: return;
    }
    r.base = word(h) + offset + buffer * sizeof(Mtx);
    if (live(h, offset + 2 * sizeof(Mtx))) add(slot, r);
}

static void effects(SideSlot *slot, int buffer) {
    for (int list = 0; list < 2; list++) {
        for (int type = 2; type < OBJ_TYPE_COUNT; type++) {
            unsigned left = blockCount;
            for (const HeapEffectHeader *h = gObjectLists[list][type]; h && left--; h = h->next) {
                uint64_t lifetime = live(h, sizeof(*h));
                if (!lifetime || h->type != type || h->kind != list) break;
                effect(slot, h, buffer, lifetime);
            }
        }
        /* afterimage.c substitutes saved poses for live matrices. */
        unsigned left = blockCount;
        for (const HeapBoneTrail *t = gBoneTrailLists[list]; t && left--; t = t->next) {
            uint64_t lifetime = live(t, list == 0 ? sizeof(*t) : offsetof(BoneTrail, hiddenParts));
            if (!lifetime || t->type != list) break;
            ConkerRange r = {.source = SIDE_TRAIL, .lifetime = lifetime, .effectList = list};
            int owner, count = 1;
            if (list == 0) {
                const Actor *a = t->owner.object;
                owner = actorIndex(a);
                if (owner < 0 || a->character_type >= 187) continue;
                count = actor_getBoneMatrixCount(a->character_type);
                /* actor_emitModel mode 4 uses collision_getLodModelId and
                   the trail's hidden parts with the saved segment 3 base. */
                int lod = a->forced_lod ? a->forced_lod - 1 : a->lodCount ? a->lodCount - 1 : 0;
                if (lod >= 7 || lod >= a->modelCount || !a->modelData[lod][buffer] ||
                    !a->modelIds || (lod && a->modelIds == &a->character_type)) continue;
                r.model = a->modelIds[lod];
                if (r.model >= 187) continue;
                r.lod = lod;
                r.vertices = word(a->modelData[lod][buffer]) - 0x38;
            } else {
                u32 delta = word(t->owner.worldObj) - word(db_Object_array);
                owner = (int)(delta / sizeof(WorldObject));
                if (delta % sizeof(WorldObject) || owner >= gWorldObjectCount) continue;
            }
            if (count <= 0 || t->numFilled > t->numFrames ||
                !live(t->frames, 2 * t->numFrames * count * sizeof(Mtx))) continue;
            r.count = count;
            r.owner = owner;
            for (int j = 0; j < t->numFilled; j++) {
                r.base = word(t->frames + (buffer * t->numFrames + j) * count);
                r.piece = j;
                unsigned range = add(slot, r);
                if (list == 0)
                    parts(slot, range, gModelDlParts[r.model], gModelDlPartCounts[r.model], t->hiddenParts);
            }
        }
    }
}

static void hudModels(SideSlot *slot, int buffer) {
    /* hud_drawModel binds the animated output to segment 3. The patched
       display lists use native pointers, unlike the source model table. */
    const HeapHudModel *models[] = {gHudCashModel, D_8009005C};
    for (int i = 0; i < 2; i++) {
        const HeapHudModel *model = models[i];
        uint64_t lifetime = live(model, sizeof(*model));
        if (!lifetime || model->displayListCount > 4 || !model->segment1Base ||
            !live(model->anim, sizeof(*model->anim)) ||
            (const void *)model->anim->matrices[buffer] != (const void *)model->matrices[buffer]) continue;
        unsigned count = model->anim->numParts;
        const void *base = model->anim->partMtx[buffer];
        if (!count || !live(base, count * sizeof(Mtx))) continue;
        unsigned range = add(slot, (ConkerRange){.base = word(base), .count = count, .source = SIDE_HUD,
                             .owner = i, .lifetime = lifetime, .vertices = word(model->segment1Base)});
        for (int j = 0; j < model->displayListCount; j++)
            addPart(slot, range, word(model->displayLists[j]), j);
    }
}

void port_sideSnapshot(SideSlot *slot) {
    ConkerSubmission *s = &slot->side.submission;
    int buffer = s->slot;
    port_pointsSent(buffer);
    /* A view can rewind the list. Accept only the original six commands
       still in the final task. */
    for (int i = 0; i < 4; i++) {
        u32 pc = quad[buffer][i].pc;
        size_t size = sizeof(quad[buffer][i].commands);
        slot->quad[i] = pc && pc >= s->begin && pc <= s->end && size <= s->end - pc &&
            !memcmp(port_hostPtr(pc), quad[buffer][i].commands, size) ? pc : 0;
    }
    memset(quad[buffer], 0, sizeof(quad[buffer]));
    /* cutscene_sendGfxTask can already have flipped gDrawBufferIndex. */
    s->buffer = -1;
    for (int i = 0; i < 2; i++)
        if (gDisplayListBuffers[i] && s->begin == word(gDisplayListBuffers[i])) s->buffer = i;
    s->level = level;
    s->levelSerial = levelSerial;
    s->cameraSerial = cameraSerial;
    s->layout = gScreenLayout;
    s->paused = gPaused;
    s->scene = gCutsceneStates[0];
    s->track = gSeqCameraTrack;
    s->sceneId = gCutsceneIds[0];
    s->sceneTime = gCutsceneTimes[0];
    s->prevTime = gCutscenePrevTimes[0];
    s->ticks = gRawFrameTicks;
    scanHeap();
    sceneSteps();
    for (int i = 0; i < 26; i++) {
        const Actor *a = &movement_obj[i];
        if (a->type) s->actors[i] = (ConkerActor){
            .lifetime = actorSerial[i], .root = {a->xpos, a->ypos, a->zpos},
            .teleport = teleport[i], .event = event[i],
            .parent = a->attach_char, .parentBone = a->basemtx, .model = a->character_type,
            .lod = a->current_lod, .angle = a->theta
        };
        places[i].went = places[i].life == actorSerial[i] ? wentTo(a, places[i].root) : 0;
        places[i].life = actorSerial[i];
        places[i].root[0] = a->xpos;
        places[i].root[1] = a->ypos;
        places[i].root[2] = a->zpos;
    }
    memcpy(s->players, gViewPlayers, sizeof(s->players));
    s->skyMode = live(gLevelHeader, sizeof(*gLevelHeader)) ? gLevelHeader->skyMode : -1;
    views(slot, buffer);
    actors(slot, buffer);
    reflections[buffer].count = 0;
    attachments(slot, buffer);
    effects(slot, buffer);
    hudModels(slot, buffer);
    u32 identity, hud;
    port_sidePrivate(&identity, &hud);
    if (identity) add(slot, (ConkerRange){.base = identity, .count = 1, .source = SIDE_IDENTITY});
    if (hud) add(slot, (ConkerRange){.base = hud, .count = 1, .source = SIDE_HUD});
    add(slot, (ConkerRange){.base = word(&gIdentityMtx), .count = 1, .source = SIDE_IDENTITY});
    add(slot, (ConkerRange){.base = word(&gHudProjection), .count = 1, .source = SIDE_HUD});
    add(slot, (ConkerRange){.base = word(gViewOrthoMtxs), .count = 4, .source = SIDE_HUD});
    add(slot, (ConkerRange){.base = word(&gHudWaterStage.mtx[buffer]), .count = 1, .source = SIDE_HUD});
    for (int i = 0; i < 6; i++)
        add(slot, (ConkerRange){.base = word(&gHudBlockMtx[i][buffer]), .count = 1, .source = SIDE_HUD, .owner = i});
    /* hud_drawBlocks follows the stack with the detached pieces.
       hud_drawClock uses a separate allocation while the clock is shown. */
    unsigned remaining = blockCount;
    for (const BlockDebris *node = gHudBlockDebris; node && remaining--; node = node->next) {
        uint64_t lifetime = live(node, sizeof(*node));
        if (!lifetime) break;
        add(slot, (ConkerRange){.base = word(&node->mtx[buffer]), .count = 1, .source = SIDE_HUD,
                               .lifetime = lifetime, .owner = -1});
    }
    if (gHudClockShown) {
        uint64_t lifetime = live(gHudClockMtx, 2 * sizeof(Mtx));
        if (lifetime) add(slot, (ConkerRange){.base = word(&gHudClockMtx[buffer]), .count = 1,
                                            .source = SIDE_HUD, .lifetime = lifetime, .owner = -1});
    }
    for (int i = 0; i < 8; i++)
        add(slot, (ConkerRange){.base = word(&gShadowProjMtxs[i][buffer]), .count = 1, .source = SIDE_SHADOW, .owner = i});
    Mtx *world = *gObjectMtxBuffers[buffer];
    if (gWorldObjectCount > 0 && gWorldObjectCount <= (s32)(PORT_RAM_SIZE / sizeof(WorldObject)) &&
        live(world, gWorldObjectCount * sizeof(Mtx)) && live(db_Object_array, gWorldObjectCount * sizeof(WorldObject))) {
        for (int i = 0; i < gWorldObjectCount; i++) {
            add(slot, (ConkerRange){.base = word(&world[i]), .count = 1, .source = SIDE_WORLD,
                                   .owner = i, .model = db_Object_array[i].modelId, .lifetime = levelSerial});
        }
    }
}
