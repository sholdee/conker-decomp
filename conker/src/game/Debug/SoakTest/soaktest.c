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
 * game/Text/FixedFont/fixedfont. game_mainLoop runs debug_updateSoakTest each frame. Hold L, R and Z in the
 * front end to start the test: it loads each level, starts the tasks of each chapter, starts each task and
 * plays each cutscene of each level, and writes a result for each of the four parts.
 */
SoakTest gSoakTest;

/* Starts the task of the chapter's resource table entry chapterTaskIndex, as save_startListSelection does. */
void debug_startSoakChapterTask(void) {
    s32 resourceCount;
    s32 resource;
    s32 startScore;

    script_loadResourceTable(gSoakTest.chapter, &resourceCount);
    gSoakTest.chapterTaskTotal = resourceCount;
    script_areResourceDepsLoaded(gSoakTest.chapter, gSoakTest.chapterTaskIndex, &resource, &startScore);
    gSoakTest.chapterTask = resource;

    zone_resetTaskProgress();
    script_markRelatedTasksDone(gSoakTest.chapterTask);
    func_1509CC94(gSoakTest.chapterTask);
    gNextLevel = script_getTaskLevel(gSoakTest.chapterTask);
    gSoakTest.level = gNextLevel;
    player_setStat(0, 9, startScore);
    gSavedScore = startScore;

    gPlayerSpawnPoints[0] = script_getTaskSpawnPoint(gSoakTest.chapterTask);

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
    gSoakTest.levelChangeLocked = FALSE;
    game_requestLevelChange(6, gNextLevel, script_getTaskSpawnPoint(gSoakTest.chapterTask), 0, 1);
    gSoakTest.levelChangeLocked = TRUE;
    script_freeResourceTable();
}

/* Steps to the next level that the soak test loads: it skips the test levels and the front end's levels. */
void debug_nextSoakLevel(void) {
    gSoakTest.level++;
    while (gSoakTest.level == LEVEL__W2_MOLEHOLE || gSoakTest.level == LEVEL_ANIMTEST
           || gSoakTest.level == LEVEL__HITS_TEST || gSoakTest.level == LEVEL__W2_WARZONE
           || gSoakTest.level == LEVEL__W2_MISSILE_SILO || gSoakTest.level == LEVEL__W3_ED_TEST
           || gSoakTest.level == LEVEL__MARK_TEST || gSoakTest.level == LEVEL_FRONTEND
           || gSoakTest.level == LEVEL__W1_DOG_FISH_NURSERY
           || gSoakTest.level == LEVEL_GENERIC_CUTSCENES || gSoakTest.level == LEVEL_WFRONTEND_TABLE
           || gSoakTest.level == LEVEL__PRESENT_CUTSCENE
           || gSoakTest.level == LEVEL__WMP_HAUNTED_HOUSE) {
        gSoakTest.level++;
    }
}

