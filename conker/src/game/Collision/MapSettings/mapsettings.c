#include <ultra64.h>
#include "conker/boot.h"
#include "conker/collision.h"
#include "conker/game.h"
#include "conker/level.h"
#include "conker/rom.h"
#include "conker/save.h"
#include "conker/script.h"
#include "version.h"

/*
 * US file boundary chosen at 0x15002F40 (collision_setFloorReach starts the next file): debug and ECTS prove a
 * boundary before collision_loadMapSettings (4 zero bytes in both), but no US evidence pins this address against
 * 0x15002FA0 (collision_setFloorReach, US only, is non-static, called from game/Game/LevelStart/levelstart.c and
 * touches game/Collision/Floor/floor.c's gFloorQueryReach); either address builds identical ROMs.
 */

#if VERSION >= VERSION_US
/** Sets gFloorQueryReach for map `map`: 150 on maps 50 and 51, otherwise 85 when gIsMultiplayer is set, else 50. */
void collision_setFloorReach(s32 map) {
    if (map == 50 || map == 51) {
        gFloorQueryReach = 150.0f;
    } else if (gIsMultiplayer) {
        gFloorQueryReach = 85.0f;
    } else {
        gFloorQueryReach = 50.0f;
    }
}

/** XOR (un)scrambling for the constants of the ROM check below. */
s32 collision_xorScramble(s32 value) {
    return value ^ 0xF0F0F0F0;
}
#endif

/**
 * Loads map `map`'s settings resource into gLevelHeader (fatal error if it is missing) and
 * publishes its gLevelTaskCount/gLevelTaskIds table. If the cartridge word at 0xB0000A5C is not the
 * expected one, the table length taskCount is halved. Debug has no cartridge check: there the soak test
 * (gSoakTest) clears taskCount while it loads each level or plays each cutscene.
 */
void collision_loadMapSettings(s32 map) {
    LevelSettingsAsset *res;
    s32 count;
    u32 loaded;
    LevelHeader *info;
#if VERSION >= VERSION_US
    u32 romWord;
#endif

    res = rom_loadPathTable(&loaded, 0, &count, 2, 21, map);
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): the level header address takes four bytes before the size word */
    if (count != 0 && (((s32 *)res)[1] << 8) != 0) {
#else
    if (count != 0 && (res->unk4 << 8) != 0) {
#endif
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): the first level settings word holds the header address */
        gLevelHeader = (LevelHeader *)(size_t)((u32 *)res)[0];
#else
        gLevelHeader = res->header;
#endif
        if (loaded == 0) {
            gDebugStatusCode = 0xC000037;
            debug_fatalTrap();
        }
        if (gLevelHeader == NULL) {
            gDebugStatusCode = 0xC000037;
            debug_fatalTrap();
        }
    } else {
        // matching: an empty else; without it IDO loads gLevelHeader for the code below later (debug)
    }
#if VERSION >= VERSION_US
    // collision_xorScramble(0x40F0FAAC) == 0xB0000A5C, collision_xorScramble(0xE7B00F09) == 0x1740FFF9
    osPiReadIo(collision_xorScramble(0x40F0FAAC), &romWord);
    romWord = collision_xorScramble(romWord);
    if (romWord != 0xE7B00F09) {
        info = gLevelHeader;
        info->taskCount >>= 1;
    }

    info = gLevelHeader;
    if (info->taskCount != 0) {
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): read the third level settings word before publishing the task count and ID list */
        {
            u16 *ids = (u16 *)(size_t)((u32 *)res)[2];

            gLevelTaskCount = info->taskCount;
            gLevelTaskIds = ids;
        }
#else
        gLevelTaskCount = info->taskCount;
        gLevelTaskIds = res->idList;
#endif
    } else {
        gLevelTaskCount = 0;
        gLevelTaskIds = NULL;
    }

    if (gHumanCount >= 2 && info->skyMode == 4) {
        info->skyMode = 2;
    }
#else
    if (gSoakTest.state == SOAK_LOADING_EACH_LEVEL) {
        gLevelHeader->taskCount = 0;
    }
    if (gSoakTest.state == SOAK_PLAYING_EACH_CUTSCENE) {
        gLevelHeader->taskCount = 0;
    }

    if (gLevelHeader->taskCount != 0) {
        gLevelTaskCount = gLevelHeader->taskCount;
        gLevelTaskIds = res->idList;
    } else {
        gLevelTaskCount = 0;
        gLevelTaskIds = NULL;
    }

    if (gHumanCount >= 2 && gLevelHeader->skyMode == 4) {
        gLevelHeader->skyMode = 2;
    }
#endif
}

/* Empty: its address ends the tamper checksum over collision_loadMapSettings in particle_spawnSoundPulse. */
void collision_loadMapSettingsChecksumEnd(void) {
}
