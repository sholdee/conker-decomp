#include <ultra64.h>

// This file's .bss, defined before the headers that declare the globals: IDO lays out .bss in
// the order it first sees each name, and that order also depends on how many types and variables are
// declared before it (see init/Sched/SchedInit/schedinit.c).
u8 gSpawnModelTypeCount;      // number of distinct spawn model types in gSpawnModelTypes
u16 gSpawnModelTypes[8];  // the distinct spawn model types (< 0xBB) of the level
s32 *gSpawnModelData[8]; // per spawn model type: data loaded by rom_loadPathTo

#include "conker/actor.h"
#include "conker/collision.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/level.h"
#include "conker/player.h"
#include "conker/rom.h"
#include "conker/save.h"
#include "version.h"

/* Collects the distinct spawn-table model types (< 0xBB) and the data rom_loadPathTo loads for each. */
void level_collectSpawnModelTypes(void) {
    s32 i;
    s32 j;
    s32 found;
    s32 *data;
    s32 id;

    gSpawnModelTypeCount = 0;
    data = NULL;
    for (i = 0; i < gSpawnRecordCount; i++) {
        id = gSpawnRecords[i].type;
        found = 0;
        for (j = 0; j < gSpawnModelTypeCount; j++) {
            if (id == gSpawnModelTypes[j]) {
                found = 1;
                break;
            }
        }
        if (found) {
            continue;
        }
        if (id < 0xBB) {
            rom_loadPathTo(&data, 2, 0x12, id);
        }
        if (data != NULL) {
            gSpawnModelData[gSpawnModelTypeCount] = data;
            gSpawnModelTypes[gSpawnModelTypeCount] = id;
            gSpawnModelTypeCount++;
        }
    }
}

/* Loads the spawn table for `levelId` (base entries from ROM plus the level's own), then fills in one
 * entry per player slot (the first gPlayerCount) from the type player_getStat reports and the slot's object.
 * Eight WMP levels take the 16-record table D_16004A58; every other level, LEVEL_WMP_ARENA and
 * LEVEL__WMP_HAUNTED_HOUSE among them, takes gBaseSpawnRecords. */
