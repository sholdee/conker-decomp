#include <ultra64.h>
#include "conker/cutscene.h"
#include "conker/game.h"
#include "version.h"

void game_clearPendingCutscene(void) {
    gPendingCutscene = 0;
    gCutsceneSkipState = 0;
}

void game_resetCutscenes(s32 arg0) {
    s32 i;

    gCutsceneActorLock = 0;
    gSpawnCutsceneActive = 0;
#if VERSION >= VERSION_US
    gCutsceneIgnorePlayed = 0;
#endif
    cutscene_resetScene(0);
    cutscene_resetScene(1);
    gCutsceneAnchorSet = 0;

    for (i = 0; i < 3; i++)
    {
        gSubtitles[i].active = 0;
        gSubtitles[i].config.numPages = 0;
    }

#if VERSION >= VERSION_US
    gCutsceneHideSky = 0;
    gCutsceneSolidSky = 0;
    gCutsceneNoPause = 0;
#endif
}

void game_startPendingCutscene(void) {
    s32 tmp = gPendingCutscene - 1;

    if (gPendingCutscene != 0) {
        if (gPendingCutsceneFromIdle == 0) {
            gCutsceneStates[0] = 2;
        }
        gPendingCutscene = 0;
        cutscene_start(level, tmp, 0, gCutsceneCallback, gCutsceneCallbackArg);
    }
}
