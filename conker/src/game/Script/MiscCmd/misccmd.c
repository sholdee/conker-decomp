#include <ultra64.h>
#include <math.h>
#include "conker/actor.h"
#include "conker/camera.h"
#include "conker/collision.h"
#include "conker/effect.h"
#include "conker/hud.h"
#include "conker/math.h"
#include "conker/mp.h"
#include "conker/save.h"
#include "conker/screen.h"
#include "conker/script.h"
#include "conker/text.h"
#include "version.h"

/* Five spring-eased script values (math_springTo / math_springAngleTo). */
static f32 gScriptSpringVelocities[5]; // velocity
static f32 gScriptSpringValues[5]; // value
static u8 gScriptSpringInitFlags[5];  // set by script_initSpringValue

// On a type-1 record (only while gScriptCmdWordCount == 3), sets both float slots of entry `index` to the
// 16.16 fixed-point `value` and flags the entry. A start handler of gScriptStartHandlers: it has the table's s32
// type but no return statement.
s32 script_initSpringValue(s32 cmdId, ScriptCmd *cmd) {
    if (cmd->arg.w == 1 && gScriptCmdWordCount == 3) {
        gScriptSpringVelocities[cmd->a[0].w] = cmd->a[1].w * (1.0f / 65536.0f);
        gScriptSpringValues[cmd->a[0].w] = cmd->a[1].w * (1.0f / 65536.0f);
        gScriptSpringInitFlags[cmd->a[0].w] = 1;
    }
}

// Empty end handler of gScriptEndHandlers: it has the table's s32 type but no return statement.
s32 script_emptyMiscEnd(s32 cmdId, ScriptCmd *cmd) {
}

// Runs command `opcode` with up to four integer params; most commands forward to a helper.
s32 script_miscCommand(s32 cmdId, s32 opcode, ScriptCmd *cmd) {
    s32 node;
    f32 x;
    f32 y;
    f32 z;
    Actor *obj;
    f32 scale;

    switch (opcode) {
    case MISC_CMD_START_OPENING:
        screen_startOpening(0);
        return 0;
    case MISC_CMD_PRINT_SECONDS:
        text_setColor(255, 255, 255, 255);
        text_printAt(150, 86, 1, "%d", (cmd->a[0].w + 59) / 60);
        gMatchFlags |= 0x80;
        break;
    case MISC_CMD_SET_CLOCK_TIME:
        gHudClockTime = cmd->a[0].w;
        break;
    case MISC_CMD_SET_CLOCK_ENABLED:
        hud_setClockEnabled(cmd->a[0].w);
        return 0;
    case MISC_CMD_MP_LOAD_GAME:
        return mp_loadGame();
    case MISC_CMD_MP_UPDATE_TARGET_LIST:
        return mp_updateTargetList();
    case MISC_CMD_MP_UPDATE:
        return mp_update();
    case MISC_CMD_MP_PICK_TEAM_OPPONENTS:
        return mp_pickTeamOpponents();
    case 8:
        return func_1508C194(cmd->a[0].w);
    case MISC_CMD_MP_AIM_BOT:
        return mp_aimBot(cmd->a[0].w, cmd->a[1].w, cmd->a[2].w, cmd->a[3].w, 0, 0);
    case MISC_CMD_MP_RESET_SLOTS:
        return mp_resetSlots();
    case MISC_CMD_MP_UPDATE_PICKUPS:
        return mp_updatePickups();
    case MISC_CMD_MP_RELEASE_SLOT:
        return mp_releaseSlot(cmd->a[0].w, cmd->a[1].w);
    case MISC_CMD_MP_PICK_OPPONENT_BY_PATH:
        return mp_pickOpponentByPath();
    case MISC_CMD_MP_UPDATE_BOT_ATTACK:
        return mp_updateBotAttack(cmd->a[0].w);
    case MISC_CMD_MP_TAKE_OVER_PLAYER:
        return mp_takeOverPlayer(cmd->a[0].w, cmd->a[1].w);
    case MISC_CMD_MP_ADD_ZONE_AT_NODE:
        node = mp_findNodeById(cmd->a[0].w);
        if (node != 255) {
            mp_getNodePos(node, &x, &y, &z);
            mp_addZone(x, y, z, cmd->a[1].w);
            return 0;
        }
        break;
    case MISC_CMD_MP_INIT_RACERS:
        mp_initRacers(cmd->a[0].w, cmd->a[1].w, cmd->a[2].w);
        return 0;
    case MISC_CMD_MP_UPDATE_RACER:
        mp_updateRacer(cmd->a[0].w, cmd->a[1].w, 0.1f);
        return 0;
    case MISC_CMD_MP_SET_RACER_ROUTE:
        mp_setRacerRoute(cmd->a[0].w, cmd->a[1].w);
        return 0;
    case MISC_CMD_MP_SET_RACER_LATERAL:
        mp_setRacerLateral(cmd->a[0].w, cmd->a[1].w);
        return 0;
    case MISC_CMD_MP_BIND_RACER:
        mp_bindRacer(cmd->a[0].w, cmd->a[1].w);
        return 0;
    case MISC_CMD_MP_CROSS_FINISH_LINE:
        return mp_crossFinishLine(cmd->a[0].w, cmd->a[1].w);
    case MISC_CMD_MP_CLEAR_TEAM_KILLS:
        mp_clearTeamKills(cmd->a[0].w);
        return 0;
    case MISC_CMD_SPRING_TO:
        // matching: a function-scope scale plus a nested block makes IDO hoist the constant load
        scale = 1.0f / 65536.0f;
        {
        Camera *cam = camera_global_Cameras;
        math_springTo(&gScriptSpringValues[cmd->a[0].w], cmd->a[1].w * scale, &gScriptSpringVelocities[cmd->a[0].w],
                      cmd->a[2].w * scale, cmd->a[3].w * scale, cam->SpringTime);
        return gScriptSpringValues[cmd->a[0].w] * 65536.0f;
        }
    case MISC_CMD_SPRING_ANGLE_TO:
        // matching: a function-scope scale plus a nested block makes IDO hoist the constant load
        scale = 1.0f / 65536.0f;
        {
        Camera *cam = camera_global_Cameras;
        math_springAngleTo(&gScriptSpringValues[cmd->a[0].w], cmd->a[1].w * scale, &gScriptSpringVelocities[cmd->a[0].w],
                      cmd->a[2].w * scale, cmd->a[3].w * scale, cam->SpringTime);
        return gScriptSpringValues[cmd->a[0].w] * 65536.0f;
        }
    case MISC_CMD_REMOVE_OBJECT:
        obj = collision_findObjectById(cmd->a[0].w);
        if (obj != NULL) {
            actor_remove(obj, 0);
        }
        break;
    }
    return 0;
}


