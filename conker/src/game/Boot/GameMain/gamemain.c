#include <ultra64.h>

#include "version.h"
#include "conker/audio.h"
#include "conker/boot.h"
#include "conker/collision.h"
#include "conker/cont.h"
#include "conker/game.h"
#include "conker/hud.h"
#include "conker/level.h"
#include "conker/music.h"
#include "conker/player.h"
#include "conker/save.h"
#include "conker/sched.h"
#include "conker/screen.h"
#include "conker/script.h"
#include "conker/sprite.h"
#include "conker/text.h"

#if VERSION == VERSION_DEBUG
extern u8 D_debug_80098AF9;
void func_debug_150081B0(void);
#endif

/*
 * Game init/Boot/EntryPoint/entrypoint: initialises the subsystems, then runs the main loop forever,
 * stepping the frame according to the game state in gLevelChangeRequest.
 */
void boot_runGame(void) {
    game_clearBss();
    gSegmentBases[0] = 0;
    osCreateMesgQueue(&gGameMesgQueue, gGameMesgBuf, 16);
    gTaskDoneMsgs[0].type = OS_SC_DONE_MSG;
    gTaskDoneMsgs[1].type = OS_SC_DONE_MSG;
    gViewLayoutChanged = 0;
    sched_init(&gGameMesgQueue);
    level_readTextureSizes();
    gTextLanguage = 0;
    audio_init();
    music_init();
    text_initAvailable();
    hud_clearCodeFlags();
    gPendingGfxTasks = 0;
    cont_initSiQueue();
    cont_init();
    save_resetSettings();
    text_loadFont(0);
    screen_resetEffects();
    text_clearQueue();
#if VERSION == VERSION_DEBUG
    D_debug_80098AF9 = 1;
    func_debug_150081B0();
#endif
    gLevelChangeRequest = 5;
    gNextMatchMode = 0;
    gNextMatchPlayerMask = 1;
    gCullLevelDisplayList = 1;
    script_reallocTaskDoneBits();

    // matching: `while (1)`, not `do {} while (1)`; only this form 32-byte-aligns the dead epilogue
    while (1) {
        switch (gLevelChangeRequest) {
            case 1:
            case 5:
                save_initMenu();
                /* fallthrough */
            case 2:
                player_clearMatch();
                if (gFrontEndState == 2) {
                    math_seedRandom(0x81280783);
                }
                game_startMatch(gNextMatchMode, gNextMatchPlayerMask, gNextLevel);
                /* fallthrough */
            case 3:
#if VERSION == VERSION_DEBUG
                if (func_1000390C()) { // the cartridge-port check (init/Boot/HardwareCheck/hardwarecheck.c) failed: stop
                    while (1) {
                    }
                }
#endif
                game_loadLevel();
                gLevelChangeRequest = 0;
                break;
            case 4:
                break;
        }
        sched_sendRetraceMsg();
        gLastPlayerIndex = 0;
#if VERSION == VERSION_DEBUG
        osViBlack(FALSE);
#endif
        game_mainLoop();
    }
}
