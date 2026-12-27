/*
 * The SDK's threads, messages, events, timers and clock, for the host (ADR 0007). Written from the SDK's
 * documented behavior (the libultra manual pages of osCreateThread, osStartThread, osSendMesg, osRecvMesg,
 * osJamMesg, osSetEventMesg, osSetTimer, osGetCount) and from the game's use of them.
 *
 * Game threads run one at a time, each on a host thread of its own (port/src/platform/host.c). A thread runs until it
 * blocks in an OS call, or until an OS call makes a thread of a higher priority runnable; then the runnable
 * thread with the highest priority runs (the first to become runnable, among equals). When no thread above
 * OS_PRIORITY_IDLE can run, the CPU is idle: the event loop (port_runEventLoop) moves the clock to the next
 * event (a retrace, a timer, the end of an RSP task) and sends its message. The game's idle thread spins at
 * OS_PRIORITY_IDLE, so it never runs again after it lowers its priority: the event loop stands in for it.
 *
 * Time is virtual. The count register (osGetCount) runs at OS_CPU_COUNTER; it moves to each event when the
 * CPU is idle, and by COUNT_STEP at each read, so a loop that polls it ends. With PORT_REALTIME set, the
 * event loop waits for the host clock before each event, so retraces come at the console's rate (60 Hz US).
 * After a host stall of more than REALTIME_LATE_RETRACES retraces, the loop does not run the owed retraces
 * fast: it moves its start time forward (port_realtimeStart in port/include/port/os.h).
 */
#include <ultra64.h>
#include <n_libaudio.h>
#include "conker/sched.h"

#include "port/host.h"
#include "port/oracle.h"
#include "port/os.h"
#include "port/memory.h"
#include "port/rom.h"
#include "avout.h"
/* The SDK's IO_READ and IO_WRITE, with PORT_H (port/memory.h). */
#undef IO_READ
#undef IO_WRITE
#define IO_READ PORT_IO_READ
#define IO_WRITE PORT_IO_WRITE

#define MAX_THREADS 16
#define COUNT_STEP 64u
#define RETRACE_COUNTS (OS_CPU_COUNTER / 60) /* US: NTSC, 60 retraces a second */

enum { T_FREE, T_STOPPED, T_READY, T_WAITING };

typedef struct {
    OSThread *t;
    void (*entry)(void *);
    void *arg;
    int host;      /* host thread, or -1 before the first start */
    int state;     /* T_* */
    unsigned seq;  /* when it became ready: first come, first run among equal priorities */
    OSMesgQueue *recvQ, *sendQ; /* what a waiting thread waits for */
} Slot;

static Slot gSlots[MAX_THREADS];
static int gCurrent = -1; /* the running game thread, or -1: the event loop */
static unsigned gSeq;
OSThread *__osRunningThread;
u32 __osShutdown;
u64 osClockRate = OS_CLOCK_RATE;

static u64 gCount;
static u64 gNextRetrace = RETRACE_COUNTS;
static u32 gRetraceIndex;
/* PORT_REALTIME=1: count C is due at host time gRealtimeStart + port_realtimeNanoseconds(C) (port_runEventLoop). */
static int gRealtime;
static u64 gRealtimeStart;

enum { AUDIO_THREAD = 4, AUDIO_REPLAY_SAMPLES = 736, AUDIO_REPLAY_STALL_EVENTS = 32 };
static Slot *gAudioReplayThread, *gAudioReplayMain;
/* The AV check's drain at a cut (port_drainGraphics). NULL outside it, so free play and the strict STATE replay
   never take its branch of the event loop. */
static Slot *gDrainMain;
static u32 gDrainTarget, gDrainRetraces;
/* Free play only: the main thread that waits for one audio dispatch (port_waitAudioDispatch). NULL otherwise. */
static Slot *gAudioWaitMain;
static u32 gAudioWaitTarget, gAudioWaitRetraces;
/* The retraces that the wait may run. The audio thread dispatches at every second retrace, so 8 is ample. */
enum { AUDIO_WAIT_RETRACES = 8 };
/* The retraces that a drain may run before it stops by name. Barn Boys needs one. */
enum { DRAIN_RETRACES = 8 };
static OSMesgQueue *gAudioReplayQueue;
static u32 gAudioDispatches;
static u32 gAudioReplayWork, gAudioReplayTarget, gAudioReplaySends;
static u32 gAudioReplayEvents;
static int gAudioReplayActive;
static const u32 *gAudioReplayInputs;
static u32 gAudioReplayInputCount;
static OSScTask *gAudioReplayTask;
static int gAudioReplayPrefix;
static Slot *gAudioPaused;

