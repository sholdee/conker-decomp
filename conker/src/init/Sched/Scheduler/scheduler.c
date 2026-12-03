#include <ultra64.h>
#include <PR/sched.h>
#include "structs.h"
#include "version.h"

/* This file's .bss, defined before the headers declare the globals. IDO's .bss order depends on the
 * declarations before it (see init/Sched/SchedInit/schedinit.c): after exactly these three headers it is the definition order. */
#if VERSION == VERSION_DEBUG
static s32 D_debug_800AC4D0; // CPU count when the audio task started
static s32 D_debug_800AC4D4; // CPU count when the graphics task started
static u64 D_debug_800AC4D8; // not referenced
#endif
static s8 gSchedGfxResumed;
static u8 gSchedAudioRunning;
static u8 gSchedGfxState; // graphics task state
static u8 gSchedGfxRspBusy;
static u8 gSchedGfxRdpDone;
static OSTimer gSchedAudioTimer; // audio start timer
#if VERSION != VERSION_DEBUG
static u8 D_8003A5A8[0x20]; // not referenced
#endif
static OSScMsg gSchedPreNmiMsg; // pre-NMI message
u64 gGfxYieldBuffer[OS_YIELD_DATA_SIZE / sizeof(u64)]; // the graphics task's yield buffer
#if VERSION == VERSION_DEBUG /* US: init/Sched/SchedInit/schedinit.c has these */
OSMesgQueue gSchedTaskQueue;
OSMesgQueue gSchedAudioTaskQueue;
OSMesgQueue gSchedInterruptQueue;
OSMesgQueue *gSchedRetraceQueue;
struct SchedulerClient *gSchedClients; /* scheduler client list */
u8 gSchedRetraceCount;
u8 D_8003B239;
u8 D_8003B23A;
OSScMsg gSchedRetraceMsg; /* retrace message */
u8 D_debug_800AD1A0;
u32 D_debug_800AD1A4;
s32 D_debug_800AD1A8;
s32 D_debug_800AD1AC;
s32 D_debug_800AD1B0;
s32 D_debug_800AD1B4;
s32 D_debug_800AD1B8;
s32 D_debug_800AD1BC;
u8 gResetPending; // a reset (pre-NMI) is pending
#endif

#include "conker/boot.h"
#include "conker/colourfb.h"
#include "conker/cont.h"
#include "conker/cutscene.h"
#include "conker/game.h"
#include "conker/sched.h"

static OSScTask *gSchedGfxTask = NULL; // the current graphics task
static OSScTask *gSchedAudioTask = NULL; // the audio task (from the gSchedAudioTaskQueue queue)
static OSScTask *gSchedLastGfxTask = NULL; // the graphics task last started on the RSP
#if VERSION != VERSION_DEBUG
u8 gResetPending = FALSE;              // a reset (pre-NMI) is pending
#endif
s8 D_8002AC60 = TRUE;
s16 D_8002AC64 = 800;
#if VERSION == VERSION_EU
static u8 D_eu_8002AFA8 = FALSE; // sched_finishGfxTask has turned the screen on (osViBlack(FALSE))
#endif
s32 D_8002AC68 = -1; // not referenced
#if VERSION == VERSION_DEBUG
static s8 D_debug_8005FA58 = 0; // set on the first retrace once a reset is pending (no other reads)
#endif
static s8 gSchedAudioTimerSet = 0;

/* Messages received on the scheduler's interrupt queue gSchedInterruptQueue. */
#define SCHED_MESG_RETRACE     0 /* VI retrace (osViSetEvent) */
#define SCHED_MESG_RDP_DONE    1 /* OS_EVENT_DP */
#define SCHED_MESG_SP_DONE     2 /* OS_EVENT_SP */
#define SCHED_MESG_AUDIO_TIMER 3 /* delay before starting the pending audio task */
#define SCHED_MESG_PRE_NMI     5 /* debug: OS_EVENT_PRENMI (sched_init) */
#define SCHED_MESG_CONT_READ   6 /* timer set in game/Cont/PadRead/padread.c: start a controller read */

#if VERSION == VERSION_DEBUG
/* Debug: it also checks its stack and the main thread (a lockup), times the RSP and RDP, and handles the
 * pre-NMI event (US has a thread for that, sched_preNmiThread). */
