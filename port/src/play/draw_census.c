/* ADR 0024. Observe only commands that survived the game's rewinds and the
   play walk. Never follow a display-list, texture or matrix pointer here. */
#include "draw_census.h"
#ifdef PORT_WIDE_VIEWS
#include "widescreen_hud.h"
#include "widescreen_views.h"
#endif
#include "port/host.h"
#include <stdint.h>
#include <string.h>

/* Only fixed symbol addresses. Dynamic matrix addresses come from the send. */
extern Mtx gViewOrthoMtxs[4], gHudProjection;

typedef struct {
    u32 target, modeHigh, modeLow, combineHigh, combineLow;
} DrawCensus;

/* Keep the call chain only for the optional log. Defer logging until the
   sender knows whether the task survived. */
static int trace;
static unsigned capacity;
static struct { unsigned depth; u32 pc[PORT_LIST_DEPTH]; } *calls;

static u32 address(const void *p) {
    return (u32)(uintptr_t)p;
}

void drawCensusBegin(void) {
    const char *opt = host_getenv("CONKER_DRAW_CENSUS");
    trace = opt && !strcmp(opt, "1") && !host_getenv("PORT_RT64_COMPARE_FD");
}

void drawCensusCalls(unsigned draw, const ListFrame *stack, unsigned depth) {
    if (!trace) return;
    if (draw == capacity) {
        capacity = capacity ? capacity * 2 : 128;
        calls = host_bufResize(calls, capacity * sizeof(*calls));
    }
    calls[draw].depth = depth;
    for (unsigned i = 0; i < depth; i++) calls[draw].pc[i] = address(stack[i].next) - sizeof(Gfx);
}

typedef struct { const char *name, *why; } Role;

static Role projection(const ConkerSideList *side, u32 source, int load, int *view) {
    const ConkerSubmission *s = &side->submission;
    if (load && source == address(&gHudProjection)) return (Role){"hud", "gHudProjection"};
    if ((unsigned)s->layout >= 4) return (Role){"unknown", "invalid-layout"};
    for (unsigned i = 0; i < side->rangeCount; i++) {
        const ConkerRange *r = &side->ranges[i];
        if (source != r->base) continue;
        Role role;
        if (load && r->source == SIDE_PROJECTION)
            role = (Role){r->owner > s->layout ? "overlay" : "world", "gViews.projectionMtx"};
        else if (!load && r->source == SIDE_VIEW)
            role = (Role){"world", "gViewMtxBuffers"};
        else if (load && r->source == SIDE_SKY)
            role = (Role){"sky", "gSkyMatrices"};
        else if (load && r->source == SIDE_SHADOW)
            return (Role){"shadow", "gShadowProjMtxs"};
        else continue;
        /* game_drawMainPass loads the player's matrices before changing the viewport. */
        *view = r->owner;
        return role;
    }
    for (int i = 0; load && i <= s->layout; i++) {
        if (source != address(&gViewOrthoMtxs[i])) continue;
        *view = i;
        return (Role){"ortho", "gViewOrthoMtxs"};
    }
    return (Role){"unknown", "unrecognized-matrix"};
}

