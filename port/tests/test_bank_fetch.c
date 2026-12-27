/*
 * audio_fetchBank (audiomgr.c) when no sound bank record is free and none can be reused.
 * Before the audio start links the 50 records, the free list has one record, so the second fetch finds none. In free
 * play it returns NULL and changes nothing, as on the N64. In a replay it stops by name.
 */
#include "port/host.h"
#include <ultra64.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef void *(*Fetch)(u32 *slot, s32 mode);
Fetch audio_bankFetchNew(void);

static int gReplay, gStops, gLogs, gDmas;
static jmp_buf gStop;

int port_replayActive(void) {
    return gReplay;
}

void port_fatal(const char *fmt, ...) {
    gStops += strstr(fmt, "check: audio_fetchBank: no free bank record") == fmt;
    longjmp(gStop, 1);
}

void port_log(const char *fmt, ...) {
    gLogs += strstr(fmt, "audio_fetchBank: no free bank record") == fmt;
}

void *allocate_memory(s32 size, s32 tag, s32 align, s32 fromEnd) {
    static u64 block[64];
    (void)size, (void)tag, (void)align, (void)fromEnd;
    return block;
}

/* Only for a record that is reused: none here. */
void heap_setTag(void *ptr, u32 tag) {
    (void)ptr, (void)tag;
    __builtin_trap();
}

void osWritebackDCache(void *address, s32 size) {
    (void)address, (void)size;
}

void osInvalDCache(void *address, s32 size) {
    (void)address, (void)size;
}

s32 osPiStartDma(OSIoMesg *mb, s32 priority, s32 direction, u32 devAddr, void *dramAddr, u32 size, OSMesgQueue *mq) {
    (void)mb, (void)priority, (void)direction, (void)devAddr, (void)dramAddr, (void)size, (void)mq;
    gDmas++;
    return 0;
}

int main(void) {
    static u32 slots[2] = {0x1001F, 0x2001F};
    Fetch fetch = audio_bankFetchNew();
    int failures = 0, i;
#define CHECK(cond) ((cond) ? (void)0 : (void)(failures++, fprintf(stderr, "line %d: %s\n", __LINE__, #cond)))

    CHECK(fetch(&slots[0], 0) == NULL && gDmas == 1 && !(slots[0] & 1)); /* the first takes the record */
    for (i = 0; i < 2; i++) {
        if (setjmp(gStop) == 0) {
            CHECK(fetch(&slots[1], 0) == NULL);
        } else {
            fprintf(stderr, "free play stopped\n");
            failures++;
        }
    }
    CHECK(slots[1] == 0x2001F && gDmas == 1); /* still the ROM reference, so the game can try again */
    CHECK(gStops == 0 && gLogs == 1);
    gReplay = 1;
    if (setjmp(gStop) == 0) {
        fetch(&slots[1], 0);
        fprintf(stderr, "a replay did not stop\n");
        failures++;
    }
    CHECK(gStops == 1);
    return failures != 0;
}
