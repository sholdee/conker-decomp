/*
 * Byte-order converters of the audio bank's ROM structures (ADR 0005). They follow
 * docs/formats/audio-engine.md ("Endianness", table 1) and this repository's viewer/wasm/audio/swap.c, which
 * describes each structure with the game's own struct definitions (libaudio.h, n_libaudio.h) and swaps exactly
 * its multi-byte fields. Here they run once on the ROM image, at load, before the game relocates the offsets:
 * - the bank file (bank 0x17, file 0): ALBankFile, each ALBank, and the instrument headers in the file,
 * - the sequence table (bank 0x17, file 3): ALSeqFile, the revision, the count and the {offset, len} pairs,
 * - the bank's data (bank 0x17, file 1): each instrument and sound blob that the bank file references
 *   (docs/formats/audio.md, "ROM references" and "Structures").
 * Each converted field is marked in the ROM's bitmap (port/src/data/rom.c), so a field that two parents share is
 * swapped once. Sample data, ALADPCMloop.state and the coefficients of ALADPCMBook stay big-endian: only the RSP
 * reads them (aLoadADPCM and aSetLoop give it their addresses).
 */
#include <ultra64.h>
#include <PR/libaudio.h>
#include <PR/n_libaudio.h>

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "port/convert.h"
#include "port/host.h"
#include "port/memory.h"
#include "port/rom.h"
#include <stdint.h>

/* The bank file is compressed (an rzip), so it is converted after boot_decompress unpacks it, in the game's
   buffer. The sequence table is stored as it is, so it is converted in the ROM image at load. */
static u8 *sBuf;     /* the bytes being converted */
static u32 sSize;    /* their size */
static u32 sRomBase; /* their ROM offset, if they are in the ROM image (for the bitmap); else 0xFFFFFFFF */

static u8 *at(u32 offset, u32 size) {
    if ((offset & 1) != 0 || offset > sSize || size > sSize - offset) {
        port_fatal("audio converter: 0x%X bytes at +0x%X are outside the 0x%X-byte structure", (unsigned)size,
                   (unsigned)offset, (unsigned)sSize);
    }
    return sBuf + offset;
}

/* The offsets already converted: a structure that two parents share is swapped once. */
#define SEEN_MAX 4096
static u32 sSeen[SEEN_MAX];
static u32 sSeenCount;

static int firstVisit(u32 offset) {
    u32 i;
    for (i = 0; i < sSeenCount; i++) {
        if (sSeen[i] == offset) {
            return 0;
        }
    }
    if (sSeenCount == SEEN_MAX) {
        port_fatal("audio converter: too many structures");
    }
    sSeen[sSeenCount++] = offset;
    return 1;
}

static void swap32(u32 offset) {
    u8 *p = at(offset, 4), t;
    t = p[0], p[0] = p[3], p[3] = t;
    t = p[1], p[1] = p[2], p[2] = t;
    if (sRomBase != 0xFFFFFFFFu) {
        port_romMarkConverted(sRomBase + offset);
    }
}

static void swap16(u32 offset) {
    u8 *p = at(offset, 2), t;
    t = p[0], p[0] = p[1], p[1] = t;
    if (sRomBase != 0xFFFFFFFFu) {
        port_romMarkConverted(sRomBase + (offset & ~3u));
    }
}

static void words(u32 offset, u32 n) {
    u32 i;
    for (i = 0; i < n; i++) {
        swap32(offset + i * 4);
    }
}

static void begin(void *buf, u32 size, u32 romBase) {
    sBuf = buf;
    sSize = size;
    sRomBase = romBase;
    sSeenCount = 0;
}

