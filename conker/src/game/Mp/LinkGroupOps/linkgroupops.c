#include <ultra64.h>
#include "conker/aim.h"
#include "conker/gfx.h"
#include "conker/math.h"
#include "conker/mp.h"

/*
 * A file of its own after game/Mp/MpGame/mpgame: in EU, zero padding after mpgame's last function puts
 * mp_findLinkedEntry on a new 16-aligned object start (ACCOUNTING.md, "File boundaries"). gLinkGroupCount
 * and gLinkGroups stay defined in game/Math/RotateAroundY/rotatearoundy, the data that follows in link order.
 */

/* Finds the entry of kind `kind` linked to (type, id); returns its id or -1. */
s32 mp_findLinkedEntry(u16 type, u16 id, u16 kind) {
    u32 i;
    u32 j;
    u32 k;
    u16 key;

    key = (type << 12) + id;
    for (i = 0; i < gLinkGroupCount; i++) {
        for (j = 0; j < gLinkGroups[i].count; j++) {
            if (key == gLinkGroups[i].members[j]) {
                for (k = 0; k < gLinkGroups[i].count; k++) {
                    if (kind == (gLinkGroups[i].members[k] >> 12) && k != j) {
                        return gLinkGroups[i].members[k] & 0xFFF;
                    }
                }
                return -1;
            }
        }
    }
    return -1;
}

/* Clears link group `index`. */
void mp_clearLinkGroup(s32 index) {
    if (index < gLinkGroupCount) {
        gLinkGroups[index].count = 0;
        gLinkGroups[index].unk4 = 0;
        gLinkGroups[index].unk0 = 0;
    }
}

/* Fires every entry of the link group containing (type, id), then clears the group. */
void mp_fireLinkGroup(u16 type, u16 id) {
    u32 i;
    u32 j;
    s32 operand;
    u16 key;

    key = (type << 12) + id;
    for (i = 0; i < gLinkGroupCount; i++) {
        for (j = 0; j < gLinkGroups[i].count; j++) {
            if (gLinkGroups[i].members[j] == key) {
                for (j = 0; j < gLinkGroups[i].count; j++) {
                    operand = gLinkGroups[i].members[j] & 0xFFF;
                    switch (gLinkGroups[i].members[j] >> 12) {
                    case 2:
                        gfx_removeObject(operand);
                        break;
                    case 3:
                        aim_removePoint(operand);
                        break;
                    }
                }
                mp_clearLinkGroup(i);
                return;
            }
        }
    }
}