static Slot *slotOf(OSThread *t) {
    int i;
    for (i = 0; i < MAX_THREADS; i++) {
        if (gSlots[i].state != T_FREE && gSlots[i].t == t) {
            return &gSlots[i];
        }
    }
    return NULL;
}

static Slot *current(void) {
    return gCurrent >= 0 ? &gSlots[gCurrent] : NULL;
}

/* The runnable thread that runs next, or -1. Threads at OS_PRIORITY_IDLE spin, and never count. */
static int pickReady(void) {
    int i, best = -1;
    for (i = 0; i < MAX_THREADS; i++) {
        Slot *s = &gSlots[i];
        if (s->state != T_READY || s->t->priority <= OS_PRIORITY_IDLE) {
            continue;
        }
        if (best < 0 || s->t->priority > gSlots[best].t->priority ||
            (s->t->priority == gSlots[best].t->priority && s->seq < gSlots[best].seq)) {
            best = i;
        }
    }
    return best;
}

static void makeReady(Slot *s) {
    s->state = T_READY;
    s->t->state = OS_STATE_RUNNABLE;
    s->seq = gSeq++;
    s->recvQ = s->sendQ = NULL;
}

static void threadEntry(void *p) {
    Slot *s = p;
    s->entry(s->arg);
    osDestroyThread(NULL); /* the SDK's __osCleanupThread */
}

/* Lets the thread `to` run (-1: the event loop). The calling game thread blocks until a switch reaches it. */
static void switchTo(int to) {
    int from = gCurrent;
    int fromHost = from >= 0 ? gSlots[from].host : 0;
    int toHost = 0;
    if (to >= 0) {
        if (gSlots[to].host < 0) {
            gSlots[to].host = host_threadCreate(threadEntry, &gSlots[to]);
        }
        toHost = gSlots[to].host;
        gSlots[to].t->state = OS_STATE_RUNNING;
        __osRunningThread = gSlots[to].t;
    } else {
        __osRunningThread = NULL;
    }
    gCurrent = to;
    host_threadSwitch(fromHost, toHost);
    /* Back on this thread: the switcher set gCurrent and __osRunningThread to it. */
}

/* The running thread blocks or stops: run the next thread, or the event loop. */
static void reschedule(void) {
    switchTo(pickReady());
}

/* A thread became runnable: if it has a higher priority than the running thread, it runs now. */
static void preempt(void) {
    Slot *cur = current();
    int best;
    if (cur == NULL) {
        return; /* the event loop picks the next thread itself */
    }
    best = pickReady();
    if (best >= 0 && cur->state == T_READY && gSlots[best].t->priority > cur->t->priority) {
        cur->seq = gSeq++;
        cur->t->state = OS_STATE_RUNNABLE;
        switchTo(best);
    } else if (cur->state == T_READY && cur->t->priority <= OS_PRIORITY_IDLE) {
        reschedule(); /* the idle thread spins from here on */
    }
}

void osCreateThread(OSThread *t, OSId id, void (*entry)(void *), void *arg, void *sp, OSPri pri) {
    Slot *s = slotOf(t);
    int i;
    (void)sp; /* the host thread has a host stack: the game's stacks are sized for MIPS code */
    if (s == NULL) {
        for (i = 0; i < MAX_THREADS && gSlots[i].state != T_FREE; i++) {
        }
        if (i == MAX_THREADS) {
            port_fatal("osCreateThread: too many threads");
        }
        s = &gSlots[i];
    } else if (s->host >= 0) {
        port_fatal("osCreateThread: thread %d is created again while it exists", (int)id);
    }
    s->t = t;
    s->entry = entry;
    s->arg = arg;
    s->host = -1;
    s->state = T_STOPPED;
    t->id = id;
    t->priority = pri;
    t->state = OS_STATE_STOPPED;
    t->next = NULL;
    t->queue = NULL;
    t->flags = 0;
}

void osStartThread(OSThread *t) {
    Slot *s = slotOf(t);
    if (s == NULL) {
        port_fatal("osStartThread: unknown thread");
    }
    if (s->state != T_STOPPED) {
        return;
    }
    makeReady(s);
    preempt();
}

