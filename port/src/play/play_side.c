/* Pair a send with one RSP start, then join only the surviving commands
   to that snapshot. The scheduler runs one game thread at a time. */
#include <ultra64.h>
#include <stddef.h>
#include <string.h>
#include "conker/sched.h"
#include "play_ranges.h"
#include "play_sprites.h"
#include "play_points.h"
#include "play_slides.h"
#include "draw_census.h"
#ifdef PORT_WIDE_VIEWS
#include "widescreen_hud.h"
#endif
#include "port/host.h"
#include "port/memory.h"

extern OSScTask gGfxTasks[2];
_Static_assert(sizeof(OSScTask) == offsetof(OSScTask, msg) + sizeof(OSMesg),
               "gGfxTasks uses the final ROM layout without scheduler timing fields");
static SideSlot slots[2], missing;
static SideSlot *active;
static uint64_t submitted;
static ConkerMatrix *matrices;
static ConkerDraw *draws;
static unsigned capacity, drawCapacity;
static int view;
static struct { u32 entry, current; } lists[PORT_LIST_DEPTH + 1];
static float turned[4][2];
static uint8_t cut[4];

double port_sideSum[2];

void port_sideTurned(int player, float right, float up) {
    if (player == 0) {
        port_sideSum[0] += right;
        port_sideSum[1] += up;
    }
    if ((unsigned)player < 4) {
        turned[player][0] += right;
        turned[player][1] += up;
    }
}

void port_sideCut(int player) {
    if ((unsigned)player < 4) {
        cut[player] = 1;
    }
}

static u32 word(const void *p) {
    return (u32)(uintptr_t)p;
}

/* The late look: play_look.c. Programs without it have no look input. */
__attribute__((weak)) void port_lookSubmit(ConkerLook *look);

s32 __real_osSendMesg(OSMesgQueue *, OSMesg, s32);
s32 __wrap_osSendMesg(OSMesgQueue *queue, OSMesg msg, s32 flag) {
    if (queue == &gSchedTaskQueue && (msg == &gGfxTasks[0] || msg == &gGfxTasks[1]) &&
        (flag != OS_MESG_NOBLOCK || queue->validCount < queue->msgCount)) {
        int i = msg == &gGfxTasks[1];
        OSScTask *task = &gGfxTasks[i];
        if (task->list.t.type == M_GFXTASK) {
            SideSlot *slot = &slots[i];
            u32 begin = word(task->list.t.data_ptr);
            slot->side = (ConkerSideList){ .submission = {
                .number = ++submitted, .slot = i, .begin = begin, .end = begin + task->list.t.data_size,
                .swap = !!(task->flags & OS_SC_SWAPBUFFER), .target = word(task->framebuffer)
            }};
            slot->partCount = 0;
            port_sideSnapshot(slot);
            port_spritesSubmit(&slot->side.submission);
            if (port_lookSubmit) port_lookSubmit(&slot->side.submission.look);
            /* Not in port_groupsTask: the game can read the next input before the graphics task starts. */
            memcpy(slot->side.submission.turned, turned, sizeof(turned));
            memset(turned, 0, sizeof(turned));
            memcpy(slot->side.submission.cut, cut, sizeof(cut));
            memset(cut, 0, sizeof(cut));
#ifdef PORT_WIDE_VIEWS
            wide_hudSubmit(&slot->side.submission);
#endif
            slot->pending = 1;
        }
    }
    /* A successful send can start the task before it returns. */
    return __real_osSendMesg(queue, msg, flag);
}

void __real_osSpTaskStartGo(OSTask *);
void __wrap_osSpTaskStartGo(OSTask *task) {
    if (task->t.type != M_GFXTASK) {
        __real_osSpTaskStartGo(task);
        return;
    }
    active = &missing;
    missing.side = (ConkerSideList){ .submission = {.slot = -1, .buffer = -1} };
    for (int i = 0; i < 2; i++) {
        if (&gGfxTasks[i].list != task || !slots[i].pending) continue;
        slots[i].pending = 0;
        const ConkerSubmission *s = &slots[i].side.submission;
        if (s->begin == word(task->t.data_ptr) && s->end - s->begin == task->t.data_size &&
            s->target == word(gGfxTasks[i].framebuffer) && s->swap == !!(gGfxTasks[i].flags & OS_SC_SWAPBUFFER))
            active = &slots[i];
    }
    port_sideCall(0, word(task->t.data_ptr), 0);
    port_slidesBegin(word(task->t.data_ptr), word(task->t.data_ptr) + task->t.data_size);
    drawCensusBegin();
    view = -1;
    __real_osSpTaskStartGo(task);
    active = NULL;
}

void port_sideCall(unsigned depth, u32 address, int branch) {
    if (!branch) lists[depth].entry = address;
    lists[depth].current = address;
}

void port_sideViewport(u32 address) {
    view = -1;
    if (!active) return;
    const ConkerSubmission *s = &active->side.submission;
    u32 overlay = s->overlayViewport;
    if (overlay && (address == overlay || address == overlay + sizeof(Vp))) view = s->layout + 1;
    for (int i = 0; i < 4; i++) {
        u32 vp = s->cameras[i].viewport;
        if ((vp && (address == vp || address == vp + sizeof(Vp))) ||
            (address && address == s->cameras[i].shadowViewport)) view = i;
    }
}

static int modelPart(unsigned range, unsigned depth, ConkerMatrix *m) {
    int found = -1;
    for (unsigned i = 0; i < active->partCount; i++) {
        const SidePart *p = &active->parts[i];
        if (p->range != range) continue;
        for (unsigned j = 0; j <= depth; j++) {
            if (p->list != lists[j].entry && p->list != lists[j].current) continue;
            if (found >= 0 && (unsigned)found != p->number) return -2;
            found = (int)p->number;
            m->offset = m->command.pc - p->list;
        }
    }
    return found;
}

