#include <ultra64.h>
#include "structs.h"

/* This file's .bss, defined before the headers declare the globals: IDO lays out .bss in the order
 * it first sees each name. */
static u8 gModeSettingsRecord[0x68]; /* the EEPROM record of blocks 0x44-0x51: a u16 checksum, then gModeSettings */
/* The transfer buffer holds a complete save file, starting with its u16 checksum. */
#if VERSION >= VERSION_US
static u8 gEepromBuffer[0x80]; /* 16 EEPROM blocks */
#else
static u8 gEepromBuffer[0x78]; /* 15 EEPROM blocks */
#endif
#define SAVE_FILE_SIZE ((s32)sizeof(gEepromBuffer))

#ifdef NATIVE_PORT /* port: EEPROM checksum bytes are big-endian. */
#define SAVE_READ_CHECKSUM(record) (((const u8 *)(record))[0] << 8 | ((const u8 *)(record))[1])
#else
#define SAVE_READ_CHECKSUM(record) (*(u16 *)(record))
#endif

#ifdef NATIVE_PORT /* port: EEPROM checksum bytes are big-endian. */
#define SAVE_WRITE_CHECKSUM(record, sum) do { \
    u8 *checksumBytes = (u8 *)(record); \
    u16 checksumValue = (sum); \
    checksumBytes[0] = checksumValue >> 8; \
    checksumBytes[1] = checksumValue; \
} while (0)
#else
#define SAVE_WRITE_CHECKSUM(record, sum) (*(u16 *)(record) = (sum))
#endif

static s8 gEepromFileSlots[4]; /* save slot loaded from each EEPROM save file, -1 if none */
s16 gScanBestFlagCount;
#if VERSION >= VERSION_US
u8 D_800BE3DE;
#endif
s8 gCheckpointLevel;
u8 gCheckpointSpawn;
u32 gSavedScore; // the player's score as saved (stat 6; 2 bytes in the save file)
s32 gPlayTime; // play time (seconds)
s8 gEepromRequestArg; // argument of the pending EEPROM request gEepromRequest
u8 *gSaveEntryBits; /* bit width of each of the 69 gPlayedCutscenes entries in a save file */
SaveSlotInfo gSaveSlots[3]; // the three save slots

#include "conker/cont.h"
#include "conker/cutscene.h"
#include "conker/game.h"
#include "conker/os.h"
#include "conker/player.h"
#include "conker/rom.h"
#include "conker/save.h"
#include "conker/sched.h"
#include "conker/script.h"
#include "conker/zone.h"
#include "version.h"

/*
 * EEPROM save data. The EEPROM is addressed in 8-byte blocks:
 *   blocks 0x00-0x03  settings (gSettings, range-checked by save_validateSettings), 0x20 bytes
 *   blocks 0x04-0x43  four save files of 0x80 bytes (16 blocks) each
 *   blocks 0x44-0x51  gModeSettingsRecord, 0x70 bytes (the last block overlaps gEepromBuffer)
 * Every record starts with a u16 checksum of its remaining bytes (see the checksum loops below).
 * gEepromBuffer is the 0x80-byte transfer buffer.
 * Under -g3 the line table steers the scheduling of the unrolled loops, so short loop bodies stay on
 * one line.
 */

/* EEPROM requests, queued in gEepromRequest (argument in gEepromRequestArg) and run by cont_runEepromRequest. */
enum EepromRequest {
    EEPROM_REQ_NONE,
    EEPROM_REQ_LOAD_FILE,     /* save_readFile */
    EEPROM_REQ_SAVE_SLOT,     /* save_writeSlot */
    EEPROM_REQ_ERASE_SLOT,    /* save_eraseSlot */
    EEPROM_REQ_LOAD_2F0,      /* save_readModeSettings */
    EEPROM_REQ_SAVE_2F0,      /* save_writeModeSettings */
    EEPROM_REQ_LOAD_SETTINGS, /* save_readSettings */
    EEPROM_REQ_SAVE_SETTINGS  /* save_writeSettings */
};

