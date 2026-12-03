#include <ultra64.h>
#include "version.h"
#include "structs.h"
#include "conker/actor.h"
#include "conker/cont.h"
#include "conker/cutscene.h"
#include "conker/game.h"
#include "conker/heap.h"
#include "conker/player.h"
#include "conker/rom.h"
#include "conker/save.h"
#include "conker/script.h"
#include "conker/text.h"
#include "conker/zone.h"

#if VERSION == VERSION_DEBUG
/*
 * Only the debug build has this file: the soak test. It lies between game/Debug/PixelMarker/pixelmarker and
 * game/Text/FixedFont/fixedfont. game_mainLoop runs func_debug_150413E8 each frame. Hold L, R and Z in the
 * front end to start the test: it loads each level, starts the tasks of each chapter, starts each task and
 * plays each cutscene of each level, and writes a result for each of the four parts.
 */
SoakTest D_debug_800A09F0;

/* Starts the task of the chapter's resource table entry chapterTaskIndex, as save_startListSelection does. */
void func_debug_15041140(void) {
    s32 resourceCount;
    s32 resource;
    s32 startScore;

    script_loadResourceTable(D_debug_800A09F0.chapter, &resourceCount);
    D_debug_800A09F0.chapterTaskTotal = resourceCount;
    script_areResourceDepsLoaded(D_debug_800A09F0.chapter, D_debug_800A09F0.chapterTaskIndex, &resource, &startScore);
    D_debug_800A09F0.chapterTask = resource;

    zone_resetTaskProgress();
    script_markRelatedTasksDone(D_debug_800A09F0.chapterTask);
    func_1509CC94(D_debug_800A09F0.chapterTask);
    gNextLevel = script_getTaskLevel(D_debug_800A09F0.chapterTask);
    D_debug_800A09F0.level = gNextLevel;
    player_setStat(0, 9, startScore);
    gSavedScore = startScore;

    gPlayerSpawnPoints[0] = script_getTaskSpawnPoint(D_debug_800A09F0.chapterTask);

    gMatchFlags = 0;
    gCurrentSaveSlot = -1;
    gFrontEndState = 0;
    D_800E0B99 = 1;
    gPlayerCount = 1;
    gHumanCount = 1;
    gHumansRemaining = 1;

    D_800BE618 = 1;
    gDefaultLives = 6;

    gDefaultCharacters[0] = 0;
    gRespawnPending = 0;
    gTeamSize = 1;
    gStartedFromListSelection = 1;
    D_debug_800A09F0.levelChangeLocked = FALSE;
    game_requestLevelChange(6, gNextLevel, script_getTaskSpawnPoint(D_debug_800A09F0.chapterTask), 0, 1);
    D_debug_800A09F0.levelChangeLocked = TRUE;
    script_freeResourceTable();
}

/* Steps to the next level that the soak test loads: it skips the test levels and the front end's levels. */
void func_debug_150412A0(void) {
    D_debug_800A09F0.level++;
    while (D_debug_800A09F0.level == LEVEL__W2_MOLEHOLE || D_debug_800A09F0.level == LEVEL_ANIMTEST
           || D_debug_800A09F0.level == LEVEL__HITS_TEST || D_debug_800A09F0.level == LEVEL__W2_WARZONE
           || D_debug_800A09F0.level == LEVEL__W2_MISSILE_SILO || D_debug_800A09F0.level == LEVEL__W3_ED_TEST
           || D_debug_800A09F0.level == LEVEL__MARK_TEST || D_debug_800A09F0.level == LEVEL_FRONTEND
           || D_debug_800A09F0.level == LEVEL__W1_DOG_FISH_NURSERY
           || D_debug_800A09F0.level == LEVEL_GENERIC_CUTSCENES || D_debug_800A09F0.level == LEVEL_WFRONTEND_TABLE
           || D_debug_800A09F0.level == LEVEL__PRESENT_CUTSCENE
           || D_debug_800A09F0.level == LEVEL__WMP_HAUNTED_HOUSE) {
        D_debug_800A09F0.level++;
    }
}