void osStopThread(OSThread *t) {
    Slot *s = t == NULL ? current() : slotOf(t);
    if (s == NULL) {
        return;
    }
    s->state = T_STOPPED;
    s->t->state = OS_STATE_STOPPED;
    if (s == current()) {
        reschedule();
    }
}

void osDestroyThread(OSThread *t) {
    Slot *s = t == NULL ? current() : slotOf(t);
    if (s == NULL) {
        return;
    }
    if (s == current()) {
        s->state = T_STOPPED; /* its host thread waits for ever */
        reschedule();
        port_fatal("a destroyed thread ran again");
    }
    s->state = T_FREE;
}

void osSetThreadPri(OSThread *t, OSPri pri) {
    Slot *s = t == NULL ? current() : slotOf(t);
    if (s == NULL) {
        return;
    }
    s->t->priority = pri;
    if (s->state == T_READY) {
        preempt();
    }
}

OSPri osGetThreadPri(OSThread *t) {
    Slot *s = t == NULL ? current() : slotOf(t);
    return s != NULL ? s->t->priority : 0;
}

OSId osGetThreadId(OSThread *t) {
    Slot *s = t == NULL ? current() : slotOf(t);
    return s != NULL ? s->t->id : 0;
}

void osYieldThread(void) {
    Slot *cur = current();
    if (cur != NULL) {
        cur->seq = gSeq++;
        reschedule();
    }
}

void osCreateMesgQueue(OSMesgQueue *mq, OSMesg *msg, s32 count) {
    mq->mtqueue = NULL;
    mq->fullqueue = NULL;
    mq->validCount = 0;
    mq->first = 0;
    mq->msgCount = count;
    mq->msg = msg;
}

/* Makes the waiting thread with the highest priority runnable (the first to wait, among equals). */
static void wake(OSMesgQueue *mq, int sender) {
    int i, best = -1;
    for (i = 0; i < MAX_THREADS; i++) {
        Slot *s = &gSlots[i];
        if (s->state == T_WAITING && (sender ? s->sendQ : s->recvQ) == mq &&
            (best < 0 || s->t->priority > gSlots[best].t->priority ||
             (s->t->priority == gSlots[best].t->priority && s->seq < gSlots[best].seq))) {
            best = i;
        }
    }
    if (best >= 0) {
        makeReady(&gSlots[best]);
    }
}

static void wait(OSMesgQueue *mq, int sender, const char *what) {
    Slot *cur = current();
    if (cur == NULL) {
        port_fatal("%s: the event loop cannot block", what);
    }
    cur->state = T_WAITING;
    cur->t->state = OS_STATE_WAITING;
    cur->seq = gSeq++;
    if (sender) {
        cur->sendQ = mq;
    } else {
        cur->recvQ = mq;
    }
    reschedule();
}

static s32 put(OSMesgQueue *mq, OSMesg msg, s32 flag, int jam) {
    while (mq->validCount >= mq->msgCount) {
        if (flag == OS_MESG_NOBLOCK) {
            return -1;
        }
        wait(mq, 1, "osSendMesg");
    }
    if (jam) {
        mq->first = (mq->first + mq->msgCount - 1) % mq->msgCount;
        mq->msg[mq->first] = msg;
    } else {
        mq->msg[(mq->first + mq->validCount) % mq->msgCount] = msg;
    }
    mq->validCount++;
    wake(mq, 0);
    preempt();
    return 0;
}

s32 osSendMesg(OSMesgQueue *mq, OSMesg msg, s32 flag) {
    port_heapCheck("osSendMesg");
    if (gAudioReplayActive && mq == &gSchedAudioTaskQueue) {
        gAudioReplayTask = (OSScTask *)msg;
    } else if (gAudioReplayTask != NULL && mq == gAudioReplayTask->msgQ && msg == gAudioReplayTask->msg) {
        gAudioReplayTask = NULL;
    }
    if (gAudioReplayActive && mq == gAudioReplayQueue && msg == &gSchedRetraceMsg) {
        return 0;
    }
    return put(mq, msg, flag, 0);
}

void __real_sched_addClient(SchedulerClient *client, OSMesgQueue *queue);
void __wrap_sched_addClient(SchedulerClient *client, OSMesgQueue *queue);
Acmd *__real_n_alAudioFrame(Acmd *commands, s32 *len, s16 *output, s32 samples);
Acmd *__wrap_n_alAudioFrame(Acmd *commands, s32 *len, s16 *output, s32 samples);