/* The soak test's frame update (game_mainLoop). */
void debug_updateSoakTest(void) {
    u8 *cutsceneCounts;
    s32 done;

    switch (gSoakTest.state) {
    case SOAK_NOT_STARTED:
        if (level == LEVEL_FRONTEND) {
            if ((gButtonsPressed[0] & L_TRIG) && (gButtonsPressed[0] & R_TRIG) && (gPadTable[0]->button & Z_TRIG)) {
                bzero(&gSoakTest, sizeof(gSoakTest));
                gSoakTest.state++;
                gSoakTest.subState = 0;
                gSoakTest.level = 0;
                gSoakTest.task = 0;
                gSoakTest.levelTest = SOAK_RESULT_FAILED;
                gSoakTest.chapter = -1;
                gSoakTest.taskIndex = 1;
                gSoakTest.cutscene = -1;
                gSoakTest.levelChangeLocked = TRUE;
                gFrontEndState = 0;
            }
        }
        break;

    case SOAK_LOADING_EACH_LEVEL:
        switch (gSoakTest.subState) {
        case 0:
            gSoakTest.levelChangeLocked = FALSE;
            game_requestLevelChange(6, gSoakTest.level, 0, 0, 1);
            gSoakTest.levelChangeLocked = TRUE;
            gSoakTest.subState++;
            gSoakTest.timer = 0;
            break;
        case 1:
            gSoakTest.timer += gFrameTicks;
            if (gSoakTest.timer > 60) {
                debug_nextSoakLevel();
                if (gSoakTest.level >= LEVEL_COUNT) {
                    gSoakTest.levelTest = SOAK_RESULT_OKAY;
                    gSoakTest.state++;
                    gSoakTest.timer = 0;
                    gSoakTest.chapterTest = SOAK_RESULT_FAILED;
                    gSoakTest.subState = 0;
                } else {
                    gSoakTest.subState = 0;
                }
            }
            break;
        }
        break;

    case SOAK_PLAYING_EACH_CHAPTER:
        switch (gSoakTest.subState) {
        case 0:
            gSoakTest.chapter++;
            gSoakTest.chapterTaskIndex = 0;
            if (gSoakTest.chapter >= 9) {
                gSoakTest.chapterTest = SOAK_RESULT_OKAY;
                gSoakTest.state++;
                gSoakTest.timer = 0;
                gSoakTest.taskTest = SOAK_RESULT_FAILED;
                gSoakTest.subState = 0;
            } else {
                debug_startSoakChapterTask();
                gSoakTest.subState = 1;
                gSoakTest.timer = 0;
            }
            /* fallthrough */
        case 1:
            if (gCutsceneStates[0] == 0) {
                gSoakTest.timer += gFrameTicks;
            }
            if (gSoakTest.timer > 300) {
                gSoakTest.timer = 0;
                gSoakTest.chapterTaskIndex++;
                if (gSoakTest.chapterTaskIndex >= gSoakTest.chapterTaskTotal) {
                    gSoakTest.subState = 0;
                } else {
                    debug_startSoakChapterTask();
                }
            }
            break;
        }
        break;

    case SOAK_PLAYING_EACH_TASK:
        switch (gSoakTest.subState) {
        case 0:
            zone_resetTaskProgress();
            zone_resetTaskWorkingSet();
            gSoakTest.task = script_findTaskIndex(gSoakTest.taskIndex);
            if (gSoakTest.task >= 202) {
                gSoakTest.taskTest = SOAK_RESULT_OKAY;
                gSoakTest.state++;
                gSoakTest.timer = 0;
                gSoakTest.cutsceneTest = SOAK_RESULT_FAILED;
                gSoakTest.subState = 0;
                gSoakTest.level = -1;
            } else {
                func_1509CC94(gSoakTest.task);
                script_markRelatedTasksDone(gSoakTest.task);
                gCurrentSaveSlot = 2;
                gNextLevel = script_getTaskLevel(gSoakTest.task);
                gSoakTest.level = gNextLevel;
                gPaused = FALSE;
                movement_obj[0].mv->spawnIndex = gPlayerSpawnPoints[0] = script_getTaskSpawnPoint(gSoakTest.task);
                gStartedFromListSelection = 1;
                gAutoSavePending = 1;
                gSoakTest.levelChangeLocked = FALSE;
                game_requestLevelChange(6, gNextLevel, script_getTaskSpawnPoint(gSoakTest.task), 0, 1);
                gSoakTest.levelChangeLocked = TRUE;
                gSoakTest.subState = 1;
                gSoakTest.timer = 0;
            }
            /* fallthrough */
        case 1:
            if (gCutsceneStates[0] == 0) {
                gSoakTest.timer += gFrameTicks;
            }
            if (gSoakTest.timer > 300) {
                gSoakTest.subState = 0;
                gSoakTest.taskIndex++;
            }
            break;
        }
        break;

    case SOAK_PLAYING_EACH_CUTSCENE:
        switch (gSoakTest.subState) {
        case 0:
            cutsceneCounts = rom_loadPath(NULL, 1, 7);
            cutsceneCounts += 8; /* the resource's header (save.h gSaveEntryBits is the same table) */
            done = FALSE;
            do {
                debug_nextSoakLevel();
                if (gSoakTest.level >= LEVEL_COUNT) {
                    gSoakTest.cutsceneTest = SOAK_RESULT_OKAY;
                    done = TRUE;
                    gSoakTest.state++;
                } else if (cutsceneCounts[gSoakTest.level] != 0) {
                    gSoakTest.levelChangeLocked = FALSE;
                    game_requestLevelChange(6, gSoakTest.level, 0, 0, 1);
                    gSoakTest.levelChangeLocked = TRUE;
                    gSoakTest.timer = 0;
                    gSoakTest.subState = 1;
                    gSoakTest.cutscene = -1;
                    gSoakTest.numCutscenes = cutsceneCounts[gSoakTest.level];
                    done = TRUE;
                }
            } while (!done);
            heap_free(cutsceneCounts - 8);
            break;
        case 1:
            if (gCutsceneStates[0] == 0) {
                gSoakTest.cutscene++;
                if (gSoakTest.cutscene >= gSoakTest.numCutscenes) {
                    gSoakTest.subState = 0;
                } else {
                    cutscene_setAnchor(0, 0, 0, 0);
                    cutscene_start(level, gSoakTest.cutscene, 0, 0, 0);
                }
            }
            break;
        }
        break;

    case SOAK_FINISHED:
        gSoakTest.state = SOAK_NOT_STARTED;
        gSoakTest.levelChangeLocked = FALSE;
        break;
    }

    if (gSoakTest.state) {
        text_setColor(0, 255, 0, 255);
        text_setPosition(150, 30);
        text_print("Soak Test Underway . . .");
        text_setColor(255, 255, 255, 255);
        text_setPosition(150, 40);
        switch (gSoakTest.state) {
        case SOAK_LOADING_EACH_LEVEL:
            text_print("Loading each level Test level %d/%d . . .", gSoakTest.level, LEVEL_COUNT);
            break;
        case SOAK_PLAYING_EACH_CHAPTER:
            text_print("Playing each Chapter Test . . .");
            text_print("Testing chapter %d  %d/%d    task %d . . .", gSoakTest.chapter,
                       gSoakTest.chapterTaskIndex, gSoakTest.chapterTaskTotal,
                       gSoakTest.chapterTask);
            break;
        case SOAK_PLAYING_EACH_TASK:
            text_print("Playing each task Test . . .");
            text_print("Testing task %d   index %d . . .", gSoakTest.task, gSoakTest.taskIndex);
            break;
        case SOAK_PLAYING_EACH_CUTSCENE:
            text_print("Playing each cutscene Test . . .");
            text_print("Testing cutscene %d of %d . . .", gSoakTest.cutscene, gSoakTest.numCutscenes);
            break;
        }
    }
}

/* A cutscene or a task ended (the sequence events and the front end call it): the soak test goes on at once. */
void debug_advanceSoakTest(void) {
    if (gSoakTest.state != SOAK_NOT_STARTED) {
        if (gSoakTest.state == SOAK_PLAYING_EACH_TASK) {
            gSoakTest.subState = 0;
            gSoakTest.taskIndex++;
        } else if (gSoakTest.state == SOAK_PLAYING_EACH_CHAPTER) {
            gSoakTest.timer = 301;
        }
    }
}
#endif