static Role classify(const DrawCensus *c, const ConkerSideList *side, ConkerDraw *d) {
    const ConkerSubmission *s = &side->submission;
    if (s->slot < 0 || s->buffer != s->slot) return (Role){"unknown", "task-buffer-conflict"};
    u32 w0 = d->w0;
    unsigned op = w0 >> 24;
    if (op == G_MTX) return projection(side, d->matrix, w0 & G_MTX_LOAD, &d->command.view);

    /* Private surface offsets from port_liveSurface. The walker validates
       the image before it emits G_SETCIMG. A target can change within a view. */
    if (c->target == LIVE_SHADOW) return (Role){"shadow", "silhouette-target"};
    if (c->target >= 0x410000 && c->target < 0x450000) return (Role){"camera-row", "camera-row-target"};
    if (c->target == 0x300000) return (Role){"depth", "depth-target"};
    if (c->target == 0x1000) return (Role){"screen-copy", "screen-copy-target"};
    if (c->target != 0x100000 && c->target != 0x200000) return (Role){"unknown", "no-known-target"};
    if (op == G_SETSCISSOR) return (Role){"screen-clip", "framebuffer-scissor"};
    if (op == G_FILLRECT && (c->modeHigh & G_CYC_FILL) == G_CYC_FILL)
        return (Role){"color-fill", "framebuffer-fill-cycle"};
#ifdef PORT_WIDE_VIEWS
    if (op == G_FILLRECT && (w0 & 0xffffff) == ((290u << 14) | (216u << 2)) &&
        d->operand == (2u << 14) && wide_enabled())
        return (Role){"coverage", "masked-screen-fill"};
#endif

    /* screen_drawOverlay and HUD art share the second textureRectangle
       path in picture.c. Its mode and combiner cannot identify the emitter. */
    if (op == G_TEXRECT && c->modeHigh == 0x002c3f && (c->modeLow & ~4u) == 0x00504240) {
        if (c->combineHigh == 0xffb3ff && c->combineLow == 0xff65feff)
            return (Role){"font", "font-mode-combiner"};
        if (c->combineHigh == 0x12d225 && c->combineLow == 0xffa7ffff)
            return (Role){"unknown", "hud-or-overlay"};
    }
    return (Role){"unknown", "no-emitter-evidence"};
}

static void logDraw(u32 task, const ConkerSubmission *s, unsigned n, const ConkerDraw *d, const u32 *p) {
    unsigned op = d->w0 >> 24;
    const char *kind = op == G_MTX ? "projection" : op == G_SETSCISSOR ? "scissor" :
                       op == G_FILLRECT ? "fill" : "texture";
    unsigned words = op == G_TEXRECT ? 6 : 2;
    char path[PORT_LIST_DEPTH * 9 + 1] = "";
    for (unsigned i = 0; i < calls[n].depth; i++)
        port_format(path + i*9, 10, "/%08x", calls[n].pc[i]);
    char bytes[6 * 8 + 1];
    for (unsigned i = 0; i < words; i++) port_format(bytes + i*8, 9, "%08x", p[i]);
    port_log("draw task=%u slot=%d buffer=%d base=%08x flat=%u pc=%08x calls=root%s view=%d ucode=%u "
             "target=%08x kind=%s bytes=%s operand=%08x matrix=%08x role=%s why=%s",
             task, s->slot, s->buffer, s->begin, d->command.index, d->command.pc, path, d->command.view,
             d->ucode, d->target, kind, bytes, d->operand, d->matrix, d->role, d->why);
}

void drawCensusFinish(u32 task, ConkerSideList *side, ConkerDraw *draws, const u32 *commands) {
    /* Read the relocated targets and the sender's combined mode words. */
    DrawCensus c = {0};
    unsigned cursor = 0;
    for (unsigned n = 0; n < side->drawCount; n++) {
        ConkerDraw *d = &draws[n];
        while (cursor < d->command.index) {
            const u32 *p = commands + 2 * cursor++;
            switch (p[0] >> 24) {
            case G_SETCIMG: c.target = p[1]; break;
            case G_RDPSETOTHERMODE: c.modeHigh = p[0] & 0xffffff; c.modeLow = p[1]; break;
            case G_SETCOMBINE: c.combineHigh = p[0] & 0xffffff; c.combineLow = p[1]; break;
            }
        }
        d->target = c.target;
        Role role = classify(&c, side, d);
        d->role = role.name;
        d->why = role.why;
    }
#ifdef PORT_WIDE_VIEWS
    wide_hudResolve(side, draws, commands);
#endif
    if (trace) for (unsigned n = 0; n < side->drawCount; ++n)
        logDraw(task, &side->submission, n, &draws[n], commands + 2 * draws[n].command.index);
}
