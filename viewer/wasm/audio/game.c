/*
 * The game functions and variables that the audio code uses and that live outside it: the general heap,
 * the ROM table reads, the scheduler's task queue, the debug traps, the MP3 player's hooks and the
 * microcode image. Each one is the smallest stand-in that keeps the audio code's behavior.
 */
#include "shim.h"
#include "conker/audio.h"
#include "conker/boot.h"
#include "conker/collision.h"
#include "conker/heap.h"
#include "conker/mp3.h"
#include "conker/rom.h"
#include "conker/sched.h"

/* ---- memory that the linker script provides on the console ---------------------------------------- */

/* The audio heap's memory (src: init/Audio/SeqPlayer/seqplayer.c:audio_init, alHeapInit). */
u8 gAudioHeapMemory[0x3E000] __attribute__((aligned(16)));

/* rspboot (0xD0 bytes) and the audio microcode text right after it, as in ROM. audiomgr.c points the task
 * at both (see audiomgr_unit.c). The text is longer than IMEM: rspboot loads its first 0xF80 bytes, and
 * the microcode loads a second part over itself on demand (the overlay table is at the start of its
 * data), so all of it has to be in RDRAM. */
u8 gUcodeImage[0x2000] __attribute__((aligned(16)));

/* The audio microcode data, as in ROM: SP_UCODE_DATA_SIZE bytes that rspboot loads, then tables that the
 * second part of the microcode loads itself. */
u8 gAudioUcodeData[0x1000] __attribute__((aligned(16)));

/* ---- scheduler and debugger ------------------------------------------------------------------------ */

OSMesgQueue gSchedAudioTaskQueue; /* osSendMesg (platform.c) runs the task sent here */
u8 gResetPending;
s32 gDebugStatusCode;

void sched_addClient(SchedulerClient *client, OSMesgQueue *msgQ) {
}

void boot_debugTrap(void) {
    host_trap(TRAP_DEBUG, gDebugStatusCode);
}

void debug_fatalTrap(void) {
    host_trap(TRAP_DEBUG, gDebugStatusCode);
}

/* ---- the MP3 player (game/Audio/Mp3Player, init/Audio/Mp3Stream): not part of this build -----------
 * TEMPORARY stand-in. The voice/MP3 worker owns that code. n_alMainBusPull asks mp3_pullFrame for a frame
 * only while gStreamVoice.playState is not 0, and it stays 0 here. A sequence can start an MP3 track
 * (init/Audio/SeqCtrl/seqctrl.c); the request is recorded so a host can play the track itself. */

StreamVoice gStreamVoice;

s32 gMp3Requests[16][4]; /* id, volume, pan, audio frame */
u32 gMp3RequestCount;
extern u32 gEngineFrame;

/* The player is not here, but its three audio heap blocks are: with them every later block of the audio
 * heap is at the console's offset (0x4A0 bytes in all; scripts/acmd-console.ts measures the same).
 * src: init/Audio/Mp3Stream/mp3stream.c:mp3_initStream, game/Audio/Mp3Voice/mp3voice.c:mp3_initVoice */
void mp3_initStream(ALHeap *heap) {
    gStreamVoice.em_state = alHeapDBAlloc(NULL, 0, heap, 1, 0x50);
    gStreamVoice.unk74[0] = alHeapDBAlloc(NULL, 0, heap, 1, 0x440);
    gStreamVoice.fstate = alHeapDBAlloc(NULL, 0, heap, 1, 8);
}

s32 mp3_pullFrame(s32 nSamples, Acmd **cmdList) {
    return 0;
}

/* mp3_startTrack itself is in implicit.c: seqctrl.c calls it without a prototype. */
void game_mp3Request(s32 id, s32 volume, s32 pan) {
    s32 *r = gMp3Requests[gMp3RequestCount++ & 15];

    r[0] = id;
    r[1] = volume;
    r[2] = pan;
    r[3] = gEngineFrame;
}

/* ---- the general heap (init/Heap/Allocator) --------------------------------------------------------
 * The audio code allocates the bank file, the sequence table, the sequence buffers and the on-demand
 * instrument and sound blobs from it. A first-fit allocator over a fixed arena, 16-byte aligned like the
 * game's. */

#define ARENA_SIZE 0x200000
#define BLOCK_MAGIC 0x48454150 /* 'HEAP' */

typedef struct {
    u32 size; /* of the whole block, header included */
    u32 used;
    u32 magic;
    u32 tag;
} Block; /* 16 bytes */

static u8 sArena[ARENA_SIZE] __attribute__((aligned(16)));
static u8 sArenaReady;
static u32 sHeapUsed;
static void *sDeferred[64];
static u32 sDeferredCount;

#define FIRST_BLOCK ((Block *)sArena)
#define NEXT_BLOCK(b) ((Block *)((u8 *)(b) + (b)->size))
#define ARENA_END ((Block *)(sArena + ARENA_SIZE))

