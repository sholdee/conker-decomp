/* The two effects that read a screen picture and can have in-between pictures: the frame echo (screen_drawFrameEcho) and
   the red and green views (screen_drawTintEffect). The game side (port_groupsTask) and the sampler
   (SampleTask::capture) use this one rule. Each other read of a screen picture holds the picture, as does a form of
   these two that the game does not draw today. */
#pragma once
#include <stdint.h>

enum {
    FEEDBACK_COPY = 0x1000,      /* gScreenCopy (port_liveSurface) */
    FEEDBACK_SLOTS = 0x100000,   /* the color slots: 0x100000 and 0x200000 */
    FEEDBACK_END = 0x300000,     /* from here on, each read belongs to its own task */
    FEEDBACK_BYTES = 292 * 216 * 2,
};

typedef enum {
    FEEDBACK_NONE, /* no read of a screen picture */
    FEEDBACK_ECHO, /* a strip of the last picture, over this one */
    FEEDBACK_SAVE, /* a strip of this picture, into the copy for the next one */
    FEEDBACK_TINT, /* a strip of this picture, over itself */
    FEEDBACK_HOLD  /* anything else */
} FeedbackKind;

/* The state of the walk through one task. Start with zeros. */
typedef struct {
    uint32_t slot, image, format, combine[2], mode[2];
    int saved;
} FeedbackScan;

/* The kind of the read that this command starts. Call it for each command of the task, in order. */
static inline FeedbackKind port_feedbackRead(FeedbackScan *s, uint32_t w0, uint32_t w1) {
    switch (w0 >> 24) {
        case 0xff:
            s->image = w1;
            s->format = w0;
            if (!s->slot && (w1 == FEEDBACK_SLOTS || w1 == 2 * FEEDBACK_SLOTS)) s->slot = w1;
            return FEEDBACK_NONE;
        case 0xfc:
            s->combine[0] = w0;
            s->combine[1] = w1;
            return FEEDBACK_NONE;
        case 0xef:
            s->mode[0] = w0;
            s->mode[1] = w1;
            return FEEDBACK_NONE;
        case 0xe2: case 0xe3: /* The game sets the whole mode for both effects, so a part of a mode is another draw. */
            s->mode[0] = 0;
            return FEEDBACK_NONE;
        case 0xfd: break;
        default: return FEEDBACK_NONE;
    }
    if (w1 < FEEDBACK_COPY || w1 >= FEEDBACK_END) return FEEDBACK_NONE;
    if (!s->slot || s->format != 0xff100123) return FEEDBACK_HOLD;
    /* The last picture times the primitive color, with its alpha: four rows in one load. A read after the write in
       the same task (an echo for each player) would need the write of the in-between picture, so it holds. */
    if (w0 == 0xfd100000 && w1 < FEEDBACK_COPY + FEEDBACK_BYTES && s->image == s->slot && !s->saved &&
        s->combine[0] == 0xfc11fe23 && s->combine[1] == 0xfffff7fb && s->mode[0] == 0xef000cff && s->mode[1] == 0x00504340)
        return FEEDBACK_ECHO;
    if (w0 != 0xfd100123 || w1 != s->slot) return FEEDBACK_HOLD;
    if (s->image == FEEDBACK_COPY && s->combine[0] == 0xfcffffff && s->combine[1] == 0xfffcf279 &&
        s->mode[0] == 0xef000cff && s->mode[1] == 0x0f0a4000) {
        s->saved = 1;
        return FEEDBACK_SAVE;
    }
    if (s->image == s->slot && s->combine[0] == 0xfc119623 && s->combine[1] == 0xff2fffff &&
        s->mode[0] == 0xef000c0f && s->mode[1] == 0x0f0a4004) return FEEDBACK_TINT;
    return FEEDBACK_HOLD;
}