void port_sideMatrix(u32 index, u32 pc, u32 operand, u32 address, u32 vertices, u32 bones, unsigned depth) {
    if (!active) return;
    ConkerSideList *side = &active->side;
    if (side->matrixCount == capacity) {
        capacity = capacity ? capacity * 2 : 128;
        matrices = host_bufResize(matrices, capacity * sizeof(*matrices));
    }
    ConkerMatrix *m = &matrices[side->matrixCount++];
    *m = (ConkerMatrix){
        .command = {index, pc, view}, .operand = operand, .address = address,
        .segment1 = vertices, .segment3 = bones, .list = lists[depth].current,
        .range = -1, .part = -1, .bone = -1,
        .reason = active == &missing ? SIDE_NO_SUBMISSION : SIDE_NO_RANGE
    };
    unsigned segment = operand >> 24;
    if (!depth && view >= 0 && view < 4 && active->quad[view] &&
        (pc == active->quad[view] || pc == active->quad[view] + 2 * sizeof(Gfx)))
        m->mixedQuad = 1;
    if (!segment && active != &missing && address != PORT_RAM_BASE + (operand & 0xffffff)) {
        m->reason = SIDE_BINDING;
        return;
    }
    for (unsigned i = 0; i < side->rangeCount; i++) {
        const ConkerRange *r = &active->ranges[i];
        u32 offset = address - r->base;
        if (offset / sizeof(Mtx) >= r->count) continue;
        int part = -1;
        ConkerReason reason = SIDE_RESOLVED;
        if (offset % sizeof(Mtx)) reason = SIDE_ALIGNMENT;
        /* Only model ranges can prove a nonzero segment binding. Direct
           pointers and segment 0 physical addresses also name plain matrices. */
        else if ((segment && segment < 16) || r->vertices ||
                 r->source == SIDE_ACTOR || r->source == SIDE_ATTACHMENT) {
            if (segment != 3 || bones != r->base || !vertices || vertices != r->vertices)
                reason = SIDE_BINDING;
            else if ((part = modelPart(i, depth, m)) < 0)
                reason = part == -2 ? SIDE_AMBIGUOUS : SIDE_PART;
        }
        if (reason != SIDE_RESOLVED) {
            if (m->range < 0) {
                /* A matching binding with an unproved part gives more
                   evidence than an address shared by unrelated models. */
                if (m->reason == SIDE_NO_RANGE || (m->reason == SIDE_BINDING && reason != SIDE_BINDING)) {
                    m->source = reason == SIDE_BINDING ? SIDE_UNKNOWN : r->source;
                    m->reason = reason;
                } else if (m->source != r->source && reason == m->reason) {
                    m->source = SIDE_UNKNOWN;
                }
            }
            continue;
        }
        if (m->range >= 0) {
            m->range = m->part = m->bone = -1;
            m->source = SIDE_UNKNOWN;
            m->reason = SIDE_AMBIGUOUS;
            return;
        }
        m->source = r->source;
        m->range = (int)i;
        m->part = part;
        m->bone = (int)(offset / sizeof(Mtx));
        if (r->source == SIDE_IDENTITY) reason = SIDE_FIXED;
        else if (r->source == SIDE_HUD) reason = SIDE_SCREEN;
        else if (r->source == SIDE_TRAIL || r->source == SIDE_SHADOW) reason = SIDE_SAVED;
        else if (!r->lifetime) reason = SIDE_LIFETIME;
        m->reason = reason;
    }
    /* view_emitRspSetup can precede the viewport change. The projection
       load and view multiply identify their own player. This also sees
       both group 5 loads, which mainloop.c emits without an external call. */
    if (m->range >= 0 && (m->source == SIDE_PROJECTION || m->source == SIDE_VIEW || m->source == SIDE_SKY))
        m->command.view = active->ranges[m->range].owner;
}

void port_sideVertex(u32 index, u32 pc, u32 w0, u32 operand) {
    if (active) port_pointsVertex(active->side.submission.slot, index, pc, w0, operand, active->side.matrixCount);
}

void port_sideDraw(u32 index, u32 pc, u32 w0, u32 operand, unsigned ucode, const ListFrame *stack, unsigned depth) {
    if (!active) return;
    ConkerSideList *side = &active->side;
    if (side->drawCount == drawCapacity) {
        drawCapacity = drawCapacity ? drawCapacity * 2 : 128;
        draws = host_bufResize(draws, drawCapacity * sizeof(*draws));
    }
    ConkerDraw *d = &draws[side->drawCount];
    *d = (ConkerDraw){.command = {index, pc, view}, .w0 = w0, .operand = operand, .ucode = ucode};
    /* The matrix hook saved the address before port_liveGeometry relocated it. */
    if (w0 >> 24 == G_MTX && side->matrixCount && matrices[side->matrixCount - 1].command.index == index)
        d->matrix = matrices[side->matrixCount - 1].address;
    drawCensusCalls(side->drawCount, stack, depth);
    side->drawCount++;
}

ConkerSideList *port_sideFreeze(u32 task, const u32 *commands, unsigned count) {
    if (!active) return NULL;
    /* A dropped task retains only the final sync and end. */
    if (count == 2) active->side.matrixCount = active->side.drawCount = 0;
    active->side.ranges = active->ranges;
    active->side.poses = active->poses;
    active->side.matrices = matrices;
    drawCensusFinish(task, &active->side, draws, commands);
    active->side.draws = draws;
    port_spritesResolve(&active->side, commands);
    return &active->side;
}