void level_loadSpawnTable(s32 levelId) {
    s32 j;
    u8 *romEnd;
    u8 *romStart;
    u32 size;
    Actor *obj;
    s32 count;

    actor_clearModelTables();
    switch (levelId) {
    case LEVEL_WMP_HEIST:
    case LEVEL_WMP_TANK:
#if VERSION == VERSION_DEBUG
    case LEVEL_WMP_ARENA:
#endif
    case LEVEL_WMP_BEACH:
    case LEVEL_WMP_MAIN_WAR:
    case LEVEL_WMP_BEACH_WAR:
    case LEVEL_WMP_VOLCANO_RACE:
    case LEVEL_WMP_TUNNELS:
    case LEVEL_WMP_RAPTOR:
        romStart = D_1A34E0;
        romEnd = compressed_ROM_START;
        break;
    default:
        romStart = D_1A33F0;
        romEnd = D_1A34E0;
        break;
    }
    size = romEnd - romStart;
    gSpawnRecords = allocate_memory(rom_getPathSize(2, 0xE, levelId) + size, 1, 2, 0);
    rom_read((s32)romStart, gSpawnRecords, size, 1);
    gSpawnRecordCount = size / sizeof(SpawnRecord);
    gSpawnFirstCount = gSpawnRecordCount;
    gSpawnRecordCount += rom_loadPathInto(&gSpawnRecords[gSpawnRecordCount], 0, 2, 0xE, levelId) / sizeof(SpawnRecord);
    level_allocSpawnPaths(levelId);
    count = gSpawnRecordCount;
    gSpawnInUse = allocate_memory(count, 1, 0, 0);
    size = count * sizeof(s16);
    gSpawnDelays = allocate_memory(size, 1, 0, 0);
    bzero(gSpawnInUse, count);
    bzero(gSpawnDelays, size);
    gActorFrameCount = 0;
    {
        s32 i;

        for (i = 0; i < gPlayerCount; i++) {
            if ((1 << i) & gMatchState.playerMask) {
                s32 type = player_getStat(i, 1);

                gSpawnRecords[i].removed = 0;
                switch (type) {
                case 0:
                    if (level == LEVEL_W5_BANK || level == LEVEL_W5_BANK_END || level == LEVEL_W5_END_ARENA) {
                        gSpawnRecords[i].type = MODEL_CONKER_MATRIX_OUTFIT;
                    } else {
                        gSpawnRecords[i].type = MODEL_CONKER;
                    }
                    break;
                case 16:
                    gSpawnRecords[i].type = MODEL_CONKER_MATRIX_OUTFIT;
                    break;
                case 1:
                    gSpawnRecords[i].type = MODEL_WEASEL_PATTERNED_SHIRT;
                    break;
                case 2:
                    gSpawnRecords[i].type = MODEL_WEASEL_BLACK_HELMET_AND_UNIFORM;
                    break;
                case 3:
                    gSpawnRecords[i].type = MODEL_TEDIZ_VARIANT_2;
                    break;
                case 4:
                    gSpawnRecords[i].type = MODEL_SHC_SOLDIER_VARIANT;
                    break;
                case 37:
                    gSpawnRecords[i].type = MODEL_SHC_SERGEANT_VARIANT;
                    gSpawnRecords[i].xz_scale = gSpawnRecords[i].y_scale = 0.6000000238f;
                    break;
                case 38:
                    gSpawnRecords[i].type = MODEL_TEDIZ_BROAD_SHOULDERED_VARIANT;
                    gSpawnRecords[i].xz_scale = gSpawnRecords[i].y_scale = 0.6000000238f;
                    break;
                case 39:
                    gSpawnRecords[i].type = MODEL_GREGG_THE_GRIM_REAPER_HOODED;
                    break;
                case 40:
                    gSpawnRecords[i].type = MODEL_GREGG_THE_GRIM_REAPER_WITHOUT_ROBE;
                    break;
                case 33:
                    gSpawnRecords[i].type = MODEL_ZOMBIE_DARK_SUIT;
                    break;
                case 34:
                    gSpawnRecords[i].type = MODEL_ZOMBIE_PURPLE_DRESS;
                    break;
                case 11:
                    gSpawnRecords[i].type = MODEL_UGA_BUGA_RED_TUNIC;
                    break;
                case 35:
                    gSpawnRecords[i].type = MODEL_ENEMY_BAT;
                    gSpawnRecords[i].interaction_state = ACTOR_TYPE_FLYING_PLAYER;
                    break;
                case 36:
                    gSpawnRecords[i].type = MODEL_CONKER_BAT;
                    gSpawnRecords[i].interaction_state = ACTOR_TYPE_FLYING_PLAYER;
                    break;
                case 17:
                case 18:
                case 19:
                case 20:
                case 21:
                case 22:
                case 23:
                case 24:
                case 25:
                case 26:
                case 27:
                case 28:
                    gSpawnRecords[i].type = MODEL_VILLAGER_BROWN_HAT;
                    break;
                case 29:
                case 30:
                case 31:
                case 32:
                    gSpawnRecords[i].type = MODEL_VILLAGER_STRIPED_BONNET;
                    break;
                case 12:
                case 13:
                case 14:
                case 15:
                    gSpawnRecords[i].type = MODEL_UGA_BUGA_SUNGLASSES;
                    if (i < gHumanCount) {
                        gSpawnRecords[i].interaction_state = ACTOR_TYPE_PLAYER;
                    } else {
                        gSpawnRecords[i].interaction_state = ACTOR_TYPE_PATH_FOLLOWER;
                    }
                    gSpawnRecords[i].objFlags |= 4;
                    gSpawnRecords[i].intelwalk = 0xD;
                    break;
                case 8:
                    gSpawnRecords[i].type = MODEL_TANK_LARGE;
                    gSpawnRecords[i].interaction_state = ACTOR_TYPE_TANK;
                    gSpawnRecords[i].drawFlags = 0xAA;
                    if (i >= gHumanCount) {
                        gSpawnRecords[i].intelwalk = 3;
                    } else {
                        gSpawnRecords[i].intelwalk = 1;
                    }
                    gSpawnRecords[i].objFlags |= 0x180000;
                    gSpawnRecords[i].unkE |= 0x80;
                    break;
                case 10:
                    gSpawnRecords[i].type = MODEL_TANK_LARGE;
                    gSpawnRecords[i].interaction_state = 0x25;
                    gSpawnRecords[i].drawFlags = 0xA8;
                    gSpawnRecords[i].intelwalk = 3;
                    gSpawnRecords[i].objFlags |= 0x100000;
                    break;
                case 9:
                    gSpawnRecords[i].type = MODEL_RAPTOR;
                    gSpawnRecords[i].interaction_state = ACTOR_TYPE_MOUNT;
                    gSpawnRecords[i].drawFlags = 0xA8;
                    gSpawnRecords[i].intelwalk = 2;
                    gSpawnRecords[i].xz_scale = 0.6999999881f;
                    gSpawnRecords[i].y_scale = 0.6999999881f;
                    gSpawnRecords[i].objFlags |= 1;
                    break;
                }
#if VERSION >= VERSION_US
                if (level == LEVEL_WMP_VOLCANO_RACE || level == LEVEL_W1_VOLCANO_RACE) {
                    gSpawnRecords[i].objFlags |= 0x4000000;
                }
#endif
                obj = movement_obj;
                // matching: `| 0` keeps IDO from strength-reducing &movement_obj[i] into a loop pointer.
                // Tried: &movement_obj[i], movement_obj + i, i + movement_obj, obj += i, &obj[i], and
                // movement_obj[i].xpos without obj.
                obj += i | 0;
                gSpawnRecords[i].x = obj->xpos;
                gSpawnRecords[i].y = obj->ypos;
                gSpawnRecords[i].z = obj->zpos;
                gSpawnRecords[i].angle = obj->angle >> 8;
                continue;
            }
            gSpawnRecords[i].removed = 1;
        }
    }
    level_collectSpawnModelTypes();
    for (j = 0; j < gSpawnRecordCount; j++) {
        if (gSpawnRecords[j].unique_id == 0) {
            gSpawnRecords[j].unique_id = collision_getFreeUniqueId();
        }
    }
    collision_trySpawnRecords(levelId, 1, 1);
    player_cancelWarp(0);
    collision_trySpawnRecords(levelId, 1, 0);
}

