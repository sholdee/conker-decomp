/*
 * Typed byte-swap of the big-endian ROM structures that the game's C reads.
 *
 * The console is big-endian and WebAssembly is little-endian. The C is compiled unchanged, so every ROM
 * structure it reads through a struct must be converted to host order when it is loaded. Each function
 * below is the typed description of one structure: it uses the game's own struct definitions (libaudio.h,
 * n_libaudio.h) and swaps exactly the multi-byte fields. It runs once, right after the load and before
 * the game relocates the structure's offsets into pointers.
 *
 * ALADPCMBook.book[] (the predictor table) is swapped too, although the C never reads it: every table
 * that A_LOADADPCM loads is kept in host order, like the low-pass coefficient tables that the C computes,
 * and task.c converts them all at the task boundary.
 *
 * What is NOT swapped, on purpose:
 *  - ALADPCMloop.state (16 s16 of decoder state) stays big-endian. The C only bcopy()s it to the voice's
 *    loop state (audio_setDecoderParam), and only the RSP reads that.
 *  - sample data (the wave table file) is never touched: only the RSP reads it.
 *  - compact sequence track data is a byte stream; only its header (ALCMidiHdr) has words.
 *
 * Every swap is logged in gSwapLog as (offset, width, count) so tests can check the description against
 * the ROM bytes.
 */
#include "shim.h"

#define SWAP_LOG_MAX 0x6000
u32 gSwapLog[SWAP_LOG_MAX * 3];
u32 gSwapLogCount;

static u8 *sBase;
static u32 sSize;

static void logSwap(void *p, u32 width, u32 count) {
    if (gSwapLogCount < SWAP_LOG_MAX) {
        u32 *e = &gSwapLog[gSwapLogCount * 3];

        e[0] = (u32)((u8 *)p - sBase);
        e[1] = width;
        e[2] = count;
    }
    gSwapLogCount++;
}

void swap_words(void *p, u32 count) {
    u32 *w = p;
    u32 i;

    for (i = 0; i < count; i++) {
        w[i] = __builtin_bswap32(w[i]);
    }
}

void swap_halves(void *p, u32 count) {
    u16 *h = p;
    u32 i;

    for (i = 0; i < count; i++) {
        h[i] = __builtin_bswap16(h[i]);
    }
}

/* Swaps one field in place. The size check makes a wrong field width a compile error. */
#define SWAP16(lv) (sizeof(char[sizeof(lv) == 2 ? 1 : -1]), logSwap(&(lv), 2, 1), swap_halves(&(lv), 1))
#define SWAP32(lv) (sizeof(char[sizeof(lv) == 4 ? 1 : -1]), logSwap(&(lv), 4, 1), swap_words(&(lv), 1))

/* The `size` bytes at `offset` of the blob being swapped. Traps when they are not inside it. */
static void *fit(u32 offset, u32 size) {
    if (offset > sSize || size > sSize - offset) {
        host_trap(TRAP_SWAP, offset);
    }
    return sBase + offset;
}

/* The same for a structure with words: it must be word-aligned too. */
static void *at(u32 offset, u32 size) {
    if ((offset & 3) != 0) {
        host_trap(TRAP_SWAP, offset);
    }
    return fit(offset, size);
}

/* Structures that several parents can share (an envelope or a wave table used by two sounds) are swapped
 * once: the offsets already done. */
#define SEEN_MAX 2048
static u32 sSeen[SEEN_MAX];
static u32 sSeenCount;

static s32 firstVisit(u32 offset) {
    u32 i;

    for (i = 0; i < sSeenCount; i++) {
        if (sSeen[i] == offset) {
            return FALSE;
        }
    }
    if (sSeenCount >= SEEN_MAX) {
        host_trap(TRAP_SWAP, offset);
    }
    sSeen[sSeenCount++] = offset;
    return TRUE;
}

static void begin(void *base, u32 size) {
    sBase = base;
    sSize = size;
    sSeenCount = 0;
    gSwapLogCount = 0;
}

/* ALADPCMBook: order, npredictors, then order * npredictors * 8 predictor coefficients. */
static void swapBook(u32 offset) {
    ALADPCMBook *book;
    u32 count;

    if (!firstVisit(offset)) {
        return;
    }
    book = at(offset, 8);
    SWAP32(book->order);
    SWAP32(book->npredictors);
    count = (u32)book->order * (u32)book->npredictors * 8;
    at(offset + 8, count * 2);
    logSwap(book->book, 2, count);
    swap_halves(book->book, count);
}

/* ALADPCMloop / ALRawLoop: start, end, count. The ADPCM loop's state[16] follows and stays big-endian. */
static void swapLoop(u32 offset) {
    ALRawLoop *loop;

    if (!firstVisit(offset)) {
        return;
    }
    loop = at(offset, sizeof(ALRawLoop));
    SWAP32(loop->start);
    SWAP32(loop->end);
    SWAP32(loop->count);
}

/* WaveTable (n_libaudio.h; src: libultra/audio/bnkf.c:_bnkfPatchWaveTable). */
static void swapWaveTable(u32 offset) {
    WaveTable *wave;

    if (!firstVisit(offset)) {
        return;
    }
    wave = at(offset, 0x10);
    SWAP32(wave->base);
    SWAP32(wave->len);
    SWAP32(wave->loop);
    if (wave->type == AL_ADPCM_WAVE) {
        at(offset, sizeof(WaveTable));
        SWAP32(wave->book);
        SWAP32(wave->unk14);
        swapBook((u32)wave->book);
        if (wave->loop != NULL) {
            at((u32)wave->loop, sizeof(ALADPCMloop));
            swapLoop((u32)wave->loop);
        }
    } else if (wave->type == AL_RAW16_WAVE && wave->loop != NULL) {
        swapLoop((u32)wave->loop);
    }
}

