/*
 * The libultra functions the game's audio code calls, for a single-threaded WebAssembly host.
 *
 * The console runs the audio manager in its own thread and talks to the scheduler, the PI manager and the
 * AI through message queues. Here there is one thread: a DMA finishes inside osPiStartDma and its message
 * is already in the queue when the game looks, and the audio task runs to completion inside the osSendMesg
 * that hands it to the scheduler. The queues are real FIFOs with the layout of OSMesgQueue, so the game's
 * own osRecvMesg calls see the same messages in the same order as on the console.
 */
#include "shim.h"
#include "conker/audio.h"
#include "conker/sched.h"

/* ---- message queues (src: libultra/os/createmesgqueue.c, sendmesg.c, recvmesg.c) ------------------- */

void osCreateMesgQueue(OSMesgQueue *mq, OSMesg *msg, s32 msgCount) {
    mq->mtqueue = NULL;
    mq->fullqueue = NULL;
    mq->validCount = 0;
    mq->first = 0;
    mq->msgCount = msgCount;
    mq->msg = msg;
}

static s32 queuePut(OSMesgQueue *mq, OSMesg msg, s32 flags) {
    s32 last;

    if (mq->validCount >= mq->msgCount) {
        if (flags == OS_MESG_BLOCK) {
            host_trap(TRAP_SEND_BLOCK, (u32)mq);
        }
        return -1;
    }
    last = (mq->first + mq->validCount) % mq->msgCount;
    mq->msg[last] = msg;
    mq->validCount++;
    return 0;
}

s32 osSendMesg(OSMesgQueue *mq, OSMesg msg, s32 flags) {
    if (mq == &gSchedAudioTaskQueue) {
        /* The scheduler thread (init/Sched/Scheduler/scheduler.c) takes the task from this queue, loads it
         * into the RSP, and posts task->msg to task->msgQ when the RSP breaks. */
        OSScTask *t = (OSScTask *)msg;

        task_run(&t->list);
        return queuePut(t->msgQ, t->msg, OS_MESG_NOBLOCK);
    }
    return queuePut(mq, msg, flags);
}

s32 osRecvMesg(OSMesgQueue *mq, OSMesg *msg, s32 flags) {
    if (mq->validCount == 0) {
        if (flags == OS_MESG_BLOCK) {
            host_trap(TRAP_RECV_BLOCK, (u32)mq);
        }
        return -1;
    }
    if (msg != NULL) {
        *msg = mq->msg[mq->first];
    }
    mq->first = (mq->first + 1) % mq->msgCount;
    mq->validCount--;
    return 0;
}

/* ---- threads and interrupts: one thread, nothing to mask ------------------------------------------- */

void osCreateThread(OSThread *t, OSId id, void (*entry)(void *), void *arg, void *sp, OSPri pri) {
}

void osStartThread(OSThread *t) {
}

void osStopThread(OSThread *t) {
}

OSIntMask osSetIntMask(OSIntMask mask) {
    return OS_IM_NONE;
}

/* __osDisableInt and __osRestoreInt are in implicit.c */

/* ---- addresses and caches -------------------------------------------------------------------------- */

/* src: libultra/os/virtualtophysical.c. Every pointer here is KSEG0. */
u32 osVirtualToPhysical(void *addr) {
    return PHYS(addr);
}

void osWritebackDCache(void *addr, s32 len) {
}

void osWritebackDCacheAll(void) {
}

void osInvalDCache(void *addr, s32 len) {
}

/* ---- libc ------------------------------------------------------------------------------------------ */

void bcopy(const void *src, void *dst, int len) {
    __builtin_memmove(dst, src, (unsigned long)len);
}

void bzero(void *p, int len) {
    __builtin_memset(p, 0, (unsigned long)len);
}

f32 sqrtf(f32 x) {
    return __builtin_sqrtf(x); /* f32.sqrt: IEEE, as the R4300 sqrt.s */
}

f32 fabsf(f32 x) {
    return __builtin_fabsf(x);
}

/* src: libultra/gu/libm_vals.s. sinf (libultra/gu/sinf.c) returns it for a NaN argument. */
float __libm_qnan_f = __builtin_nanf("");

/* ---- PI: ROM reads ---------------------------------------------------------------------------------- */

