#include <ultra64.h>

#include "version.h"

/* This file's .bss, defined before the headers declare the globals: IDO lays out .bss in the order it first
 * sees each name. It starts the .bss of the program (0x8002D4B0..0x80043B40, which boot_entry clears). */
u64 gIdleThreadStack[0x400 / sizeof(u64)];  // idle thread stack
#if VERSION != VERSION_DEBUG /* debug: at the end of the .bss */
u64 gMainThreadStack[0x3C00 / sizeof(u64)]; // main thread stack, with gMainThreadStackTop (the debugger checks all 0x4000 bytes)
u64 gMainThreadStackTop[0x400 / sizeof(u64)];  // the top of the main thread stack; the boot code starts with sp here
#endif
static OSThread gIdleThread;           // idle thread
static u8 D_80031A60[0x80];           // not referenced
OSThread gMainThread;                  // main thread
static u8 gPageFaultStack[0xE88];          // not referenced in C: init/Boot/Paging/pagefault.s runs on the stack below gPageFaultStackTop
u32 gPageFaultStackTop[6];                    // [0]: the stack pointer that init/Boot/Paging/pagefault.s saves before it switches stacks
#if VERSION == VERSION_DEBUG
static u8 gChunk0OffsetsBuf[0x860];          // size from debug's .bss layout: gPageDmaBufferStorage starts 0x860 after it (the ROM builds byte-identical)
#else
/* port: the 0x800-byte read at ALIGN16 of this buffer fits only if it is 16-aligned, as on the N64; Clang aligns it to 4 */
#ifndef NATIVE_PORT
static u8 gChunk0OffsetsBuf[0x800];          // chunk0 offset table (16-byte aligned through gChunk0Offsets)
#else
static u8 gChunk0OffsetsBuf[0x800] __attribute__((aligned(16)));
#endif
#endif
static u8 gPageDmaBufferStorage[0xDB8];          // buffer for init/Boot/Paging/pagefault.s (16-byte aligned through gPageDmaBuffer)
u8 gPageInflateWork[0x1410];                // init/Boot/Paging/pagefault.s: work area of the decompressor
u8 *gPageDmaBuffer;                       // gPageDmaBufferStorage, aligned to 16 bytes
s32 *gChunk0Offsets;                      // chunk0 offsets (gChunk0OffsetsBuf, aligned to 16 bytes)
#if VERSION == VERSION_DEBUG
u64 gMainThreadStack[0x3C00 / sizeof(u64)]; // main thread stack, with gMainThreadStackTop
u64 gMainThreadStackTop[0x400 / sizeof(u64)];  // the top of the main thread stack
#endif

#include "conker/boot.h"
#include "conker/heap.h"
#include "conker/level.h"
#include "conker/music.h"
#include "conker/os.h"
#include "conker/rom.h"
#include "conker/sched.h"
#include "macros.h"

/* ROM range of the compressed game code (game/Prop/PropMover/propmover.c reads it). */
/* port: in a 64-bit build an address in a 32-bit word is not a link-time constant. port_fillBootMain writes these
   addresses at start-up, before any game code runs (phase 6, question 6) */
#ifdef NATIVE_PORT
RomFile gRomFiles[2] = {
    { 0, 0 },
};
void port_fillBootMain(void);
void port_fillBootMain(void) {
    gRomFiles[0].start = (s32)&game_us_rzip_ROM_START;
    gRomFiles[0].end = (s32)&debugger_us_ROM_START;
}
#else
RomFile gRomFiles[2] = {
    { (s32)&game_us_rzip_ROM_START, (s32)&debugger_us_ROM_START },
};
#endif
#if VERSION != VERSION_DEBUG /* debug has no pre-NMI thread (init/Sched/SchedInit/schedinit.c), which reads them */
u8 gPageFaultsDisabled = 0;
u8 gPadInitDone = 0;
#endif
#if VERSION == VERSION_EU
u8 gContReadDone = 1; // US defines it in game/Cont/PadRead/padread.c
#endif
#if VERSION >= VERSION_US
u16 *gFramebuffers[2] = { NULL, NULL }; // the two framebuffers (debug defines them in game/Game/LevelChange/levelchange.c)
#endif
#if VERSION == VERSION_EU
s8 D_eu_8002AE24 = FALSE; // set by sched_finishGfxTask after each swap; sched_preNmiThread reads it
#endif