static s32 D_80082BB0 = 0xFF000000; // not referenced
s8 gEepromRequest = EEPROM_REQ_NONE; // the pending EEPROM request, run by cont_runEepromRequest
static s32 D_80082BB8 = 0; // not referenced
ModeSettings *gModeSettings = (ModeSettings *)&gModeSettingsRecord[2]; // saved settings, one record per multiplayer mode
#if VERSION >= VERSION_US
u8 gSaveScanning = FALSE; // scanning the EEPROM save files (save_readFile records each in its save slot)
#endif

/* EEPROM access (game/Save/EepromTimedWrite/eepromtimedwrite.c, game/Os/EepromLongRead/eepromlongread.c) */
/* matching: compiled with a void return, where eepromlongread.c's definition returns s32 (save_readFile's registers change) */
void func_151DD3A0(OSMesgQueue *mq, u8 block, u8 *buffer, s32 size);

/* Resets the saved game state (zone_resetTaskProgress, every gPlayedCutscenes entry and the values saved with them). */
void save_resetGameState(void) {
    s32 i;

    zone_resetTaskProgress();
    for (i = 0; i < LEVEL_COUNT; i++) { gPlayedCutscenes[i] = 0; }

    gCheckpointLevel = LEVEL_W5_THRONE_ROOM;
    gPlayTime = 0;
    D_800D2E45 = 1;
}

/*
 * Loads EEPROM save file `eepromSlot` (0-3) into the game state. A file whose checksum fails resets the
 * state instead. While gSaveScanning is set (scanning all files), it also records the file in its save
 * slot's SaveSlotInfo if it is newer, and keeps the 27 bytes at gTaskDoneBits from the file with the most
 * bits set.
 */
