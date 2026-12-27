#include <ultra64.h>

#include "version.h"

/*
 * Audio manager: synthesis driver setup, the audio thread, the sample DMA cache
 * (after the SDK's audiomgr.c) and Conker's sound bank loader.
 */

#define QUIT_MSG 10

#if VERSION == VERSION_DEBUG
#define NUM_DMA_BUFFERS   49
#else
#define NUM_DMA_BUFFERS   52
#endif
#define DMA_BUFFER_LENGTH 0x800
#define MAX_SAMPLE_DMAS   32 /* sample DMAs per frame */

#define NUM_BANK_RECORDS 50
#define MAX_BANK_DMAS    40 /* bank loads in flight */

#define AUDIO_STACK_SIZE 0x2000

/*
 * The SDK audio manager's debug print, compiled out: no build holds the text of any of its prints
 * (IDO has no variadic macros, so it takes one argument, as its one use does).
 */
#define PRINTF(fmt)

/* Output frames are a whole number of 184-sample blocks. */
#define FRAME_SAMPLE_ALIGN 184
#if VERSION >= VERSION_US
#define EXTRA_SAMPLES      84
#else
#define EXTRA_SAMPLES      80
#endif

/* libaudio's alLink() and alUnlink(), inlined for any node type with next/prev links. */
#define LIST_LINK(type, element, after) { type *ln = (element); type *to = (after); ln->next = to->next; ln->prev = to; if (to->next != NULL) { to->next->prev = ln; } to->next = ln; }
#define LIST_UNLINK(type, element) { type *ln = (element); if (ln->next != NULL) { ln->next->prev = ln->prev; } if (ln->prev != NULL) { ln->prev->next = ln->next; } }

typedef struct {
    Acmd *ACMDList[2];
    struct AudioInfo_s *audioInfo[3];
} AudioMgr;


typedef struct {
    s32 values[2][66];
} FxParams;

/* A cached 0x800-byte window of sample data in ROM. */
typedef struct DMABuffer {
    struct DMABuffer *next;
    struct DMABuffer *prev;
    u32 startAddr;
    u32 lastFrame;
    u8 *ptr;
} DMABuffer;

typedef struct {
    u8 initialized;
    DMABuffer *firstUsed; /* sorted by startAddr */
    DMABuffer *firstFree;
} DMAState;

/*
 * A bank loaded from ROM on demand. The owner slot holds either a ROM reference
 * (bit 0 set: ROM offset in the upper bits, size in the low byte) or, once a load
 * has started, a pointer to its record.
 */
struct BankRecord {
    struct BankRecord *next;
    struct BankRecord *prev;
    u32 romRef;     /* the owner slot's original contents */
    u32 *ownerSlot;
    void *buffer;
    s8 refCount;
    u8 state;       /* 0: loading, 1: loaded, 2: claimed */
    u8 mode;        /* 1: an instrument whose sound pointers are relocated after loading */
};

typedef struct {
    u8 initialized;
    struct BankRecord *loadedList;
    struct BankRecord *freeList;
    struct BankRecord *pendingList; /* DMA in flight */
    struct BankRecord *releaseList; /* unreferenced, buffer still allocated */
} BankState;

typedef struct {
    u8 pad0[0xA];
    u8 fieldA;
} AudioWaveState;

typedef struct {
    u8 pad0[8];
    AudioWaveState *wave;
} AudioBankSound;

/* port: the DMA buffer contains an instrument with four-byte sound slots */
#ifdef NATIVE_PORT /* port: phase 6, four-byte slot (question 7) */
typedef ALInstrument AudioInstrument;
#else
typedef struct {
    u8 pad0[0xE];
    s16 soundCount;
    AudioBankSound *sounds[1];
} AudioInstrument;
#endif

/*
 * This file's .bss, 0x8003E380-0x800417B0. It is defined before the subsystem headers: IDO places a
 * variable that an extern declared earlier (gReleaseRawBanksPending, of conker/audio.h) after the others. The types
 * above are defined before it on purpose: IDO rotates the .bss order by the number of types and externs
 * declared before the definitions, and with fewer of them gAudioGlobalsPtr is no longer first.
 */
#if VERSION == VERSION_DEBUG
/* Debug has another .bss order, no gReleaseBanks, debug's audio-frame counters and 49 DMA buffers. */
static OSIoMesg gSampleDmaMsgs[MAX_SAMPLE_DMAS];
static OSMesgQueue gSampleDmaQueue;      /* sample DMA completions */
static OSMesg gSampleDmaMesgBuf[MAX_SAMPLE_DMAS];
static OSIoMesg gBankDmaMsgs[MAX_BANK_DMAS];
static OSMesgQueue gBankDmaQueue;      /* bank DMA completions */
static OSMesg gBankDmaMesgBuf[MAX_BANK_DMAS];
static u8 gBankListsReady;          /* the lists are set up */
static struct BankRecord *gLoadedBanks; /* loaded */
static struct BankRecord *gFreeBanks; /* free */
static struct BankRecord *gDmaBanks; /* DMA in flight */

