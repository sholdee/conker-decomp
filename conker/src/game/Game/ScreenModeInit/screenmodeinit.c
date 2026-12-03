#include <ultra64.h>
#include "version.h"
#include "conker/boot.h"

#if VERSION == VERSION_DEBUG
/*
 * Only the debug build has this file: zero words pad its code on both sides, so it was a file of its own
 * between game/Game/LevelStart/levelstart and game/Game/PendingCutscene/pendingcutscene.
 * Sets the screen mode gScreenMode (boot_initScreenMode reads the width and height of modes 0-6 from a
 * table) to 1 and sets the screen up again, keeping the views (first argument); the second argument says whether
 * the mode changed (boot_initScreenMode does not read it).
 */
void game_setDefaultScreenMode(void) {
    u8 prev = gScreenMode;

    gScreenMode = 1;
    boot_initScreenMode(1, (gScreenMode != prev) ? 1 : 0);
}
#endif