void save_readFile(s32 eepromSlot) {
    u64 mask;
    s32 i;
    s32 j;
    u16 sum;
    u8 *p;
    s32 block;
    u8 byte;
    u8 bit;
    s32 flagCount;
    u8 bits;
    u32 value;
    s32 kept; /* debug: set when the scan keeps this file's task bits (the most bits so far); US only declares it */
    u8 saveSlot;
    s32 sequence;
    u8 backup[27];

    for (i = 0; i < 27; i++) {
        backup[i] = gTaskDoneBits[i];
    }
    if (gSaveEntryBits == NULL) {
        gSaveEntryBits = (u8 *)rom_loadPath(NULL, 1, 7) + 8;
    }
#if VERSION >= VERSION_US
    osWritebackDCache(gEepromBuffer, SAVE_FILE_SIZE);
    osInvalDCache(gEepromBuffer, SAVE_FILE_SIZE);
#endif
    block = eepromSlot * (SAVE_FILE_SIZE / 8) + 4;
    func_151DD3A0(&gSiMesgQueue, block, gEepromBuffer, SAVE_FILE_SIZE);
    p = gEepromBuffer;
#if VERSION >= VERSION_US
    sum = 0xCC;
#else
    sum = 0xCA;
#endif
    for (i = 2; i < SAVE_FILE_SIZE; i++) { sum += p[i] << (i & 3); }
    p += 2;
    if (sum != SAVE_READ_CHECKSUM(gEepromBuffer)) {
        save_resetGameState();
#if VERSION >= VERSION_US
        if (gScanBestFlagCount >= 0 && gSaveScanning != 0) {
#else
        if (gScanBestFlagCount >= 0) {
#endif
            for (i = 0; i < 27; i++) {
                gTaskDoneBits[i] = backup[i];
            }
        }
#if VERSION >= VERSION_US
        if (block == 0x34) {
            gSaveScanning = 0;
        }
#endif
    } else {
        saveSlot = *p;
        p += 5;
        sequence = p[-4] << 24;
        sequence |= p[-3] << 16;
        sequence |= p[-2] << 8;
        sequence |= p[-1];
        for (i = 0; i < 27; i++) {
            gTaskDoneBits[i] = *p++;
        }
        for (i = 0; i < 9; i++) {
            gSeenTextBits[i] = *p++;
        }
        gCheckpointLevel = *p++;
        gCheckpointSpawn = *p++;
        gSavedScore = *p++ << 8;
        gSavedScore |= *p++;
        player_setStat(0, 9, gSavedScore);
        value = *p++ << 24;
        value |= *p++ << 16;
        value |= *p++ << 8;
        value |= *p++;
        gPlayTime = value;
        byte = *p++;
        bit = 0x80;
        for (i = 0; i < LEVEL_COUNT; i++) {
            gPlayedCutscenes[i] = 0;
            mask = (u64)1 << (gSaveEntryBits[i] - 1);
            for (j = 0; j < gSaveEntryBits[i]; j++) {
                if (byte & bit) {
                    gPlayedCutscenes[i] |= mask;
                }
                if (bit == 1) {
                    byte = *p++;
                    bit = 0x80;
                } else {
                    bit >>= 1;
                }
                mask >>= 1;
            }
        }
#if VERSION >= VERSION_US
        if (gSaveScanning != 0 && saveSlot < 3) {
#else
        kept = FALSE;
        if (saveSlot < 3) {
#endif
            gEepromFileSlots[eepromSlot] = saveSlot;
            if (gSaveSlots[saveSlot].sequence < sequence) {
                flagCount = 0;
                for (i = 0; i < 27; i++) {
                    bits = gTaskDoneBits[i];
                    for (j = 8; j != 0; j--) {
                        if (bits & 1) {
                            flagCount++;
                        }
                        bits >>= 1;
                    }
                }
                gSaveSlots[saveSlot].playTime = gPlayTime;
                gSaveSlots[saveSlot].flagCount = flagCount;
                gSaveSlots[saveSlot].checkpointLevel = gCheckpointLevel;
                gSaveSlots[saveSlot].score = gSavedScore;
                gSaveSlots[saveSlot].sequence = sequence;
                gSaveSlots[saveSlot].eepromSlot = eepromSlot;
                if ((u8)flagCount >= gScanBestFlagCount) {
                    gScanBestFlagCount = (u8)flagCount;
#if VERSION >= VERSION_US
                    if (gSeenTextBits[8] & 0x20) {
                        D_800BE3DE = 1;
                    }
                } else {
                    for (i = 0; i < 27; i++) {
                        gTaskDoneBits[i] = backup[i];
                    }
                }
            } else {
                for (i = 0; i < 27; i++) {
                    gTaskDoneBits[i] = backup[i];
                }
            }
        }
        if (block == 0x34) {
            gSaveScanning = 0;
        }
#else
                    kept = TRUE;
                }
            }
        }
        if (!kept) {
            for (i = 0; i < 27; i++) {
                gTaskDoneBits[i] = backup[i];
            }
        }
#endif
    }
}
/*
 * Writes the game state as save slot `saveSlot` (0-2). The save goes to an EEPROM save file that no
 * other slot uses. Its last block is overwritten with 0xFE first, so an interrupted write fails the
 * checksum. Layout: checksum, slot, sequence, the gTaskDoneBits/gSeenTextBits/gCheckpointLevel/gCheckpointSpawn/
 * gSavedScore/gPlayTime values, then each gPlayedCutscenes entry packed MSB-first in gSaveEntryBits[i] bits.
 */
