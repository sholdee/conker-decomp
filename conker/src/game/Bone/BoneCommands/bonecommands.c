#include <ultra64.h>
#include "conker/actor.h"
#include "conker/attach.h"
#include "conker/bone.h"
#include "conker/effect.h"
#include "conker/game.h"
#include "conker/model.h"
#include "version.h"

/* Builds the command list for actor `index`, dispatching on its id, and terminates it with 0x1000. */
void bone_buildCommands(GameCommand *commands, s32 index) {
    Actor *actor;
    s32 first;
    GameCommand *cursor;

    actor = &movement_obj[index];
    cursor = commands;
    if (actor->ob_matrix_ptr == NULL) {
        commands->opcode = 0x1000;
        return;
    }
    if (actor->type == ACTOR_TYPE_PLAYER) {
        cursor = func_150341BC(commands, index);
    } else {
        switch (actor->character_type) {
        case MODEL_THE_BOILER:
            cursor = attach_buildStoveCommands(commands, index);
            break;
        case MODEL_TANK:
        case MODEL_TANK_LARGE:
            cursor = bone_buildTankCommands(commands, index);
            break;
        case MODEL_HAYBOT_COMBAT_ARMOR:
            cursor = effect_emitFacingCommand(commands, index);
            break;
        case MODEL_REAGAN:
            cursor = effect_buildReaganCommands(commands, index);
            break;
        case MODEL_MACHINE_GUN_TURRET:
            cursor = bone_buildMachineGunTurretCommands(commands, index);
            break;
        case MODEL_BULL:
            cursor = effect_buildBullCommands(commands, index);
            break;
        case MODEL_WEASEL_BLACK_HELMET_AND_UNIFORM:
            cursor = bone_buildBlackHelmetWeaselCommands(commands, index);
            break;
        case MODEL_TEDIZ:
        case MODEL_TEDIZ_VARIANT_1:
        case MODEL_TEDIZ_VARIANT_3:
        case MODEL_TEDIZ_DOCTOR:
            cursor = func_150343B0(commands, index);
            break;
        }
    }
    first = model_getLevelChannel(actor->character_type, 0);
    bone_addLevelCommands(cursor, actor, first, model_getLevelChannel(actor->character_type, 1))->opcode = 0x1000;
}

/* Appends the commands for an actor in interaction state 1. Angles are in degrees, scaled to 65536/360 units. */
GameCommand *func_150341BC(GameCommand *cmd, s32 index) {
    Actor *actor;
    ActorCtl *sub;
    s16 angle;
    s32 kind;
    s32 offset;

    actor = &movement_obj[index];
    sub = actor->mv;
    if ((sub != NULL) && !(actor->unk2F8 & 0x80)) {
        angle = actor->bodyLean * (65536.0f / 360.0f);
        kind = actor->animseq.uh;
        if ((kind != 0x42) && (kind != 0x14) && (kind != 0x76)) {
            offset = (sub->rt_context_b == 10) ? 0 : 4;
            cmd->opcode = offset + 6;
            cmd->value = angle;
            cmd++;
        } else {
            cmd->opcode = 10;
            cmd->value = angle;
            cmd++;
            cmd->opcode = 4;
            cmd->value = -angle;
        // matching: an unused label stops IDO from merging the two branches' increments
        lbl:
            cmd++;
        }
    }
    if (actor->aimPitch != 0) {
        cmd->opcode = 6;
        cmd++;
        cmd[-1].value = actor->aimPitch * 200;
    }
    if ((movement_obj[dc_glbl_CharNum].mv != NULL) && (movement_obj[dc_glbl_CharNum].mv->pssd_waist_tilt != 0)) {
        cmd->opcode = 8;
        cmd++;
        cmd[-1].value = -movement_obj[dc_glbl_CharNum].mv->pssd_waist_tilt;
    }
    return cmd;
}

/* Appends an opcode-6 command scaled from aimPitch, if it is set. */
/* bone_buildCommands case MODEL_WEASEL_BLACK_HELMET_AND_UNIFORM (census: tools/dyntrace/dyntrace.sh --focus 0x98 --focus-borrow --frames 1830 L4). */
GameCommand *bone_buildBlackHelmetWeaselCommands(GameCommand *cmd, s32 index) {
    Actor *actor = &movement_obj[index];

    if (actor->aimPitch != 0) {
        cmd->opcode = 6;
        cmd++;
        cmd[-1].value = actor->aimPitch * 200;
    }
    return cmd;
}

/* Identical to bone_buildBlackHelmetWeaselCommands. */
GameCommand *func_150343B0(GameCommand *cmd, s32 index) {
    Actor *actor = &movement_obj[index];

    if (actor->aimPitch != 0) {
        cmd->opcode = 6;
        cmd++;
        cmd[-1].value = actor->aimPitch * 200;
    }
    return cmd;
}

