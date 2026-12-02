#include <ultra64.h>
#include "version.h"
#include "conker/sprite.h"

void level_emptySetupBarnInside(void) {
#if VERSION == VERSION_DEBUG
    gSpriteQueuedCmd = 0;
#endif
}
