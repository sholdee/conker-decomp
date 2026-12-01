#include <ultra64.h>
#include "version.h"

#if VERSION == VERSION_DEBUG
extern u8 D_debug_80098AF8;
void func_debug_1501C2D0(s32 arg0, s32 arg1);

/*
 * Only the debug build has this file: zero words pad its code on both sides, so it was a file of its own
 * between game/Game/LevelStart/levelstart and game/Game/PendingCutscene/pendingcutscene.
 * Sets the screen mode D_debug_80098AF8 (func_debug_1501C2D0 reads the width and height of modes 0-6 from a
 * table) to 1 and sets the screen up again; the second argument says whether the mode changed.
 */
void func_debug_150081B0(void) {
    u8 prev = D_debug_80098AF8;

    D_debug_80098AF8 = 1;
    func_debug_1501C2D0(1, (D_debug_80098AF8 != prev) ? 1 : 0);
}
#endif