void sched_threadMain(void *arg) {
    OSMesg msg;
    SchedulerClient *client;
    OSTime delay;
    u32 i;

    gSchedAudioRunning = 0;
    gSchedGfxState = 0;
    gSchedGfxRdpDone = 1;
    gSchedGfxRspBusy = 0;
    msg = NULL;
    gSchedRetraceMsg.type = OS_SC_RETRACE_MSG;
    gSchedPreNmiMsg.type = OS_SC_PRE_NMI_MSG;
    while (TRUE) {
        if (gSchedThreadStack[0] != 0xFEFEFEFE) {
            gDebugStatusCode = 0x0C00004E;
            debug_fatalTrap();
        }
        osRecvMesg(&gSchedInterruptQueue, &msg, OS_MESG_BLOCK);
        if (D_8002AC60 == 0) {
            D_8002AC64--;
        }
        if (gResetPending) {
            D_8002AC64 = 800;
        }
        if (D_8002AC64 < 0) {
            D_8002AC64 = 800;
            boot_drawString(0xE1, "CPU LOCKUP (PC RA)");
            boot_drawHexWord(0x101, gMainThread.context.pc);
            boot_drawHexWord(0x10B, gMainThread.context.ra);
            gDebugStatusCode = 0x0C000032;
            debug_fatalTrap();
        }
        switch ((s32)msg) {
        case SCHED_MESG_RETRACE:
            if (gResetPending && (D_debug_8005FA58 == 0)) {
                D_debug_8005FA58 = 1;
            }
            if (D_debug_800AD1A0 || (D_800E9D00 & 0x200000)) {
                D_debug_800AD1BC = osGetCount();
            }
            for (client = gSchedClients; client != NULL; client = client->next) {
                if (!(client->flags & 1)) {
                    osSendMesg(client->msgQ, &gSchedRetraceMsg, OS_MESG_NOBLOCK);
                }
            }
            if ((gSchedRetraceCount != 0xFF) && (gSchedRetraceCount < 0x7F)) {
                gSchedRetraceCount++;
            }
            if (gSchedGfxState != 0 && gSchedRetraceCount >= 121 && gSchedAudioRunning == 0) {
                osViSwapBuffer(gSchedGfxTask->framebuffer);
                gDebugStatusCode = 0x0B000000;
                debug_fatalTrap();
                gSchedRetraceCount = 0;
            }
            if (D_8003B23A != 0) {
                D_8003B23A--;
            }
            if ((gSchedAudioRunning == 0) && (gSchedAudioTimerSet == 0)) {
                if (osRecvMesg(&gSchedAudioTaskQueue, (OSMesg *)&gSchedAudioTask, OS_MESG_NOBLOCK) == 0) {
                    if (gSchedAudioTimerSet) {
                        gDebugStatusCode = 0x0F000000;
                        debug_fatalTrap();
                    }
                    delay = 200000;
                    osSetTimer(&gSchedAudioTimer, delay, 0, &gSchedInterruptQueue, (OSMesg)SCHED_MESG_AUDIO_TIMER);
                    gSchedAudioTimerSet = 1;
                }
            }
            sched_updateGfxTask();
            break;
        case SCHED_MESG_SP_DONE:
            if (gSchedGfxState == 3) {
                if (osSpTaskYielded(&gSchedGfxTask->list) == 1) {
                    osSpTaskLoad(&gSchedAudioTask->list);
                    osSpTaskStartGo(&gSchedAudioTask->list);
                    if (D_debug_800AD1A0 || (D_800E9D00 & 0x200000)) {
                        D_debug_800AC4D0 = osGetCount();
                    }
                    gSchedAudioRunning = 1;
                    gSchedGfxState = 4;
                    D_debug_800AD1B4 = osGetCount() - D_debug_800AD1B4;
                } else {
                    gSchedGfxState = 1;
                    osSpTaskLoad(&gSchedAudioTask->list);
                    osSpTaskStartGo(&gSchedAudioTask->list);
                    if (D_debug_800AD1A0 || (D_800E9D00 & 0x200000)) {
                        D_debug_800AC4D0 = osGetCount();
                    }
                    gSchedAudioRunning = 1;
                    gSchedGfxRspBusy = 0;
                }
            } else if (gSchedAudioRunning != 0) {
                if (D_debug_800AD1A0 || (D_800E9D00 & 0x200000)) {
                    D_debug_800AD1A4 = osGetCount() - D_debug_800AC4D0;
                }
                osSendMesg(gSchedAudioTask->msgQ, gSchedAudioTask->msg, OS_MESG_BLOCK);
                gSchedAudioRunning = 0;
                if (gSchedGfxState == 4) {
                    osSpTaskLoad(&gSchedGfxTask->list);
                    osSpTaskStartGo(&gSchedGfxTask->list);
                    gSchedGfxResumed = 1;
                    gSchedGfxState = 1;
                    D_debug_800AD1B4 = osGetCount() - D_debug_800AD1B4;
                }
            } else {
                gSchedGfxRspBusy = 0;
                D_debug_800AD1B4 = osGetCount() - D_debug_800AD1B4;
                D_debug_800AD1B0 = D_debug_800AD1B4;
                if (gSchedGfxRdpDone == 1) {
                    sched_swapOrWait();
                }
            }
            break;
        case SCHED_MESG_RDP_DONE:
            gSchedGfxRdpDone = 1;
            D_debug_800AD1B8 = osGetCount() - D_debug_800AD1B8;
            D_debug_800AD1AC = D_debug_800AD1B8;
            if (gSchedGfxRspBusy == 0) {
                sched_swapOrWait();
            }
            break;
        case SCHED_MESG_AUDIO_TIMER:
            gSchedAudioTimerSet = 0;
            if (gSchedGfxRspBusy != 0) {
                osSpTaskYield();
                gSchedGfxState = 3;
            } else {
                osSpTaskLoad(&gSchedAudioTask->list);
                osSpTaskStartGo(&gSchedAudioTask->list);
                if (D_debug_800AD1A0 || (D_800E9D00 & 0x200000)) {
                    D_debug_800AC4D0 = osGetCount();
                }
                gSchedAudioRunning = 1;
            }
            break;
        case SCHED_MESG_PRE_NMI:
            for (client = gSchedClients; client != NULL; client = client->next) {
                osSendMesg(client->msgQ, &gSchedPreNmiMsg, OS_MESG_NOBLOCK);
            }
            osSendMesg(gSchedRetraceQueue, &gSchedPreNmiMsg, OS_MESG_NOBLOCK);
            gResetPending = 1;
            if (gSchedGfxState == 0) {
                boot_clearFramebuffers(0, 0, 0);
            }
            for (i = 0; i < 4; i++) {
                if (gRumblePakPresent[i] != 0) {
                    osMotorInit(&gSiMesgQueue, &gRumblePaks[i], i);
                    osMotorStop(&gRumblePaks[i]);
                    gMotorRunning[i] = 0;
                }
            }
        }
        // matching: only the high word of the u64 fill pattern is tested (a u32 read); a u64 shift calls __ull_rshift
        if (((u32 *)gSchedThreadStack)[0] != 0) {
            gDebugStatusCode = 0x0E000000;
            debug_fatalTrap();
        }
    }
}
#else
/* Scheduler thread: dispatches VI retrace, RSP/RDP completion and timer messages. */
void sched_threadMain(void *arg) {
    OSMesg msg;
    SchedulerClient *client;
    OSTime delay;

    gSchedAudioRunning = 0;
    gSchedGfxState = 0;
    gSchedGfxRdpDone = 1;
    gSchedGfxRspBusy = 0;
    gSchedRetraceMsg.type = OS_SC_RETRACE_MSG;
    msg = NULL;
    /* matching: the thread argument is reused as a scratch variable (here and below). It also carries the
     * D_8003B23A counter through its decrement in case RETRACE. uopt stops growing the live range of
     * &D_8003B23A when more than 26 candidates interfere with it, and then keeps the address in a register (v1).
     * With one variable for the counter and for gSchedAudioRunning, the next block adds no candidate, so EU's
     * reset code (two more constants) stays under that and the address is loaded with lui pairs, as in US. */
    arg = NULL;
    gSchedPreNmiMsg.type = OS_SC_PRE_NMI_MSG;
    while (TRUE) {
        osRecvMesg(&gSchedInterruptQueue, &msg, OS_MESG_BLOCK);
        switch ((s32)msg) {
        case SCHED_MESG_RETRACE:
#if VERSION == VERSION_EU
            if (gResetPending) {
                gViModePal.fldRegs[0].yScale = 1024;
                gViModePal.fldRegs[1].yScale = 1024;
                gViModePal.fldRegs[0].vStart = (61 << 16) | 488;
                gViModePal.fldRegs[1].vStart = (61 << 16) | 488;
                gViModePal.comRegs.xScale = 512;
                gViModePal.comRegs.hStart = (140 << 16) | 725;
                boot_clearFramebuffers(0, 0, 0);
            }
#endif
            for (client = gSchedClients; client != NULL; client = client->next) {
                if (!(client->flags & 1)) {
                    osSendMesg(client->msgQ, &gSchedRetraceMsg, OS_MESG_NOBLOCK);
                }
            }
            if ((gSchedRetraceCount != 0xFF) && (gSchedRetraceCount < 0xFF)) {
                gSchedRetraceCount++;
            }
            arg = (void *)D_8003B23A;
            if (arg != NULL) {
                D_8003B23A = (s32)arg - 1;
            }
            arg = (void *)gSchedAudioRunning;
            if ((arg == NULL) && (gSchedAudioTimerSet == 0)) {
                if (osRecvMesg(&gSchedAudioTaskQueue, (OSMesg *)&gSchedAudioTask, OS_MESG_NOBLOCK) == 0) {
                    delay = 200000;
                    if ((gSchedGfxState != 0) || !(osAiGetStatus() & AI_STATUS_FIFO_FULL)) {
                        delay = 20000;
                    }
                    osSetTimer(&gSchedAudioTimer, delay, 0, &gSchedInterruptQueue, (OSMesg)SCHED_MESG_AUDIO_TIMER);
                    gSchedAudioTimerSet = 1;
                }
            }
            if (gSchedAudioRunning == 0) {
                sched_updateGfxTask();
            }
            arg = NULL;
            break;
        case SCHED_MESG_SP_DONE:
            if (gSchedGfxState == 3) {
                if (osSpTaskYielded(&gSchedGfxTask->list) == 1) {
                    osSpTaskLoad(&gSchedAudioTask->list);
                    osSpTaskStartGo(&gSchedAudioTask->list);
                    gSchedAudioRunning = 1;
                    gSchedGfxState = 4;
                } else {
                    gSchedGfxState = 1;
                    osSpTaskLoad(&gSchedAudioTask->list);
                    osSpTaskStartGo(&gSchedAudioTask->list);
                    gSchedAudioRunning = 1;
                    gSchedGfxRspBusy = 0;
                }
            } else if (gSchedAudioRunning != 0) {
                osSendMesg(gSchedAudioTask->msgQ, gSchedAudioTask->msg, OS_MESG_BLOCK);
                gSchedAudioRunning = 0;
                if (gSchedGfxState == 4) {
                    osSpTaskLoad(&gSchedGfxTask->list);
                    osSpTaskStartGo(&gSchedGfxTask->list);
                    gSchedGfxResumed = 1;
                    gSchedGfxState = 1;
                }
            } else {
                gSchedGfxRspBusy = 0;
                if (gSchedGfxRdpDone == 1) {
                    sched_swapOrWait();
                }
            }
            break;
        case SCHED_MESG_RDP_DONE:
            gSchedGfxRdpDone = 1;
            if (gSchedGfxRspBusy == 0) {
                sched_swapOrWait();
            }
            break;
        case SCHED_MESG_AUDIO_TIMER:
            gSchedAudioTimerSet = (s32)arg;
            if (gSchedGfxRspBusy != 0) {
                osSpTaskYield();
                gSchedGfxState = 3;
            } else {
                osSpTaskLoad(&gSchedAudioTask->list);
                osSpTaskStartGo(&gSchedAudioTask->list);
                gSchedAudioRunning = 1;
            }
            break;
        case SCHED_MESG_CONT_READ:
            if (gResetPending == 0) {
                osContStartReadData(&gSiMesgQueue);
            }
            break;
        }
    }
}