/* src: libultra/io/pidma.c. The transfer is done before this returns. audio_fetchBank's loads are ROM
 * structures the C reads, so they are byte-swapped here by their typed description (swap.c);
 * audio_dmaSample's are sample bytes that only the RSP reads, so they stay as they are in ROM. */
s32 osPiStartDma(OSIoMesg *mb, s32 priority, s32 direction, u32 devAddr, void *vAddr, u32 nbytes, OSMesgQueue *mq) {
    s32 mode;

    if (direction != OS_READ) {
        host_trap(TRAP_UNSUPPORTED, 1);
    }
    host_romRead(devAddr, vAddr, nbytes);
    mode = audiomgr_pendingBankMode(vAddr);
    if (mode == 1) {
        swap_instrumentBlob(vAddr, nbytes);
    } else if (mode == 0) {
        swap_soundBlob(vAddr, nbytes);
    }
    mb->hdr.retQueue = mq;
    mb->dramAddr = vAddr;
    mb->devAddr = devAddr;
    mb->size = nbytes;
    queuePut(mq, (OSMesg)mb, OS_MESG_NOBLOCK);
    return 0;
}

/* ---- AI: the audio output ---------------------------------------------------------------------------
 * A model of the AI's two-deep buffer queue, to give audio_handleFrame the AI_LEN_REG it steers its frame
 * length by. One call of the audio thread step is two video fields; the DAC plays outputRate * 2 /
 * fieldsPerSecond samples in that time. */

u32 osViClock = 48681812; /* VI_NTSC_CLOCK */
f64 gAiFieldsPerSecond = 60000.0 / 1001.0;

s16 gAiOut[2 * 1024];
s32 gAiOutSamples;
u32 gAiDropped;

static s32 sAiRate;
static f64 sAiCurrent; /* samples left in the buffer the DAC is playing */
static f64 sAiNext;    /* samples in the queued buffer */

/* src: libultra/io/aisetfreq.c */
s32 osAiSetFrequency(u32 frequency) {
    register f32 f = osViClock / (f32)frequency + .5f;
    register u32 dacRate = f;

    if (dacRate < AI_MIN_DAC_RATE) {
        return -1;
    }
    sAiRate = osViClock / (s32)dacRate;
    return sAiRate;
}

/* src: libultra/io/aisetnextbuf.c. `bufPtr` is RSP output: big-endian s16 pairs. */
s32 osAiSetNextBuffer(void *bufPtr, u32 size) {
    u8 *p = bufPtr;
    s32 n = size >> 2;
    s32 i;

    if (n > 1024) {
        n = 1024;
    }
    for (i = 0; i < n * 2; i++) {
        gAiOut[i] = (s16)(p[i * 2] << 8 | p[i * 2 + 1]);
    }
    gAiOutSamples = n;
    if (sAiCurrent <= 0) {
        sAiCurrent = n;
    } else if (sAiNext <= 0) {
        sAiNext = n;
    } else {
        gAiDropped++; /* AI_STATUS_FIFO_FULL: the console drops the buffer */
        return -1;
    }
    return 0;
}

/* Advances the DAC by one audio thread step and clears the output of the previous one. */
void platform_frameStart(void) {
    f64 played = sAiRate * 2.0 / gAiFieldsPerSecond;

    gAiOutSamples = 0;
    while (played > 0 && sAiCurrent > 0) {
        if (played < sAiCurrent) {
            sAiCurrent -= played;
            played = 0;
        } else {
            played -= sAiCurrent;
            sAiCurrent = sAiNext;
            sAiNext = 0;
        }
    }
}

/* A test hook: the sample count that the next read of AI_LEN_REG returns, instead of the model's (-1: the
 * model). scripts/acmd-console.ts replays the values that the console read, frame by frame. */
static s32 sAiLenForced = -1;

void platform_forceAiLen(s32 samples) {
    sAiLenForced = samples;
}

/* IO_READ() of audiomgr.c (see audiomgr_unit.c). */
u32 platform_ioRead(u32 addr) {
    if (addr == AI_LEN_REG) {
        if (sAiLenForced >= 0) {
            u32 forced = (u32)sAiLenForced << 2;

            sAiLenForced = -1;
            return forced;
        }
        return (u32)(s32)sAiCurrent << 2;
    }
    host_trap(TRAP_UNSUPPORTED, addr);
    return 0;
}
