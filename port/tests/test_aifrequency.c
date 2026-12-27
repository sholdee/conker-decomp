#define _POSIX_C_SOURCE 200809L
#include <ultra64.h>
#include "port/host.h"
#include "port/memory.h"
#include "port/os.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

/* The SDK's IO_READ, with PORT_H (port/memory.h). */
#undef IO_READ
#define IO_READ(addr) PORT_IO_READ(addr)

s32 osTvType = OS_TV_NTSC;

/* sp.c also implements RSP task completion. */
void port_pictureTask(const OSTask *task) {
    (void)task;
}

void port_postEvent(OSEvent event) {
    (void)event;
}

static int check(s32 tv, u32 requested, s32 returned, u32 dac, u32 bits) {
    osTvType = tv;
    if (osAiSetFrequency(requested) != returned ||
        IO_READ(AI_DACRATE_REG) != dac || IO_READ(AI_BITRATE_REG) != bits ||
        IO_READ(AI_CONTROL_REG) != AI_CONTROL_DMA_ON) {
        fprintf(stderr, "AI frequency mismatch for TV type %d, request %u\n", tv, requested);
        return 1;
    }
    return 0;
}

static int checkLiveClock(void) {
    int pair[2];
    char fd[16];
    static s16 frames[736 * 2];
    unsigned total = 0, shortFrames = 0, cooldown = 0, previous = 736;
    if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair))
        return 1;
    snprintf(fd, sizeof(fd), "%d", pair[0]);
    setenv("PORT_LIVE_AUDIO_FD", fd, 1);
    osTvType = OS_TV_NTSC;
    if (osAiSetFrequency(22020) != 22018)
        return 1;
    /* Four minutes at the US manager's two-retrace cadence. It reads AI_LEN
       before submitting the previous buffer and synthesizing its next one. */
    for (unsigned n = 0; n < 7200; n++) {
        unsigned remaining = IO_READ(AI_LEN_REG) / 4;
        osAiSetNextBuffer(frames, previous * 4);
        total += previous;
        if (remaining >= 249 && !cooldown) {
            previous = 552;
            shortFrames++;
            cooldown = 2;
        } else {
            previous = 736;
            if (cooldown) cooldown--;
        }
        port_liveAiRetrace();
        port_liveAiRetrace();
    }
    /* An independently clocked SDL backend can report excess queued time. */
    for (int ahead = 1; ahead >= 0; ahead--) {
        unsigned char flag = ahead;
        if (send(pair[1], &flag, 1, 0) != 1) {
            perror("aifrequency: send");
            return 1;
        }
        osAiSetNextBuffer(frames, sizeof(frames));
        for (unsigned n = 0; n < 4; n++)
            port_liveAiRetrace();
        if ((osAiGetLength() >= 249 * 4) != ahead)
            return 1;
    }
    close(pair[0]);
    close(pair[1]);
    if (shortFrames == 0 || total < 240u * 22018 || total - 240u * 22018 > 249) {
        fprintf(stderr, "live AI clock drift: submitted %u frames, short buffers %u\n", total, shortFrames);
        return 1;
    }
    return 0;
}

int main(void) {
    host_mapFixed(PORT_AI_REGS, 0x1000, 3, "the AI registers");
    if (check(OS_TV_NTSC, 22020, 22018, 2210, 15) ||
        check(OS_TV_PAL, 22020, 22020, 2254, 15) ||
        check(OS_TV_MPAL, 22020, 22023, 2207, 15) ||
        check(OS_TV_NTSC, 200000, 200336, 242, 2)) {
        return 1;
    }
    /* The SDK rejects a divisor below 132 and leaves the registers alone. */
    return check(OS_TV_NTSC, 400000, -1, 242, 2) || checkLiveClock();
}