/* An entry of the level's path table: the path's byte offset from the table start and its point count. */
typedef struct {
    s32 offset;
    s32 count;
} PathTableEntry;

/* Allocates one path per spawn entry: an empty two-point path for each player slot, and the level's own
 * paths for the level-specific spawn entries. */
void level_allocSpawnPaths(s32 levelId) {
    s16 count;
    PathTableEntry *table;
    s32 i;
    u32 countsSize;

    count = gSpawnRecordCount;
    table = NULL;
#ifdef NATIVE_PORT /* port: phase 6, literal size: an array of pointers */
    gSpawnPaths = allocate_memory(count * (s32)sizeof(PathPoint *), 1, 0, 0);
    countsSize = count;
    gSpawnPathCounts = allocate_memory(countsSize, 1, 0, 0);
    bzero(gSpawnPaths, count * (s32)sizeof(PathPoint *));
#else
    gSpawnPaths = allocate_memory(count * 4, 1, 0, 0); // matching: `* sizeof(PathPoint *)` makes the size unsigned and moves bytes
    countsSize = count;
    gSpawnPathCounts = allocate_memory(countsSize, 1, 0, 0);
    bzero(gSpawnPaths, count * 4);
#endif
    bzero(gSpawnPathCounts, countsSize);
    for (i = 0; i < gPlayerCount; i++) {
        gSpawnPaths[i] = allocate_memory(2 * sizeof(PathPoint), 1, 2, 0); // centre + one waypoint
        bzero(gSpawnPaths[i], 2 * sizeof(PathPoint));
        gSpawnPathCounts[i] = 2;
    }
    if (rom_loadPathTo(&table, 2, 0x10, levelId) != 0) {
        for (i = gSpawnFirstCount; i < gSpawnRecordCount; i++) {
            if (table[i - gSpawnFirstCount].offset != 0) {
                gSpawnPathCounts[i] = table[i - gSpawnFirstCount].count;
                gSpawnPaths[i] = (PathPoint *)((u8 *)table + table[i - gSpawnFirstCount].offset);
            }
        }
    }
}
