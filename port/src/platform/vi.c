/*
 * The SDK's video interface, for the host. Written from the libultra manual pages of osCreateViManager,
 * osViSetEvent, osViSwapBuffer and osViGetCurrentFramebuffer. The platform latches the framebuffer at
 * retrace, presents it when live output is enabled, and sends the retrace message.
 */
#include <ultra64.h>

#include "port/os.h"
#include "live_rdp.h"
#include "devreplay.h"
#include <stdint.h>

extern u16 *gFramebuffers[2];

/* The framebuffer that address is, 0 or 1, or -1 for another address. */
static int framebufferSlot(const void *address) {
    return address == NULL ? -1 : address == gFramebuffers[0] ? 0 : address == gFramebuffers[1] ? 1 : -1;
}

static OSMesgQueue *gViQueue;
static OSMesg gViMsg;
static u32 gViEvery = 1;
static void *gViCurrent;
static void *gViNext;
static OSViMode *gViMode;
static u32 gViBlack;
static u32 gViFeatures;

void osCreateViManager(OSPri pri) {
    (void)pri; /* no manager thread: port_retrace does its work */
}

void osViSetMode(OSViMode *mode) {
    gViMode = mode;
#ifdef PORT_RT64_INPROC
    port_liveMode(mode);
#endif
}

void osViSetEvent(OSMesgQueue *mq, OSMesg msg, u32 retraceCount) {
    gViQueue = mq;
    gViMsg = msg;
    gViEvery = retraceCount != 0 ? retraceCount : 1;
}

void osViBlack(u8 black) {
    gViBlack = black;
}

void osViSetSpecialFeatures(u32 features) {
    gViFeatures = features;
}

void osViSwapBuffer(void *frameBufPtr) {
    gViNext = frameBufPtr;
}

void *osViGetCurrentFramebuffer(void) {
    return gViCurrent;
}

void *osViGetNextFramebuffer(void) {
    return gViNext;
}

void __osViInit(void) {
    gViCurrent = gViNext = NULL;
}

void port_retrace(u32 index) {
    port_liveAiRetrace();
    gViCurrent = gViNext;
    if (port_devReplay()) port_devField(port_devReplay(), gViBlack ? -1 : framebufferSlot(gViCurrent));
    port_liveVI(index, (u32)(uintptr_t)gViCurrent, gViBlack);
    if (gViQueue != NULL && index % gViEvery == 0) {
        osSendMesg(gViQueue, gViMsg, OS_MESG_NOBLOCK);
    }
    (void)gViMode;
    (void)gViBlack;
    (void)gViFeatures;
}
