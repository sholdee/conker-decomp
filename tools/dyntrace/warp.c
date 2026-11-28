
/* ---- tools/dyntrace warp (added to a copy of the tree for a test build; never committed into src/) ----
 * levelpatch.py points entry 3 of gFrontEndStateHandlers (the menu pages) here. tools/dyntrace and
 * tools/shifttest both use it. The emulator front end (m64run.py --poke) writes the warp mailbox:
 *   0x80400010  'DYNW'
 *   0x80400014  the level (s16, enum LevelId)
 *   0x80400016  the spawn point (s16)
 *   0x80400018  set to 1 here once the warp ran
 * The mailbox is in the upper 4 MB of RDRAM, which the game does not use (runtime.c). Without 'DYNW' in
 * the mailbox, the menu runs as usual. levelpatch.py defines DYN_MENU_PAGES as the function that entry 3
 * held (save_updateMenuPages), so the hook does not depend on its name.
 */
#ifndef DYN_WORD
#define DYN_WORD(a) (*(volatile u32 *)(a))
#endif

extern s32 level;
extern s8 gCheckpointLevel;
extern u8 gCheckpointSpawn;
extern s8 gCurrentSaveSlot;
extern u8 gFrontEndState;
extern u8 gFrontEndFadeStep;
extern void (*gPendingTransition)(void);
void save_startSavedGame(void);
void DYN_MENU_PAGES(void);

/* On the front end's first menu frame, start a one-player game the way the menu does for a saved game:
 * a fade (gFrontEndState 7), then save_startSavedGame. */
void dyn_menuPagesHook(void) {
    if (DYN_WORD(0x80400010) == 0x44594E57 && DYN_WORD(0x80400018) == 0 && level == 29 /* LEVEL_FRONTEND */) {
        DYN_WORD(0x80400018) = 1;
        gCheckpointLevel = *(volatile s16 *)0x80400014;
        gCheckpointSpawn = *(volatile s16 *)0x80400016;
        gCurrentSaveSlot = -1;
        gFrontEndState = 7;
        gPendingTransition = save_startSavedGame;
        gFrontEndFadeStep = 3;
        return;
    }
    DYN_MENU_PAGES();
}
