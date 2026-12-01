#include <ultra64.h>
#include "version.h"
#if VERSION == VERSION_DEBUG
#include "conker/boot.h"
#include "conker/cont.h"
#endif

/* Empty in US. Debug: all four C buttons pressed together stop the game in the debugger (status 0x0D000000). */
void func_1501C870(void) {
#if VERSION == VERSION_DEBUG
    if ((gButtonsPressed[0] & U_CBUTTONS) && (gButtonsPressed[0] & D_CBUTTONS) && (gButtonsPressed[0] & L_CBUTTONS) &&
        (gButtonsPressed[0] & R_CBUTTONS)) {
        gDebugStatusCode = 0x0D000000;
        boot_debugTrap();
    }
#endif
}
