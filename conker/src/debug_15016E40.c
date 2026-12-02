#include <ultra64.h>
#include "version.h"
#include "conker/mp.h"
#include "conker/player.h"
#include "conker/rom.h"

#if VERSION == VERSION_DEBUG
/*
 * Only the debug build has this file: it lies between game/Player/StatsInit/statsinit and
 * game/Player/LinkGroups/linkgroups. game_loadLevel calls func_debug_15016E40 with the level id: it loads the
 * level's attach records (debug_1508DC90), counts them by group and gives each record its group's value.
 */
void func_debug_15016FBC(void);

void func_debug_15016E40(s32 levelId) {
    s32 total;
    s32 i;
    s32 kind;

    D_debug_800AC4B8 = rom_loadPathTo(&D_debug_800AC4B4, 3, 12, levelId, 0) / sizeof(Struct_debug_800AC4B4);
    player_loadLinkGroups(levelId);
    func_debug_15016FBC();
    total = 0;
    for (i = 0; i < 1; i++) {
        total += D_debug_8005FA00[i].count;
    }
    for (i = 0; i < total; i++) {
        kind = D_debug_800AC4B4[i].unk16;
        if (kind == 0) {
            kind = 0x20;
        }
        func_debug_1508DC90(i, D_debug_800AC4B4[i].group, D_debug_800AC4B4[i].unk14, kind);
        if (D_debug_800AC4B4[i].group != 0) {
            D_debug_800AC4B4[i].unk18 = D_debug_8005FA00[D_debug_800AC4B4[i].group - 1].unk4;
        }
    }
    for (i = total; i < D_debug_800AC4B8; i++) {
        D_debug_800AC4B4[i].group = 0;
    }
}

void func_debug_15016FBC(void) {
    s32 i;

    for (i = 0; i < 1; i++) {
        D_debug_8005FA00[i].count = 0;
    }
    for (i = 0; i < D_debug_800AC4B8; i++) {
        if (D_debug_800AC4B4[i].group >= 2) {
            D_debug_800AC4B4[i].group = 1;
        }
        if (D_debug_800AC4B4[i].group != 0) {
            D_debug_8005FA00[D_debug_800AC4B4[i].group - 1].count++;
        } else {
            break;
        }
    }
}
#endif
