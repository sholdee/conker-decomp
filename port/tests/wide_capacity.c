/* GPU-free free-play receiver. Count the actual flat commands and uploads
   between the same two PCs even if the sky calls a nested display list. */
#include <ultra64.h>
#include <string.h>
#include "conker/game.h"
#include "conker/view.h"
#include "port/host.h"
#include "../rt64/inproc.h"
#include "../src/play/widescreen_views.h"

typedef struct { unsigned vertices, commands, payload; } Peak;
static Peak sky, task;
static unsigned tasks, passes, rootPeak;
static uint32_t sentEnd[2];
static struct {
    uint32_t start, end;
    unsigned first, last, bytes;
    int entered, finished;
} ranges[2][4];

/* Overflow in a player, object or HUD pass hits the guard before its
   rewind. Also catch a truncated submission at the final task boundary. */
void wide_measureSend(unsigned buffer, const void *end) {
    if (buffer >= 2 || sentEnd[buffer]) port_fatal("dropped wide task");
    sentEnd[buffer] = (uint32_t)(uintptr_t)end;
}

void wide_measureSky(const void *start, const void *end) {
    unsigned b = gDrawBufferIndex, v = gCurrentView;
    if (b >= 2 || v >= 4 || ranges[b][v].start) port_fatal("unexpected sky pass");
    ranges[b][v].start = (uint32_t)(uintptr_t)start;
    ranges[b][v].end = (uint32_t)(uintptr_t)end;
}

void wide_measureCommand(uint32_t pc, unsigned index, unsigned payload) {
    for (unsigned b = 0; b < 2; ++b) {
        for (unsigned v = 0; v < 4; ++v) {
            if (pc == ranges[b][v].start) {
                ranges[b][v].first = index;
                ranges[b][v].bytes = payload;
                ranges[b][v].entered = 1;
            }
            if (pc == ranges[b][v].end) {
                ranges[b][v].last = index;
                ranges[b][v].bytes = payload - ranges[b][v].bytes;
                ranges[b][v].finished = 1;
            }
        }
    }
}

static void measure(Peak *peak, const uint32_t *words, unsigned count, unsigned payload) {
    unsigned vertices = 0;
    for (unsigned i = 0; i < count; ++i)
        if (words[2*i] >> 24 == G_VTX) vertices += (words[2*i] >> 12) & 255;
    if (vertices > peak->vertices) peak->vertices = vertices;
    if (count > peak->commands) peak->commands = count;
    if (payload > peak->payload) peak->payload = payload;
}

int conker_gpu_group_log(void) { return 0; }

int conker_gpu_start(int compare, ConkerGraphics graphics, int drawable[2]) {
    if (compare || !graphics.widescreen) port_fatal("capacity test needs wide free play");
    drawable[0] = 1152;
    drawable[1] = 648;
    return 1;
}

/* A CPU write of a framebuffer before a task (live_rdp.c): nothing to check here. */
void conker_gpu_write(uint32_t address, const uint16_t *pixels, uint32_t count) {
    (void)address;
    (void)pixels;
    (void)count;
}

void conker_gpu_task(const uint32_t h[6], const uint32_t *words, const uint8_t *payload,
                     const uint16_t *colors[2], uint32_t pixels, const ConkerSideList *side) {
    (void)payload;
    (void)colors;
    (void)pixels;
    if (!side || ++tasks != h[1] || h[2] <= 4 || h[2] > 0xb0000 / 4 || h[3] > 0x300000)
        port_fatal("missing or oversized wide packet");
    const ConkerSubmission *s = &side->submission;
    for (unsigned i = 0; i < side->drawCount; ++i) {
        const ConkerDraw *d = side->draws + i;
        if (!strcmp(d->role, "unknown"))
            port_fatal("wide task %u view %d command %u pc %08x: %s", tasks, d->command.view,
                       d->command.index, d->command.pc, d->why);
    }
    for (unsigned i = 0; i < side->anchorCount; ++i) {
        unsigned index = side->anchors[i].index;
        if (index >= h[2]/2 || (i && index <= side->anchors[i-1].index))
            port_fatal("wide task %u: misplaced anchor %u", tasks, index);
    }
    unsigned b = s->buffer;
    unsigned bytes = s->end - s->begin;
    if (b >= 2 || s->begin != (uint32_t)(uintptr_t)gDisplayListBuffers[b] ||
        !wide_listSpan(gDisplayListBuffers[b], bytes)) port_fatal("unguarded wide task");
    if (s->end != sentEnd[b]) port_fatal("wide display list rewound before submission");
    sentEnd[b] = 0;
    if (bytes / 8 > rootPeak) rootPeak = bytes / 8;
    measure(&task, words, h[2] / 2, h[3]);
    for (unsigned v = 0; v < 4; ++v) {
        if (!ranges[b][v].start) continue;
        unsigned first = ranges[b][v].first, last = ranges[b][v].last;
        if (!ranges[b][v].entered || !ranges[b][v].finished || first >= last || last > h[2] / 2 ||
            ranges[b][v].bytes > h[3]) port_fatal("dropped sky pass");
        measure(&sky, words + 2*first, last - first, ranges[b][v].bytes);
        ++passes;
    }
    memset(ranges[b], 0, sizeof(ranges[b]));
}

void conker_gpu_vi(const uint32_t regs[14], const uint16_t *pixels, const uint32_t *comparison) {
    (void)regs;
    (void)pixels;
    (void)comparison;
}

void conker_gpu_mouse(int movement[2], int playing) { (void)playing, movement[0] = movement[1] = 0; }

void conker_gpu_end(void) {
    port_log("wide capacity: %u tasks, %u sky passes, root %u, flat %u vertices %u commands %u bytes, sky %u vertices %u commands %u bytes",
             tasks, passes, rootPeak, task.vertices, task.commands, task.payload, sky.vertices, sky.commands, sky.payload);
}