void save_writeSlot(s32 saveSlot) {
    u64 mask;
    s32 i;
    s32 j;
    volatile s32 ret; // matching: the dead save_writeEeprom result is stored to the stack
    u8 *p;
    s32 eepromSlot;
    u16 *check = (u16 *)gEepromBuffer; /* the record's checksum word */
    s32 sequence;
    u8 bit;
    u8 byte;
    u16 sum;

    sequence = (gSaveSlots[saveSlot].sequence + 1) & 0x7FFFFFFF;
    j = -1; /* bit mask of free EEPROM save files; matching: reuses j, a separate local allocates differently */
    for (i = 0; i < 3; i++) {
        if (gSaveSlots[i].sequence >= 0) {
            j &= ~(1 << gSaveSlots[i].eepromSlot);
        }
    }
    eepromSlot = 0;
    for (i = 0; i < 4; i++) {
        if ((1 << i) & j) {
            eepromSlot = i;
        }
    }
#if VERSION >= VERSION_US
    gSaveSlots[saveSlot].eepromSlot = eepromSlot;
    gSaveSlots[saveSlot].sequence = sequence;
    if (gResetPending == 0) {
        for (i = 0; i < 8; i++) { gEepromBuffer[i] = 0xFE; }
        osWritebackDCacheAll();
        osEepromWrite(&gSiMesgQueue, (eepromSlot << 4) + 0x13, gEepromBuffer);
    }
#endif
    if (gSaveEntryBits == NULL) {
        gSaveEntryBits = (u8 *)rom_loadPath(NULL, 1, 7) + 8;
    }
    p = (u8 *)(u32)&gEepromBuffer[2]; // matching: without the (u32) round trip the code changes
    *p++ = saveSlot;
    *p++ = (sequence >> 24) & 0xFF;
    *p++ = (sequence >> 16) & 0xFF;
    *p++ = (sequence >> 8) & 0xFF;
    *p++ = sequence & 0xFF;
    for (i = 0; i < 27; i++) { *p++ = gTaskDoneBits[i]; }
    for (i = 0; i < 9; i++) { *p++ = gSeenTextBits[i]; }
    *p++ = gCheckpointLevel; // matching: original loads it signed (lb)
    *p++ = gCheckpointSpawn;
    gSavedScore = player_getStat(0, 6);
    *p++ = (gSavedScore >> 8) & 0xFF;
    *p++ = gSavedScore & 0xFF;
    *p++ = ((u32)gPlayTime >> 24) & 0xFF;
    *p++ = ((u32)gPlayTime >> 16) & 0xFF;
    *p++ = ((u32)gPlayTime >> 8) & 0xFF;
    *p++ = gPlayTime & 0xFF;
#if VERSION >= VERSION_US
    for (i = 0; i < 69; i++) { p[i] = 0; }
#else
    for (i = 0; i < 65; i++) { p[i] = 0; }
#endif
    byte = 0;
    bit = 0x80;
    for (i = 0; i < LEVEL_COUNT; i++) {
        mask = (u64)1 << (gSaveEntryBits[i] - 1);
        for (j = 0; j < gSaveEntryBits[i]; j++) {
            if (gPlayedCutscenes[i] & mask) {
                byte |= bit;
            }
            if (bit == 1) {
                *p++ = byte;
                byte = 0;
                bit = 0x80;
            } else {
                bit >>= 1;
            }
            mask >>= 1;
        }
    }
#if VERSION >= VERSION_US
    sum = 0xCC;
#else
    sum = 0xCA;
#endif
    for (i = 2; i < SAVE_FILE_SIZE; i++) { sum += gEepromBuffer[i] << (i & 3); }
    SAVE_WRITE_CHECKSUM(check, sum);
#if VERSION >= VERSION_US
    osWritebackDCacheAll();
#endif
    if (gResetPending == 0) {
        ret = save_writeEeprom(&gSiMesgQueue, eepromSlot * (SAVE_FILE_SIZE / 8) + 4, gEepromBuffer, SAVE_FILE_SIZE);
    }
}
/* Erases every EEPROM save file loaded as save slot `saveSlot` by overwriting its first two blocks. */
void save_eraseSlot(s32 saveSlot) {
    s32 i;
    s32 ret;
    s32 block;
    u8 *buffer = gEepromBuffer;

    for (i = 0; i < 8; i++) { buffer[i] = 0xFF; }
#if VERSION >= VERSION_US
    osWritebackDCacheAll();
#endif
    if (gResetPending == 0) {
        for (i = 0; i < 4; i++) {
            if (saveSlot == gEepromFileSlots[i]) {
#if VERSION >= VERSION_US
                block = i * 16 + 4;
                ret = osEepromWrite(&gSiMesgQueue, block, buffer);
                // matching: "+ ret - ret" and "if (ret) {}" keep the unused first result in a saved register
                ret = osEepromWrite(&gSiMesgQueue, block + 1, buffer) + ret - ret;
                if (ret) {}
#else
                block = i * 15 + 4;
                ret = osEepromWrite(&gSiMesgQueue, block, buffer);
#endif
            }
        }
    }
}
void save_resetModeSettings(void) {
    s32 i;

    for (i = 0; i < 0x68; i++) {
        gModeSettingsRecord[i] = 0;
    }

    for (i = 0; i < 10; i++) {
        gModeSettings[i].lives = 3;
        gModeSettings[i].botDifficulty = 2;
        gModeSettings[i].unk4 = 1;
        gModeSettings[i].timeLimit = 10;
        switch (i) {
            case 0:
                gModeSettings[i].unk5 = 3;
                break;
            case 1:
            case 2:
                gModeSettings[i].unk5 = 5;
                break;
            case 7:
                gModeSettings[i].unk5 = 20;
                break;
            case 5:
                gModeSettings[i].unk5 = 20;
                gModeSettings[i].timeLimit = 0;
                break;
            case 8:
            case 9:
                gModeSettings[i].unk5 = 3;
                break;
        }
        gModeSettings[i].scoreLimit = 0;
    }
}
/* Reads the gModeSettingsRecord record from EEPROM; resets it (save_resetModeSettings) if its checksum fails. */
void save_readModeSettings(void) {
    s32 i;
    u16 sum;

#if VERSION >= VERSION_US
    func_151DD3A0(&gSiMesgQueue, 0x44, gModeSettingsRecord, 0x70);
    sum = 0xCC;
#else
    func_151DD3A0(&gSiMesgQueue, 0x40, gModeSettingsRecord, 0x68);
    sum = 0xCA;
#endif
    for (i = 2; i < 0x68; i++) { sum += gModeSettingsRecord[i] << (i & 3); }
    if (SAVE_READ_CHECKSUM(gModeSettingsRecord) != sum) {
        save_resetModeSettings();
    }
}
/* Checksums the gModeSettingsRecord record and writes it to EEPROM. */
void save_writeModeSettings(void) {
    u16 sum;
    volatile s32 ret; // matching: the dead save_writeEeprom result is stored to the stack (plain, IDO drops the store and the slot)
    s32 i;

#if VERSION >= VERSION_US
    sum = 0xCC;
#else
    sum = 0xCA;
#endif
    for (i = 2; i < 0x68; i++) { sum += gModeSettingsRecord[i] << (i & 3); }
    SAVE_WRITE_CHECKSUM(gModeSettingsRecord, sum);
    if (gResetPending == 0) {
#if VERSION >= VERSION_US
        ret = save_writeEeprom(&gSiMesgQueue, 0x44, gModeSettingsRecord, 0x70);
#else
        ret = save_writeEeprom(&gSiMesgQueue, 0x40, gModeSettingsRecord, 0x68);
#endif
    }
}
/*
 * Reads the settings record (gSettings) from EEPROM, or sets every entry to -1 if its checksum fails;
 * entry 0x10 keeps its current value either way. save_validateSettings then resets out-of-range entries.
 */