#endif

/* Advances the graphics task state machine (gSchedGfxState) on a retrace while no audio task runs. */
void sched_updateGfxTask(void) {
    if (gSchedGfxState == 0) {
        if (osRecvMesg(&gSchedTaskQueue, (OSMesg *)&gSchedGfxTask, OS_MESG_NOBLOCK) == 0) {
            if ((osViGetCurrentFramebuffer() != gSchedGfxTask->framebuffer) &&
                (osViGetNextFramebuffer() != gSchedGfxTask->framebuffer) &&
                ((D_8003B23A == 0) || (gSchedRetraceCount >= D_8003B239))) {
                if ((gSchedRetraceCount != 0xFF) &&
                    ((gSchedRetraceCount >= D_8003B239) || (D_8003B23A == 0))) {
                    D_8003B239 = gSchedRetraceCount;
                }
                sched_startGfxTask();
                return;
            }
            gSchedGfxState = 2;
        }
    } else if (gSchedGfxState == 2) {
        if ((D_8003B23A == 0) || (gSchedRetraceCount >= D_8003B239)) {
            sched_startGfxTask();
        }
    } else if (gSchedGfxState == 6) {
        sched_swapOrWait();
    }
}
/* Starts the current graphics task gSchedGfxTask on the RSP unless a reset is pending. */
void sched_startGfxTask(void) {
#if VERSION == VERSION_DEBUG
    D_debug_800AD1B8 = D_debug_800AD1B4 = osGetCount();
#else
    if (gResetPending == 0)
#endif
    {
        osSpTaskLoad(&gSchedGfxTask->list);
        osSpTaskStartGo(&gSchedGfxTask->list);
        gSchedGfxResumed = 0;
        gSchedLastGfxTask = gSchedGfxTask;
        gSchedGfxRspBusy = 1;
        gSchedGfxRdpDone = 0;
        if ((gSchedRetraceCount == 255) ||
#if VERSION >= VERSION_US
            ((gSchedRetraceCount >= 11) && ((gSchedRetraceCount >= 21) || (gCutsceneStates[0] != 1)))) {
#else
            (gSchedRetraceCount >= 11)) {
#endif
            gSchedRetraceCount = 2;
        }
        gFrameTicks = gSchedRetraceCount;
        gSchedRetraceCount = 0;
#if VERSION == VERSION_DEBUG
        if ((D_debug_800AD1A0 != 0) || (D_800E9D00 & 0x200000)) {
            D_debug_800AC4D4 = osGetCount();
        }
#endif
        gSchedGfxState = 1;
        osSendMesg(gSchedRetraceQueue, &gSchedRetraceMsg, OS_MESG_NOBLOCK);
    }
}

