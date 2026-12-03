#include <ultra64.h>
#include "version.h"
#include "conker/trail.h"

#if VERSION == VERSION_DEBUG
/*
 * Only the debug build has this file: it lies between game/Effects/EffectQueueInit/effectqueueinit and
 * game/Level/ZoneSpray/zonespray. Forgets the pending trail pair task (effect_resetTrailPairTask calls it).
 */
void trail_clearTrailPairTask(void) {
    gPendingTrailPairTask = NULL;
}
#endif