static void arenaInit(void) {
    FIRST_BLOCK->size = ARENA_SIZE;
    FIRST_BLOCK->used = 0;
    FIRST_BLOCK->magic = BLOCK_MAGIC;
    FIRST_BLOCK->tag = 0;
    sArenaReady = TRUE;
}

void *allocate_memory(s32 size, s32 tag, s32 align, s32 mode) {
    u32 need = (((u32)size + 15) & ~15u) + sizeof(Block);
    Block *b;

    if (!sArenaReady) {
        arenaInit();
    }
    for (b = FIRST_BLOCK; b < ARENA_END; b = NEXT_BLOCK(b)) {
        if (b->magic != BLOCK_MAGIC) {
            host_trap(TRAP_HEAP, (u32)b);
        }
        if (!b->used && b->size >= need) {
            if (b->size - need >= sizeof(Block) + 16) {
                Block *rest = (Block *)((u8 *)b + need);

                rest->size = b->size - need;
                rest->used = 0;
                rest->magic = BLOCK_MAGIC;
                rest->tag = 0;
                b->size = need;
            }
            b->used = 1;
            b->tag = tag;
            sHeapUsed += b->size;
            return b + 1;
        }
    }
    return NULL;
}

void heap_free(void *ptr) {
    Block *b = (Block *)ptr - 1;
    Block *n;

    if (ptr == NULL) {
        return;
    }
    if ((u8 *)b < sArena || b >= ARENA_END || b->magic != BLOCK_MAGIC || !b->used) {
        host_trap(TRAP_HEAP, (u32)ptr);
    }
    b->used = 0;
    sHeapUsed -= b->size;
    /* merge runs of free blocks */
    for (b = FIRST_BLOCK; b < ARENA_END; b = NEXT_BLOCK(b)) {
        while (!b->used && (n = NEXT_BLOCK(b)) < ARENA_END && !n->used) {
            b->size += n->size;
            n->magic = 0;
        }
    }
}

/* audio_fetchBank tags an evicted bank's buffer with 4: the game frees tagged blocks later
 * (heap_freeTaggedBlocks). Here they are freed at the start of the next audio frame. */
void heap_setTag(void *ptr, u32 tag) {
    ((Block *)ptr - 1)->tag = tag;
    if (tag == 4 && sDeferredCount < 64) {
        sDeferred[sDeferredCount++] = ptr;
    }
}

void game_frameStart(void) {
    while (sDeferredCount > 0) {
        heap_free(sDeferred[--sDeferredCount]);
    }
}

u32 game_heapUsed(void) {
    return sHeapUsed;
}

/* ---- ROM table reads (game/Rom/RomTable/romtable.c, init/Rom/RomDma/romdma.c) -----------------------
 * The host walks the ROM tables. The audio code makes these calls and no others:
 *   rom_findPath(0, 2, 0x17, n)            the ROM address of a file of the audio bank
 *   rom_getPathSize(2, 0x17, 0)            the unpacked size of the bank file
 *   rom_loadPathInto(p, size, 2, 0x17, 0)  the bank file (an ALBankFile)
 *   rom_readLarge(seqTable, p, size)       the sequence table (an ALSeqFile), twice
 *   rom_read(seq, p, size, 1)              one compact sequence (an ALCMidiHdr and its tracks)
 * so each one knows the type of what it loads and byte-swaps it by its typed description (swap.c). */

static void pathArgs(__builtin_va_list ap, s32 depth, s32 *bank, s32 *index) {
    if (depth != 2) {
        host_trap(TRAP_UNSUPPORTED, 2);
    }
    *bank = __builtin_va_arg(ap, s32);
    *index = __builtin_va_arg(ap, s32);
}

u8 *rom_findPath(s32 *size, s32 depth, ...) {
    __builtin_va_list ap;
    s32 bank;
    s32 index;

    __builtin_va_start(ap, depth);
    pathArgs(ap, depth, &bank, &index);
    __builtin_va_end(ap);
    if (size != NULL) {
        *size = host_romSize(bank, index);
    }
    return (u8 *)host_romFind(bank, index);
}

s32 rom_getPathSize(s32 depth, ...) {
    __builtin_va_list ap;
    s32 bank;
    s32 index;

    __builtin_va_start(ap, depth);
    pathArgs(ap, depth, &bank, &index);
    __builtin_va_end(ap);
    return host_romSize(bank, index);
}

s32 rom_loadPathInto(void *dst, u32 maxSize, s32 depth, ...) {
    __builtin_va_list ap;
    s32 bank;
    s32 index;
    u32 size;

    __builtin_va_start(ap, depth);
    pathArgs(ap, depth, &bank, &index);
    __builtin_va_end(ap);
    size = host_romLoad(bank, index, dst, maxSize);
    swap_bankFile(dst, size);
    return size;
}

void rom_readLarge(s32 devAddr, void *dramAddr, u32 size) {
    host_romRead(devAddr, dramAddr, size);
    swap_seqFile(dramAddr, size);
}

void rom_read(s32 devAddr, void *dramAddr, u32 size, s32 blocking) {
    host_romRead(devAddr, dramAddr, size);
    swap_cseqHeader(dramAddr, size);
}
