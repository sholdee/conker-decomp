/* picture.c a second time: the software picture alone, on the copy of a task (redraw.h). It sends nothing to RT64 and
   knows neither the trap of stale memory nor development replay, which draw every picture in full (need_only.h). */
#undef PORT_RT64_PLAY
#undef PORT_RT64_COMPARE
#undef PORT_RT64_INPROC
#undef PORT_RT64_LIVE
#undef PORT_RT64_FEATURES
#undef PORT_WIDE_VIEWS
#undef PORT_WIDE_CAPACITY_TEST
#define PORT_REDRAW 1
#define port_pictureTask port_redrawTask
#include "port/host.h"
#include "live_rdp.h"
#include "devreplay.h"
#include "stale.h"
static inline void quiet(const char *format, ...) { (void)format; }
#define port_log quiet
#define port_liveRDP() 0
#define port_liveCompare() 0
#define port_devReplay() ((DevReplay *)NULL)
#define port_staleMap() ((Stale *)NULL)
#define port_staleArm() ((Stale *)NULL)
#define port_staleSuspend() ((void)0)
#define port_staleResume() ((void)0)
#include "picture.c"

void redraw_draw(Redraw *r, const int box[4]) {
    PictureState *s = &r->state;
    OSTask task = {{0}};
    redraw = r;
    redrawBox = box;
    kept.task = *r;
    kept.used = 0;
    r->answerNext = 0;
#ifdef PORT_NEED_GUARD
    redrawDraws = 0;
#endif
    s->target = redrawAt(r, (u32)(uintptr_t)s->target);
    s->shadow = redrawAt(r, (u32)(uintptr_t)s->shadow);
    s->depth = redrawAt(r, (u32)(uintptr_t)s->depth);
    redrawKeep(s->target, s->capacity * 2);
    redrawKeep(r->depth, (u32)gScreenWidth * (u32)gScreenHeight * 2);
    hiddenCoverage = r->hidden;
    rasterNoise = r->noise;
    task.t.data_ptr = redrawAt(r, r->list);
    task.t.data_size = r->bytes;
    port_pictureTask(&task);
    r->noise = rasterNoise;
#ifdef PORT_NEED_GUARD
    if (port_needFault && port_needFaultAfter == PORT_FAULT_ANSWER) port_needFault--, redrawAnswer();
    if (port_needFault && port_needFaultAfter == PORT_FAULT_NOISE) port_needFault--, r->noise.seed ^= 1;
#endif
}

void redraw_back(Redraw *r) {
    *r = kept.task;
    redrawImagesBack(r, 0);
}