void save_readSettings(void) {
    u16 sum;
    s32 i;
    s8 saved;

    func_151DD3A0(&gSiMesgQueue, 0, gEepromBuffer, 0x20);
#if VERSION >= VERSION_US
    sum = 0xCC;
#else
    sum = 0xCA;
#endif
    for (i = 2; i < 0x1E; i++) { sum += gEepromBuffer[i] << (i & 3); }
    saved = gSettings[0x10];
    if (sum != SAVE_READ_CHECKSUM(gEepromBuffer)) {
        for (i = 0; i < 0x1C; i++) { gSettings[i] = -1; }
    } else {
        for (i = 0; i < 0x1C; i++) { gSettings[i] = gEepromBuffer[i + 2]; }
    }
    gSettings[0x10] = saved;
    save_validateSettings();
    save_checkCodeTamper();
    gSettingsLoaded = 1;
}

/* Checksums the settings record (gSettings) and writes it to EEPROM. */
void save_writeSettings(void) {
    u16 sum;
    volatile s32 ret; // matching: the dead save_writeEeprom result is stored to the stack
    s32 i;

    for (i = 0; i < 0x1C; i++) { gEepromBuffer[i + 2] = gSettings[i]; }
#if VERSION >= VERSION_US
    sum = 0xCC;
#else
    sum = 0xCA;
#endif
    for (i = 2; i < 0x1E; i++) { sum += gEepromBuffer[i] << (i & 3); }
    SAVE_WRITE_CHECKSUM(gEepromBuffer, sum);
    if (gResetPending == 0) {
        ret = save_writeEeprom(&gSiMesgQueue, 0, gEepromBuffer, 0x20);
    }
}