/* Swaps in the finished frame, or waits (state 6) until at least one retrace has passed. */
void sched_swapOrWait(void) {
    if (gSchedRetraceCount <= 0) {
        gSchedGfxState = 6;
    } else {
        sched_finishGfxTask();
#if VERSION == VERSION_DEBUG
        D_debug_800AD1A8 = osGetCount() - D_debug_800AC4D4;
        if (gResetPending) {
            boot_clearFramebuffers(0, 0, 0);
        }
#endif
    }
}

/* Finishes the current graphics task: swaps its framebuffer if requested and notifies its owner. */
void sched_finishGfxTask(void) {
#if VERSION == VERSION_DEBUG
    // matching: debug's frame has one more word above framebuffer (sp+0x18, US sp+0x1C); only one more local gives
    // it (permuter: 1225 matches, each adds a local; see permuter-results/init/Sched/Scheduler/scheduler/sched_finishGfxTask)
    s32 pad;
#endif
    void *framebuffer;

    gSchedGfxState = 0;
    framebuffer = gSchedGfxTask->framebuffer;
#if VERSION >= VERSION_US
    if ((gSchedGfxTask->flags & OS_SC_SWAPBUFFER) && (gResetPending == 0)) {
#else
    if (gSchedGfxTask->flags & OS_SC_SWAPBUFFER) {
#endif
        colourfb_drawScreenEffects(framebuffer);
#if VERSION == VERSION_EU
        if (D_eu_8002AFA8 == FALSE) {
            osViBlack(FALSE);
            D_eu_8002AFA8 = TRUE;
        }
#endif
        osViSwapBuffer(framebuffer);
#if VERSION == VERSION_EU
        D_eu_8002AE24 = TRUE;
#endif
    }
    osSendMesg(gSchedGfxTask->msgQ, gSchedGfxTask->msg, OS_MESG_BLOCK);
}