void __wrap_sched_addClient(SchedulerClient *client, OSMesgQueue *queue) {
    __real_sched_addClient(client, queue);
    if (osGetThreadId(NULL) == AUDIO_THREAD) {
        gAudioReplayThread = current();
        gAudioReplayQueue = queue;
    }
}

u32 port_audioDispatchOrdinal(void) {
    return gAudioDispatches + 1;
}

void port_setReplayAudioInputs(const u32 *lengthAndSamples, u32 count) {
    gAudioReplayInputs = lengthAndSamples;
    gAudioReplayInputCount = count;
}

static void setReplayAiLength(void) {
    if (gAudioReplayInputs != NULL) {
        u32 bytes = gAudioReplayWork < gAudioReplayInputCount ? gAudioReplayInputs[2 * gAudioReplayWork] : 0;
        IO_WRITE(AI_LEN_REG, bytes);
    }
}

Acmd *__wrap_n_alAudioFrame(Acmd *commands, s32 *len, s16 *output, s32 samples) {
    Acmd *result;

    if (gAudioReplayActive) {
        u32 expected = AUDIO_REPLAY_SAMPLES;
        if (current() != gAudioReplayThread) {
            port_fatal("audio timing: dispatch on thread %d", osGetThreadId(NULL));
        }
        if (gAudioReplayInputs != NULL) {
            if (gAudioReplayWork >= gAudioReplayInputCount) {
                port_fatal("audio timing: unexpected dispatch %u", gAudioReplayWork);
            }
            expected = gAudioReplayInputs[2 * gAudioReplayWork + 1];
        }
        if ((u32)samples != expected) {
            port_fatal("audio timing: dispatch %u used %d samples, expected %u at AI length %u",
                       gAudioReplayWork, samples, expected, IO_READ(AI_LEN_REG));
        }
        if (gAudioReplayInputs != NULL && samples != AUDIO_REPLAY_SAMPLES) {
            port_log("audio timing: dispatch %u used %d samples at AI length %u",
                     gAudioReplayWork, samples, IO_READ(AI_LEN_REG));
        }
    }
    /* audio_handleFrame has read AI_LEN and queued the previous samples. The
       measured dispatch can cross a main-thread STATE here, before synthesis. */
    if (gAudioReplayPrefix && gAudioReplayWork == gAudioReplayTarget) {
        gAudioReplayPrefix = 0;
        gAudioPaused = current();
        makeReady(gAudioReplayMain);
        gAudioReplayMain = NULL;
        wait(NULL, 0, "audio dispatch prefix");
    }
    result = __real_n_alAudioFrame(commands, len, output, samples);
    if (port_avAudioOutput != NULL)
        port_avAudioOutput(output, (unsigned)samples * 4); /* the AV check's played audio (avout.c) */
    gAudioDispatches++;
    if (gAudioReplayActive) {
        gAudioReplayWork++;
        gAudioReplayEvents = AUDIO_REPLAY_STALL_EVENTS;
        setReplayAiLength();
    }
    return result;
}

static void replayAudioTo(u32 target, int prefix) {
    if (!gAudioReplayActive) {
        if (gAudioReplayThread == NULL || gAudioReplayQueue->validCount != 0) {
            port_fatal("audio timing: cannot start at this audio boundary");
        }
        gAudioReplayActive = 1;
        setReplayAiLength();
    }
    if (gAudioReplayWork > target) {
        port_fatal("audio timing: ran %u frames of audio before a target of %u", gAudioReplayWork, target);
    }
    if (gAudioReplayWork < target || prefix) {
        gAudioReplayMain = current();
        gAudioReplayTarget = target;
        gAudioReplayPrefix = prefix;
        gAudioReplaySends = 2 * (target - gAudioReplayWork + prefix) + 1;
        if (gAudioPaused != NULL) {
            if (prefix && gAudioReplayWork == target) {
                port_fatal("audio timing: duplicate dispatch prefix");
            }
            makeReady(gAudioPaused);
            gAudioPaused = NULL;
        }
        gAudioReplayEvents = AUDIO_REPLAY_STALL_EVENTS;
        wait(NULL, 0, "audio timing");
        if (gAudioReplayWork != target) {
            port_fatal("audio timing: expected %u dispatches, got %u", target, gAudioReplayWork);
        }
    }
}

