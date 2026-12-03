#include <ultra64.h>
#include "version.h"
#include "conker/game.h"
#include "conker/debug.h"

#if VERSION == VERSION_DEBUG
/*
 * Only the debug build has this file: it lies between game/Debug/TaskMenu/taskmenu and the debug-only
 * object game/Debug/TimingBars/timingbars. Behind code flag 0x200000, game_drawModeOverlayPass calls it: it
 * draws with taskmenu's func_debug_1503F888, then runs func_debug_1503FA64 (which walks the heap blocks with
 * func_debug_1503F9E8).
 */
Gfx *func_debug_1503FD20(Gfx *gfx) {
    gfx = func_debug_1503F888(gfx);
    func_debug_1503FA64();
    return gfx;
}
#endif
