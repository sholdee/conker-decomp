/* GPU-free receiver for a recorded route. Use the real play walker and
   compare the tags with the final GBI words before writing each trace. */
#include <ultra64.h>
#include <stdlib.h>
#include <string.h>
#include "port/host.h"
#include "../src/replay/stale.h"
#include "../rt64/inproc.h"
#include "../rt64/matrix_log.h"

static unsigned tasks, loads, unresolved;
static int digests;

/* Compare the complete handoff with group collection on and off.
   Exclude the side list itself. Hash only the bytes sent to RT64. */
static void digest(const char *what, const void *data, unsigned bytes) {
    if (!digests || !data) return;
    const uint8_t *p = data;
    uint64_t h = 14695981039346656037ull;
    port_staleSuspend();
    for (unsigned i = 0; i < bytes; i++) h = (h ^ p[i]) * 1099511628211ull;
    port_staleResume();
    fprintf(stderr, "digest %u %s %u %016llx\n", tasks, what, bytes, (unsigned long long)h);
}

void probeAudio(const void *data, unsigned bytes) {
    digest("audio", data, bytes);
}

void probeCompletion(void) {
    if (digests) fprintf(stderr, "digest %u done\n", tasks);
}

int conker_gpu_group_log(void) {
    const char *value = host_getenv("CONKER_GROUP_LOG");
    return value && !strcmp(value, "1");
}

int conker_gpu_start(int compare, ConkerGraphics graphics, int drawable[2]) {
    (void)drawable;
    if (!compare || graphics.interpolation || graphics.widescreen)
        port_fatal("test_side_replay requires an oracle replay with both features off");
    digests = host_getenv("CONKER_SIDE_DIGEST") != NULL;
    return 1;
}

/* A CPU write of a framebuffer before the next task (live_rdp.c): its address and bytes go into the digest. */
void conker_gpu_write(uint32_t address, const uint16_t *pixels, uint32_t count) {
    digest("write-address", &address, 4);
    digest("write", pixels, 2 * count);
}

void conker_gpu_task(const uint32_t header[6], const uint32_t *commands, const uint8_t *payload,
                     const uint16_t *colors[2], uint32_t pixels, const ConkerSideList *side) {
    if (!side || header[1] != ++tasks) port_fatal("missing side list or task %u", tasks);
    digest("header", header, 24);
    digest("commands", commands, 4*header[2]);
    digest("payload", payload, header[3]);
    digest("slot0", colors[0], 2*pixels);
    digest("slot1", colors[1], 2*pixels);
    if (!side->submission.number) port_fatal("unpaired graphics task %u", tasks);
    unsigned n = 0, draws = 0;
    u32 target = 0;
    for (unsigned i = 0; i < header[2] / 2; i++) {
        const u32 *p = commands + 2 * i;
        unsigned op = p[0] >> 24;
        if (op == G_SETCIMG) target = p[1];
        if (op == G_TEXRECT || op == G_FILLRECT || op == G_SETSCISSOR ||
            (op == G_MTX && (p[0] & G_MTX_PROJECTION))) {
            if (draws >= side->drawCount || side->draws[draws].command.index != i)
                port_fatal("missing draw tag at task %u command %u", tasks, i);
            const ConkerDraw *d = &side->draws[draws++];
            if (d->w0 != p[0] || d->target != target || !d->role || !d->why ||
                (op != G_MTX && d->operand != p[1]))
                port_fatal("wrong draw tag at task %u command %u", tasks, i);
            if (op == G_TEXRECT && (i + 2 >= header[2] / 2 || p[2] >> 24 != G_RDPHALF_1 ||
                                    p[4] >> 24 != G_RDPHALF_2))
                port_fatal("incomplete texture rectangle at task %u command %u", tasks, i);
        }
        if (op != G_MTX) continue;
        if (n >= side->matrixCount || side->matrices[n].command.index != i)
            port_fatal("missing matrix tag at task %u command %u", tasks, i);
        const ConkerMatrix *m = &side->matrices[n++];
        if (p[0] & G_MTX_PROJECTION) {
            const ConkerDraw *d = &side->draws[draws - 1];
            if (d->matrix != m->address || d->operand != m->operand || d->command.pc != m->command.pc)
                port_fatal("wrong projection tag at task %u command %u", tasks, i);
        }
        if (m->source == SIDE_UNKNOWN || m->range < 0 ||
            (m->reason != SIDE_RESOLVED && m->reason != SIDE_FIXED &&
             m->reason != SIDE_SCREEN && m->reason != SIDE_SAVED))
            unresolved++;
    }
    if (side->matrixCount != n) port_fatal("extra matrix tag at task %u", tasks);
    if (side->drawCount != draws) port_fatal("extra draw tag at task %u", tasks);
    loads += n;
    if (host_getenv("CONKER_MOTION_LOG")) {
        const ConkerSubmission *s = &side->submission;
        const ConkerCamera *c = s->cameras;
        fprintf(stderr, "motion %u %d %d %d %d %d %d %d %d %d %u %u %d %d %d %d %g %g %g %g %g %g %g %g\n",
                tasks, s->level, s->swap, s->buffer, s->ticks, s->scene, s->sceneId, s->track,
                s->sceneTime, s->prevTime, c->mode, c->flags, c->target, c->buildSnap, c->snapTimer,
                c->valid, c->eye[0], c->eye[1], c->eye[2], c->lookAt[0], c->lookAt[1], c->lookAt[2],
                c->fovX, c->fovY);
        for (int i = 0; i < 26; i++) {
            const ConkerActor *a = &s->actors[i];
            if (a->lifetime) fprintf(stderr, "root %u %d %llu %g %g %g %.9g\n", tasks, i,
                (unsigned long long)a->lifetime, a->root[0], a->root[1], a->root[2], a->angle);
        }
    } else if (!digests && !conker_gpu_group_log()) logMatrices(tasks, side);
}

void conker_gpu_vi(const uint32_t regs[14], const uint16_t *pixels, const uint32_t *comparison) {
    digest("regs", regs, 14*4);
    if (comparison) {
        digest("frame", comparison, 12*4);
        digest("pixels", pixels, 2*comparison[3]*comparison[4]);
    }
    if (comparison && host_getenv("CONKER_MOTION_LOG"))
        fprintf(stderr, "shown %u %u %u %u %u\n", tasks, comparison[1], comparison[2], comparison[5], comparison[8]);
}

void conker_gpu_mouse(int movement[2], int playing) { (void)playing, movement[0] = movement[1] = 0; }

void conker_gpu_end(void) {
    port_log("side replay: %u matrix loads in %u tasks, %u unresolved", loads, tasks, unresolved);
    if (unresolved) exit(EXIT_FAILURE);
}
