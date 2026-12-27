#include <ultra64.h>
#include "conker/collision.h"
#include "conker/face.h"
#include "conker/rom.h"

/* Loads the level's cylinder-set table (gCylinderSets) and relocates each set's cylinder offset to a pointer. */
void collision_loadCylinderSets(s32 levelId) {
    s32 count;
    s32 i;

    if ((s32)rom_loadPathTo(&gCylinderSets, 3, 12, levelId, 9) > 0) {
        count = 1;
        i = 0;
#ifdef NATIVE_PORT /* port: phase 6, literal offset (question 54): a zero address ends the list of eight-byte cylinder sets */
        while (((u32 (*)[2])gCylinderSets)[i][0] != 0) {
#else
        while (gCylinderSets[i].cylinders != NULL) {
#endif
            count++;
            i++;
        }
        for (i = 0; i < count - 1; i++) {
#ifdef NATIVE_PORT /* port: phase 6, cast (question 7): relocate the first word of each eight-byte cylinder set */
            ((u32 (*)[2])gCylinderSets)[i][0] += (u32)(size_t)gCylinderSets;
#else
            gCylinderSets[i].cylinders = (BoundCylinder *)((s32)gCylinderSets[i].cylinders + (s32)gCylinderSets);
#endif
        }
    } else {
        gCylinderSets = NULL;
    }
}