/* ALEnvelope: three times, then two volume bytes. */
static void swapEnvelope(u32 offset) {
    ALEnvelope *env;

    if (!firstVisit(offset)) {
        return;
    }
    env = at(offset, sizeof(ALEnvelope));
    SWAP32(env->attackTime);
    SWAP32(env->decayTime);
    SWAP32(env->releaseTime);
}

/* ALSound (src: libultra/audio/bnkf.c:_bnkfPatchSound). Its ALKeyMap is all bytes. */
static void swapSound(u32 offset) {
    ALSound *sound;

    if (!firstVisit(offset)) {
        return;
    }
    sound = at(offset, sizeof(ALSound));
    SWAP32(sound->envelope);
    SWAP32(sound->keyMap);
    SWAP32(sound->wavetable);
    swapEnvelope((u32)sound->envelope);
    fit((u32)sound->keyMap, sizeof(ALKeyMap));
    swapWaveTable((u32)sound->wavetable);
}

/* ALInstrument: twelve setting bytes, bendRange, soundCount, soundArray[soundCount]. */
static s32 swapInstrumentHeader(u32 offset) {
    ALInstrument *inst = at(offset, 0x10);
    s32 i;

    SWAP16(inst->bendRange);
    SWAP16(inst->soundCount);
    if (inst->soundCount < 0) {
        host_trap(TRAP_SWAP, offset);
    }
    at(offset + 0x10, (u32)inst->soundCount * 4);
    logSwap(inst->soundArray, 4, inst->soundCount);
    for (i = 0; i < inst->soundCount; i++) {
        swap_words(&inst->soundArray[i], 1);
    }
    return inst->soundCount;
}

/* An instrument as audio_fetchBank loads it in mode 1. soundArray[] holds offsets from the instrument
 * (audio_updateBanks adds its address), and so do the sounds' and wave tables' pointers
 * (src: libultra/audio/n_seqplayer.c:audio_loadChannelProgram, which passes the instrument to
 * _bnkfPatchSound). */
void swap_instrumentBlob(void *blob, u32 size) {
    ALInstrument *inst = blob;
    s32 count;
    s32 i;

    begin(blob, size);
    count = swapInstrumentHeader(0);
    for (i = 0; i < count; i++) {
        swapSound((u32)inst->soundArray[i]);
    }
}

/* A sound as audio_fetchBank loads it in mode 0: an ALSound whose pointers are offsets from itself
 * (src: libultra/audio/n_sndplayer.c:_n_handleEvent, case 0x4000). */
void swap_soundBlob(void *blob, u32 size) {
    begin(blob, size);
    swapSound(0);
}

/* ALBankFile (src: libultra/audio/bnkf.c:alBnkfNew, _bnkfPatchBank). The percussion instrument and
 * instrument 0 are in the file; their soundArray[] entries, and the other instArray[] entries, are ROM
 * references that audio_fetchBank loads on demand, so they are plain words here. */
void swap_bankFile(void *file, u32 size) {
    ALBankFile *f = file;
    s32 i;
    s32 j;

    begin(file, size);
    at(0, 4);
    SWAP16(f->revision);
    SWAP16(f->bankCount);
    for (i = 0; i < f->bankCount; i++) {
        ALBank *bank;

        at(4 + (u32)i * 4, 4);
        SWAP32(f->bankArray[i]);
        if (!firstVisit((u32)f->bankArray[i])) {
            continue;
        }
        bank = at((u32)f->bankArray[i], 12);
        SWAP16(bank->instCount);
        SWAP32(bank->sampleRate);
        SWAP32(bank->percussion);
        at((u32)f->bankArray[i] + 12, (u32)bank->instCount * 4);
        logSwap(bank->instArray, 4, bank->instCount);
        for (j = 0; j < bank->instCount; j++) {
            swap_words(&bank->instArray[j], 1);
        }
        if (bank->percussion != NULL && firstVisit((u32)bank->percussion)) {
            swapInstrumentHeader((u32)bank->percussion);
        }
        if (bank->instCount > 0 && bank->instArray[0] != NULL && firstVisit((u32)bank->instArray[0])) {
            swapInstrumentHeader((u32)bank->instArray[0]);
        }
    }
}

/* ALSeqFile (src: libultra/audio/bnkf.c:alSeqFileNew): revision, seqCount, then {offset, len} pairs. Only
 * the pairs that are whole in `size` are swapped: audio_init first reads a 16-byte prefix. */
void swap_seqFile(void *file, u32 size) {
    ALSeqFile *f = file;
    u32 count;
    u32 i;

    begin(file, size);
    at(0, 4);
    SWAP16(f->revision);
    SWAP16(f->seqCount);
    count = (size - 4) / sizeof(ALSeqData);
    if (count > (u32)(u16)f->seqCount) {
        count = (u16)f->seqCount;
    }
    for (i = 0; i < count; i++) {
        SWAP32(f->seqArray[i].offset);
        SWAP32(f->seqArray[i].len);
    }
}

/* ALCMidiHdr (src: libultra/audio/n_csq.c:n_alCSeqNew): trackOffset[16], division. */
void swap_cseqHeader(void *seq, u32 size) {
    ALCMidiHdr *hdr = seq;
    s32 i;

    begin(seq, size);
    at(0, sizeof(ALCMidiHdr));
    for (i = 0; i < 16; i++) {
        SWAP32(hdr->trackOffset[i]);
    }
    SWAP32(hdr->division);
}
