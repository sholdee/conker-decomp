#include <ultra64.h>
#include "version.h"
#include "conker/trail.h"

#if VERSION == VERSION_DEBUG
/*
 * Only the debug build has this file: it lies between game/Effects/EffectQueueInit/effectqueueinit and
 * game/Level/ZoneSpray/zonespray. Forgets the pending trail pair task (func_debug_15008D90 calls it).
 */
void func_debug_15008BA0(void) {
    gPendingTrailPairTask = NULL;
}
#endif
