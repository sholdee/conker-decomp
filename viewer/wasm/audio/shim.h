/*
 * Shared declarations of the WebAssembly build of the game's audio code (see docs/formats/audio-engine.md).
 *
 * The decompiled C in conker/src is compiled unchanged. Everything in viewer/wasm/audio/ is the thin layer
 * around it: the libultra and game functions it calls (platform.c, game.c), the typed byte-swap of the
 * big-endian ROM structures (swap.c), the RSP task runner (task.c) and the exported API (engine.c).
 */
#ifndef CONKER_AUDIO_SHIM_H
#define CONKER_AUDIO_SHIM_H

#include <ultra64.h>
#include <n_libaudio.h>

/* ---- memory map ------------------------------------------------------------------------------------
 * The linear memory is linked at 0x80000000 (wasm-ld --global-base), so every pointer in the C is a KSEG0
 * address of an 8 MB RDRAM, as on the console. Rare's loader tells a loaded structure from a ROM reference
 * by `(ptr & 0xFF000003) == 0x80000000`: those tests work unmodified. */
#define RDRAM_BASE 0x80000000u
#define RDRAM_SIZE 0x00800000u
#define PHYS(p) ((u32)(p) & 0x1FFFFFFFu)

/* ---- host imports (JavaScript) --------------------------------------------------------------------- */
#define HOST(name) __attribute__((import_module("env"), import_name(name)))
/* Copies `len` ROM bytes at ROM offset `romAddr` to `dst`. Bytes outside the ROM read as 0. */
HOST("rom_read") void host_romRead(u32 romAddr, void *dst, u32 len);
/* rom_findPath(NULL, 2, bank, index): the ROM offset of a file. The host maps bank 0x17 to the version's
 * audio bank. */
HOST("rom_find") u32 host_romFind(s32 bank, s32 index);
/* rom_getPathSize(2, bank, index): the unpacked size of a file. */
HOST("rom_size") u32 host_romSize(s32 bank, s32 index);
/* rom_loadPathInto(dst, max, 2, bank, index): unpacks a file to `dst`. Returns the size. */
HOST("rom_load") u32 host_romLoad(s32 bank, s32 index, void *dst, u32 max);
/* A condition the game treats as fatal (debug trap), or one this build cannot continue from. Throws. */
HOST("trap") void host_trap(u32 code, u32 arg);

enum {
  TRAP_DEBUG = 1,        /* boot_debugTrap / debug_fatalTrap; arg = gDebugStatusCode */
  TRAP_RECV_BLOCK = 2,   /* osRecvMesg(OS_MESG_BLOCK) on an empty queue: would wait for another thread */
  TRAP_SEND_BLOCK = 3,   /* osSendMesg(OS_MESG_BLOCK) on a full queue */
  TRAP_HEAP = 4,         /* the game heap arena is corrupt (arg = pointer) */
  TRAP_SWAP = 5,         /* a ROM structure does not fit its typed description (arg = offset) */
  TRAP_RSP = 6,          /* the audio task did not finish (arg = SP_STATUS) */
  TRAP_UNSUPPORTED = 7,  /* a call this build does not model (arg = id) */
};

/* ---- swap.c: typed byte-swap of ROM structures ----------------------------------------------------- */
void swap_bankFile(void *file, u32 size);
/* An instrument as audio_fetchBank loads it in mode 1: the ALInstrument and everything it points to. */
void swap_instrumentBlob(void *blob, u32 size);
/* A sound as audio_fetchBank loads it in mode 0: the ALSound and everything it points to. */
void swap_soundBlob(void *blob, u32 size);
void swap_seqFile(void *file, u32 size);
void swap_cseqHeader(void *seq, u32 size);
/* Swaps `count` 32-bit words in place (the Acmd list at the task boundary). */
void swap_words(void *p, u32 count);
/* Swaps `count` 16-bit values in place (coefficient tables at the task boundary). */
void swap_halves(void *p, u32 count);
/* Log of the last swap_* call: (offset, width, count) triples, for tests. */
extern u32 gSwapLog[];
extern u32 gSwapLogCount;

/* ---- platform.c ------------------------------------------------------------------------------------ */
u32 platform_ioRead(u32 addr);
void platform_frameStart(void);
extern u32 osViClock;
extern s16 gAiOut[];         /* the buffer last queued to the AI, host order, interleaved L R */
extern s32 gAiOutSamples;    /* its length in sample pairs (0: nothing queued since platform_frameStart) */
extern u32 gAiDropped;       /* buffers the AI model had no room for */
extern f64 gAiFieldsPerSecond;

/* ---- game.c ---------------------------------------------------------------------------------------- */
void game_frameStart(void);
u32 game_heapUsed(void);
extern u8 gUcodeImage[];     /* rspboot text (0xD0 bytes), then the audio microcode text */

/* ---- task.c ---------------------------------------------------------------------------------------- */
/* Runs one audio task on the RSP, as the scheduler thread does with osSpTaskLoad and osSpTaskStartGo. */
void task_run(OSTask *task);
extern u32 gTaskInstructions; /* RSP instructions of the last task */
extern u32 gTaskCommands;     /* Acmd count of the last task */
extern u8 *gTaskListCopy;     /* optional: where to copy each task's command list (host order) */
extern u32 gTaskListCopyMax;
extern u32 gTaskListCopyLen;  /* bytes copied for the last task */

/* ---- unit wrappers (they see the statics of the file they include) ---------------------------------- */
s32 audiomgr_threadStep(void);
s32 audiomgr_pendingBankMode(void *buffer);
N_ALCSPlayer *seqplayer_get(s32 player);
s32 seqplayer_count(void);
u32 seqplayer_seqLength(s32 sequence);

#endif