void port_replayAudioTo(u32 target) {
    replayAudioTo(target, 0);
}

u32 port_replayedAudioWork(void) {
    return gAudioReplayWork;
}

void port_replayAudioPrefix(u32 dispatch) {
    replayAudioTo(dispatch, 1);
}

void port_endReplayAudio(void) {
    gAudioReplayActive = 0;
    if (gAudioReplayInputs != NULL) {
        if (gAudioReplayWork != gAudioReplayInputCount) {
            port_fatal("audio timing: ended after %u of %u measured dispatches",
                       gAudioReplayWork, gAudioReplayInputCount);
        }
        IO_WRITE(AI_LEN_REG, 0);
    }
}

s32 osJamMesg(OSMesgQueue *mq, OSMesg msg, s32 flag) {
    return put(mq, msg, flag, 1);
}

s32 osRecvMesg(OSMesgQueue *mq, OSMesg *msg, s32 flag) {
    OSMesg taken;
    port_heapCheck("osRecvMesg");
    port_beforeRecv(mq, flag);
    while (mq->validCount == 0) {
        if (flag == OS_MESG_NOBLOCK) {
            return -1;
        }
        wait(mq, 0, "osRecvMesg");
    }
    taken = mq->msg[mq->first];
    if (msg != NULL) {
        *msg = taken;
    }
    mq->first = (mq->first + 1) % mq->msgCount;
    mq->validCount--;
    port_afterRecv(mq, taken);
    wake(mq, 1);
    preempt();
    return 0;
}

/* Events. */
static struct {
    OSMesgQueue *mq;
    OSMesg msg;
} gEvents[OS_NUM_EVENTS];

void osSetEventMesg(OSEvent e, OSMesgQueue *mq, OSMesg msg) {
    if (e < OS_NUM_EVENTS) {
        gEvents[e].mq = mq;
        gEvents[e].msg = msg;
    }
}

void port_postEvent(OSEvent e) {
    if (e < OS_NUM_EVENTS && gEvents[e].mq != NULL) {
        osSendMesg(gEvents[e].mq, gEvents[e].msg, OS_MESG_NOBLOCK);
    }
}

/* The clock. */
u32 osGetCount(void) {
    gCount += COUNT_STEP;
    return (u32)gCount;
}

OSTime osGetTime(void) {
    gCount += COUNT_STEP;
    return gCount;
}

/* Timers: a list in the order they were set; each fires at its count. */
#define MAX_TIMERS 16
static struct {
    OSTimer *t;
    u64 at;
} gTimers[MAX_TIMERS];

int osSetTimer(OSTimer *t, OSTime countdown, OSTime interval, OSMesgQueue *mq, OSMesg msg) {
    int i;
    t->interval = interval;
    t->value = countdown != 0 ? countdown : interval;
    t->mq = mq;
    t->msg = msg;
    for (i = 0; i < MAX_TIMERS; i++) {
        if (gTimers[i].t == NULL || gTimers[i].t == t) {
            gTimers[i].t = t;
            gTimers[i].at = gCount + t->value;
            return 0;
        }
    }
    port_fatal("osSetTimer: too many timers");
}

int osStopTimer(OSTimer *t) {
    int i;
    for (i = 0; i < MAX_TIMERS; i++) {
        if (gTimers[i].t == t) {
            gTimers[i].t = NULL;
            return 0;
        }
    }
    return -1;
}

/* The CPU's interrupt mask and status: no interrupts reach game code between OS calls, so these only keep
   their values. The FPU's FS bit has no effect: host_setFloatModes keeps denormals, as the reference does,
   or with PORT_FLUSH_DENORMALS sets FTZ and DAZ in place of the FS rule. */
static OSIntMask gIntMask = OS_IM_ALL;
static u32 gSr;
static u32 gFpcCsr;

OSIntMask osSetIntMask(OSIntMask mask) {
    OSIntMask old = gIntMask;
    gIntMask = mask;
    return old;
}

int port_interruptsMasked(void) {
    return gIntMask == OS_IM_NONE;
}

u32 __osDisableInt(void) {
    return 1;
}

void __osRestoreInt(u32 mask) {
    (void)mask;
}

u32 __osGetSR(void) {
    return gSr;
}

void __osSetSR(u32 sr) {
    gSr = sr;
}