static struct BankRecord gBankRecords[NUM_BANK_RECORDS];
s32 messageNotServicedCount;
s32 starvationCount;
s32 interfaceBusyCount;
static void *gAudioGlobalsPtr;          /* the synthesis driver's globals */
s32 gReleaseRawBanksPending;
static AudioMgr gAudioMgr;
static OSThread gAudioThread;       /* audio thread */
static u8 D_8003E550[0x80];       /* not referenced */
static OSMesgQueue gAudioMsgQueue;    /* retrace and pre-NMI messages from the scheduler */
static OSMesg gAudioMesgBuf[8];
static OSMesgQueue gAudioDoneQueue;    /* audio task done messages */
static OSMesg gAudioDoneMesgBuf[8];
static u8 gAudioGlobals[0x60];       /* N_ALGlobals of the synthesis driver (n_alInit) */
static u64 gAudioThreadStack[AUDIO_STACK_SIZE / sizeof(u64)]; /* audio thread stack */
static DMABuffer gAudioDmaBuffers[NUM_DMA_BUFFERS];
static u8 D_debug_800B9554[4]; /* not referenced */
static DMAState gAudioDmaState;
static u8 gShortFrameCountdown;               /* frames left before the next short frame */
static u32 gShortFrameSamples;              /* short audio frame, in samples */
static u32 gFrameSamples;              /* audio frame, in samples */
static u32 gMaxFrameSamples;              /* longest audio frame, in samples */
static u32 gMaxAcmdSize;              /* command list length */
#else
static void *gAudioGlobalsPtr;          /* the synthesis driver's globals */
s32 gReleaseRawBanksPending;
static AudioMgr gAudioMgr;
static OSThread gAudioThread;       /* audio thread */
static u8 D_8003E550[0x80];       /* not referenced */
static OSMesgQueue gAudioMsgQueue;    /* retrace and pre-NMI messages from the scheduler */
static OSMesg gAudioMesgBuf[8];
static OSMesgQueue gAudioDoneQueue;    /* audio task done messages */
static OSMesg gAudioDoneMesgBuf[8];
#ifdef NATIVE_PORT /* port: phase 6, heap (question 34). The wide N_ALGlobals needs 0xA0 bytes. */
static u8 gAudioGlobals[sizeof(void *) == 8 ? 0xA0 : 0x60] __attribute__((aligned(sizeof(void *) == 8 ? 16 : 1)));
#else
static u8 gAudioGlobals[0x60];       /* N_ALGlobals of the synthesis driver (n_alInit) */
#endif
static u64 gAudioThreadStack[AUDIO_STACK_SIZE / sizeof(u64)]; /* audio thread stack */

/*
 * The bank loader's state: five separate variables that the code mostly uses as one BankState.
 * matching: the ROM needs both forms. Most accesses go through one base register at gBankListsReady with
 * offsets 0x4 to 0x10, which IDO emits only for one object (BANK_STATE). Three stores in audio_retireBank
 * and audio_fetchBank have their own lui, which IDO emits only for a separate symbol (gLoadedBanks,
 * gReleaseBanks). Separate variables read by name, or a defined BankState, each change those functions.
 */
static u8 gBankListsReady;          /* the lists are set up */
static struct BankRecord *gLoadedBanks; /* loaded */
static struct BankRecord *gFreeBanks; /* free */
static struct BankRecord *gDmaBanks; /* DMA in flight */
static struct BankRecord *gReleaseBanks; /* unreferenced, buffer still allocated */

static DMABuffer gAudioDmaBuffers[NUM_DMA_BUFFERS];
static struct BankRecord gBankRecords[NUM_BANK_RECORDS];
static DMAState gAudioDmaState;
static u8 gShortFrameCountdown;               /* frames left before the next short frame */
static u32 gShortFrameSamples;              /* short audio frame, in samples */
static u32 gFrameSamples;              /* audio frame, in samples */
static u32 gMaxFrameSamples;              /* longest audio frame, in samples */
static u32 gMaxAcmdSize;              /* command list length */
static OSIoMesg gSampleDmaMsgs[MAX_SAMPLE_DMAS];
static OSMesgQueue gSampleDmaQueue;      /* sample DMA completions */
static OSMesg gSampleDmaMesgBuf[MAX_SAMPLE_DMAS];
static OSIoMesg gBankDmaMsgs[MAX_BANK_DMAS];
static OSMesgQueue gBankDmaQueue;      /* bank DMA completions */
static OSMesg gBankDmaMesgBuf[MAX_BANK_DMAS];
#endif

/* port: volatile keeps the accesses past the one byte of gBankListsReady, which Clang -O2 drops */
#ifndef NATIVE_PORT
#define BANK_STATE (*(BankState *)&gBankListsReady)
#else
#define BANK_STATE (*(volatile BankState *)&gBankListsReady)
#endif