/* ALInstrument: twelve setting bytes, bendRange (s16), soundCount (s16), soundArray[soundCount]. */
static void instrumentHeader(u32 offset) {
    ALInstrument *inst = (ALInstrument *)at(offset, 0x10);
    _Static_assert(sizeof(inst->bendRange) == 2 && sizeof(inst->soundCount) == 2, "ALInstrument");
    swap16(offset + 0xC);
    swap16(offset + 0xE);
    if (inst->soundCount < 0) {
        port_fatal("audio converter: instrument at +0x%X has %d sounds", (unsigned)offset, inst->soundCount);
    }
    words(offset + 0x10, (u32)inst->soundCount);
}

/* ALBankFile: revision, bankCount (s16 each), bankArray[]; each ALBank: instCount (s16), flags and pad
   (bytes), sampleRate, percussion, instArray[instCount]; and the headers of the percussion instrument and of
   instrument 0, which are in the file. The other instruments are ROM references that the game loads later. */
void port_convertBankHeader(void *data, unsigned size) {
    ALBankFile *f;
    s32 i;
    _Static_assert(offsetof(ALBankFile, bankCount) == 2 && offsetof(ALBankFile, bankArray) == 4 &&
                       sizeof(f->bankArray[0]) == 4, "ALBankFile slots");
    _Static_assert(offsetof(ALBank, sampleRate) == 4 && offsetof(ALBank, percussion) == 8 &&
                       offsetof(ALBank, instArray) == 12 && sizeof(((ALBank *)0)->instArray[0]) == 4, "ALBank slots");
    begin(data, size, 0xFFFFFFFFu);
    f = (ALBankFile *)at(0, 4);
    swap16(0);
    swap16(2);
    for (i = 0; i < f->bankCount; i++) {
        ALBank *bank;
        u32 off;
        swap32(4 + (u32)i * 4);
        off = f->bankArray[i];
        if (!firstVisit(off)) {
            continue;
        }
        bank = (ALBank *)at(off, 12);
        swap16(off);
        words(off + 4, 2);
        if (bank->instCount < 0) {
            port_fatal("audio converter: bank at +0x%X has %d instruments", (unsigned)off, bank->instCount);
        }
        words(off + 12, (u32)bank->instCount);
        if (bank->percussion && firstVisit(bank->percussion)) {
            instrumentHeader(bank->percussion);
        }
        if (bank->instCount > 0 && bank->instArray[0] && firstVisit(bank->instArray[0])) {
            instrumentHeader(bank->instArray[0]);
        }
    }
}

int port_convertBankFile(unsigned src, void *data, unsigned size) {
    unsigned bankSize;
    if (src != port_romFile(0x17, 0, &bankSize)) {
        return 0;
    }
    port_convertBankHeader(data, size);
    return 1;
}

/* ALSeqFile: revision, seqCount (s16 each), then {offset, len} pairs. */
static void seqFile(void) {
    ALSeqFile *f = (ALSeqFile *)at(0, 4);
    u32 count, i;
    _Static_assert(offsetof(ALSeqFile, seqArray) == 4 && offsetof(ALSeqData, offset) == 0 &&
                       offsetof(ALSeqData, len) == 4 && sizeof(ALSeqData) == 8, "ALSeqFile slots");
    swap16(0);
    swap16(2);
    count = (u16)f->seqCount;
    if (4 + count * sizeof(ALSeqData) > sSize) {
        port_fatal("audio converter: the sequence table has %u entries, more than its file holds", (unsigned)count);
    }
    for (i = 0; i < count; i++) {
        words(4 + i * 8, 2);
    }
    /* Each sequence: its ALCMidiHdr (16 track offsets and the division, u32 each), which n_alCSeqNew reads as words.
       The tracks after it are byte streams. audio_playSequence reads a sequence with rom_read, from the offset in the
       table, so the header is converted here, in the ROM image. */
    for (i = 0; i < count; i++) {
        u32 off = f->seqArray[i].offset, len = (u32)f->seqArray[i].len;
        if (len == 0) {
            continue;
        }
        if (len < sizeof(ALCMidiHdr)) {
            port_fatal("audio converter: sequence %u has 0x%X bytes, less than its header", (unsigned)i, (unsigned)len);
        }
        words(off, sizeof(ALCMidiHdr) / 4);
    }
}