void func_15007644(void) {
}

/* Requests a settings load (save_readSettings). */
void save_requestReadSettings(void) {
    gEepromRequest = EEPROM_REQ_LOAD_SETTINGS;
    gEepromRequestArg = 0;
}

/* Requests a settings save (save_writeSettings). */
void save_requestWriteSettings(void) {
    gEepromRequest = EEPROM_REQ_SAVE_SETTINGS;
    gEepromRequestArg = 0;
}

/* Requests a gModeSettingsRecord load (save_readModeSettings). */
void save_requestReadModeSettings(void) {
    gEepromRequest = EEPROM_REQ_LOAD_2F0;
    gEepromRequestArg = 0;
}

/* Requests a gModeSettingsRecord save (save_writeModeSettings). */
void save_requestWriteModeSettings(void) {
    gEepromRequest = EEPROM_REQ_SAVE_2F0;
    gEepromRequestArg = 0;
}

/* Requests a load of EEPROM save file `eepromSlot` (save_readFile); a negative one resets the state. */
void save_requestReadFile(s32 eepromSlot) {
    if (eepromSlot < 0) {
        save_resetGameState();
    }
    if (eepromSlot >= 0 && eepromSlot < 4 && gIsMultiplayer == 0) {
        gEepromRequest = EEPROM_REQ_LOAD_FILE;
        gEepromRequestArg = eepromSlot;
    }
}

/* Requests a save to save slot `saveSlot` (save_writeSlot). */
void save_requestWriteSlot(s32 saveSlot) {
    if (saveSlot >= 0 && saveSlot < 3 && gIsMultiplayer == 0) {
        gEepromRequest = EEPROM_REQ_SAVE_SLOT;
        gEepromRequestArg = saveSlot;
    }
}

/* Requests erasing save slot `saveSlot` (save_eraseSlot). */
void save_requestEraseSlot(s32 saveSlot) {
    if (saveSlot >= 0 && saveSlot < 3) {
        gEepromRequest = EEPROM_REQ_ERASE_SLOT;
        gEepromRequestArg = saveSlot;
    }
}

/* Marks all save slots empty and clears the save state, ready to scan the EEPROM save files. */
void save_beginScan(void) {
    s32 i;

    gSaveSlots[0].sequence = -1;
    gSaveSlots[1].sequence = -1;
    gSaveSlots[2].sequence = -1;
    gSaveSlots[0].eepromSlot = -1;
    gSaveSlots[1].eepromSlot = -1;
    gSaveSlots[2].eepromSlot = -1;
    gScanBestFlagCount = -1;
#if VERSION >= VERSION_US
    D_800BE3DE = 0;
    gSaveScanning = 1;
    for (i = 0; i < 27; i++) { gTaskDoneBits[i] = 0; }
    for (i = 0; i < 9; i++) { gSeenTextBits[i] = 0; }
#endif
    for (i = 0; i < 4; i++) { gEepromFileSlots[i] = -1; }
}