#include "conker/audio.h"
#include "conker/boot.h"
#include "conker/collision.h"
#include "conker/heap.h"
#include "conker/mp3.h"
#include "conker/sched.h"

/* The synthesis driver (libultra/audio/n_sl.c, n_synthesizer.c). n_libaudio.h declares n_alInit with an
 * ALSynConfig, but this file passes its SynDriverConfig (the same layout, with Conker's bank hooks), so it
 * declares the three functions itself and does not include n_libaudio.h. */
void n_alInit(void *globals, void *config);
void n_alClose(void *globals);
Acmd *n_alAudioFrame(Acmd *cmdList, s32 *cmdLen, s16 *outBuf, s32 outLen);


typedef union {
    struct {
        s16 type;
    } gen;
    struct {
        s16 type;
        AudioInfo *info;
    } done;
    OSScMsg app;
} AudioMsg;

/* One audio frame: its output buffer, its RSP task and the task's completion message. */
struct AudioInfo_s {
    u8 *data;
#if VERSION >= VERSION_US
    u8 *alignedData; /* data, or data + 0x10 when the frame would end on an 8KB boundary */
#endif
    s16 frameSamples;
    OSScTask task;
    AudioMsg msg;
};


/* This file's .data. */
#if VERSION >= VERSION_US
static u8 gAudioThreadStarted = FALSE; /* the audio thread was started */
#endif
static u32 gAudioFrameCount = 0;    /* audio frame count */
static u32 gSampleDmaCount = 0;    /* sample DMAs issued this frame */
static s32 gAcmdListIndex = 0;    /* the command list being built */
static u32 gBankDmaCount = 0;    /* bank DMAs in flight */
/* Effect parameters of the two FX busses: the section count, the delay length, then
   8 values per section (input, output, fbcoef, ffcoef, gain, chorus rate, chorus depth, lowpass). */