/* The bank's data (bank 0x17, file 1) is stored as it is, and audio_fetchBank DMAs one blob at a time from the ROM,
   so each blob is converted in the ROM image at load. The bank file (file 0, an rzip) says where the blobs are: a
   ROM reference is (offset in file 1 << 5) | size bits, with bit 0 set. Instruments 1 and up are instrument blobs
   (audio_fetchBank mode 1), and the sounds of instrument 0 and of the percussion are sound blobs (mode 0). In an
   instrument blob, every offset is relative to the blob. In a sound blob, it is relative to the sound, which is
   the blob's start. The game relocates these offsets after the DMA (audio_updateBanks, _bnkfPatchSound), and reads
   the fields as their types give them. */
static unsigned *sBlobs; /* the ROM offset of each blob that the rule converted, sorted */
static unsigned sBlobCount;
static unsigned sDataStart, sDataEnd; /* file 1 in the ROM */

static unsigned dataWord(unsigned off) {
    if (off < sDataStart || off + 4 > sDataEnd || (off & 3) != 0) {
        port_fatal("audio converter: a structure of the bank's data at ROM 0x%X is outside file 1 or not aligned", off);
    }
    port_romConvertWord(off);
    return port_romHostWord(off);
}

/* ALSound at base + off; its envelope, key map, wave table, ADPCM book and loop are at base + their offsets. */
static void bankSound(unsigned base, unsigned off) {
    const u8 *rom = (const u8 *)port_hostPtr(PORT_ROM_BASE);
    unsigned s = base + off, env, wave, type, loop, book;
    _Static_assert(offsetof(ALSound, envelope) == 0 && offsetof(ALSound, keyMap) == 4 &&
                       offsetof(ALSound, wavetable) == 8 && offsetof(ALSound, samplePan) == 12,
                   "ALSound");
    _Static_assert(offsetof(ALEnvelope, attackTime) == 0 && offsetof(ALEnvelope, releaseTime) == 8 &&
                       offsetof(ALEnvelope, attackVolume) == 12,
                   "ALEnvelope");
    _Static_assert(offsetof(WaveTable, base) == 0 && offsetof(WaveTable, len) == 4 && offsetof(WaveTable, type) == 8 &&
                       offsetof(WaveTable, loop) == 12 && offsetof(WaveTable, book) == 16 &&
                       offsetof(WaveTable, unk14) == 20,
                   "WaveTable");
    _Static_assert(offsetof(ALADPCMBook, order) == 0 && offsetof(ALADPCMBook, npredictors) == 4 &&
                       offsetof(ALADPCMBook, book) == 8,
                   "ALADPCMBook");
    _Static_assert(offsetof(ALADPCMloop, start) == 0 && offsetof(ALADPCMloop, count) == 8 &&
                       offsetof(ALADPCMloop, state) == 12 && offsetof(ALRawLoop, count) == 8,
                   "the loops");
    env = dataWord(s);
    dataWord(s + 4); /* the key map: six bytes */
    wave = dataWord(s + 8);
    dataWord(base + env);
    dataWord(base + env + 4);
    dataWord(base + env + 8);
    dataWord(base + wave);     /* base: an offset in file 2 */
    dataWord(base + wave + 4); /* len */
    type = rom[base + wave + 8];
    loop = dataWord(base + wave + 12);
    book = dataWord(base + wave + 16);
    dataWord(base + wave + 20); /* unk14, which _bnkfPatchWaveTable clears */
    if (type == AL_ADPCM_WAVE) {
        dataWord(base + book);
        dataWord(base + book + 4);
    } else if (type != AL_RAW16_WAVE) {
        port_fatal("audio converter: the wave table at ROM 0x%X has type %u", base + wave, type);
    }
    if (loop != 0) {
        dataWord(base + loop);
        dataWord(base + loop + 4);
        dataWord(base + loop + 8);
    }
}