// Answers query `opcode` with up to four integer params and returns the result as an s32.
s32 script_miscQuery(s32 cmdId, s32 opcode, ScriptCmd *cmd) {
    // matching: cases 1 and 18 must share these two locals for IDO's register allocation
    s32 x;
    s32 z;

    switch (opcode) {
    case MISC_QUERY_ROTATING_ZONE_ANGLE:
        return effect_getAngleAroundRotatingZonePivot(cmd->a[0].w, cmd->a[1].w);
    case MISC_QUERY_DISTANCE_2D:
        x = cmd->a[0].w - cmd->a[2].w;
        z = cmd->a[1].w - cmd->a[3].w;
        return sqrtf(x * x + z * z);
    case MISC_QUERY_MP_NEXT_HUMAN:
        return mp_nextHuman();
    case MISC_QUERY_MP_NEXT_BOT:
        return mp_nextBot();
    case MISC_QUERY_MP_UPDATE_LINE_OF_SIGHT:
        return mp_updateLineOfSight(cmd->a[0].w, cmd->a[1].w);
    case MISC_QUERY_BOT_DIFFICULTY:
        return gBotDifficulty;
    case MISC_QUERY_MP_PICK_OPPONENT_IN_RANGE:
        return mp_pickOpponentInRange(cmd->a[0].w);
    case MISC_QUERY_MP_ITEM_RANGE:
        return mp_getItemRange(cmd->a[0].w);
    case 8:
        return 0;
    case MISC_QUERY_MP_RACER_LATERAL:
        return mp_getRacerLateral(cmd->a[0].w);
    case MISC_QUERY_MP_RACER_DISTANCE:
        return mp_getRacerDistance(cmd->a[0].w);
    case MISC_QUERY_MP_RACER_SPEED:
        return mp_getRacerSpeed(cmd->a[0].w);
    case MISC_QUERY_MP_RACER_LAP:
        return mp_getRacerLap(cmd->a[0].w);
    case MISC_QUERY_MP_FIND_RACER_BY_RANK:
        return mp_findRacerByRank(cmd->a[0].w, cmd->a[1].w);
    case MISC_QUERY_MP_IS_FLY_THROUGH_ENDING:
        return mp_isFlyThroughEnding();
    case 15:
        return gMatchFlags & 0x40;
    case MISC_QUERY_SETTING:
        return gSettings[cmd->a[0].w];
    case MISC_QUERY_MP_TEAM_KILLS:
        return mp_getTeamKills(cmd->a[0].w);
#if VERSION == VERSION_EU
    case 22: /* EU's number of the spring-value query (US MISC_QUERY_SPRING_VALUE, 20): EU's 20 is below */
#else
    case MISC_QUERY_SPRING_VALUE:
#endif
    case 21:
        return gScriptSpringValues[cmd->a[0].w] * 65536.0f;
    case MISC_QUERY_OBJECT_XZ: {
        Actor *obj = collision_findObjectById(cmd->a[0].w);

        if (obj != NULL) {
            x = obj->xpos;
            z = obj->zpos;
            return (x << 16) | (z & 0xFFFF);
        }
        return 0;
    }
    case MISC_QUERY_OBJECT_Y: {
        Actor *obj = collision_findObjectById(cmd->a[0].w);

        if (obj != NULL) {
            return (s16)obj->ypos;
        }
        return 0;
    }
#if VERSION == VERSION_EU
    case 20: { /* EU only: the number of actors whose character type is a[0] */
        s32 i;
        s32 count = 0;

        for (i = 0; i < 25; i++) {
            if ((movement_obj[i].type != ACTOR_TYPE_NONE) && (movement_obj[i].character_type == cmd->a[0].w)) {
                count++;
            }
        }
        return count;
    }
#endif
    }
    return 0;
}
