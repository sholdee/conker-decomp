#include <ultra64.h>
#include <PR/sched.h>

#include "version.h"

/*
 * IDO lays out this file's .bss in an order that depends on the declarations before it, and the static
 * gPreNmiTime of sched_preNmiThread must come last. So this file does not include the other subsystems' headers,
 * which change often. It declares what it needs from other subsystems here, defines its .bss, and
 * includes its own header after the .bss. A new type in conker/sched.h can still change the order.
 */

/* From other subsystems: conker/boot.h, cont.h and sched.h declare them too, and conker/os.h declares libultra's
 * __osShutdown and piThread (D_80035910). */
/* matching: these lines also set the .bss order; with fewer declarations here the .bss moves */
extern u32 __osShutdown;
extern u8 gPageFaultsDisabled;
extern u8 gPadInitDone;
extern u8 gResetPending;
extern OSThread gMainThread;
extern OSThread D_80035910; /* piThread */
extern u8 gContReadDone;
extern OSPfs gRumblePaks[MAXCONTROLLERS]; /* rumble pak per controller channel */
extern OSMesgQueue gSiMesgQueue;
extern u8 gRumblePakPresent[];
extern u8 gMotorRunning[];
extern OSMesg gSiMesg;
void boot_initScreen(void);

#if VERSION == VERSION_EU
#define PRENMI_STACK_SIZE 0x140 /* the pre-NMI thread stack: the .bss of EU leaves 0x140 bytes below gPreNmiQueue */
#else
#define PRENMI_STACK_SIZE 0x180
#endif

/*
 * Scheduler state, linked at 0x8003B1E8..0x8003BC28 in this order (with gPreNmiTime of sched_preNmiThread last).
 * They are defined before conker/sched.h declares them: an earlier extern changes the order.
 */
#if VERSION != VERSION_DEBUG /* debug: init/Sched/Scheduler/scheduler.c's .bss has these (0x800AD128, after its own) */
OSMesgQueue gSchedTaskQueue;
OSMesgQueue gSchedAudioTaskQueue;
OSMesgQueue gSchedInterruptQueue;
OSMesgQueue *gSchedRetraceQueue;
struct SchedulerClient *gSchedClients; /* scheduler client list */
u8 gSchedRetraceCount;
u8 D_8003B239;
u8 D_8003B23A;
OSScMsg gSchedRetraceMsg; /* retrace message */
#endif
u64 gSchedThreadStack[0x80]; /* scheduler thread stack; [0] holds a fill pattern */
OSMesg gSchedTaskMsgs[4];
OSMesg gSchedAudioTaskMsgs[4];
#if VERSION < VERSION_EU
OSMesg gSchedInterruptMsgs[8];
#endif
OSThread gSchedThread; /* scheduler thread */
#if VERSION == VERSION_EU
u64 D_eu_8003BB90[0x10]; /* not referenced: 0x80 such bytes also follow gIdleThread, gAudioThread and gPreNmiThread */
OSMesg gSchedInterruptMsgs[8]; /* EU: boot_mainThread creates gSchedInterruptQueue */
#endif
#if VERSION != VERSION_DEBUG /* debug has no pre-NMI thread */
u64 gPreNmiThreadStack[PRENMI_STACK_SIZE / sizeof(u64)]; /* pre-NMI thread stack */
OSMesgQueue gPreNmiQueue;
OSMesg gPreNmiMsgs[2];
OSThread gPreNmiThread; /* pre-NMI thread */
#endif
u64 D_8003BBA0[0x10]; /* not referenced */

#include "conker/sched.h"
#if VERSION == VERSION_EU
#include <PR/os_internal_rsp.h>
extern s8 D_eu_8002AE24;
#endif