/* Converts taskint[0] (tenths of a degree) to angle units and splits it across an opcode-0 and an opcode-0x18 command. */
/* bone_buildCommands case MODEL_MACHINE_GUN_TURRET (census: tools/dyntrace/dyntrace.sh --focus 0x5F,0x8A --frames 2060 L38). */
GameCommand *bone_buildMachineGunTurretCommands(GameCommand *cmd, s32 index) {
    s16 part;
    s16 value;

    value = movement_obj[index].taskint[0] * (65536.0f / 3600.0f);
    part = value >> 4;
    value -= part;
    cmd[0].value = part;
    cmd[1].value = value;
    cmd[0].opcode = 0;
    cmd[1].opcode = 0x18;
    return cmd + 2;
}

/*
 * Appends two commands built from the object's taskint[0] angle pair (two s16s):
 * opcode 0x12 with the second angle, opcode 0xE with the negated first one,
 * both scaled by 65536 / 18000.
 */
/* bone_buildCommands case MODEL_TANK and MODEL_TANK_LARGE (census: tools/dyntrace/dyntrace.sh --focus 0x28 --focus-borrow --frames 1830 L4; tools/dyntrace/dyntrace.sh --focus 0x77 --focus-borrow --frames 1830 L4). */
GameCommand *bone_buildTankCommands(GameCommand *cmd, s32 index) {
    s32 angle;

    cmd[0].opcode = 0x12;
    angle = ((s16 *)&movement_obj[index].taskint[0])[1];
    cmd[0].value = angle * 3.640889f;
    cmd[1].opcode = 0xE;
    angle = -((s16 *)&movement_obj[index].taskint[0])[0];
    cmd[1].value = angle * 3.640889f;
    return cmd + 2;
}

/* Calls bone_updateChain for objects with id 0-4, 0x80 or 0xB0. */
void bone_updateChainByType(s32 index) {
    switch (movement_obj[index].character_type) {
    case MODEL_CONKER:
    case MODEL_CONKER_LOD1:
    case MODEL_CONKER_LOD2:
    case MODEL_CONKER_LOD3:
    case MODEL_CONKER_LOD4:
    case MODEL_SHC_SOLDIER_VARIANT:
    case MODEL_SHC_SERGEANT_VARIANT:
        bone_updateChain(index);
        break;
    }
}

/* Per-object update hook for objects that have bone matrices. */
void bone_updateObject(s32 index) {
    if (movement_obj[index].ob_matrix_ptr != NULL) {
        if (movement_obj[index].type == ACTOR_TYPE_PLAYER || movement_obj[index].drawtype == 7) {
            bone_updateChainByType(index);
        }

        if (movement_obj[index].type == 0x22) {
            bone_updateChainByType(index);
        }

        switch (movement_obj[index].character_type) {
        case MODEL_CONKER_LOD4:
            if (gIsMultiplayer == 0) {
                bone_lookAtCamera(0, index, 9, 0);
                bone_lookAtCamera(0, index, 4, 0);
            }
            break;
        case MODEL_GREGG_THE_GRIM_REAPER_SCYTHE:
            bone_lowerBones(&movement_obj[index], 10, 11);
            break;
        case MODEL_REAGAN:
            effect_pulseReaganBone62(&movement_obj[index]);
            break;
        case MODEL_HANGING_METAL_BOX:
            effect_pinHangingCrateBone1(&movement_obj[index]);
            break;
        }
    }
}

/* Zeroes the 3x3 rotation part of every bone matrix whose bit is set in hiddenBones (bones 0-31). */
void bone_collapseMaskedBones(Actor *obj) {
    s32 bone;
    s32 row;
    s32 col;
    s32 lastBone;
    MtxF *bones;

#if VERSION >= VERSION_US
    if (obj->ob_matrix_ptr != NULL && obj->hiddenBones != 0) {
#else
    if (obj->ob_matrix_ptr != NULL) {
#endif
        lastBone = actor_getBoneMatrixCount(obj->character_type) - 1;
        bones = obj->ob_matrix_ptr;
        bone = 31;
        if (lastBone < 31) {
            bone = lastBone;
        }
        for (; bone >= 0; bone--) {
            if (obj->hiddenBones & (1 << bone)) {
                for (row = 0; row < 3; row++) {
                    for (col = 0; col < 3; col++) {
                        // matching: bones[bone][row][col] lets IDO strength-reduce the row loop; the
                        // explicit (row << 4) byte offset keeps the per-row address recompute
                        ((f32 *)((u8 *)(bone + bones) + (row << 4)))[col] = 0.0f;
                    }
                }
            }
        }
    }
}

/* Runs bone_collapseMaskedBones on every active object with a non-zero hiddenBones mask. */
void bone_collapseAllMaskedBones(void) {
    s32 i;

    if (gPaused != 0) {
        return;
    }

    for (i = 0; i < 25; i++) {
        if (movement_obj[i].type != ACTOR_TYPE_NONE && movement_obj[i].hiddenBones != 0) {
            bone_collapseMaskedBones(&movement_obj[i]);
        }
    }
}
