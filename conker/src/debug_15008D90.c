#include <ultra64.h>
#include "version.h"

#if VERSION == VERSION_DEBUG
void func_debug_15008BA0(void);

/*
 * Only the debug build has this file: it lies between game/Level/ZoneSpray/zonespray and
 * game/Anim/MorphReset/morphreset. A reset callback of effect_clearObjectLists's mode 1 table
 * (game/Effects/ObjectReset/objectreset.c): it calls func_debug_15008BA0.
 */
void func_debug_15008D90(void) {
    func_debug_15008BA0();
}
#endif