/* The soak test's frame update (game_mainLoop). */
void func_debug_150413E8(void) {
    u8 *cutsceneCounts;
    s32 done;

    switch (D_debug_800A09F0.state) {
    case SOAK_NOT_STARTED:
        if (level == LEVEL_FRONTEND) {
            if ((gButtonsPressed[0] & L_TRIG) && (gButtonsPressed[0] & R_TRIG) && (gPadTable[0]->button & Z_TRIG)) {
                bzero(&D_debug_800A09F0, sizeof(D_debug_800A09F0));
                D_debug_800A09F0.state++;
                D_debug_800A09F0.subState = 0;
                D_debug_800A09F0.level = 0;
                D_debug_800A09F0.task = 0;
                D_debug_800A09F0.levelTest = SOAK_RESULT_FAILED;
                D_debug_800A09F0.chapter = -1;
                D_debug_800A09F0.taskIndex = 1;
                D_debug_800A09F0.cutscene = -1;
                D_debug_800A09F0.levelChangeLocked = TRUE;
                gFrontEndState = 0;
            }
        }
        break;

    case SOAK_LOADING_EACH_LEVEL:
        switch (D_debug_800A09F0.subState) {
        case 0:
            D_debug_800A09F0.levelChangeLocked = FALSE;
            game_requestLevelChange(6, D_debug_800A09F0.level, 0, 0, 1);
            D_debug_800A09F0.levelChangeLocked = TRUE;
            D_debug_800A09F0.subState++;
            D_debug_800A09F0.timer = 0;
            break;
        case 1:
            D_debug_800A09F0.timer += gFrameTicks;
            if (D_debug_800A09F0.timer > 60) {
                func_debug_150412A0();
                if (D_debug_800A09F0.level >= LEVEL_COUNT) {
                    D_debug_800A09F0.levelTest = SOAK_RESULT_OKAY;
                    D_debug_800A09F0.state++;
                    D_debug_800A09F0.timer = 0;
                    D_debug_800A09F0.chapterTest = SOAK_RESULT_FAILED;
                    D_debug_800A09F0.subState = 0;
                } else {
                    D_debug_800A09F0.subState = 0;
                }
            }
            break;
        }
        break;

    case SOAK_PLAYING_EACH_CHAPTER:
        switch (D_debug_800A09F0.subState) {
        case 0:
            D_debug_800A09F0.chapter++;
            D_debug_800A09F0.chapterTaskIndex = 0;
            if (D_debug_800A09F0.chapter >= 9) {
                D_debug_800A09F0.chapterTest = SOAK_RESULT_OKAY;
                D_debug_800A09F0.state++;
                D_debug_800A09F0.timer = 0;
                D_debug_800A09F0.taskTest = SOAK_RESULT_FAILED;
                D_debug_800A09F0.subState = 0;
            } else {
                func_debug_15041140();
                D_debug_800A09F0.subState = 1;
                D_debug_800A09F0.timer = 0;
            }
            /* fallthrough */
        case 1:
            if (gCutsceneStates[0] == 0) {
                D_debug_800A09F0.timer += gFrameTicks;
            }
            if (D_debug_800A09F0.timer > 300) {
                D_debug_800A09F0.timer = 0;
                D_debug_800A09F0.chapterTaskIndex++;
                if (D_debug_800A09F0.chapterTaskIndex >= D_debug_800A09F0.chapterTaskTotal) {
                    D_debug_800A09F0.subState = 0;
                } else {
                    func_debug_15041140();
                }
            }
            break;
        }
        break;

    case SOAK_PLAYING_EACH_TASK:
        switch (D_debug_800A09F0.subState) {
        case 0:
            zone_resetTaskProgress();
            zone_resetTaskWorkingSet();
            D_debug_800A09F0.task = script_findTaskIndex(D_debug_800A09F0.taskIndex);
            if (D_debug_800A09F0.task >= 202) {
                D_debug_800A09F0.taskTest = SOAK_RESULT_OKAY;
                D_debug_800A09F0.state++;
                D_debug_800A09F0.timer = 0;
                D_debug_800A09F0.cutsceneTest = SOAK_RESULT_FAILED;
                D_debug_800A09F0.subState = 0;
                D_debug_800A09F0.level = -1;
            } else {
                func_1509CC94(D_debug_800A09F0.task);
                script_markRelatedTasksDone(D_debug_800A09F0.task);
                gCurrentSaveSlot = 2;
                gNextLevel = script_getTaskLevel(D_debug_800A09F0.task);
                D_debug_800A09F0.level = gNextLevel;
                gPaused = FALSE;
                movement_obj[0].mv->spawnIndex = gPlayerSpawnPoints[0] = script_getTaskSpawnPoint(D_debug_800A09F0.task);
                gStartedFromListSelection = 1;
                gAutoSavePending = 1;
                D_debug_800A09F0.levelChangeLocked = FALSE;
                game_requestLevelChange(6, gNextLevel, script_getTaskSpawnPoint(D_debug_800A09F0.task), 0, 1);
                D_debug_800A09F0.levelChangeLocked = TRUE;
                D_debug_800A09F0.subState = 1;
                D_debug_800A09F0.timer = 0;
            }
            /* fallthrough */
        case 1:
            if (gCutsceneStates[0] == 0) {
                D_debug_800A09F0.timer += gFrameTicks;
            }
            if (D_debug_800A09F0.timer > 300) {
                D_debug_800A09F0.subState = 0;
                D_debug_800A09F0.taskIndex++;
            }
            break;
        }
        break;

    case SOAK_PLAYING_EACH_CUTSCENE:
        switch (D_debug_800A09F0.subState) {
        case 0:
            cutsceneCounts = rom_loadPath(NULL, 1, 7);
            cutsceneCounts += 8; /* the resource's header (save.h gSaveEntryBits is the same table) */
            done = FALSE;
            do {
                func_debug_150412A0();
                if (D_debug_800A09F0.level >= LEVEL_COUNT) {
                    D_debug_800A09F0.cutsceneTest = SOAK_RESULT_OKAY;
                    done = TRUE;
                    D_debug_800A09F0.state++;
                } else if (cutsceneCounts[D_debug_800A09F0.level] != 0) {
                    D_debug_800A09F0.levelChangeLocked = FALSE;
                    game_requestLevelChange(6, D_debug_800A09F0.level, 0, 0, 1);
                    D_debug_800A09F0.levelChangeLocked = TRUE;
                    D_debug_800A09F0.timer = 0;
                    D_debug_800A09F0.subState = 1;
                    D_debug_800A09F0.cutscene = -1;
                    D_debug_800A09F0.numCutscenes = cutsceneCounts[D_debug_800A09F0.level];
                    done = TRUE;
                }
            } while (!done);
            heap_free(cutsceneCounts - 8);
            break;
        case 1:
            if (gCutsceneStates[0] == 0) {
                D_debug_800A09F0.cutscene++;
                if (D_debug_800A09F0.cutscene >= D_debug_800A09F0.numCutscenes) {
                    D_debug_800A09F0.subState = 0;
                } else {
                    cutscene_setAnchor(0, 0, 0, 0);
                    cutscene_start(level, D_debug_800A09F0.cutscene, 0, 0, 0);
                }
            }
            break;
        }
        break;

    case SOAK_FINISHED:
        D_debug_800A09F0.state = SOAK_NOT_STARTED;
        D_debug_800A09F0.levelChangeLocked = FALSE;
        break;
    }

    if (D_debug_800A09F0.state) {
        text_setColor(0, 255, 0, 255);
        text_setPosition(150, 30);
        text_print("Soak Test Underway . . .");
        text_setColor(255, 255, 255, 255);
        text_setPosition(150, 40);
        switch (D_debug_800A09F0.state) {
        case SOAK_LOADING_EACH_LEVEL:
            text_print("Loading each level Test level %d/%d . . .", D_debug_800A09F0.level, LEVEL_COUNT);
            break;
        case SOAK_PLAYING_EACH_CHAPTER:
            text_print("Playing each Chapter Test . . .");
            text_print("Testing chapter %d  %d/%d    task %d . . .", D_debug_800A09F0.chapter,
                       D_debug_800A09F0.chapterTaskIndex, D_debug_800A09F0.chapterTaskTotal,
                       D_debug_800A09F0.chapterTask);
            break;
        case SOAK_PLAYING_EACH_TASK:
            text_print("Playing each task Test . . .");
            text_print("Testing task %d   index %d . . .", D_debug_800A09F0.task, D_debug_800A09F0.taskIndex);
            break;
        case SOAK_PLAYING_EACH_CUTSCENE:
            text_print("Playing each cutscene Test . . .");
            text_print("Testing cutscene %d of %d . . .", D_debug_800A09F0.cutscene, D_debug_800A09F0.numCutscenes);
            break;
        }
    }
}

/* A cutscene or a task ended (the sequence events and the front end call it): the soak test goes on at once. */
void func_debug_15041A64(void) {
    if (D_debug_800A09F0.state != SOAK_NOT_STARTED) {
        if (D_debug_800A09F0.state == SOAK_PLAYING_EACH_TASK) {
            D_debug_800A09F0.subState = 0;
            D_debug_800A09F0.taskIndex++;
        } else if (D_debug_800A09F0.state == SOAK_PLAYING_EACH_CHAPTER) {
            D_debug_800A09F0.timer = 301;
        }
    }
}
#endif