/* ALInstrument at off: bendRange and soundCount (s16), then soundCount offsets of sounds in the blob. */
static void bankInstrument(unsigned off) {
    u8 *p = (u8 *)port_hostPtr(PORT_ROM_BASE + off), t;
    s16 count;
    s32 i;
    _Static_assert(offsetof(ALInstrument, bendRange) == 12 && offsetof(ALInstrument, soundCount) == 14 &&
                       offsetof(ALInstrument, soundArray) == 16,
                   "ALInstrument");
    if (off + 16 > sDataEnd) {
        port_fatal("audio converter: the instrument at ROM 0x%X is outside file 1", off);
    }
    if (!port_romIsConverted(off + 12)) {
        t = p[12], p[12] = p[13], p[13] = t;
        t = p[14], p[14] = p[15], p[15] = t;
        port_romMarkConverted(off + 12);
    }
    memcpy(&count, p + 14, 2);
    if (count < 0) {
        port_fatal("audio converter: the instrument at ROM 0x%X has %d sounds", off, count);
    }
    for (i = 0; i < count; i++) {
        bankSound(off, dataWord(off + 16 + (unsigned)i * 4));
    }
}

static void bankBlob(u32 ref, int instrument) {
    unsigned off = sDataStart + ((ref >> 5) & ~7u);
    if ((ref & 1) == 0) {
        port_fatal("audio converter: the bank reference 0x%08X has no bit 0", (unsigned)ref);
    }
    if (sBlobCount == 4096) {
        port_fatal("audio converter: too many blobs");
    }
    sBlobs[sBlobCount++] = off;
    if (instrument) {
        bankInstrument(off);
    } else {
        bankSound(off, 0);
    }
}

static int byOffset(const void *a, const void *b) {
    unsigned x = *(const unsigned *)a, y = *(const unsigned *)b;
    return x < y ? -1 : x > y;
}

/* Read the same four-byte slots that the driver receives after decompression. */
static void bankData(void) {
    unsigned size, file = port_romFile(0x17, 0, &size);
    u8 *f = port_romUnpack(file, &size);
    ALBankFile *header = (ALBankFile *)f;
    s32 i, j;
    sBlobs = malloc(4096 * sizeof(*sBlobs));
    if (f == NULL || sBlobs == NULL) {
        port_fatal("audio converter: the bank file does not unpack");
    }
    port_convertBankHeader(f, size);
    sDataStart = port_romFile(0x17, 1, &size);
    sDataEnd = sDataStart + size;
    for (i = 0; i < header->bankCount; i++) {
        const ALBank *bank = (const ALBank *)(f + header->bankArray[i]);
        if (bank->percussion != 0) {
            const ALInstrument *perc = (const ALInstrument *)(f + bank->percussion);
            if (perc->soundCount == 0) {
                port_fatal("audio converter: percussion instrument has no first sound");
            }
            bankBlob(perc->soundArray[0], 0);
        }
        for (j = 0; j < bank->instCount; j++) {
            u32 inst = bank->instArray[j];
            if (inst == 0) {
                continue;
            }
            if (j != 0) {
                bankBlob(inst, 1);
            } else {
                const ALInstrument *instrument = (const ALInstrument *)(f + inst);
                for (s32 k = 0; k < instrument->soundCount; k++) {
                    bankBlob(instrument->soundArray[k], 0);
                }
            }
        }
    }
    free(f);
    qsort(sBlobs, sBlobCount, sizeof(*sBlobs), byOffset);
    port_log("audio converter: converted %u blobs of the bank's data", sBlobCount);
}

int port_bankBlobConverted(unsigned off) {
    unsigned lo = 0, hi = sBlobCount;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (sBlobs[mid] < off) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo < sBlobCount && sBlobs[lo] == off;
}

void port_convertAudio(void) {
    unsigned size, file = port_romFile(0x17, 3, &size);
    begin((u8 *)port_hostPtr(PORT_ROM_BASE + file), size, file);
    seqFile();
    bankData();
}
