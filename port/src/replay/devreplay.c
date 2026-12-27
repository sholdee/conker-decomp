/* The development mode of strict software replay. See devreplay.h. */
#include "devreplay.h"
#include "port/host.h"
#include <stdio.h>
#include <string.h>

int port_devParse(const char *value, const char *replay, const char *picture, const char **error) {
    *error = NULL;
    if (value == NULL || strcmp(value, "0") == 0) return 0;
    if (strcmp(value, "1") != 0) {
        *error = "PORT_ORACLE_DEVELOPMENT must be 0 or 1";
        return 0;
    }
    if (replay == NULL) {
        *error = "PORT_ORACLE_DEVELOPMENT=1 needs a replay (PORT_ORACLE_REPLAY)";
        return 0;
    }
    if (picture == NULL || strcmp(picture, "1") != 0) {
        *error = "PORT_ORACLE_DEVELOPMENT=1 needs the software picture (PORT_PICTURE=1)";
        return 0;
    }
    return 1;
}

void port_devTriangle(DevReplay *d, const char *reason, const uint32_t words[4], int slot) {
    d->triangles++;
    d->markedTriangles++;
    if (slot == 0 || slot == 1) d->drawnSlots |= 1u << slot;
    else d->offscreen = 1;
    for (unsigned i = 0; i < d->modeCount; i++) {
        DevMode *m = &d->modes[i];
        if (m->reason == reason && !memcmp(m->words, words, sizeof m->words)) {
            m->triangles++;
            return;
        }
    }
    if (d->modeCount == DEV_TASK_MODES) {
        d->extraModes++;
        return;
    }
    DevMode *m = &d->modes[d->modeCount++];
    m->reason = reason;
    memcpy(m->words, words, sizeof m->words);
    m->triangles = 1;
}

void port_devTarget(DevReplay *d, int slot) {
    if (slot == 0 || slot == 1) d->targetSlots |= 1u << slot;
}

int port_devTaskEnd(DevReplay *d, unsigned task, const char *stop, char *line, unsigned size) {
    int drew = d->triangles != 0;
    d->tasks++;
    d->slotMarks &= ~(d->targetSlots | d->drawnSlots);
    if (drew && !stop) {
        d->slotMarks |= d->drawnSlots;
        d->markedTasks++;
        d->offscreenTasks += d->offscreen != 0;
    }
    d->stoppedTasks += drew && stop;
    if (drew) {
        unsigned used = stop ? (unsigned)snprintf(line, size, "task %u: stopped at %s, so not marked: %u triangles "
                                                  "in unmeasured modes", task, stop, d->triangles)
                             : (unsigned)snprintf(line, size, "task %u: %u triangles in unmeasured modes", task,
                                                  d->triangles);
        for (unsigned i = 0; i < d->modeCount && used < size; i++) {
            const DevMode *m = &d->modes[i];
            used += (unsigned)snprintf(line + used, size - used, "%s %s %06x %08x / %06x %08x (%u)",
                                       i ? ";" : ":", m->reason, (unsigned)m->words[0], (unsigned)m->words[1],
                                       (unsigned)m->words[2], (unsigned)m->words[3], m->triangles);
        }
        if (d->extraModes && used < size)
            used += (unsigned)snprintf(line + used, size - used, "; %u more triangles in other modes", d->extraModes);
        if (used < size) {
            snprintf(line + used, size - used, "; framebuffers %s%s%s", d->drawnSlots & 1 ? "0" : "",
                     d->drawnSlots == 3 ? " and 1" : d->drawnSlots == 2 ? "1" : "",
                     d->offscreen ? (d->drawnSlots ? ", and another target" : "none, another target") : "");
        }
    }
    d->modeCount = d->extraModes = d->triangles = 0;
    d->drawnSlots = d->targetSlots = 0;
    d->offscreen = 0;
    return drew;
}

void port_devClear(DevReplay *d, unsigned slots) {
    d->slotMarks &= ~slots;
}

int port_devField(DevReplay *d, int shown) {
    int marked = (shown == 0 || shown == 1) && (d->slotMarks >> shown & 1);
    d->fields++;
    d->markedFields += marked != 0;
    return marked;
}

void port_devSummary(const DevReplay *d, char *line, unsigned size) {
    snprintf(line, size,
             "%llu of %llu graphics tasks marked (%llu triangles in unmeasured modes, %llu tasks with a marked "
             "draw into another target), %llu tasks with unmeasured draws stopped and not marked, "
             "%llu of %llu VI fields marked",
             d->markedTasks, d->tasks, d->markedTriangles, d->offscreenTasks, d->stoppedTasks, d->markedFields,
             d->fields);
}

static DevReplay gDev;

void port_devInit(void) {
    static int done;
    if (done) return;
    done = 1;
    const char *error;
    gDev.on = port_devParse(host_getenv("PORT_ORACLE_DEVELOPMENT"), host_getenv("PORT_ORACLE_REPLAY"),
                           host_getenv("PORT_PICTURE"), &error);
    if (error) port_fatal("%s", error);
    if (gDev.on)
        port_log("development replay: unmeasured raster modes draw and mark their tasks. "
                 "This is not a strict replay");
}

DevReplay *port_devReplay(void) {
    port_devInit();
    return gDev.on ? &gDev : NULL;
}
