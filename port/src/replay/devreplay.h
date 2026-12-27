/* The development mode of strict software replay.

   PORT_ORACLE_DEVELOPMENT=1 lets a triangle whose draw mode the rasterizer has
   not measured on the reference draw through the general pipeline. The
   graphics task that drew it is marked, with the list of its unmeasured modes.
   A task that ends on a stop that the mode does not cover is not marked,
   whatever it drew. A VI field is marked when a marked task drew the picture
   of the framebuffer that the field shows. Game state, VALUE reads, audio and EEPROM stay compared as in a
   strict replay. The output files say that the mode was on: the recording's
   header mode is 2 and the native AV journal starts with NVD1.

   The functions below keep no hidden state, so the unit tests can drive them.
   devreplay.c also holds the one instance that the program uses. */
#ifndef PORT_DEVREPLAY_H
#define PORT_DEVREPLAY_H
#include <stdint.h>

/* The distinct unmeasured modes of one task that the log line lists. */
#define DEV_TASK_MODES 8

typedef struct {
    const char *reason; /* the rejection that development mode drew past */
    uint32_t words[4];  /* othermode high and low, combiner high and low */
    unsigned triangles;
} DevMode;

typedef struct {
    int on;
    /* The current task. */
    DevMode modes[DEV_TASK_MODES];
    unsigned modeCount, extraModes, triangles;
    unsigned drawnSlots;  /* framebuffer slots that a marked triangle drew into (bit 0, bit 1) */
    unsigned targetSlots; /* framebuffer slots that the task set as its color image */
    int offscreen;        /* a marked triangle drew into another target */
    /* The framebuffers. */
    unsigned slotMarks; /* bit n: framebuffer n holds the draw of a marked task */
    /* Totals. */
    unsigned long long tasks, markedTasks, offscreenTasks, markedTriangles, fields, markedFields, stoppedTasks;
} DevReplay;

/* The value of PORT_ORACLE_DEVELOPMENT: 0 off (unset or "0"), 1 on ("1").
   Any other value, or "1" without a replay (PORT_ORACLE_REPLAY) and the
   software picture (PORT_PICTURE=1), is an error: *error names it. */
int port_devParse(const char *value, const char *replay, const char *picture, const char **error);

/* One triangle that development mode drew. slot is the framebuffer it drew
   into (0 or 1), or -1 for any other target. */
void port_devTriangle(DevReplay *d, const char *reason, const uint32_t words[4], int slot);
/* The task set framebuffer slot (0 or 1) as its color image. */
void port_devTarget(DevReplay *d, int slot);
/* The end of a graphics task. stop is NULL if the task reached its end, or
   the stop that ended it: a stop is never covered, so the task is not marked.
   The game draws one frame in one task, so a task that sets a framebuffer as
   its color image starts that framebuffer's picture and clears its mark.
   Then a marked task marks the framebuffers that its unmeasured triangles
   drew into. If the task drew unmeasured modes, writes its report line to
   line and returns 1. */
int port_devTaskEnd(DevReplay *d, unsigned task, const char *stop, char *line, unsigned size);
/* The CPU filled the framebuffers of these slots (bit n: framebuffer n). */
void port_devClear(DevReplay *d, unsigned slots);
/* A VI retrace. shown is the framebuffer slot that the field shows, or -1
   for a black field or another address. Returns 1 if the field is marked. */
int port_devField(DevReplay *d, int shown);
/* The summary line of the run. */
void port_devSummary(const DevReplay *d, char *line, unsigned size);

/* The program's instance. port_devInit reads the switch once and stops the
   program on an error. port_devReplay calls it, and is NULL when the mode is
   off. */
void port_devInit(void);
DevReplay *port_devReplay(void);

#endif