u32 __osSetFpcCsr(u32 csr) {
    u32 old = gFpcCsr;
    gFpcCsr = csr;
    return old;
}

void __osInitialize_common(void) { /* osInitialize() is a macro of it */
    u32 *ram = (u32 *)port_hostPtr(PORT_RAM_BASE);
    /* The four exception vectors take the first four words of the US
       __osExceptionPreamble from the user's cartridge. */
    for (unsigned vector = 0; vector <= 0x180; vector += 0x80) {
        for (unsigned i = 0; i < 4; i++) {
            ram[vector / 4 + i] = port_romWord(0x71d0 + i * 4);
        }
    }
    if (ram[0x30c / 4] == 0) {
        for (unsigned i = 0x31c; i < 0x35c; i += 4) ram[i / 4] = 0;
    }
}

/* The original core can reach another video interrupt after its final STATE.
 * During that interval only the measured audio notifications are eligible. */
void port_replayFinalVi(void) {
    if (gAudioReplayActive || gAudioReplayInputs == NULL || gAudioReplayWork != gAudioReplayInputCount)
        port_fatal("AV output: final VI before measured audio finished");
    gAudioReplayActive = 1;
    if (gCount < gNextRetrace)
        gCount = gNextRetrace;
    gNextRetrace += RETRACE_COUNTS;
    port_retrace(gRetraceIndex++);
    gAudioReplayActive = 0;
}

/* A comparison that ends inside a capture drains the native at the cut. Only port_avClose
   calls it, for the AV check, after the final VI fields. The main thread waits while the event loop runs the other
   game threads, the RSP, the timers and the retraces as it always does, until the AV journal has TARGET graphics
   completions: the game's scheduler starts a graphics task only at a retrace or after an audio task. A retrace also
   wakes the audio thread, so the drain can run audio dispatches that the measured timing does not have. They come
   after the last compared field (the check does not compare them), and the main thread runs at once when the count
   is reached, so the native does nothing after the drained completion. If the count is not reached within
   DRAIN_RETRACES retraces, the run stops by name. */
void port_drainGraphics(u32 target) {
    if (port_avGraphicsDone() >= target)
        return;
    gDrainMain = current();
    gDrainTarget = target;
    gDrainRetraces = 0;
    {
        unsigned long long start = host_nanoseconds();
        wait(NULL, 0, "AV drain");
        port_stall(start, "game", "av-drain");
    }
    if (port_avGraphicsDone() != target)
        port_fatal("AV drain: the native completed %u graphics tasks, the reference clock %u",
                   port_avGraphicsDone(), target);
    port_log("AV drain: %u graphics completions after %u retraces", target, gDrainRetraces);
}

/* Free play: the main thread waits until the audio thread has finished one more dispatch. The event loop runs the
   other threads, the RSP, the timers and the retraces as it always does. On the N64 the main thread's work takes time
   and the audio thread runs at its retraces in the middle of it. In the port the main thread's work takes no virtual
   time, so without a wait no dispatch can come between two points of one main-thread pass (port_afterReleaseRawBanks
   in oracle.c). If no dispatch ends within AUDIO_WAIT_RETRACES retraces, the main thread goes on and the port logs
   it. Strict replay never calls it: there the audio calls run the audio thread to the N64's dispatch counts. */
void port_waitAudioDispatch(void) {
    if (gAudioReplayThread == NULL || current() == NULL) {
        return; /* no audio thread is a client of the scheduler yet */
    }
    unsigned long long start = host_nanoseconds();
    gAudioWaitMain = current();
    gAudioWaitTarget = gAudioDispatches + 1;
    gAudioWaitRetraces = 0;
    wait(NULL, 0, "audio dispatch wait");
    port_stall(start, "game", "audio-dispatch-wait");
    if (gAudioDispatches < gAudioWaitTarget) {
        port_log("audio dispatch wait: no dispatch in %u retraces, the main thread goes on", AUDIO_WAIT_RETRACES);
    }
}

u64 port_retraceDueNanoseconds(unsigned after) {
    return gRealtime ? gRealtimeStart + port_realtimeNanoseconds(gNextRetrace + (u64)after * RETRACE_COUNTS) : 0;
}