static FxParams gAudioFxParams = { {
        { 8, 6712,
          0, 192, 9830, -9830, 0, 0, 0, 0,
          192, 392, 9830, -9830, 11140, 0, 0, 9472,
          880, 2816, 16384, -16384, 4587, 0, 0, 12288,
          1056, 2112, 8192, -8192, 0, 0, 0, 0,
          3520, 6160, 16384, -16384, 4587, 0, 0, 13568,
          3696, 5280, 8192, -8192, 0, 0, 0, 0,
          5280, 5944, 8192, -8192, 0, 0, 0, 0,
          0, 6512, 13000, -13000, 0, 380, 10, 17664 },
#if VERSION == VERSION_DEBUG
        { 1, 2640,
#else
        { 1, 1760,
#endif
          0, 1536, 13108, 0, 29493, 0, 0, 0,
          0, 0, 0, 0, 0, 0, 0, 0,
          0, 0, 0, 0, 0, 0, 0, 0,
          0, 0, 0, 0, 0, 0, 0, 0,
          0, 0, 0, 0, 0, 0, 0, 0,
          0, 0, 0, 0, 0, 0, 0, 0,
          0, 0, 0, 0, 0, 0, 0, 0,
          0, 0, 0, 0, 0, 0, 0, 0 },
} };

/* Sets up the synthesis driver, the DMA and bank caches and starts the audio thread. */
void audio_createAudioMgr(SynDriverConfig *config, OSPri priority, AudioMgrConfig *amConfig) {
    u32 i;
    f32 fsize;

    mp3_initStream(&gAudioHeap);
    config->dma = audio_dmaNew;
    config->outputRate = osAiSetFrequency(amConfig->frequency);
    config->bankFetchNew = audio_bankFetchNew;
    config->bankDecRef = audio_bankDecRef;
    config->bankAddRef = audio_bankAddRef;
    config->bankRelease = audio_bankRelease;

#if VERSION == VERSION_EU
    fsize = (f32)amConfig->framesPerField * config->outputRate / 25.0f; /* 5/6 of US, presumably for PAL's 50 Hz */
#else
    fsize = (f32)amConfig->framesPerField * config->outputRate / 30.0f;
#endif
    gFrameSamples = (s32)fsize;
    if (gFrameSamples < fsize) {
        gFrameSamples++;
    }
    gFrameSamples = ((gFrameSamples / FRAME_SAMPLE_ALIGN) * FRAME_SAMPLE_ALIGN) + FRAME_SAMPLE_ALIGN;
    gShortFrameSamples = gFrameSamples - FRAME_SAMPLE_ALIGN;
    gMaxFrameSamples = gFrameSamples + EXTRA_SAMPLES;
    gShortFrameCountdown = 0;

    {
        FxParams params = gAudioFxParams;

        config->params[0] = params.values[0];
        config->params[1] = params.values[1];
        n_alInit(&gAudioGlobals, config);
    }
    gAudioGlobalsPtr = &gAudioGlobals;

    gAudioDmaBuffers[0].prev = NULL;
    gAudioDmaBuffers[0].next = NULL;
    for (i = 0; i < NUM_DMA_BUFFERS - 1; i++) {
        LIST_LINK(DMABuffer, &gAudioDmaBuffers[i + 1], &gAudioDmaBuffers[i]);
        gAudioDmaBuffers[i].ptr = alHeapAlloc(config->heap, 1, DMA_BUFFER_LENGTH);
    }
    gAudioDmaBuffers[i].ptr = alHeapAlloc(config->heap, 1, DMA_BUFFER_LENGTH);

    bzero(gBankRecords, sizeof(gBankRecords));
    gBankRecords[0].prev = NULL;
    gBankRecords[0].next = NULL;
    for (i = 0; i < NUM_BANK_RECORDS - 1; i++) {
        LIST_LINK(BankRecord, &gBankRecords[i + 1], &gBankRecords[i]);
        gBankRecords[i].buffer = NULL;
    }
    gBankRecords[i].buffer = NULL;

    for (i = 0; i < 2; i++) {
        gAudioMgr.ACMDList[i] = alHeapAlloc(config->heap, 1, amConfig->maxACMDSize * sizeof(Acmd));
    }
    gMaxAcmdSize = amConfig->maxACMDSize;

    for (i = 0; i < 3; i++) {
        gAudioMgr.audioInfo[i] = alHeapAlloc(config->heap, 1, sizeof(AudioInfo));
        gAudioMgr.audioInfo[i]->msg.done.type = OS_SC_DONE_MSG;
        gAudioMgr.audioInfo[i]->msg.done.info = gAudioMgr.audioInfo[i];
        gAudioMgr.audioInfo[i]->data = alHeapAlloc(config->heap, 1, 4 * gMaxFrameSamples);
    }

    osCreateMesgQueue(&gAudioDoneQueue, gAudioDoneMesgBuf, 8);
    osCreateMesgQueue(&gAudioMsgQueue, gAudioMesgBuf, 8);
    osCreateMesgQueue(&gSampleDmaQueue, gSampleDmaMesgBuf, MAX_SAMPLE_DMAS);
    osCreateMesgQueue(&gBankDmaQueue, gBankDmaMesgBuf, MAX_BANK_DMAS);
    osCreateThread(&gAudioThread, 4, audio_threadMain, NULL, gAudioThreadStack + AUDIO_STACK_SIZE / sizeof(u64), priority);
#if VERSION >= VERSION_US
    gAudioThreadStarted = TRUE;
#endif
    osStartThread(&gAudioThread);
}

#if VERSION >= VERSION_US
void audio_stopThread(void) {
    if (gAudioThreadStarted) {
        osStopThread(&gAudioThread);
    }
}
#endif

/* Audio thread: builds and submits an audio frame on every second retrace. */
void audio_threadMain(void *arg) {
    u32 done;
    AudioInfo *lastInfo;
    AudioMsg *msg;
    u32 fieldCount;
    SchedulerClient client;
    s32 firstFrame;

    done = FALSE;
    msg = NULL;
    lastInfo = NULL;
    fieldCount = 0;
    firstFrame = TRUE;
    client.flags = 0;
    sched_addClient(&client, &gAudioMsgQueue);
    while (!done) {
        osRecvMesg(&gAudioMsgQueue, (OSMesg *)&msg, OS_MESG_BLOCK);
#if VERSION >= VERSION_US
        if (gResetPending != 0) {
            msg->gen.type = OS_SC_PRE_NMI_MSG;
        }
#endif
        switch (msg->gen.type) {
            case OS_SC_RETRACE_MSG:
                if (fieldCount >= 2) {
                    fieldCount = 0;
                }
                if (fieldCount == 0 && audio_handleFrame(gAudioMgr.audioInfo[gAudioFrameCount % 3], lastInfo) != 0) {
                    if (!firstFrame) {
                        /* wait for the previous frame's task */
                        osRecvMesg(&gAudioDoneQueue, (OSMesg *)&msg, OS_MESG_BLOCK);
                        lastInfo = msg->done.info;
                    }
                    firstFrame = FALSE;
                }
                fieldCount++;
                break;
            case OS_SC_PRE_NMI_MSG:
                done = TRUE;
                break;
            case QUIT_MSG:
                done = TRUE;
                break;
        }
    }
    n_alClose(&gAudioGlobals);
    while (TRUE) {
        osRecvMesg(&gAudioMsgQueue, (OSMesg *)&msg, OS_MESG_BLOCK);
    }
}

/*
 * Queues the previous frame's samples to the AI, then builds this frame's command
 * list and sends its task to the scheduler. Returns 0 when there was nothing to do.
 */
s32 audio_handleFrame(AudioInfo *info, AudioInfo *lastInfo) {
    s16 *outBuffer;
    Acmd *cmdp;
    s32 cmdLen;
    s32 samplesLeft;
    OSScTask *t;
#if VERSION >= VERSION_US
    u32 end;
#else
    s32 ret = 0;
#endif

    outBuffer = (s16 *)osVirtualToPhysical(info->data);
    audio_clearDma();
    audio_updateBanks();
    samplesLeft = IO_READ(AI_LEN_REG) >> 2;
#if VERSION >= VERSION_US
    if (lastInfo != NULL) {
        osAiSetNextBuffer(lastInfo->alignedData, lastInfo->frameSamples << 2);
    }
#else
    if (lastInfo != NULL) {
        if (osAiGetLength() == 0) {
            starvationCount++;
        }
        ret = osAiSetNextBuffer(lastInfo->data, lastInfo->frameSamples << 2);
    }
    if (ret == -1) {
        interfaceBusyCount++;
        starvationCount--;
    }
#endif
    if (samplesLeft >= 249 && gShortFrameCountdown == 0) {
        /* the AI is running ahead: make a short frame */
        info->frameSamples = gShortFrameSamples;
        gShortFrameCountdown = 2;
    } else {
        info->frameSamples = gFrameSamples;
        if (gShortFrameCountdown != 0) {
            gShortFrameCountdown--;
        }
    }
#if VERSION >= VERSION_US
    end = (u32)outBuffer + (info->frameSamples << 2);
    if ((end & 0x1FFF) == 0) {
        outBuffer += 8;
        info->alignedData = info->data + 0x10;
    } else {
        info->alignedData = info->data;
    }
#endif
    cmdp = n_alAudioFrame(gAudioMgr.ACMDList[gAcmdListIndex], &cmdLen, outBuffer, info->frameSamples);
    if (cmdLen == 0) {
        return 0;
    }
    t = &info->task;
    t->next = NULL;
    t->msgQ = &gAudioDoneQueue;
    t->msg = &info->msg;
    t->flags = OS_SC_NEEDS_RSP;
    t->framebuffer = NULL;
    t->list.t.data_ptr = (u64 *)gAudioMgr.ACMDList[gAcmdListIndex];
    t->list.t.data_size = (cmdp - gAudioMgr.ACMDList[gAcmdListIndex]) * sizeof(Acmd);
    t->list.t.type = M_AUDTASK;
    t->list.t.ucode_boot = (u64 *)rspbootTextStart;
    t->list.t.ucode_boot_size = (s32)rspbootTextEnd - (s32)rspbootTextStart;
    t->list.t.flags = 0;
    t->list.t.ucode = (u64 *)((u8 *)rspbootTextStart + 0xD0); /* aspMain text follows rspboot */
    t->list.t.ucode_data = (u64 *)gAudioUcodeData;
    t->list.t.ucode_data_size = SP_UCODE_DATA_SIZE;
    t->list.t.yield_data_ptr = NULL;
    t->list.t.yield_data_size = OS_YIELD_AUDIO_SIZE;
    osWritebackDCacheAll();
#if VERSION >= VERSION_US
    osSendMesg(&gSchedAudioTaskQueue, t, OS_MESG_BLOCK);
#else
    if (osSendMesg(&gSchedAudioTaskQueue, t, OS_MESG_NOBLOCK) == -1) {
        messageNotServicedCount++;
        osSendMesg(&gSchedAudioTaskQueue, t, OS_MESG_BLOCK);
    }
#endif
    gAcmdListIndex ^= 1;
    return 1;
}

/* ALDMAproc: returns the physical address of ROM sample data, DMAing it into a cache buffer if needed. */
s32 audio_dmaSample(s32 addr, s32 len, void *state) {
    u8 *foundBuffer;
    s32 delta;
    s32 addrEnd;
    DMABuffer *dmaPtr;
    DMABuffer *lastDmaPtr;
    s32 buffEnd;

    dmaPtr = gAudioDmaState.firstUsed;
    lastDmaPtr = NULL;
    addrEnd = addr + len;
    while (dmaPtr != NULL) {
        buffEnd = dmaPtr->startAddr + DMA_BUFFER_LENGTH;
        if (dmaPtr->startAddr > addr) {
            break; /* the list is sorted, so no later buffer holds it */
        }
        if (addrEnd <= buffEnd) {
            dmaPtr->lastFrame = gAudioFrameCount;
            return osVirtualToPhysical(dmaPtr->ptr + addr - dmaPtr->startAddr);
        }
        lastDmaPtr = dmaPtr;
        dmaPtr = dmaPtr->next;
    }

    dmaPtr = gAudioDmaState.firstFree;
#if VERSION >= VERSION_US
    if (dmaPtr == NULL || gSampleDmaCount >= MAX_SAMPLE_DMAS) {
        return 0;
    }
#else
    if (dmaPtr == NULL) {
        /* as the SDK's audio manager: a bogus pointer is better than nothing */
        return osVirtualToPhysical(gAudioDmaState.firstUsed);
    }
#endif
    gAudioDmaState.firstFree = dmaPtr->next;
    LIST_UNLINK(DMABuffer, dmaPtr);
    if (lastDmaPtr != NULL) {
        LIST_LINK(DMABuffer, dmaPtr, lastDmaPtr);
    } else if (gAudioDmaState.firstUsed != NULL) {
        lastDmaPtr = gAudioDmaState.firstUsed;
        gAudioDmaState.firstUsed = dmaPtr;
        dmaPtr->next = lastDmaPtr;
        dmaPtr->prev = NULL;
        lastDmaPtr->prev = dmaPtr;
    } else {
        gAudioDmaState.firstUsed = dmaPtr;
        dmaPtr->next = NULL;
        dmaPtr->prev = NULL;
    }
    foundBuffer = dmaPtr->ptr;
    delta = addr & 1;
    addr -= delta;
    dmaPtr->startAddr = addr;
    dmaPtr->lastFrame = gAudioFrameCount;
    osPiStartDma(&gSampleDmaMsgs[gSampleDmaCount++], OS_MESG_PRI_HIGH, OS_READ, addr, foundBuffer, DMA_BUFFER_LENGTH,
                 &gSampleDmaQueue);
    return osVirtualToPhysical(foundBuffer) + delta;
}

/* ALDMANew */
ALDMAproc audio_dmaNew(void *state) {
    if (!gAudioDmaState.initialized) {
        gAudioDmaState.firstUsed = NULL;
        gAudioDmaState.firstFree = gAudioDmaBuffers;
        gAudioDmaState.initialized = TRUE;
    }
#if VERSION >= VERSION_US
    *(void **)state = NULL;
#else
    *(void **)state = &gAudioDmaState; /* as the SDK's __amDmaNew */
#endif
    return audio_dmaSample;
}

/* Collects this frame's sample DMAs and frees cache buffers unused for two frames. */
void audio_clearDma(void) {
    u32 i;
    OSMesg iomsg;
    DMABuffer *dmaPtr;
    DMABuffer *nextPtr;

    iomsg = NULL;
    for (i = 0; i < gSampleDmaCount; i++) {
        if (osRecvMesg(&gSampleDmaQueue, &iomsg, OS_MESG_NOBLOCK) == -1) {
#if VERSION >= VERSION_US
            osRecvMesg(&gSampleDmaQueue, &iomsg, OS_MESG_BLOCK);
#else
            PRINTF("Dma not done\n");
#endif
        }
    }
    dmaPtr = gAudioDmaState.firstUsed;
    while (dmaPtr != NULL) {
        nextPtr = dmaPtr->next;
        if (dmaPtr->lastFrame + 1 < gAudioFrameCount) {
            if (gAudioDmaState.firstUsed == dmaPtr) {
                gAudioDmaState.firstUsed = nextPtr;
            }
            LIST_UNLINK(DMABuffer, dmaPtr);
            if (gAudioDmaState.firstFree != NULL) {
                LIST_LINK(DMABuffer, dmaPtr, gAudioDmaState.firstFree);
            } else {
                gAudioDmaState.firstFree = dmaPtr;
                dmaPtr->next = NULL;
                dmaPtr->prev = NULL;
            }
        }
        dmaPtr = nextPtr;
    }
    gSampleDmaCount = 0;
    gAudioFrameCount++;
}

/* Drops a reference to a loaded bank. */
void audio_bankDecRef(BankRecord *record) {
    if (((u32)record & 1) == 0) {
        record->refCount--;
    }
}

/*
 * Drops a reference to a loaded bank and releases it when none are left. Debug releases an unreferenced
 * bank at once: it restores the owner slot, frees the buffer's tag and moves the record to the free list.
 */
void audio_bankRelease(BankRecord *record) {
#if VERSION >= VERSION_US
    if (((u32)record & 1) == 0) {
        record->refCount--;
        if (record->refCount == 0) {
            audio_retireBank(record);
        }
    }
#else
    if ((((u32)record & 1) == 0) && (record->refCount == 0)) {
        u32 *ownerSlot = record->ownerSlot;
        struct BankRecord *next;

        *ownerSlot = record->romRef;
        next = record->next;
        heap_setTag(record->buffer, 4);
        record->refCount = 0;
        record->state = 0;
        record->buffer = NULL;
        record->ownerSlot = NULL;
        if (record == BANK_STATE.loadedList) {
            BANK_STATE.loadedList = next;
        }
        LIST_UNLINK(BankRecord, record);
        if (BANK_STATE.freeList != NULL) {
            LIST_LINK(BankRecord, record, BANK_STATE.freeList);
        } else {
            gFreeBanks = record;
            record->next = NULL;
            record->prev = NULL;
        }
    }
#endif
}

/* Takes a reference to a loaded bank. */
void audio_bankAddRef(BankRecord *record) {
    if (((u32)record & 1) == 0) {
        if (record->state == 1) {
            if (record->mode == 1) {
                record->refCount++;
            }
            record->state = 2;
            return;
        }
        record->refCount++;
    }
}

#if VERSION >= VERSION_US
/* Restores the bank's owner slot and moves its record to the release list. */
void audio_retireBank(BankRecord *record) {
    if ((u32)record & 1) {
        gDebugStatusCode = 0x0F000004;
        debug_fatalTrap();
    } else {
        u32 *ownerSlot = record->ownerSlot;

        *ownerSlot = record->romRef;
        if (record == BANK_STATE.loadedList) {
            gLoadedBanks = record->next;
        }
        LIST_UNLINK(BankRecord, record);
        if (BANK_STATE.releaseList != NULL) {
            LIST_LINK(BankRecord, record, BANK_STATE.releaseList);
        } else {
            gReleaseBanks = record;
            record->next = NULL;
            record->prev = NULL;
        }
    }
}
#endif

/*
 * Bank fetch: returns the loaded bank for an owner slot, or NULL while it is not
 * loaded yet, starting its DMA (and pointing the slot at its record) on first use.
 */
void *audio_fetchBank(u32 *slot, s32 mode) {
    BankRecord *record;
    BankRecord *reuse;
    s32 size;
    s32 alignedSize;
    BankRecord *unused; // matching: IDO -g3 gives every local a stack slot; this one shifts the rest
    u32 value;
    u32 *ownerSlot;

    reuse = NULL;
    value = *slot;
    if (value & 1) {
        if (mode == 0) {
            size = (value & 0xFF) + 1;
        } else {
            size = (value & 0xFF & ~1) << 6;
        }
        record = BANK_STATE.freeList;
        if (record == NULL) {
            /* no free record: evict an unreferenced, claimed raw bank */
            record = BANK_STATE.loadedList;
            while (record != NULL) {
#if VERSION >= VERSION_US
                if (record->refCount == 0 && record->mode == 0 && record->state == 2) {
#else
                if (record->refCount == 0) {
#endif
                    reuse = record;
                }
                record = record->next;
            }
            record = reuse;
            /* port: with no record a replay stops by name (question 49); free play returns NULL, as the N64 does */
#ifdef NATIVE_PORT
            if (record == NULL) {
                extern void port_bankExhausted(u32 romRef);

                port_bankExhausted(value);
            }
#endif
            if (reuse != NULL) {
                ownerSlot = reuse->ownerSlot;
                *ownerSlot = reuse->romRef;
                heap_setTag(reuse->buffer, 4);
                reuse->buffer = NULL;
                reuse->ownerSlot = NULL;
                if (reuse == BANK_STATE.loadedList) {
                    gLoadedBanks = reuse->next;
                }
                LIST_UNLINK(BankRecord, reuse);
            }
        } else {
            BANK_STATE.freeList = record->next;
            LIST_UNLINK(BankRecord, record);
        }
        if (record != NULL) {
            record->next = NULL;
            record->prev = NULL;
            if (BANK_STATE.pendingList != NULL) {
                LIST_LINK(BankRecord, record, BANK_STATE.pendingList);
            } else {
                BANK_STATE.pendingList = record;
#if VERSION >= VERSION_US
                record->next = NULL;
                record->prev = NULL;
#endif
            }
            record->romRef = value;
            record->refCount = 0;
            record->mode = mode;
            record->ownerSlot = slot;
            record->state = 0;
            if (gBankDmaCount < MAX_BANK_DMAS) {
                alignedSize = (size + 0xF) & ~0xF;
                record->buffer = allocate_memory(alignedSize, 0xFF, 2, 0);
                bzero(record->buffer, alignedSize);
            } else {
                record->buffer = NULL;
            }
            if (record->buffer != NULL) {
                osWritebackDCache(record->buffer, alignedSize);
#if VERSION >= VERSION_US
                osInvalDCache(record->buffer, alignedSize);
#endif
                osPiStartDma(&gBankDmaMsgs[gBankDmaCount++], OS_MESG_PRI_HIGH, OS_READ, (value >> 5) & ~7,
                             record->buffer, alignedSize, &gBankDmaQueue);
                *slot = (u32)record;
            }
        }
        return NULL;
    }
    *slot = value;
    record = (BankRecord *)value;
    if (record->state != 0) {
        if (mode == 1) {
            if (record->state == 1) {
                record->state = 2;
            } else {
                record->refCount++;
            }
        }
        return record->buffer;
    }
    return NULL;
}

/* Returns the bank fetch callback, initialising the bank records on first use. */
BankFetchProc audio_bankFetchNew(void) {
    if (!BANK_STATE.initialized) {
        BANK_STATE.loadedList = NULL;
        BANK_STATE.freeList = gBankRecords;
        BANK_STATE.pendingList = NULL;
#if VERSION >= VERSION_US
        BANK_STATE.releaseList = NULL;
#endif
        BANK_STATE.initialized = TRUE;
    }
    return audio_fetchBank;
}

/*
 * Moves banks whose DMA has finished to the loaded list (relocating instrument
 * sound pointers), then frees the buffers of released banks.
 */
void audio_updateBanks(void) {
    u32 i;
    u32 sound;
    s32 found;
    s32 received;
    OSIoMesg *message;
#if VERSION >= VERSION_US
    BankRecord *record;
    BankRecord *next;
#endif
    AudioInstrument *instrument;
#if VERSION >= VERSION_US
    AudioWaveState *wave;
    s32 busy;
#endif

    received = 0;
    message = NULL;
    for (i = 0; i < gBankDmaCount; i++) {
        if (osRecvMesg(&gBankDmaQueue, (OSMesg *)&message, OS_MESG_NOBLOCK) != -1) {
#if VERSION <= VERSION_DEBUG /* only this loop uses it in debug */
            BankRecord *record;
#endif

            record = BANK_STATE.pendingList;
            received++;
            found = FALSE;
            while (record != NULL && !found) {
                if (record->buffer == message->dramAddr) {
                    if (record == BANK_STATE.pendingList) {
                        BANK_STATE.pendingList = record->next;
                    }
                    LIST_UNLINK(BankRecord, record);
                    record->next = NULL;
                    record->prev = NULL;
                    if (BANK_STATE.loadedList != NULL) {
                        LIST_LINK(BankRecord, record, BANK_STATE.loadedList);
                    } else {
                        BANK_STATE.loadedList = record;
#if VERSION >= VERSION_US
                        record->next = NULL;
                        record->prev = NULL;
#endif
                    }
                    if (record->mode == 1) {
                        instrument = record->buffer;
                        for (sound = 0; sound < instrument->soundCount; sound++) {
                            /* port: relocate each sound slot within the ROM-sized DMA buffer */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                            instrument->soundArray[sound] += (u32)(size_t)record->buffer;
#else
                            instrument->sounds[sound] =
                                (AudioBankSound *)((u32)instrument->sounds[sound] + (u32)record->buffer);
#endif
                        }
                    }
                    record->state = 1;
                    record->refCount++;
                    found = TRUE;
                } else {
                    record = record->next;
                }
            }
        }
    }
    gBankDmaCount -= received;

#if VERSION >= VERSION_US
    record = BANK_STATE.releaseList;
    if (record != NULL) {
        do {
            busy = FALSE;
            next = record->next;
            if (record->mode == 1) {
                AudioInstrument *instrument = record->buffer;

                for (sound = 0; sound < instrument->soundCount; sound++) {
                    /* port: follow the four-byte sound and wavetable slots before testing the in-use byte */
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7) */
                    ALSound *bankSound = (ALSound *)(size_t)instrument->soundArray[sound];
                    wave = (AudioWaveState *)(size_t)bankSound->wavetable;
#else
                    wave = instrument->sounds[sound]->wave;
#endif
                    if (wave->fieldA != 0) {
                        wave->fieldA = 0;
                        busy = TRUE;
                    }
                }
            }
            if (!busy) {
                record->refCount = 0;
                record->state = 0;
                heap_free(record->buffer);
                record->ownerSlot = NULL;
                if (record == BANK_STATE.releaseList) {
                    BANK_STATE.releaseList = next;
                }
                LIST_UNLINK(BankRecord, record);
                if (BANK_STATE.freeList != NULL) {
                    BankRecord *ln = record;
                    BankRecord *to = BANK_STATE.freeList;

                    ln->next = to->next;
                    ln->prev = to;
                    if (to->next != NULL) {
                        to->next->prev = record;
                    }
                    to->next = record;
                    record = next;
                    continue; // matching: IDO gives the other branch its own copy of the loop test
                } else {
                    BANK_STATE.freeList = record;
                    record->next = NULL;
                    record->prev = NULL;
                }
            }
            record = next;
        } while (next != NULL);
    }
#endif
    if (gReleaseRawBanksPending != 0) {
        audio_releaseRawBanks();
        gReleaseRawBanksPending = 0;
    }
}

/* Moves every unreferenced raw bank from the loaded list to the release list. */
void audio_releaseRawBanks(void) {
    BankRecord *record;
    BankRecord *next;
    u32 *ownerSlot;

    record = BANK_STATE.loadedList;
    if (record != NULL) {
        do {
            next = record->next;
            if (record->refCount == 0 && record->mode == 0) {
                ownerSlot = record->ownerSlot;
                *ownerSlot = record->romRef;
#if VERSION == VERSION_DEBUG
                heap_setTag(record->buffer, 4);
                record->buffer = NULL;
#endif
                record->ownerSlot = NULL;
                if (record == BANK_STATE.loadedList) {
                    BANK_STATE.loadedList = next;
                }
                LIST_UNLINK(BankRecord, record);
#if VERSION >= VERSION_US
                if (BANK_STATE.releaseList != NULL) {
                    LIST_LINK(BankRecord, record, BANK_STATE.releaseList);
                } else {
                    BANK_STATE.releaseList = record;
                    record->next = NULL;
                    record->prev = NULL;
                }
#else
                /* debug frees the buffer at once and returns the record to the free list */
                if (BANK_STATE.freeList != NULL) {
                    LIST_LINK(BankRecord, record, BANK_STATE.freeList);
                } else {
                    BANK_STATE.freeList = record;
                    record->next = NULL;
                    record->prev = NULL;
                }
#endif
            }
            record = next;
        } while (next != NULL);
    }
}
