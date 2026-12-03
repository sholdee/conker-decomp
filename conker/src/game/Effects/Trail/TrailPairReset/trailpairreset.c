#include <ultra64.h>
#include "version.h"

#if VERSION == VERSION_DEBUG
void trail_clearTrailPairTask(void);

/*
 * Only the debug build has this file: it lies between game/Level/ZoneSpray/zonespray and
 * game/Anim/MorphReset/morphreset. A reset callback of gEffectResetFuncsMode1, the mode 1
 * table of effect_runResetCallbacks (game/Effects/ObjectReset/objectreset.c): it calls trail_clearTrailPairTask.
 */
void effect_resetTrailPairTask(void) {
    trail_clearTrailPairTask();
}
#endif