/* The event loop: the CPU when no game thread can run. port/src/platform/main.c calls it after boot_entry. */
void port_runEventLoop(void) {
    const char *rt = host_getenv("PORT_REALTIME");
    int realtime = gRealtime = rt != NULL && rt[0] == '1';
    u64 start = gRealtimeStart = host_nanoseconds();
    for (;;) {
        int next = pickReady();
        u64 at;
        int i, timer = -1;
        if (gDrainMain != NULL && port_avGraphicsDone() >= gDrainTarget) {
            /* The drained completion: the main thread runs before any other thread can act on it. */
            Slot *drained = gDrainMain;
            gDrainMain = NULL;
            makeReady(drained);
            switchTo((int)(drained - gSlots));
            continue;
        }
        if (gAudioWaitMain != NULL && gAudioDispatches >= gAudioWaitTarget) {
            makeReady(gAudioWaitMain);
            gAudioWaitMain = NULL;
            continue;
        }
        if (next >= 0) {
            switchTo(next);
            continue;
        }
        if (gAudioReplayMain != NULL && gAudioReplayWork == gAudioReplayTarget && !gAudioReplayPrefix) {
            makeReady(gAudioReplayMain);
            gAudioReplayMain = NULL;
            continue;
        }
        if (port_rspPending()) {
            port_rspFinish(); /* the RSP and RDP take no time on the host */
            continue;
        }
        if (gAudioReplayMain != NULL) {
            if (gAudioReplayWork > gAudioReplayTarget || gAudioReplayEvents == 0) {
                port_fatal("audio timing: audio thread cannot reach target %u from %u", gAudioReplayTarget, gAudioReplayWork);
            }
            /* A synthetic retrace can arrive before the real scheduler has dequeued
               the previous task. Finish that task before the next producer dispatch
               can reuse an ADPCM loop history, filter table or MP3 ring slot. */
            if (gAudioReplayTask == NULL && gAudioReplayThread->state == T_WAITING &&
                gAudioReplayThread->recvQ == gAudioReplayQueue) {
                if (gAudioReplaySends == 0 || put(gAudioReplayQueue, &gSchedRetraceMsg, OS_MESG_NOBLOCK, 0) != 0) {
                    port_fatal("audio timing: cannot send a replay notification");
                }
                gAudioReplaySends--;
                continue;
            }
            /* A previous task can still need the scheduler's next retrace and timer. */
            gAudioReplayEvents--;
        }
        at = gNextRetrace;
        for (i = 0; i < MAX_TIMERS; i++) {
            if (gTimers[i].t != NULL && gTimers[i].at < at) {
                at = gTimers[i].at;
                timer = i;
            }
        }
        if (realtime) {
            u64 now = host_nanoseconds(), due = start + port_realtimeNanoseconds(at);
            if (port_spIdleWanted && now <= due) { /* the later controller read (cont.c) */
                port_spIdleAt = now;
                port_spIdleWanted = 0;
            }
            if (now > due + port_realtimeNanoseconds((u64)REALTIME_LATE_RETRACES * (OS_CPU_COUNTER / 60))) {
                /* The next event is so late that the loop drops the owed time (port_realtimeStart). */
                port_stall(due, "game", "behind-retrace");
            }
            start = gRealtimeStart = port_realtimeStart(start, port_realtimeNanoseconds(at), now);
            host_sleepUntil(start + port_realtimeNanoseconds(at));
        }
        if (at > gCount) {
            gCount = at;
        }
        if (timer >= 0) {
            OSTimer *t = gTimers[timer].t;
            if (t->interval != 0) {
                gTimers[timer].at += t->interval;
            } else {
                gTimers[timer].t = NULL;
            }
            if (t->mq != NULL) {
                osSendMesg(t->mq, t->msg, OS_MESG_NOBLOCK);
            }
            continue;
        }
        if (gDrainMain != NULL && gDrainRetraces++ == DRAIN_RETRACES) {
            port_fatal("AV drain: %u retraces after the cut, the native completed %u graphics tasks, the reference "
                       "clock %u", DRAIN_RETRACES, port_avGraphicsDone(), gDrainTarget);
        }
        if (gAudioWaitMain != NULL && gAudioWaitRetraces++ == AUDIO_WAIT_RETRACES) {
            makeReady(gAudioWaitMain);
            gAudioWaitMain = NULL;
            continue;
        }
        gNextRetrace += RETRACE_COUNTS;
        port_stallField();
        port_spNextRetrace = gRetraceIndex + 1; /* the later controller read (cont.c) */
        port_retrace(gRetraceIndex++);
    }
}
