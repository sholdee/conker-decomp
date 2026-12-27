#include <ultra64.h>
#include <n_libaudio.h>
#include "port/host.h"
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void _removeEvents(ALEventQueue *evtq, struct SndState *state, u16 typeMask);

static ALEventQueue sQueue;
static N_ALEventListItem sItem;
static max_align_t sStateToken;
static int sExpectStop;

OSIntMask osSetIntMask(OSIntMask mask) {
    return mask;
}

void port_fatal(const char *fmt, ...) {
    char message[128];
    va_list args;
    va_start(args, fmt);
    vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);
    puts(message);
    if (!sExpectStop || strcmp(message, "check: sound player: tick event 32 was removed. Please report it") != 0 ||
            sQueue.allocList.next != &sItem.node || sQueue.freeList.next != NULL) {
        exit(1);
    }
    exit(0);
}

static void queueEvent(s16 type, struct SndState *state) {
    sQueue = (ALEventQueue){ 0 };
    sItem = (N_ALEventListItem){ 0 };
    sItem.evt.type = type;
    sItem.evt.msg.unknown1.unk0 = state;
    sItem.node.prev = &sQueue.allocList;
    sQueue.allocList.next = &sItem.node;
}

int main(void) {
    /* The removal routine compares the state address. It never reads the record. */
    struct SndState *state = (struct SndState *)&sStateToken;
    queueEvent(16, state);
    _removeEvents(&sQueue, state, 0xFFFF);
    if (sQueue.allocList.next != NULL || sQueue.freeList.next != &sItem.node) {
        fputs("test_soundtick: ordinary event was not removed\n", stderr);
        return 1;
    }

    queueEvent(32, state);
    _removeEvents(&sQueue, state, 16);
    if (sQueue.allocList.next != &sItem.node || sQueue.freeList.next != NULL) {
        fputs("test_soundtick: removal ignored the event mask\n", stderr);
        return 1;
    }

    sExpectStop = 1;
    _removeEvents(&sQueue, state, 0xFFFF);
    fputs("test_soundtick: event 32 removal returned without the named stop\n", stderr);
    return 1;
}
