#include <ultra64.h>

#include "conker/actor.h"
#include "conker/collision.h"
#include "conker/event.h"
#include "conker/model.h"


void actor_clearModelTables(void) {
#ifdef NATIVE_PORT /* port: phase 6, literal size: the pointer tables have 187 entries of the pointer's width: their sizes from sizeof, as 748 is 187 words at 32 bits */
    bzero(&gModelData, sizeof(gModelData)); // bzero
    bzero(&gModelDefs, sizeof(gModelDefs));
    bzero(&gModelDataRefCounts, 187);
    bzero(&gModelUnloadTimers, 187);
    bzero(&gModelAnimTables, sizeof(gModelAnimTables));
    bzero(&gModelAnimCounts, 374);
    bzero(&gModelVtxRuns, sizeof(gModelVtxRuns));
    bzero(&gModelTris, sizeof(gModelTris));
    bzero(&gModelSavedTexCoords, sizeof(gModelSavedTexCoords));
#else
    bzero(&gModelData, 748); // bzero
    bzero(&gModelDefs, 748);
    bzero(&gModelDataRefCounts, 187);
    bzero(&gModelUnloadTimers, 187);
    bzero(&gModelAnimTables, 748);
    bzero(&gModelAnimCounts, 374);
    bzero(&gModelVtxRuns, 748);
    bzero(&gModelTris, 748);
    bzero(&gModelSavedTexCoords, 748);
#endif
}