/** Boot entry: clear BSS, set up the CPU/FPU and start the idle thread (boot_idleThread). */
void boot_entry(void) {
    /* port: the host's loader clears the .bss; on the host it is not one range up to gPageSlots */
#ifndef NATIVE_PORT
    bzero(&gIdleThreadStack, (s32)gPageSlots - (s32)&gIdleThreadStack); // clear BSS
#endif
#if VERSION == VERSION_DEBUG
    func_100038E0(); // init/Boot/HardwareCheck/hardwarecheck.c
#endif
    boot_invalidateTlbEntries(1, 31);
    osInitialize();
    __osSetSR(__osGetSR() | SR_CU1 | SR_FR);
    __osSetFpcCsr(FPCSR_FS);
    osCreateThread(&gIdleThread, 1, boot_idleThread, NULL, &gIdleThreadStack[0x80], 5);
    osStartThread(&gIdleThread);
}

/** Idle thread: start the main thread (boot_mainThread), then drop to priority 0 and spin. */
void boot_idleThread(void *arg) {
    rom_init(); // create message queues
    osCreateThread(&gMainThread, 3, boot_mainThread, arg, &gMainThreadStackTop[0x80], 10);
#if VERSION == VERSION_US
    if ((gResetPending == 0) && (D_80000310 == 6105)) { // osCicId: CIC-NUS-6105
#else
    if (D_80000310 == 6105) { // osCicId: CIC-NUS-6105
#endif
        osStartThread(&gMainThread);
    }
    osSetThreadPri(&gIdleThread, OS_PRIORITY_IDLE);
    for (;;) {
    }
}

/**
 * Main thread: clear the heap, set up framebuffers and the VI manager, load and decompress the
 * boot data from ROM, load the chunk0 offset table, then hand over to the game.
 */
void boot_mainThread(void *arg) {
    u32 size; // compressed size, later the offset-table entry count
#if VERSION == VERSION_EU
    s32 pad[2]; // matching: EU's frame has 8 more bytes, between compressedRomAddr and size
#endif
#if VERSION >= VERSION_US
    u32 blockCount;
#endif
    s32 compressedRomAddr;
    void *compressed;
#if VERSION == VERSION_DEBUG
    u32 blockCount; // declared after compressed in debug: its frame has compressedRomAddr and compressed 4 bytes higher
#endif
    s32 romBase;
    s32 clearSize;
    s32 i;
#if VERSION >= VERSION_US
    u32 framebufferSize;
#endif

#if VERSION == VERSION_EU
    if (D_8000030C != 0) { // osResetType: warm reset; start the VI (black, in the PAL mode) before the pre-NMI thread
        osCreateMesgQueue(&gSchedInterruptQueue, gSchedInterruptMsgs, 8);
        osCreateViManager(OS_PRIORITY_VIMGR);
        osViSetMode(&gViModePal);
        osViBlack(TRUE);
        osViSetEvent(&gSchedInterruptQueue, 0, 1);
    }
#endif
#if VERSION >= VERSION_US
    sched_startPreNmiThread();
#endif
    clearSize = 0x80400000 - (s32)gPageSlots;
    if (D_8000030C == 0) { // osResetType: cold reset
        bzero(gPageSlots, clearSize);
    } else {
        bzero(D_800E9D10, 0x80400000 - (s32)D_800E9D10);
    }
    osInvalICache(gPageSlots, clearSize);
    osInvalDCache(gPageSlots, clearSize);
    heap_clearExpansionPak();
    heap_initMemoryLayout();
    heap_init();
    boot_initInflateFixedTables();
#if VERSION >= VERSION_US
    framebufferSize = 0x1ECC0;
    gFramebuffers[0] = heap_alloc(framebufferSize, 0xFF, 3, 1, 0);
    gFramebuffers[1] = heap_alloc(framebufferSize, 0xFF, 3, 1, 0);
#endif
#if VERSION == VERSION_EU
    if (D_8000030C == 0) { // osResetType: cold reset (in US, sched_init creates the queue and sets the VI event)
        osCreateMesgQueue(&gSchedInterruptQueue, gSchedInterruptMsgs, 8);
        osCreateViManager(OS_PRIORITY_VIMGR);
        osViSetMode(&gViModePal);
        osViBlack(TRUE);
        osViSetEvent(&gSchedInterruptQueue, 0, 1);
    }
#elif VERSION == VERSION_US
    osCreateViManager(OS_PRIORITY_VIMGR);
#endif

    romBase = (s32)&game_us_rzip_ROM_START;
    /* port: the host links the game segment's .data, so the ROM's copy is not unpacked over it; only the objects
       that the host does not link are taken from it. The heap block is still allocated, read and freed. */
#ifndef NATIVE_PORT
    rom_read(romBase, gLevelAssetLists, 16, 1);
    compressedRomAddr = (s32)gLevelAssetLists[0] + romBase; // the segment header, not yet a list pointer
    size = (u32)&debugger_us_ROM_START - compressedRomAddr;
    compressed = allocate_memory(size, 1, 2, 0);
    rom_read(compressedRomAddr, compressed, size, 1);
    boot_decompress(compressed, gLevelAssetLists, gDecompressWork);
    heap_free(compressed);
#else
    {
        static u8 header[16] __attribute__((aligned(16)));
        rom_read(romBase, header, 16, 1);
        compressedRomAddr = (s32)((u32)header[0] << 24 | (u32)header[1] << 16 | (u32)header[2] << 8 | header[3]) + romBase;
        size = (u32)&debugger_us_ROM_START - compressedRomAddr;
        compressed = allocate_memory(size, 1, 2, 0);
        rom_read(compressedRomAddr, compressed, size, 1);
        {
            extern unsigned port_loadGameData(void *compressed); /* port/src/data/romdata.c */
            port_loadGameData(compressed); /* the ROM data objects of this segment, at their N64 addresses */
        }
        heap_free(compressed);
    }
#endif

    gPageDmaBuffer = (u8 *)ALIGN16(&gPageDmaBufferStorage);
    blockCount = ((u32)&D_151FA130 - (u32)&music_init + 0xFFF) >> 12;
    gChunk0Offsets = (s32 *)ALIGN16(&gChunk0OffsetsBuf);
    size = blockCount + 1;
    // matching: 16-byte round-up written as (x + 0xF | 0xF) ^ 0xF; `& ~0xF` or `* 4` change the code
    rom_read(romBase + 4, gChunk0Offsets, ((((blockCount + 2) << 2) + 0xF) | 0xF) ^ 0xF, 1);
    for (i = 0; i < size; i++) {
        gChunk0Offsets[i] = (gChunk0Offsets[i] ^ 0x8039CCCA) + romBase;
    }
#if VERSION == VERSION_DEBUG
    boot_allocPagePool();
#else
    gPagePool = 0;
    boot_initPaging(0xEB);
#endif
    boot_clearPageSlots();
    boot_resetPageBitmap();
    boot_runGame();
}

/* Zeroes the 0xFE0-byte block at gPageSlots, one word at a time. */
void boot_clearPageSlots(void) {
    // matching: the four zero terms and the if (1) block steer IDO's allocator to a1/a0
    // (plain loop is byte-identical but uses v0/v1); no idiomatic form found
    s32 zero0 = 0;
    s32 zero1 = 0;
#if VERSION == VERSION_DEBUG
    s32 size = 0x10A0;
#else
    s32 size = 0xFE0;
#endif
    s32 zero2;
    s32 zero3;
    s32 *p = gPageSlots;

    if (1) {
        zero2 = 0;
        zero3 = 0;
        do {
            *p++ = 0;
        } while ((u32)p < (u32)gPageSlots + size + zero0 + zero1 + zero2 + zero3);
    }
}

/* With interrupts disabled: clears gPageSlots and invalidates the I-cache from
 * D_1002AAD0 up to the end of 4MB RDRAM. */
void boot_resetPaging(void) {
    u32 saveMask = __osDisableInt();
    boot_invalidateTlbEntries(2, 31);
    boot_clearPageSlots();
    boot_resetPageBitmap();
    osInvalICache(&D_1002AAD0, 0x80400000 - (u32)&D_1002AAD0);
    __osRestoreInt(saveMask);
}

/* Stops thread gMainThread. */
void boot_stopMainThread(void) {
    osStopThread(&gMainThread);
}

#if VERSION >= VERSION_US
/* With interrupts disabled: releases the gPagePool and gPageFreeBitmap blocks (as KSEG0
 * pointers) through heap_free, then hands arg0 to boot_initPaging and clears gPageSlots. */
void boot_reinitPaging(s32 arg0) {
    u32 saveMask = __osDisableInt();
    boot_invalidateTlbEntries(2, 31);

    if (gPagePool) {
        heap_free((void *)(gPagePool | 0x80000000));
    }
    if (gPageFreeBitmap) {
        heap_free((void *)(gPageFreeBitmap | 0x80000000));
    }
    boot_initPaging(arg0);
    boot_clearPageSlots();
    boot_resetPageBitmap();
    __osRestoreInt(saveMask);
}
#endif