void sched_init(OSMesgQueue *queue) {
    gSchedThreadStack[0] = 0x00000000FEFEFEFE;
    gSchedClients = 0;
#if VERSION == VERSION_DEBUG /* US: boot_mainThread starts the VI manager */
    osCreateViManager(OS_PRIORITY_VIMGR);
#endif
    gSchedRetraceQueue = queue;
    gSchedRetraceCount = 0xFF;
    D_8003B239 = 0;
    D_8003B23A = 0;
    osCreateMesgQueue(&gSchedTaskQueue, gSchedTaskMsgs, 3);
    osCreateMesgQueue(&gSchedAudioTaskQueue, gSchedAudioTaskMsgs, 1);
#if VERSION < VERSION_EU /* EU: boot_mainThread does both */
    osCreateMesgQueue(&gSchedInterruptQueue, gSchedInterruptMsgs, 8);
#endif
#if VERSION >= VERSION_US /* debug sets up the screen in the game code (game/Boot/ScreenModes/screenmodes) */
    boot_initScreen();
#endif
#if VERSION == VERSION_US
    osViSetEvent(&gSchedInterruptQueue, 0, 1);
#endif
    osSetEventMesg(OS_EVENT_DP, &gSchedInterruptQueue, (OSMesg)1);
    osSetEventMesg(OS_EVENT_SP, &gSchedInterruptQueue, (OSMesg)2);
#if VERSION == VERSION_DEBUG /* debug has no pre-NMI thread (sched_startPreNmiThread): the scheduler gets the event */
    osSetEventMesg(OS_EVENT_PRENMI, &gSchedInterruptQueue, (OSMesg)5);
    osViSetEvent(&gSchedInterruptQueue, 0, 1);
#endif
    osCreateThread(&gSchedThread, 0x14, sched_threadMain, NULL, &gSchedThreadStack[0x80], 13);
    osStartThread(&gSchedThread);
}

void sched_addClient(SchedulerClient *client, OSMesgQueue *msgQ) {
    client->msgQ = msgQ;
    client->next = gSchedClients;
    gSchedClients = client;
}

void sched_sendRetraceMsg(void) {
    osSendMesg(gSchedRetraceQueue, &gSchedRetraceMsg, 0);
}

#if VERSION >= VERSION_US /* debug has no pre-NMI thread: sched_init routes OS_EVENT_PRENMI to the scheduler */
void sched_startPreNmiThread(void) {
    osCreateMesgQueue(&gPreNmiQueue, gPreNmiMsgs, 2);
    osSetEventMesg(OS_EVENT_PRENMI, &gPreNmiQueue, (OSMesg)5);
    osCreateThread(&gPreNmiThread, 0x15, sched_preNmiThread, NULL, &gPreNmiThreadStack[PRENMI_STACK_SIZE / sizeof(u64)],
                   OS_PRIORITY_RMON);
    osStartThread(&gPreNmiThread);
}

void func_10005298(void) {
}

#include "conker/cont.h"
#include "conker/audio.h"

void sched_preNmiThread(void *arg) {
    static u64 gPreNmiTime; // boottime?
    OSMesg mesg;
    s32 i;
#if VERSION == VERSION_EU
    u32 rumble;
#endif

    mesg = NULL;
    if (__osShutdown == 0) {
        osRecvMesg(&gPreNmiQueue, &mesg, 1);
    }
    gResetPending = 1;
    osStopThread(&D_80035910);
    osStopThread(&gMainThread);
    audio_stopThread(); // stop thread gAudioThread if gAudioThreadStarted not null
    gPreNmiTime = osGetTime();
#if VERSION < VERSION_EU
    __osViInit();
    gPageFaultsDisabled = 1;
#endif
    osSetThreadPri(NULL, 11);

    if (gPadInitDone != 0) {
#if VERSION == VERSION_EU
        rumble = FALSE;
        for (i = 0; i < 4; i++) {
            if (gRumblePakPresent[i] != 0) {
                rumble = TRUE;
            }
        }
        if (rumble == TRUE && gContReadDone == 0) {
#else
        if (gContReadDone == 0) {
#endif
            osRecvMesg(&gSiMesgQueue, &gSiMesg, 1);
        }
        for (i = 0; i < 4; i++) { // 4 controllers?
            if (gRumblePakPresent[i] != 0) {
                osMotorInit(&gSiMesgQueue, &gRumblePaks[i], i);
                osMotorStop(&gRumblePaks[i]);
                gMotorRunning[i] = 0;
            }
        }
    }

    while (osGetTime() < gPreNmiTime + 2272727) {
    }

    while (osGetTime() < gPreNmiTime + 7500000) {
    }

#if VERSION == VERSION_EU
    __osSpSetStatus(SP_SET_HALT | SP_CLR_INTR_BREAK | SP_CLR_SIG0 | SP_CLR_SIG1 | SP_CLR_SIG2 | SP_CLR_SIG3 |
                    SP_CLR_SIG4 | SP_CLR_SIG5 | SP_CLR_SIG6 | SP_CLR_SIG7);
    if (D_eu_8002AE24) {
        osDpSetStatus(DPC_SET_XBUS_DMEM_DMA | DPC_CLR_FREEZE | DPC_CLR_FLUSH | DPC_CLR_TMEM_CTR | DPC_CLR_PIPE_CTR |
                      DPC_CLR_CMD_CTR);
    }
    __osSpSetPc(0);
#endif
    osWritebackDCacheAll();

    while (1) {
    }
}
#endif
