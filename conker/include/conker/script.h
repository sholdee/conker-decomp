#ifndef CONKER_SCRIPT_H
#define CONKER_SCRIPT_H

#include <ultra64.h>
#include "structs.h"
#include "version.h"

/*
 * Subsystem "script": prototypes of the non-static functions and declarations of the globals
 * that these files define, grouped by file in address order:
 *   game/Script/ObjScript/objscript.c
 *   game/Script/CameraCmd/cameracmd.c
 *   game/Script/ActorCmd/actorcmd.c
 *   game/Script/TaskSet/taskset.c
 *   game/Script/CutsceneCmd/cutscenecmd.c
 *   game/Script/TaskTable/tasktable.c
 *   game/Script/EffectCmd/effectcmd.c
 *   game/Script/SwarmCmd/swarmcmd.c
 *   game/Script/MiscCmd/misccmd.c
 *   game/Script/MusicCmd/musiccmd.c
 *   game/Script/ObjectCmd/objectcmd.c
 *   game/Script/TaskCmd/taskcmd.c
 *   game/Script/TimerCmd/timercmd.c
 *   game/Script/ZoneCmd/zonecmd.c
 */

/* One argument word of a script command; handlers also read just its low halfword or low byte. */
typedef union CmdArg {
    s32 w;
/* port: the argument words are host-order values, so on a little-endian host the low half and low byte come first */
#ifndef NATIVE_PORT
    struct {
        s16 hi;
        s16 lo;
    } h;
    struct {
        u8 b0;
        u8 b1;
        u8 b2;
        u8 lo;
    } b;
#else
    struct {
        s16 lo;
        s16 hi;
    } h;
    struct {
        u8 lo;
        u8 b2;
        u8 b1;
        u8 b0;
    } b;
#endif
} CmdArg;

/* A script command record: a command word, then its argument words. The interpreter (game/Script/ScriptInterp/scriptinterp.s) passes
 * the record to the start/end handlers of gScriptStartHandlers / gScriptEndHandlers (script_startEffect, script_endEffect) as
 * (id, cmd), and to the handlers of gScriptQueryHandlers / gScriptCommandHandlers as (id, arg, cmd); the dispatchers
 * script_query / script_command build one in gScriptCmdBuffer. Arguments that are speeds, scales or distances are
 * 16.16 fixed point (hence the many `* 1.52587890625e-05f`, i.e. 1/65536); angles in binary units convert
 * to degrees with 0.0054931640625f (360/65536) and back with 182.04444885f. */
typedef struct ScriptCmd {
    /* 0x00 */ s32 id;     /* bits 12-15: handler table + 1, bits 0-11: command or object id */
    /* 0x04 */ CmdArg arg; /* the handler's opcode, phase or first argument */
    /* 0x08 */ CmdArg a[14]; /* the parameters (gScriptCmdWordCount - 2 of them; gScriptCmdBuffer holds 16 words) */
} ScriptCmd;

/* Object id arguments carry flags above the low 12 bits. */
#define CMD_OBJECT_ID(arg) ((arg).w & 0xFFF)

/* game/Script/ObjScript/objscript.c */
void script_jump(s32 target);
void script_applyMoveFlags(void);
void script_startMove(void);
void script_pickWaypoint(void);
void script_startTimedMove(void);
void script_jumpIfWaypointCompare(void);
void script_jumpIfWaypoint(void);
void script_startMoveUnlessNear(void);
void script_startMoveWatchingTarget(void);
void script_pickWaypointWatchingTarget(void);
void func_15075BB8(void);
void script_setSpotScript(void);
void script_setYSpeedAndGravity(void);
void script_startChase(void);
void script_startIntercept(void);
void script_startChaseNoLeash(void);
void script_startChase3D(void);
void script_startChasePlayer(void);
void script_startMoveToTarget(void);
void script_startChaseAlt(void);
void script_switchScript(void);
void script_startFlee(void);
void script_setSpotWideScript(void);
void script_jumpRandom(void);
void script_setNearScript(void);
void script_startFollowTarget(void);
void script_setYSpeedGravityAndHop(void);
void script_leapToWaypoint(void);
void script_startOrbitWaypoint(void);
void func_150761F4(void);
void script_startHoldTargetOffset(void);
void script_playPlayerSound(void);
void script_fadeFirstTwoChannels(void);
void script_spawnPuff(void);
void script_jumpIfNotHit(void);
void script_setNearRange(void);
void script_setTurnRates(void);
void script_setStunEndScript(void);
void script_setHitRoute(void);
void script_setAlertCooldown(void);
void script_setImmune(void);
void func_1507659C(void);
void script_emptyCommand61(void);
void script_setTurnStopScript(void);
void script_setNoshoveFlags(void);
void script_clearNoshoveFlags(void);
void script_waitUntilNearGround(void);
void script_emptyCommand70(void);
void func_15076768(void);
void script_jumpIfBehindTarget(void);
void script_findNearestInView(void);
void script_targetFoundObject(void);
void script_setDrawType(void);
void script_moveToLastOfType(void);
void script_setAlpha(void);
void script_setAngleFromFangle(void);
void script_removeSelf(void);
void script_setSpeed(void);
void script_setScale(void);
void script_setType(void);
void func_15076E10(void);
void script_emptyCommand113(void);
void script_startRandomJump(void);
void script_removeSelfAlt(void);
void script_setHeightOffset(void);
void func_15076FA8(void);
void script_jumpIfTargetSlow(void);
void script_setDeathReaction(void);
void script_playUntrackedSound(void);
void script_runFadeCommand(void);
void script_setEnergy(void);
void script_breakIntoParts(void);
void script_setHidden(void);
void script_doNothing(void);
void script_setAnimSpeedAndAccel(void);
void script_setOrStepAnimSpeed(void);
void script_jumpIfAtDestination(void);
void script_stepPathGraph(void);
void script_advanceWaypoint(void);
void script_pickWaypointNoAdvance(void);
void script_jumpIfWithinRange(void);
void script_setHitRouteAlt(void);
void script_setOrbit(void);
void script_setStandOnScript(void);
void script_playSoundOnSelf(void);
void script_setTaskAttrib(void);
void script_restartObjectOfType(void);
void script_clearTaskAttrib(void);
void script_setSightRange(void);
void script_findTarget(void);
void script_setWaypoint(void);
void script_warpToWaypoint(void);
void script_startTrackAt(void);
void script_setHitPlayerScript(void);
void script_setTurnAccel(void);
void script_setTurnAnim(void);
void script_turnToWaypoint(void);
void script_jumpIfAnyObjectNear(void);
void script_jumpIfTargetInactive(void);
void script_setTypeSpot(void);
void script_jumpIfNearWaypoint(void);
void script_setArriveRange(void);
void script_jumpIfUniqueId(void);
void script_targetUniqueId(void);
void script_jumpIfTargetDistance(void);
void script_goto(void);
void script_placeWaypointNearTarget(void);
void script_jumpIfTargetAnimFrame(void);
void func_15078874(void);
void func_15078890(void);
void func_15078900(void);
void script_copyTargetAnimFrame(void);
s32 script_testProperty(s32 index);
void script_jumpIfPlayerProperty(void);
void script_switchIfPlayerProperty(void);
void script_jumpIfProperty(void);
void script_switchIfProperty(void);
void script_jumpIfCoordBelow(void);
void script_setForcedLod(void);
void func_15079228(void);
void script_setIntelWalk(void);
void script_setAimTargetMode(void);
void script_restartFoundObject(void);
void script_sendAttachmentMessage(void);
void script_placeWaypointNearPlayer(void);
void script_leapToTarget(void);
void script_restartById(void);
void func_150796CC(void);
void func_15079790(void);
void script_startMoveAtPlayerSpeed(void);
void script_jumpIfAtWaypoint(void);
void script_requestExpression(void);
void script_setDefaultExpression(void);
void script_playRandomSoundOnSelf(void);
void script_setFallReaction(void);
void script_setSpawnDelay(void);
u16 script_getAngleToPathStart(s32 index);
void script_changeObjectProperty(void);
void script_setSpeedup(void);
void script_setHitReaction(void);
void func_15079F6C(void);
void script_steerByPlayerStick(void);
void script_setWaypointCoord(void);
void script_setSpeedFromPlayer(void);
void script_startMoveKeepSpeed(void);
void script_breakIntoPartsVariant(void);
void script_startChaseRandomAnim(void);
void script_targetRandomOfType(void);
void script_restoreTarget(void);
void script_setSpotHeight(void);
s32 script_getArgWord(void);
void script_showOnlyParts(void);
void script_showParts(void);
void script_hideParts(void);
void script_changeWaypointDirection(void);
void script_jumpIfAngleInRange(void);
s32 script_getPadButtons(s32 player);
void script_jumpIfButtonsHeld(void);
void script_jumpIfLevel(void);
void script_setNorun(void);
void script_removePartSet(void);
void func_1507A808(void);
void script_jumpIfEnergy(void);
void script_startViewEnvelope(void);
void script_jumpIfPlayerAttachedOrMultiplayer(void);
void script_jumpIfTargetType(void);
void script_attachToObject(void);
void script_setFacing(void);
void script_setWaypointRange(void);
void script_setTurnRatesWithFrac(void);
void script_setFallScript(void);
void script_setFamily(void);
void script_setMvmtControl(void);
void script_clearMvmtControl(void);
void script_setFaceTurnTime(void);
void script_setSpotHeightAlt(void);
void script_setHitCylinder(void);
void script_setHitOffsetY(void);
void script_setHitOffsetXZ(void);
void script_setAngleFromLangle(void);
void script_commandOwnedObject(void);
void script_setNojump(void);
void script_setBodySize(void);
void script_playSound1Range1800(void);
void script_playSound1Range3000(void);
void script_playSound2Range1800(void);
void script_playSound2Range3000(void);
void script_playSound1Range4000(void);
void script_playSound2Range4000(void);
void script_playSound1Range8000(void);
void script_playSound1Range1300(void);
void script_playSound2Range1300(void);
void script_playSound1Range800(void);
void script_playSound2Range800(void);
void script_setDoingHit(void);
void script_jumpIfContext(void);
void func_1507B630(void);
void script_waitUntilCanRun(void);
void script_pressButtons(void);
void script_startWeavingMove(void);
void script_jumpIfTargetStunned(void);
void script_callHandler(void);
void func_1507B8F4(void);
void script_setFloatDepth(void);
void script_jumpIfWaypointParam(void);
void script_playRandomUntrackedSound(void);
void script_setHitSound(void);
void script_setImpactSound(void);
void script_emptyCommand108(void);
const ObjScriptCmd *script_getScript(s32 arg0, s32 scriptId);
void script_runActor(Actor *obj);
extern u8 gScriptArg0; // argument bytes of the current script command (arg0)
extern f32 gScriptSpeedups[2];

/* game/Script/CameraCmd/cameracmd.c */
extern f32 gPendingCutbackAngle;
extern s32 gPoseCommandRunning; // a command is running
void script_clearPoseCommands(void);
s32 script_isPoseCommandActive(s32 count);
s32 script_updatePoseCommand(s32 slot);
void script_updatePoseCommands(void);
s32 script_cameraCommand(s32 camIndex, s32 opcode, s32 *cmd);
s32 script_cameraQuery(s32 camIndex, s32 opcode, s32 *cmd);
void script_dollyPoseCamera(s32 camIndex);

/*
 * The opcodes of the script commands and queries of class 9 (command word 0x9000 | camera; the handlers of
 * gScriptCommandHandlers[8] and gScriptQueryHandlers[8]). They are not the CamCmd types of Camera.cmd, which the
 * zone cameras run (camera_runCommand). Each name says what the case of script_cameraCommand or
 * script_cameraQuery does. Only commands 4-9 and a started 17 return 1. Command 13 (an empty case) and the
 * values without a case stay numbers.
 */
enum CameraCmd {
    CAMERA_CMD_SET_EYE = 2,                 // eye = a[0..2]; also unk358 = eye.y and camera_updateFloorHeights
    CAMERA_CMD_SET_FOCUS = 3,               // focus = a[0..2], nothing else
    CAMERA_CMD_PUSH_MODE = 4,               // camera_pushMode(mode a[0], motion a[1], tightness a[2], CAMERA_MODE_TASK)
    CAMERA_CMD_POP_MODE = 5,                // camera_popMode(CAMERA_MODE_TASK): restores what command 4 saved
    CAMERA_CMD_SET_AVAILABLE_MODES = 6,     // a[0] != 0 sets, else clears, the bits a[1] of AvailableModes
    CAMERA_CMD_SET_DISTANCE_PRESETS = 7,    // DistMask = a[0], DistIndex = a[1] (no camera_loadDistancePreset)
    CAMERA_CMD_SET_DISTANCE_AND_HEIGHT = 8, // IdealTripodMagnitude = a[0], idealHeight = height = a[1]; only while alive
    CAMERA_CMD_SET_TIGHTNESS = 9,           // Tightness = a[0]
    CAMERA_CMD_START_POSE_SHOT = 10,        // gCamShot from gCameraPoses[a[0]]; enters cutscene mode (camera messages 5 and 7)
    CAMERA_CMD_END_POSE_SHOT = 11,          // undoes command 10: camera message 6 leaves cutscene mode
    CAMERA_CMD_START_POSE_COMMAND = 12,     // fills gPoseCommands[a[0]] (pose a[1], timer a[2], flags a[3], scale a[4] 16.16)
    CAMERA_CMD_SET_FOCUS_AND_EYE = 14,      // focus = target = a[0..2], eye = a[3..5] (target is set too)
    CAMERA_CMD_SET_XZ_OFFSET = 15,          // XZOffsetTget = a[0]; with 4 words also XZOffset = a[1] at once
    CAMERA_CMD_SET_Y_OFFSET = 16,           // YOffsetTget = a[0]; with 4 words also YOffset = a[1] at once
    CAMERA_CMD_START_ENVELOPE = 17,         // camera_startEnvelope(a[0], a[1]) when idle or a[2] != 0; returns 1 if it starts
    CAMERA_CMD_ATTACH_TO_OBJECT = 18,       // camera_attachToObject(object a[0]); a missing object is not checked
    CAMERA_CMD_SET_PAIR_OBJECT = 19,        // camera_setPairObject(object a[0]): keeps it in frame with the player
    CAMERA_CMD_SET_FOV = 20,                // TgetFOVX/Y = a[0], a[1] (16.16); with a[2] != 0 also FOVX/Y at once
    CAMERA_CMD_SET_POSE_POSITION = 21,      // gCameraPoses[a[0]].x/y/z = a[1..3]; the angles stay
    CAMERA_CMD_SNAP = 22,                   // Snap = 1: jump to the targets instead of easing
    CAMERA_CMD_SET_CENTRE_BIAS = 23,        // CentreBiasTarget = a[0] (16.16)
    CAMERA_CMD_SET_AIM_OVERRIDE = 24,       // with 5 words: aim override yaw offset a[0], pitch a[1], distance a[2]; else off
    CAMERA_CMD_SET_CUTBACK_ANGLE = 25,      // CutbackAngle = gPendingCutbackAngle = a[0] (16.16)
    CAMERA_CMD_RESET = 26,                  // camera_reset: the defaults, attached to the player
    CAMERA_CMD_SET_CUTSCENE_EXIT_SKIPS = 27 // gCameraCutsceneExitSkips = a[0] - 1
};

enum CameraQuery {
    CAMERA_QUERY_POSE_COMMAND_STATE = 29, // gPoseCommands[a[0]].state: 0 idle, 1 start pending, 2 running
    CAMERA_QUERY_ANGLE = 30,              // CameraAngle in 16.16 degrees
    CAMERA_QUERY_CHAR_REL_ANGLE = 31,     // CharRelAngle in 16.16
    CAMERA_QUERY_POSE_DISTANCE = 32,      // XZ distance from the eye to gCameraPoses[a[0]], in whole units (not 16.16)
    CAMERA_QUERY_OBJECT_SIDE = 33         // -1 or 1: the side of the view that object a[0] is on (-1 when it is missing)
};

/* game/Script/ActorCmd/actorcmd.c */
s32 script_spawnActor(s32 scriptId, s32 cmd);
s32 script_removeActor(s32 objId, ScriptCmd *cmd);
s32 script_actorCommand(s32 objId, s32 opcode, ScriptCmd *cmd);
s32 script_actorQuery(s32 objId, s32 opcode, ScriptCmd *cmd);

/*
 * The opcodes of the script commands of class 2 (command word 0x2000 | spawn index; script_actorCommand).
 * Each name says what the case does, with the Actor and ActorCtl (mv) field names. The bit suffixes are bit
 * numbers. Notes: 0x17 off destroys every trail emitter of the game (trail_destroyAllEmitters, whose owner test
 * always passes); 0x1D also sets count5; 0x2F sub-op 0 scales the actor itself, not the owned object; 0x70 takes the
 * bits in a[0] and set/clear in a[1], the reverse of 0x01, 0x36 and 0x40. These have neutral names
 * (ACTOR_CMD_<US value>), because the field has no meaning that the code shows or the case has no single meaning:
 * 0x58 (unk140 is written and never read), 0x6B (bits a[1] of unk101, which mixes unrelated bits), 0x75 (bits of
 * unk2F8, a mixed word) and 0x78 (a switch on a[0] with six unrelated actions). 0x0D (the case of 0x0C), and 0x52
 * and 0x5E (one empty case) also have neutral names: a case shared with another value, or an empty one, has no
 * name of its own.
 * The values follow from the order; the numbers in the comments are US's. The jump table of debug's
 * script_actorCommand has no 0x2C, 0x6B, 0x88, 0x8B, 0x8D and 0x8E: debug's values are 1 lower from 0x2D, 2 lower
 * from 0x6C, 3 lower from 0x89 and 4 lower for 0x8C.
 */
enum ActorCmd {
    ACTOR_CMD_CHANGE_TASK_ATTRIB = 0x01,         // a[0] != 0 sets, else clears, the bits a[1] of task_attrib
    ACTOR_CMD_SET_TASK_ATTRIB_BIT_3,             // 0x02: task_attrib |= 8
    ACTOR_CMD_CLEAR_TASK_ATTRIB_BIT_3,           // 0x03: task_attrib &= ~8
    ACTOR_CMD_SET_TASK_ATTRIB_BIT_4,             // 0x04: task_attrib |= 0x10 (actor_applyTaskAttrib clears it)
    ACTOR_CMD_SET_TASK_ATTRIB_BIT_0,             // 0x05: task_attrib |= 1
    ACTOR_CMD_SET_TASK_ATTRIB_BIT_2_CLEAR_BIT_0, // 0x06: task_attrib |= 4, then &= ~1
    ACTOR_CMD_DROP_LIFTED_OBJECT,                // 0x07: actor_dropLiftedObject
    ACTOR_CMD_SET_POSITION,                      // 0x08: xpos, ypos, zpos = a[0..2]; 0x7FFFFFFF keeps that coordinate
    ACTOR_CMD_SET_POSITION_TO_NODE,              // 0x09: the position of path node a[0] (mp_findNodeById), if found
    ACTOR_CMD_CLEAR_TASK_ATTRIB_BIT_2,           // 0x0A: task_attrib &= ~4
    ACTOR_CMD_SET_CARRIED,                       // 0x0B: carried = a[0]
    ACTOR_CMD_SET_SPEED,                         // 0x0C: speed = a[0] (16.16)
    ACTOR_CMD_0D,                                // 0x0D: the case of 0x0C
    ACTOR_CMD_SET_Y_SPEED,                       // 0x0E: yspd = a[0] (16.16)
    ACTOR_CMD_SET_GRAVITY,                       // 0x0F: ygrav = a[0] (16.16)
    ACTOR_CMD_SET_ANGLE_DEGREES,                 // 0x10: angle = langle = a[0] (16.16 degrees) as a binary angle, - 0x4000
    ACTOR_CMD_SET_ANGLE,                         // 0x11: angle = langle = a[0] / 256
    ACTOR_CMD_SET_FANGLE,                        // 0x12: fangle = a[0] / 256
    ACTOR_CMD_SET_IMMUNE,                        // 0x13: imune = a[0]
    ACTOR_CMD_SWITCH_SCRIPT,                     // 0x14: intelwalk = a[0] and restarts that script (scriptCmd, scriptTimer = 0)
    ACTOR_CMD_SET_VTILT,                         // 0x15: vtilt = a[0] (16.16)
    ACTOR_CMD_SET_SPEEDUP,                       // 0x16: speedup = a[0] (16.16)
    ACTOR_CMD_SET_TRAIL,                         // 0x17: a[0] != 0: trail_getActorEmitter; else trail_destroyAllEmitters (all of them)
    ACTOR_CMD_SET_INTEL_ACCEL,                   // 0x18: intel_accel = a[0]
    ACTOR_CMD_SET_TARGET,                        // 0x19: targetIndex = a[0] when < 0, else the slot of object a[0]
    ACTOR_CMD_SET_WIDEN_AMOUNT,                  // 0x1A: widenAmount = a[0]
    ACTOR_CMD_CHANGE_HIDDEN_BONES,               // 0x1B: a[0] == 1 sets, else clears, the bits a[1] of hiddenBones
    ACTOR_CMD_SCALE_TO,                          // 0x1C: targetScaleXz, targetScaleY, scaleStep = a[0..2] (16.16)
    ACTOR_CMD_SET_NORUN_NOJUMP,                  // 0x1D: norun = nojump = count5 = 0xFF when a[0] != 0, else 0
    ACTOR_CMD_CHANGE_ACTIVE_FLAGS_BIT_7,         // 0x1E: a[0] != 0 sets, else clears, activeFlags bit 0x80
    ACTOR_CMD_SET_PLAYER_SPAWN_INDEX,            // 0x1F: player_setSpawnIndex(a[0] & 0xFFF)
    ACTOR_CMD_SET_ENERGY,                        // 0x20: energy = a[0]; with 4 words also gHudBlockCount = gHudBlockTarget
    ACTOR_CMD_SET_PLAYER_STAT,                   // 0x21: player_setStat(objId, a[0], a[1])
    ACTOR_CMD_SET_TASK_FLOATS,                   // 0x22: taskFloat[j] = a[j] (16.16) for each argument, unless 0x78000000
    ACTOR_CMD_SET_TASKINTS,                      // 0x23: taskint[j] = a[j] for each argument, unless 0x7FFFFFFF
    ACTOR_CMD_SET_PISSED_STATE,                  // 0x24: a[0] 0 sober, 1 pissed_up, 2 pissed_up and pissed_hangover (query 0xAF)
    ACTOR_CMD_SET_PISSED_UP,                     // 0x25: mv->pissed_up = a[0], mv->pissed_walk = 0xA6
    ACTOR_CMD_LOCK_CONTEXT_A,                    // 0x26: text_lockObjectText(objId, 0, a[0], 0)
    ACTOR_CMD_LOCK_CONTEXT_B,                    // 0x27: text_lockObjectText(objId, 1, a[0], 0); 3 words and a[0] == 0: CONTEXT_B_NONE
    ACTOR_CMD_SET_CONTEXT_Z,                     // 0x28: mv->context_z = a[0]
    ACTOR_CMD_SET_SCRIPT_VAR,                    // 0x29: scriptVar = a[0]
    ACTOR_CMD_HIT,                               // 0x2A: actor_hitScripted(a[0], a[1], no source)
    ACTOR_CMD_HIT_FROM,                          // 0x2B: actor_hitScripted(a[0], a[1], source slot a[2])
#if VERSION >= VERSION_US
    ACTOR_CMD_RUN_ATTACK_AT,                     // 0x2C: actor_runAttackAt(a[1], a[2], a[3], a[0], a[4], a[5])
#endif
    ACTOR_CMD_SET_WAYPOINT,                      // 0x2D: waypoint = a[0]
    ACTOR_CMD_SET_PAD_BUTTONS,                   // 0x2E: gButtonsPressed[a[0]] = gPadTable[a[0]]->button = a[1]
    ACTOR_CMD_COMMAND_OWNED_OBJECT,              // 0x2F: owned object a[0], sub-op a[1]: 0 scale (of this actor), 1 anim, 2 script a[2]
    ACTOR_CMD_SET_STUNNED,                       // 0x30: stunned = a[0]
    ACTOR_CMD_SET_HIT_ROUTE,                     // 0x31: intelhitroute = a[0]
    ACTOR_CMD_SET_LAST_ATTACKER,                 // 0x32: lastAttacker = a[0]
    ACTOR_CMD_SET_SCRIPT_SPEEDUP,                // 0x33: gScriptSpeedups[a[0]] = a[1] (16.16)
    ACTOR_CMD_PLACE_NEAR_CAMERA,                 // 0x34: 1800 ahead of the camera eye, +-400 random, kept in box a[0..3], y floor + a[4]
    ACTOR_CMD_START_SCRIPT,                      // 0x35: runs script a[0] from its start; intelwalk stays (compare 0x14)
    ACTOR_CMD_CHANGE_WATER_ATTRIBS,              // 0x36: a[0] != 0 sets, else clears, the bits a[1] of mv->water_attribs
    ACTOR_CMD_SET_FAMILY,                        // 0x37: family = a[0]
    ACTOR_CMD_SET_INTELWALK,                     // 0x38: intelwalk = a[0], no restart
    ACTOR_CMD_SET_WAYPOINT_STEP,                 // 0x39: waypointStep = a[0]
    ACTOR_CMD_SET_SCALE,                         // 0x3A: actor_setScale(a[0], a[0]) (16.16)
    ACTOR_CMD_ADD_WALK_ATTRIB,                   // 0x3B: mv->walk_attrib |= a[0]; with 4 words mv->lockAngle = a[1]
    ACTOR_CMD_SET_INJURED,                       // 0x3C: mv->injured = a[0] != 0
    ACTOR_CMD_SET_PART_VISIBILITY,               // 0x3D: a[0] 0: show only the parts a[1] (and part 0); 1: show a[1]; else hide a[1]
    ACTOR_CMD_BREAK_INTO_PARTS,                  // 0x3E: model_breakIntoParts(a[0], a[1])
    ACTOR_CMD_SET_NOJUMP,                        // 0x3F: nojump = a[0]
    ACTOR_CMD_CHANGE_NOSHOVE,                    // 0x40: a[0] != 0 sets, else clears, the bits a[1] of noshove
    ACTOR_CMD_SET_FALL_START_Y,                  // 0x41: fallStartY = a[0]
    ACTOR_CMD_SET_ANIM_SPEED,                    // 0x42: intel_animspd = a[0] >> 8, animSpeedFrac = a[0] & 0xFF
    ACTOR_CMD_SET_WAYPOINT_POS,                  // 0x43: gSpawnPaths[listpos][a[0] + 1] = (a[1], a[2], a[3])
    ACTOR_CMD_SET_WAYPOINT_TO_NODE,              // 0x44: gSpawnPaths[listpos][a[0] + 1] = the position of path node a[1]
    ACTOR_CMD_SET_INST_CONTEXT,                  // 0x45: mv->inst_context = a[0]
    ACTOR_CMD_SET_NEAR_SCRIPT,                   // 0x46: nearScript, nearRange, nearCone = a[0..2]
    ACTOR_CMD_SET_IND_CNT,                       // 0x47: mv->ind_cnt = a[0]
    ACTOR_CMD_SET_DOING_HIT,                     // 0x48: doing_hit = a[0], doingHitTimer = a[1]
    ACTOR_CMD_SET_FORCED_LOD,                    // 0x49: forced_lod = a[0]
    ACTOR_CMD_SET_DEFAULT_EXPRESSION,            // 0x4A: face_setDefaultExpression(a[0])
    ACTOR_CMD_CREATE_PART_SET,                   // 0x4B: collision_createPartSet(a[0])
    ACTOR_CMD_REMOVE_PART_SET,                   // 0x4C: collision_removePartSet(a[0])
    ACTOR_CMD_SET_ATTACHMENT_HOOK_STATE,         // 0x4D: attach_find(a[0], a[1])->hookState = a[2]
    ACTOR_CMD_ATTACH_TO_OBJECT,                  // 0x4E: attach_char = slot of object a[0] + 1, basemtx = a[1]
    ACTOR_CMD_SET_UNIQUE_ID,                     // 0x4F: unique_id = a[0]
    ACTOR_CMD_SET_CULL_MASK,                     // 0x50: cullMask = (cullMask & ~a[1]) | a[0]
    ACTOR_CMD_SET_CHASED,                        // 0x51: mv->chased = a[0]
    ACTOR_CMD_52,                                // 0x52: an empty case
    ACTOR_CMD_SET_NORUN,                         // 0x53: norun = a[0]
    ACTOR_CMD_RUN_FADE_COMMAND,                  // 0x54: actor_fadeCommand: 3 words (1, a[0]), else (2, a[0], a[1])
    ACTOR_CMD_PRESS_B_BUTTON,                    // 0x55: B_BUTTON pressed and held on this actor's own pad (index < 4)
    ACTOR_CMD_SET_ATTACH_CHAR,                   // 0x56: attach_char = a[0]
    ACTOR_CMD_SET_SCRIPT_TIMER,                  // 0x57: scriptTimer = a[0]
    ACTOR_CMD_58,                                // 0x58: unk140 = a[0] (written, never read)
    ACTOR_CMD_SET_VISIBLE_WITH,                  // 0x59: visibleWith[a[1]] = a[0]
    ACTOR_CMD_RESPAWN_AT_SPAWN_POINT,            // 0x5A: player_respawnAt(-1)
    ACTOR_CMD_SET_PATH_GOAL,                     // 0x5B: pathGoal = path node a[0] (0xFF when a[0] < 0)
    ACTOR_CMD_SET_PATH_NODE,                     // 0x5C: pathNode = path node a[0] (0xFF when a[0] < 0)
    ACTOR_CMD_SET_PATH_AVOID,                    // 0x5D: pathAvoid = path node a[0] (0xFF when a[0] < 0)
    ACTOR_CMD_5E,                                // 0x5E: an empty case
    ACTOR_CMD_LIMIT_STICK_SPEED,                 // 0x5F: stickspeed = a[0] if a[0] is lower
    ACTOR_CMD_SET_PATH_GOAL_AND_SCRIPT,          // 0x60: pathGoal = node a[0], pathNode = 0xFF, clears 0x800; runs script a[1]
    ACTOR_CMD_PRESS_BUTTONS,                     // 0x61: mv->pressedButtons = a[0] (-1: 0x8000); some values also hold mv->buttons
    ACTOR_CMD_ADD_SCORE,                         // 0x62: player stat 10 (score += a[0]); gSavedScore = the score
    ACTOR_CMD_SET_SCORE,                         // 0x63: player stat 9 (score = a[0]); gSavedScore = the score
    ACTOR_CMD_SET_LIVES,                         // 0x64: player stat 2 (lives = a[0]; 0x33 in single player with D_800E9D00 & 0x200)
    ACTOR_CMD_ADD_LIVES,                         // 0x65: player stat 3 (lives += a[0], at most 100)
    ACTOR_CMD_SET_TEXT_ANCHOR,                   // 0x66: text_setAnchor(a[0]): the next queued text is drawn above the actor
    ACTOR_CMD_SET_TEXT_QUADRANT,                 // 0x67: in split screen: text_setPosition of quadrant a[0] (2 x 2)
    ACTOR_CMD_SET_CULL_DISTANCE,                 // 0x68: cullDistance = a[0]
    ACTOR_CMD_ADD_IDLE_REQUEST,                  // 0x69: gIdleRequestFlags |= a[0]
    ACTOR_CMD_SET_HIDDEN,                        // 0x6A: a[0] != 0 sets, else clears, unk101 bit 0: culled in every view (script_setHidden)
#if VERSION >= VERSION_US
    ACTOR_CMD_6B,                                // 0x6B: a[0] == 1 sets, else clears, the bits a[1] of unk101
#endif
    ACTOR_CMD_EQUIP_WEAPON,                      // 0x6C: a[0] 9: actor_equipContext9Weapon, 0x3B: actor_equipContext3BWeapon; else nothing
    ACTOR_CMD_UNEQUIP_WEAPON,                    // 0x6D: a[0] 9: actor_unequipContext9Weapon; else nothing
    ACTOR_CMD_SET_EYE_CODE,                      // 0x6E: eyeCode[a[0]] = a[1] + 10
    ACTOR_CMD_SET_SWAP_TEXTURE,                  // 0x6F: swapTexture[a[0]] = a[1]
    ACTOR_CMD_CHANGE_TANK_FLAGS,                 // 0x70: a[1] != 0 sets, else clears, the bits a[0] of mv->tankFlags (the order of 0x01, 0x36, 0x40 reversed)
    ACTOR_CMD_PLACE_RANDOMLY_AROUND,             // 0x71: around (a[0], a[1]) at a random distance a[2]..a[3] and angle a[4]..a[5]
    ACTOR_CMD_SET_TARGET_INDEX,                  // 0x72: targetIndex (mv's when there is one) = a[0], a raw slot (compare 0x19)
    ACTOR_CMD_SET_TYPE,                          // 0x73: type = a[0] (enum ActorType)
    ACTOR_CMD_SET_PROP,                          // 0x74: mv->prop = a[0]
    ACTOR_CMD_75,                                // 0x75: a[0] != 0 sets, else clears, the bits a[1] of unk2F8
    ACTOR_CMD_SET_AMMO_COUNT,                    // 0x76: mv->ammo_count = a[0]
    ACTOR_CMD_SET_AIM_FIXED_POINT,               // 0x77: gAimFixedPoint = a[0..2]
    ACTOR_CMD_78,                                // 0x78: a switch on a[0] with six unrelated actions
    ACTOR_CMD_SET_MATRIX_PHYSICS,                // 0x79: mv->matrix_physics = a[0] != 0
    ACTOR_CMD_LIFT_OBJECT,                       // 0x7A: lifts object a[0]: lifting = its slot + 100, actor_attachToHost
    ACTOR_CMD_SET_TOUCH_RADIUS_SCALE,            // 0x7B: mv->touchRadiusScale = a[0]
    ACTOR_CMD_SET_ARRIVE_RANGE,                  // 0x7C: arriveRange = a[0]
    ACTOR_CMD_SET_RADAR_COLOR,                   // 0x7D: radarColor = a[0] + 1
    ACTOR_CMD_SET_DEFAULT_CONTEXT,               // 0x7E: mv->defaultContext = a[0]
    ACTOR_CMD_SET_SPAWN_FLAGS,                   // 0x7F: listpos_ptr->flags = a[0] (the spawn record)
    ACTOR_CMD_RESPAWN_IN_PLACE,                  // 0x80: actor_respawnInPlace(a[0], a[1], a[2] / 100)
    ACTOR_CMD_SET_TOUCHING_CHAR,                 // 0x81: touching_char = a[0]
    ACTOR_CMD_RESPAWN,                           // 0x82: actor_respawn, with gMatchFlags cleared around it
    ACTOR_CMD_SET_STUN_END_SCRIPT,               // 0x83: stunEndScript = a[0]
    ACTOR_CMD_SET_TRANSPORT,                     // 0x84: mv->transport = a[0]
    ACTOR_CMD_FINISH_DEATH,                      // 0x85: actor_finishDeath
    ACTOR_CMD_SET_SIGHT_RANGE,                   // 0x86: sightRange = a[0]
    ACTOR_CMD_KILL_CAUSE_15,                     // 0x87: actor_kill(cause 15)
#if VERSION >= VERSION_US
    ACTOR_CMD_KILL_CAUSE_9,                      // 0x88: actor_kill(cause 9)
#endif
    ACTOR_CMD_SET_ALERT_COOLDOWN,                // 0x89: alertCooldown = a[0]
    ACTOR_CMD_SET_FOG,                           // 0x8A: fogMode, fogLevel, fogRate, fogColor, fogFade = a[0..4]
#if VERSION >= VERSION_US
    ACTOR_CMD_START_VIEW_FADE,                   // 0x8B: screen_startViewFade(a[0..4]) of this player's view
#endif
    ACTOR_CMD_SET_WEAPON_STATUS,                 // 0x8C: mv->weapon_status = a[0]
#if VERSION >= VERSION_US
    ACTOR_CMD_REMOVE_OWNED_DRAWTYPE_5,           // 0x8D: removes the actors this one owns that have drawtype 5
    ACTOR_CMD_SET_FLOOR_Y,                       // 0x8E: floorY = a[0]
#endif
    ACTOR_CMD_END                                // one past the last command (the range of the switch of script_actorCommand)
};

/*
 * The opcodes of the script queries of class 2 (script_actorQuery). They continue the numbering of the commands.
 * Queries 0x99, 0x9C, 0xBD, 0xCD, 0xCE and 0xE7 do not check that the object a[0] exists. 0xC7 returns 0x800,
 * not 1, when it is true. These have neutral names (ACTOR_QUERY_<US value>), because the field has no name or
 * the result has no clear meaning: 0xA2 (mv->unk57), 0xD3 (groups context_b values into 0-3), 0xD9 and 0xF3 (one
 * body, unkA9 == 2) and 0xF2. 0xF2 returns movement_obj[lifting].listpos | 0x2000, but lifting is slot + 100, so it
 * reads past the slot it means (an original bug).
 * The values follow from the order; the numbers in the comments are US's. Debug has 6 commands fewer (enum
 * ActorCmd), so the jump table of its script_actorQuery starts at 0x8B and each query is 6 lower; it has no 0xF1,
 * 0xF2 and 0xF3.
 */
enum ActorQuery {
#if VERSION >= VERSION_US
    ACTOR_QUERY_INTELWALK = 0x91,          // intelwalk
#else
    ACTOR_QUERY_INTELWALK = 0x8B,          // debug: 6 commands fewer before the queries
#endif
    ACTOR_QUERY_SCRIPT_TIMER,              // 0x92: scriptTimer
    ACTOR_QUERY_ENERGY,                    // 0x93: energy
    ACTOR_QUERY_IS_CARRIED,                // 0x94: carried != 0
    ACTOR_QUERY_IS_LIFTING,                // 0x95: whether it lifts object a[0]
    ACTOR_QUERY_IS_IN_WATER,               // 0x96: inwater == 1
    ACTOR_QUERY_POS_XZ,                    // 0x97: (xpos << 16) | (zpos & 0xFFFF)
    ACTOR_QUERY_POS_Y,                     // 0x98: (s16)ypos
    ACTOR_QUERY_IS_NEAR,                   // 0x99: XZ distance to object a[0] < a[1]
    ACTOR_QUERY_DISTANCE,                  // 0x9A: XZ distance to object a[0], 32000 when it is missing
    ACTOR_QUERY_DISTANCE_TO_POINT,         // 0x9B: XZ distance to (a[0], a[1])
    ACTOR_QUERY_ANGLE_TO,                  // 0x9C: the angle to object a[0], 16.16 degrees
    ACTOR_QUERY_ANGLE_TO_POINT,            // 0x9D: the angle to (a[0], a[1]), 16.16 degrees (its offset sign differs from 0x9C)
    ACTOR_QUERY_IS_NEAR_POINT,             // 0x9E: XZ distance to (a[0], a[1]) < a[2]
    ACTOR_QUERY_SPEEDUP,                   // 0x9F: speedup
    ACTOR_QUERY_MOVE_MODE,                 // 0xA0: moveMode (enum MoveMode)
    ACTOR_QUERY_NEAR_SCRIPT,               // 0xA1: nearScript
    ACTOR_QUERY_A2,                        // 0xA2: mv->unk57
    ACTOR_QUERY_TASK_ATTRIB_BIT_6,         // 0xA3: task_attrib & 0x40
    ACTOR_QUERY_LANGLE,                    // 0xA4: langle
    ACTOR_QUERY_PLAYER_STAT,               // 0xA5: player_getStat(objId, a[0])
    ACTOR_QUERY_HAS_FALLEN_150,            // 0xA6: fallStartY - ypos > 150
    ACTOR_QUERY_PLAYER_SPAWN_INDEX,        // 0xA7: player_getSpawnIndex | 0xD000
    ACTOR_QUERY_IS_STUNNED,                // 0xA8: stunned != 0
    ACTOR_QUERY_RT_CONTEXT_A,              // 0xA9: mv->rt_context_a
    ACTOR_QUERY_RT_CONTEXT_B,              // 0xAA: mv->rt_context_b (no check of mv; compare 0xD4)
    ACTOR_QUERY_RT_CONTEXT_Z,              // 0xAB: mv->rt_context_z
    ACTOR_QUERY_FIND_ZONE,                 // 0xAC: the first of the zones a[...] that the actor is in, | 0x4000; 0 when none
    ACTOR_QUERY_SCRIPT_VAR,                // 0xAD: scriptVar
    ACTOR_QUERY_SPEED,                     // 0xAE: speed
    ACTOR_QUERY_PISSED_STATE,              // 0xAF: 2 pissed_hangover, 1 pissed_up, else 0 (the states of command 0x24)
    ACTOR_QUERY_IS_MISSING,                // 0xB0: actor_findOnPath finds no actor
    ACTOR_QUERY_IS_MISSING_OR_FADING,      // 0xB1: no actor, or ACTOR_TYPE_FADING_OUT / ACTOR_TYPE_FROZEN_UNTIL_REMOVAL
    ACTOR_QUERY_TASKINT,                   // 0xB2: taskint[a[0]]
    ACTOR_QUERY_THETA,                     // 0xB3: theta (16.16)
    ACTOR_QUERY_LAST_ATTACKER,             // 0xB4: lastAttacker (slot | 0x80)
    ACTOR_QUERY_LAST_ATTACKER_TYPE,        // 0xB5: the type of the last attacker, 0xFFFF when none
    ACTOR_QUERY_TAKE_LAST_ATTACKER,        // 0xB6: gLastAttackers[slot], and clears its bit 7 (fresh)
    ACTOR_QUERY_FIND_SPAWN,                // 0xB7: collision_findSpawnById(objId)
    ACTOR_QUERY_LOOK_YAW,                  // 0xB8: lookYaw
    ACTOR_QUERY_PATH_POINT_XZ,             // 0xB9: gSpawnPaths[listpos][a[0]], (x << 16) | (z & 0xFFFF)
    ACTOR_QUERY_PATH_POINT_Y,              // 0xBA: gSpawnPaths[listpos][a[0]].y
    ACTOR_QUERY_ATTACHED_TO_SPAWN,         // 0xBB: the listpos of the object it is attached to, -1 when none
    ACTOR_QUERY_LIFTING,                   // 0xBC: lifting (slot + 100, 0 = none)
    ACTOR_QUERY_DISTANCE_UNCHECKED,        // 0xBD: as 0x9A, without the check of object a[0]
    ACTOR_QUERY_Y_SPEED,                   // 0xBE: yspd
    ACTOR_QUERY_SHAD,                      // 0xBF: shad (16.16)
    ACTOR_QUERY_IND_CNT,                   // 0xC0: mv->ind_cnt
    ACTOR_QUERY_TRANSPORT,                 // 0xC1: mv->transport
    ACTOR_QUERY_UNIQUE_ID,                 // 0xC2: unique_id
    ACTOR_QUERY_MVMT_CONTROL,              // 0xC3: mvmt_control
    ACTOR_QUERY_TASK_ATTRIB,               // 0xC4: task_attrib
    ACTOR_QUERY_NORUN,                     // 0xC5: norun
    ACTOR_QUERY_SCORE,                     // 0xC6: player stat 6 (score); 0 for other actors
    ACTOR_QUERY_IS_AT_PATH_GOAL,           // 0xC7: 1 without a goal, else task_attrib & 0x800 (the arrival bit)
    ACTOR_QUERY_PATH_DISTANCE,             // 0xC8: pathDistance + the distance to pathNode, or the straight distance to the goal
    ACTOR_QUERY_PATH_LAYER,                // 0xC9: path_getLayerAt(ypos)
    ACTOR_QUERY_PATH_NODE_OR_NEAREST_NODE, // 0xCA: the id of pathNode, or of the nearest node when it is unset
    ACTOR_QUERY_LINE_OF_SIGHT_DISTANCE,    // 0xCB: 3D distance to object a[0] when nothing blocks the ray, else 0
    ACTOR_QUERY_FIND_NEUTRAL_ZONE_11,      // 0xCC: the index of the ZONE_TYPE_NEUTRAL zone of subtype 11 here, -1 when none
    ACTOR_QUERY_ANGLE_OFF_FACING,          // 0xCD: theta - the bearing to object a[0], -180..180 (a[1] == 1: absolute)
    ACTOR_QUERY_PITCH_TO,                  // 0xCE: the pitch to object a[0], -180..180 (a[1] == 1: absolute)
    ACTOR_QUERY_NEAREST_GOAL_NODE,         // 0xCF: the id of the nearest of the a[0] path nodes a[1..] (path_search), -1 when none
    ACTOR_QUERY_DISTANCE_TO_NODE,          // 0xD0: XZ distance to path node a[0], 30000 without a position
    ACTOR_QUERY_TAKE_RESPAWNED,            // 0xD1: unk22C & 0x100 (set by actor_respawn), and clears it
    ACTOR_QUERY_TAKE_MOVED_TO_SPAWN,       // 0xD2: unk22C & 0x200 (set by player_moveToSpawn), and clears it
    ACTOR_QUERY_D3,                        // 0xD3: groups context_b values into 0-3
    ACTOR_QUERY_RT_CONTEXT_B_CHECKED,      // 0xD4: mv->rt_context_b, 0 without mv
    ACTOR_QUERY_IS_FREE_FOR_ALL,           // 0xD5: save_isFreeForAll()
    ACTOR_QUERY_IS_MATCH_OVER,             // 0xD6: save_checkMatchOver()
    ACTOR_QUERY_HAS_FALLEN_600_NO_WATER,   // 0xD7: fallStartY - ypos > 600 and no water (waterHeight == -10000)
    ACTOR_QUERY_IN_WATER,                  // 0xD8: inwater (compare 0x96)
    ACTOR_QUERY_D9,                        // 0xD9: unkA9 == 2 (the body of 0xF3)
    ACTOR_QUERY_FLOOR_Y,                   // 0xDA: floorY
    ACTOR_QUERY_PATH_NODE_OR_GOAL_ID,      // 0xDB: a[0] == 1: the id of pathNode, else of pathGoal; 0xFF when unset
    ACTOR_QUERY_BEING_SNIPED_CHAR,         // 0xDC: mv->being_s_char | 0x80 while mv->being_sniped, else 0
    ACTOR_QUERY_DOOR_WALK_TIME,            // 0xDD: mv->door_walkf_time, 0 without mv
    ACTOR_QUERY_SLOT,                      // 0xDE: the movement_obj slot
    ACTOR_QUERY_AMMO_COUNT,                // 0xDF: mv->ammo_count, 0 without mv
    ACTOR_QUERY_SCALE_Y,                   // 0xE0: scale_y (16.16)
    ACTOR_QUERY_IMMUNE,                    // 0xE1: imune
    ACTOR_QUERY_MATRIX_PHYSICS,            // 0xE2: mv->matrix_physics
    ACTOR_QUERY_LAST_DEATH_KIND,           // 0xE3: gLastDeathKind
    ACTOR_QUERY_RESPAWN_PENDING,           // 0xE4: gRespawnPending
    ACTOR_QUERY_TOUCHING_CHAR,             // 0xE5: touching_char (slot + 1)
    ACTOR_QUERY_TAKE_TOUCHED_BY_MODEL,     // 0xE6: clears touching_char and returns whether the toucher's model is a[0]
    ACTOR_QUERY_NEAREST_PATH_POINT,        // 0xE7: the gSpawnPaths point nearest object a[0] (a[1] min, a[2] max), -1 when none
    ACTOR_QUERY_ANIMSEQ,                   // 0xE8: animseq
    ACTOR_QUERY_LAND_FLOOR,                // 0xE9: mv->land_floor
    ACTOR_QUERY_ATTACHMENT_HOOK_STATE,     // 0xEA: attach_find(a[0], a[1])->hookState, 0 when none (command 0x4D)
    ACTOR_QUERY_POS_CLAMPED_TO_CIRCLE,     // 0xEB: the position clamped into circle (a[0], a[1]) radius a[2], packed XZ
    ACTOR_QUERY_LADDER,                    // 0xEC: mv->ladder
    ACTOR_QUERY_PAD_BUTTONS,               // 0xED: gButtonsPressed[objId]
    ACTOR_QUERY_POS_BEHIND,                // 0xEE: the point a[0] behind the actor (langle + 0x8000), packed XZ
    ACTOR_QUERY_TYPE,                      // 0xEF: type (enum ActorType)
    ACTOR_QUERY_TEAM_RANK,                 // 0xF0: gPlayerRanks[team]
#if VERSION >= VERSION_US
    ACTOR_QUERY_IS_CULLED_FOR_ALL,         // 0xF1: (cullMask & 0xF) == 0xF: culled in every player's view
    ACTOR_QUERY_F2,                        // 0xF2: movement_obj[lifting].listpos | 0x2000
    ACTOR_QUERY_F3,                        // 0xF3: unkA9 == 2 (the body of 0xD9)
#endif
    ACTOR_QUERY_END                        // one past the last query (the range of the switch of script_actorQuery)
};

/*
 * The id of a hit reaction of gDefaultHitReactions: the low byte of the flags of actor_hitScripted (the a[1] of
 * ACTOR_CMD_HIT and ACTOR_CMD_HIT_FROM), for example 0x60000 | HIT_34. The values follow from the order. Debug's
 * table has 0x3E entries: it has no US 0x1C, so US 0x1D..0x3E are debug 0x1C..0x3D, and US 0x3F..0x43 are not
 * in debug either. The debug code agrees: particle_hitActorWithFireInZone sends 0x60033 for US 0x60034 and
 * particle_applyShotHit 0x10001F for US 0x100020. A name is HIT_<US id> until the reaction has a descriptive name.
 */
enum HitId {
    HIT_00,
    HIT_01,
    HIT_02,
    HIT_03,
    HIT_04,
    HIT_05,
    HIT_06,
    HIT_07,
    HIT_08,
    HIT_09,
    HIT_0A,
    HIT_0B,
    HIT_0C,
    HIT_0D,
    HIT_0E,
    HIT_0F,
    HIT_10,
    HIT_11,
    HIT_12,
    HIT_13,
    HIT_14,
    HIT_15,
    HIT_16,
    HIT_17,
    HIT_18,
    HIT_19,
    HIT_1A,
    HIT_1B,
#if VERSION >= VERSION_US
    HIT_1C, /* not in debug */
#endif
    HIT_1D,
    HIT_1E,
    HIT_1F,
    HIT_20,
    HIT_21,
    HIT_22,
    HIT_23,
    HIT_24,
    HIT_25,
    HIT_26,
    HIT_27,
    HIT_28,
    HIT_29,
    HIT_2A,
    HIT_2B,
    HIT_2C,
    HIT_2D,
    HIT_2E,
    HIT_2F,
    HIT_30,
    HIT_31,
    HIT_32,
    HIT_33,
    HIT_34,
    HIT_35,
    HIT_36,
    HIT_37,
    HIT_38,
    HIT_39,
    HIT_3A,
    HIT_3B,
    HIT_3C,
    HIT_3D,
    HIT_3E,
#if VERSION >= VERSION_US
    HIT_3F, /* HIT_3F..HIT_43: not in debug */
    HIT_40,
    HIT_41,
    HIT_42,
    HIT_43,
#endif
    HIT_COUNT
};

/* game/Script/TaskSet/taskset.c */
typedef struct {
    u8 unk0;
    u8 unk1;
} Struct_80087410;

/*
 * The id of a task (a resource of gTaskManifest): its index in gTaskManifest and gTaskStates, its done bit in
 * gTaskDoneBits (TASK_IS_DONE) and the low bits of its command word (0x5000 | id: script_taskCommand,
 * script_taskQuery). The values follow from the order. Debug's manifest has 0xCA entries: it has no US 0x16 and
 * 0x47 (two unnamed slots), so US 0x17..0x46 are debug 0x16..0x45 and US 0x48..0xCB are debug 0x46..0xC9. The
 * debug code agrees: done bit 0x27 is 0x26 there (music_startLevelMusic), 0x53 is 0x51 (func_150C7870), 0x78
 * is 0x76 (script_updateDiveLock), 0x96 is 0x94 (level_setupCanyon) and 0xA0 is 0x9E (level_setupBankEntrance).
 * A name is TASK_<US id> until the task has a descriptive name.
 */
enum TaskId {
    TASK_00,
    TASK_01,
    TASK_02,
    TASK_03,
    TASK_04,
    TASK_05,
    TASK_06,
    TASK_07,
    TASK_08,
    TASK_09,
    TASK_0A,
    TASK_0B,
    TASK_0C,
    TASK_0D,
    TASK_0E,
    TASK_0F,
    TASK_10,
    TASK_11,
    TASK_12,
    TASK_13,
    TASK_14,
    TASK_15,
#if VERSION >= VERSION_US
    TASK_16, /* not in debug */
#endif
    TASK_17,
    TASK_18,
    TASK_19,
    TASK_1A,
    TASK_1B,
    TASK_1C,
    TASK_1D,
    TASK_1E,
    TASK_1F,
    TASK_20,
    TASK_21,
    TASK_22,
    TASK_23,
    TASK_24,
    TASK_25,
    TASK_26,
    TASK_27,
    TASK_28,
    TASK_29,
    TASK_2A,
    TASK_2B,
    TASK_2C,
    TASK_2D,
    TASK_2E,
    TASK_2F,
    TASK_30,
    TASK_31,
    TASK_32,
    TASK_33,
    TASK_34,
    TASK_35,
    TASK_36,
    TASK_37,
    TASK_38,
    TASK_39,
    TASK_3A,
    TASK_3B,
    TASK_3C,
    TASK_3D,
    TASK_3E,
    TASK_3F,
    TASK_40,
    TASK_41,
    TASK_42,
    TASK_43,
    TASK_44,
    TASK_45,
    TASK_46,
#if VERSION >= VERSION_US
    TASK_47, /* not in debug */
#endif
    TASK_48,
    TASK_49,
    TASK_4A,
    TASK_4B,
    TASK_4C,
    TASK_4D,
    TASK_4E,
    TASK_4F,
    TASK_50,
    TASK_51,
    TASK_52,
    TASK_53,
    TASK_54,
    TASK_55,
    TASK_56,
    TASK_57,
    TASK_58,
    TASK_59,
    TASK_5A,
    TASK_5B,
    TASK_5C,
    TASK_5D,
    TASK_5E,
    TASK_5F,
    TASK_60,
    TASK_61,
    TASK_62,
    TASK_63,
    TASK_64,
    TASK_65,
    TASK_66,
    TASK_67,
    TASK_68,
    TASK_69,
    TASK_6A,
    TASK_6B,
    TASK_6C,
    TASK_6D,
    TASK_6E,
    TASK_6F,
    TASK_70,
    TASK_71,
    TASK_72,
    TASK_73,
    TASK_74,
    TASK_75,
    TASK_76,
    TASK_77,
    TASK_78,
    TASK_79,
    TASK_7A,
    TASK_7B,
    TASK_7C,
    TASK_7D,
    TASK_7E,
    TASK_7F,
    TASK_80,
    TASK_81,
    TASK_82,
    TASK_83,
    TASK_84,
    TASK_85,
    TASK_86,
    TASK_87,
    TASK_88,
    TASK_89,
    TASK_8A,
    TASK_8B,
    TASK_8C,
    TASK_8D,
    TASK_8E,
    TASK_8F,
    TASK_90,
    TASK_91,
    TASK_92,
    TASK_93,
    TASK_94,
    TASK_95,
    TASK_96,
    TASK_97,
    TASK_98,
    TASK_99,
    TASK_9A,
    TASK_9B,
    TASK_9C,
    TASK_9D,
    TASK_9E,
    TASK_9F,
    TASK_A0,
    TASK_A1,
    TASK_A2,
    TASK_A3,
    TASK_A4,
    TASK_A5,
    TASK_A6,
    TASK_A7,
    TASK_A8,
    TASK_A9,
    TASK_AA,
    TASK_AB,
    TASK_AC,
    TASK_AD,
    TASK_AE,
    TASK_AF,
    TASK_B0,
    TASK_B1,
    TASK_B2,
    TASK_B3,
    TASK_B4,
    TASK_B5,
    TASK_B6,
    TASK_B7,
    TASK_B8,
    TASK_B9,
    TASK_BA,
    TASK_BB,
    TASK_BC,
    TASK_BD,
    TASK_BE,
    TASK_BF,
    TASK_C0,
    TASK_C1,
    TASK_C2,
    TASK_C3,
    TASK_C4,
    TASK_C5,
    TASK_C6,
    TASK_C7,
    TASK_C8,
    TASK_C9,
    TASK_CA,
    TASK_CB,
    TASK_COUNT
};

/* The done bit of task `id` (enum TaskId) in gTaskDoneBits. */
#define TASK_IS_DONE(id) (gTaskDoneBits[(id) >> 3] & (1 << ((id) & 7)))

extern u8 gStartedFromListSelection;
extern u8 D_800D2E41;
extern u8 D_800D2E42;
extern u8 gAutoSavePending;
extern u8 gAutoSaveDisabled;
extern u8 D_800D2E45;
extern s32 gCurrentTaskId;
extern u8 *gTaskDoneBits; // 0x1B-byte bit array of per-id flags (saved with the game)
extern s32 D_800D2E50[4];
extern u8 gSeenTextBits[9]; // bit array of seen text ids (saved with the game); [8] also holds flags
extern u8 gSeenTextChanged;
extern u8 gTaskStates[TASK_COUNT]; // one state byte per resource id
extern u8 gLevelTaskCount;
extern u16 *gLevelTaskIds;
extern IdRecordList gTaskWorkingSet;
extern s32 gLevelTasksDirty;
extern Struct_80087410 D_80087410;
void script_loadLevelTasks(s32 unused, s32 reload);
void *script_getTaskBss(s32 id);
IdRecord *script_getTask(s32 id, s32 reload);
IdRecord *script_findTask(s16 id);
void script_freeTask(IdRecord *node);
void script_insertTask(IdRecord *node);
IdRecord *script_loadTask(s16 id);
IdRecord *script_allocTaskBss(IdRecord *node);
void script_purgeTasks(s32 unloadAll);
void script_runTasks(s32 mode);
s32 script_query(s32 count, s32 cmdWord, s32 arg, ...);
s32 script_command(s32 count, s32 cmdWord, s32 arg, ...);
void script_reallocTaskDoneBits(void);
void script_updateDiveLock(void);
s32 script_canAutoSave(void);
void script_autoSave(void);
s32 func_1509C414(s32 index);
extern s32 gScriptCmdBuffer[16];

/* game/Script/CutsceneCmd/cutscenecmd.c */
s32 script_cutsceneCommand(s32 cutscene, s32 opcode, ScriptCmd *cmd);
s32 script_cutsceneQuery(s32 cutscene, s32 opcode, s32 cmd);
void script_setAnchorAtObject(s32 ref, s32 alt);

/*
 * The opcodes of the script commands of class 1 (command word 0x1000 | cutscene; script_cutsceneCommand). With
 * 6 words (8 for opcode 3) the arguments also give an anchor position and a 16.16 angle; with 3 words a[0] is an
 * object (0x2nnn) to anchor at, or the level.
 */
enum CutsceneCmd {
    CUTSCENE_CMD_START = 1,               // cutscene_start when none is playing; returns 1 if it starts
    CUTSCENE_CMD_CHAIN = 2,               // plays the cutscene after this one (gNextCutscene) and sets gCutsceneChained (a skip runs on)
    CUTSCENE_CMD_START_WITH_CALLBACK = 3, // as 1, with gCutsceneCallback = a[0] and its argument a[1]
    CUTSCENE_CMD_START_GENERIC = 4,       // as 1, in LEVEL_GENERIC_CUTSCENES
#if VERSION >= VERSION_US
    CUTSCENE_CMD_CHAIN_GENERIC = 5,       // as 2, in LEVEL_GENERIC_CUTSCENES, but leaves gCutsceneChained alone
    CUTSCENE_CMD_SET_NO_SKIP = 6          // gCutsceneNoSkip = 1: the running cutscene cannot be skipped (not in debug)
#else
    CUTSCENE_CMD_CHAIN_GENERIC = 5        // as 2, in LEVEL_GENERIC_CUTSCENES, but leaves gCutsceneChained alone
#endif
};

/* The opcodes of the script queries of class 1 (script_cutsceneQuery). Query 6 has the same body as query 3, and
 * nothing tells why there are two, so it stays a number. */
enum CutsceneQuery {
    CUTSCENE_QUERY_IS_CHAIN_DONE = 1,    // 0 while the chain that cutscene id started (gLastCutscene) plays or is pending
    CUTSCENE_QUERY_IS_CHAIN_PLAYING = 2, // a cutscene plays and id started its chain (gLastCutscene)
    CUTSCENE_QUERY_IS_PLAYING = 3,       // cutscene id itself plays (gCutsceneIds[0])
    CUTSCENE_QUERY_NONE_PLAYING = 4,     // no cutscene plays (id is ignored; between chained cutscenes counts as none)
    CUTSCENE_QUERY_WAS_SKIPPED = 5       // gCutsceneSkipped
};

/* The resource manifest gTaskManifest (game/Script/CmdTables/cmdtables.c). Its dependency lists and names
 * (.rodata 0x242F30) stay data extracted from the ROM: the names are game text, which stays out of the
 * repository. */
/* One 0x14-byte record per resource/task; gTaskManifest holds RESOURCE_COUNT of them. */
typedef struct ResourceDescriptor {
    /* 0x00 */ const char *name;                 // NULL for unused slots
    /* 0x04 */ s32 packedId;                     // low 29 bits: id - 1
    /* 0x08 */ u16 levelId;
    /* 0x0A */ u16 packedSpawnPoint;             // low 12 bits: spawn point
    /* 0x0C */ const u16 *dependencies;          // resource indices, RESOURCE_LIST_END-terminated
    /* 0x10 */ const u16 *relatedDependencies;   // resource indices, RESOURCE_LIST_END-terminated
} ResourceDescriptor; // size = 0x14

#define RESOURCE_COUNT TASK_COUNT /* 204 (debug 202: enum TaskId) */
#define RESOURCE_LIST_END 0xFFFF

extern ResourceDescriptor gTaskManifest[RESOURCE_COUNT];

/* game/Script/CmdTables/cmdtables.c: the script command handlers by class (bits 12-15 of the command word, minus one): start,
 * end, query and command. Declared without a prototype: the handlers take different parameter types. */
extern s32 (*gScriptStartHandlers[15])();
extern s32 (*gScriptEndHandlers[15])();
extern s32 (*gScriptQueryHandlers[15])();
extern s32 (*gScriptCommandHandlers[15])();

/* game/Script/TaskTable/tasktable.c */
const char *script_getTaskName(s32 index);
u16 script_getTaskLevel(s32 index);
s32 script_getTaskSpawnPoint(s32 index);
s32 script_getTaskPackedId(s32 index);
s32 script_findTaskIndex(s32 id);
#if VERSION == VERSION_DEBUG
s32 func_debug_1509C2DC(s32 id); /* debug only: the same search as script_findTaskIndex (debug_drawTaskMenu calls it) */
#endif
s32 script_countTasks(void);
s32 script_areTaskDepsDone(s32 index);
void func_1509CC94(s32 index);
void script_markTaskDepsDone(s32 index);
#if VERSION >= VERSION_US
s32 script_markRelatedTasksDone(s32 index);
#else
void script_markRelatedTasksDone(s32 index);
#endif
void script_propagateTasksDone(s32 index);
void script_markTasksDone(const u16 *list, void (*callback)(s32));
s32 script_loadResourceTable(s32 category, s32 *countOut);
void script_freeResourceTable(void);
s32 script_areResourceDepsLoaded(s32 category, s32 index, s32 *firstDepOut, s32 *startScoreOut);

/* game/Script/EffectCmd/effectcmd.c */
s32 script_startEffect(s32 cmdId, ScriptCmd *cmd);
s32 script_endEffect(s32 cmdId, ScriptCmd *cmd);
s32 script_effectCommand(s32 cmdId, s32 phase, ScriptCmd *cmd);
s32 script_effectQuery(s32 cmdId, s32 phase, s32 cmd);

/* game/Script/SwarmCmd/swarmcmd.c */
s32 script_alwaysTrue0(s32 arg0);
s32 script_alwaysTrue1(s32 arg0);
s32 script_alwaysTrue2(s32 arg0);
s32 script_alwaysTrue13(s32 arg0);
s32 script_spawnSwarm(s32 arg0, SwarmSpawnCmd *cmd);
s32 script_destroySwarm(s32 tag, ScriptCmd *cmd);
s32 script_swarmCommand(s32 tag, s32 opcode, SwarmTargetCmd *cmd);
s32 script_swarmQuery(s32 tag, s32 opcode, SwarmTargetCmd *cmd);

/* The opcodes of the script commands and queries of class 8 (command word 0x8000 | swarm tag). */
enum SwarmCmd {
    SWARM_CMD_FOLLOW_OBJECT = 0, // swarm_setTarget: follows the live position of the object
    SWARM_CMD_HEAD_FOR_POINT = 1 // swarm_setTargetPoint: heads for a fixed point
};

enum SwarmQuery {
    SWARM_QUERY_DISTANCE_TO_OBJECT = 0 // swarm_getDistanceToActor of the object
};

/* game/Script/MiscCmd/misccmd.c */
s32 script_initSpringValue(s32 cmdId, ScriptCmd *cmd);
s32 script_emptyMiscEnd(s32 cmdId, ScriptCmd *cmd);
s32 script_miscCommand(s32 cmdId, s32 opcode, ScriptCmd *cmd);
s32 script_miscQuery(s32 cmdId, s32 opcode, ScriptCmd *cmd);

/* The opcodes of the script commands of class 15 (script_miscCommand). Command 8 calls func_1508C194, which has
 * no name, so it stays a number. MP_ is for the functions of the multiplayer bots (game/Mp). */
enum MiscCmd {
    MISC_CMD_START_OPENING = 0,             // screen_startOpening(0)
    MISC_CMD_PRINT_SECONDS = 1,             // prints a[0] frames as seconds, rounded up; also sets gMatchFlags 0x80 (holds respawns that frame)
    MISC_CMD_SET_CLOCK_TIME = 2,            // gHudClockTime = a[0] (frames)
    MISC_CMD_SET_CLOCK_ENABLED = 3,         // hud_setClockEnabled(a[0])
    MISC_CMD_MP_LOAD_GAME = 4,              // mp_loadGame()
    MISC_CMD_MP_UPDATE_TARGET_LIST = 5,     // mp_updateTargetList()
    MISC_CMD_MP_UPDATE = 6,                 // mp_update()
    MISC_CMD_MP_PICK_TEAM_OPPONENTS = 7,    // mp_pickTeamOpponents()
    MISC_CMD_MP_AIM_BOT = 9,                // mp_aimBot(a[0..3])
    MISC_CMD_MP_RESET_SLOTS = 10,           // mp_resetSlots()
    MISC_CMD_MP_UPDATE_PICKUPS = 11,        // mp_updatePickups()
    MISC_CMD_MP_RELEASE_SLOT = 12,          // mp_releaseSlot(a[0], a[1])
    MISC_CMD_MP_PICK_OPPONENT_BY_PATH = 13, // mp_pickOpponentByPath()
    MISC_CMD_MP_UPDATE_BOT_ATTACK = 14,     // mp_updateBotAttack(a[0])
    MISC_CMD_MP_TAKE_OVER_PLAYER = 15,      // mp_takeOverPlayer(a[0], a[1])
    MISC_CMD_MP_ADD_ZONE_AT_NODE = 16,      // mp_addZone at the position of path node a[0], with a[1]
    MISC_CMD_MP_INIT_RACERS = 17,           // mp_initRacers(a[0..2])
    MISC_CMD_MP_UPDATE_RACER = 18,          // mp_updateRacer(a[0], a[1], 0.1f)
    MISC_CMD_MP_SET_RACER_ROUTE = 19,       // mp_setRacerRoute(a[0], a[1])
    MISC_CMD_MP_SET_RACER_LATERAL = 20,     // mp_setRacerLateral(a[0], a[1])
    MISC_CMD_MP_BIND_RACER = 21,            // mp_bindRacer(a[0], a[1])
    MISC_CMD_MP_CROSS_FINISH_LINE = 22,     // mp_crossFinishLine(a[0], a[1])
    MISC_CMD_MP_CLEAR_TEAM_KILLS = 23,      // mp_clearTeamKills(a[0])
#if VERSION >= VERSION_US
    MISC_CMD_REMOVE_OBJECT = 24,            // actor_remove of object a[0] (debug does not have it)
#endif
    MISC_CMD_SPRING_TO,                     // 25 (debug 24): math_springTo of gScriptSpringValues[a[0]] toward a[1]; returns the value (all 16.16)
    MISC_CMD_SPRING_ANGLE_TO                // 26: as 25, with math_springAngleTo
};

/* The opcodes of the script queries of class 15 (script_miscQuery). These stay numbers: 8 (returns 0), 15 (an
 * unnamed bit of gMatchFlags) and 21 (19 in debug: the same body as MISC_QUERY_SPRING_VALUE). Debug has no object
 * queries 18 and 19. EU adds query 20, an actor count, and moves the spring-value query to 22. */
enum MiscQuery {
    MISC_QUERY_ROTATING_ZONE_ANGLE = 0,       // effect_getAngleAroundRotatingZonePivot(a[0], a[1])
    MISC_QUERY_DISTANCE_2D = 1,               // the distance from (a[0], a[1]) to (a[2], a[3])
    MISC_QUERY_MP_NEXT_HUMAN = 2,             // mp_nextHuman()
    MISC_QUERY_MP_NEXT_BOT = 3,               // mp_nextBot()
    MISC_QUERY_MP_UPDATE_LINE_OF_SIGHT = 4,   // mp_updateLineOfSight(a[0], a[1])
    MISC_QUERY_BOT_DIFFICULTY = 5,            // gBotDifficulty
    MISC_QUERY_MP_PICK_OPPONENT_IN_RANGE = 6, // mp_pickOpponentInRange(a[0])
    MISC_QUERY_MP_ITEM_RANGE = 7,             // mp_getItemRange(a[0]): the range of the item or context a[0]
    MISC_QUERY_MP_RACER_LATERAL = 9,          // mp_getRacerLateral(a[0])
    MISC_QUERY_MP_RACER_DISTANCE = 10,        // mp_getRacerDistance(a[0])
    MISC_QUERY_MP_RACER_SPEED = 11,           // mp_getRacerSpeed(a[0])
    MISC_QUERY_MP_RACER_LAP = 12,             // mp_getRacerLap(a[0])
    MISC_QUERY_MP_FIND_RACER_BY_RANK = 13,    // mp_findRacerByRank(a[0], a[1])
    MISC_QUERY_MP_IS_FLY_THROUGH_ENDING = 14, // mp_isFlyThroughEnding()
    MISC_QUERY_SETTING = 16,                  // gSettings[a[0]]
    MISC_QUERY_MP_TEAM_KILLS = 17,            // mp_getTeamKills(a[0])
#if VERSION >= VERSION_US
    MISC_QUERY_OBJECT_XZ = 18,                // (xpos << 16) | (zpos & 0xFFFF) of object a[0], 0 when it is missing
    MISC_QUERY_OBJECT_Y = 19,                 // (s16)ypos of object a[0], 0 when it is missing
#endif
#if VERSION == VERSION_EU
    MISC_QUERY_CHARACTER_COUNT = 20,          // the number of actors whose character type is a[0]
    MISC_QUERY_SPRING_VALUE = 22              // gScriptSpringValues[a[0]] (16.16), the value that commands 25 and 26 move
#elif VERSION >= VERSION_US
    MISC_QUERY_SPRING_VALUE = 20              // gScriptSpringValues[a[0]] (16.16), the value that commands 25 and 26 move
#else
    MISC_QUERY_SPRING_VALUE = 18              // gScriptSpringValues[a[0]] (16.16), the value that commands 25 and 26 move
#endif
};

/* game/Script/MusicCmd/musiccmd.c */
s32 script_streamCommand(s32 track, s32 opcode, ScriptCmd *cmd);
s32 script_streamQuery(s32 track, s32 opcode, ScriptCmd *cmd);
s32 script_musicCommand(s32 tune, u32 opcode, ScriptCmd *cmd);
s32 script_musicQuery(s32 tune, s32 opcode, ScriptCmd *cmd);

/* The opcodes of the script commands and queries of class 6 (command word 0x6000 | track; the streamed MP3). */
enum StreamCmd {
    STREAM_CMD_START = 0,      // mp3_startTrack(track, volume a[0] or 0x7FFF)
    STREAM_CMD_SET_VOLUME = 1, // mp3_setVolume(a[0], ramp a[1] or 0); a ramp to 0 stops the stream
    STREAM_CMD_STOP = 2        // mp3_stop()
};

enum StreamQuery {
    STREAM_QUERY_IS_PLAYING = 3 // mp3_getPlayState() == 1 (running)
};

/* The opcodes of the script commands and queries of class 10 (command word 0xA000 | tune). */
enum MusicCmd {
    MUSIC_CMD_PLAY = 0,                // music_playTune(tune, replacing a[0], transition a[1])
    MUSIC_CMD_STOP = 1,                // music_stopTune(tune, transition a[0])
    MUSIC_CMD_SET_FADE = 2,            // music_setFade(tune, a[0], 0): fades at the default rate
    MUSIC_CMD_FADE_CHANNEL_VOLUME = 3, // music_fadeChannelVolume(tune, percent a[0], mask a[1], frames a[2] or 60)
    MUSIC_CMD_JUMP_TO_MARKER = 4,      // music_jumpToMarker(tune, marker a[0], waitMask a[1], sync tune a[2] or tune)
    MUSIC_CMD_SET_FADE_NOW = 5,        // music_setFade(tune, a[0], 1): sets the volume at once
    MUSIC_CMD_PAUSE = 6                // music_pauseTune(tune, a[0] or 1): 0 resumes
};

enum MusicQuery {
    MUSIC_QUERY_IS_ACTIVE = 7, // music_isTuneActive(tune)
    MUSIC_QUERY_MARKERS = 8    // music_getMarkers(tune): the marker bits raised this frame
};

/* game/Script/ObjectCmd/objectcmd.c */
s32 script_worldObjectCommand(s32 objId, s32 opcode, s32 *cmd);
s32 script_worldObjectQuery(s32 objId, s32 opcode, s32 *cmd);
s32 script_playSound(s32 sound, u32 *cmd);
s32 script_stopSound(s32 cmdId, u32 *cmd);
s32 script_actorSoundCommand(s32 cmdId, s32 opcode, u32 *cmd);
s32 script_soundQuery(s32 cmdId, s32 opcode, s32 cmd);
s32 script_playRandomActorSound(); /* (s32 first, s32 last, s32 unplayed, u32 volume, s32 path, s16 nearDistance, s32 farDistance); K&R definition, declared without a prototype */
void script_playRandomObjectSound(); /* (s32 first, s32 last, s32 volume, s32 objId, s16 nearDistance, s32 farDistance); K&R definition, declared without a prototype */
s32 script_playRandomZoneSound(s32 first, s32 last, s32 volume, s32 index, u32 nearDistance);
s32 script_playRandomSound(s32 first, s32 last, s32 volume);
void script_playActorSound(); /* (u16 sound, s32 volume, s32 path, s16 nearDistance, s32 farDistance, s32 force); K&R definition, declared without a prototype */
void script_stopActorSound(s32 path, s32 secondVoice);
s32 script_playPlainSound(s32 sound, s32 volume, s32 cents, s32 pan);
s32 script_playSoundAtActor(s32 sound, s32 path, s32 volume, s32 nearDistance, s32 farDistance);
void script_moveSoundToActor(s32 handle, s32 path, s32 cents, s32 nearDistance, s32 farDistance);
s32 script_emptyQuery12(s32 cmdId, s32 opcode, s32 cmd);
s32 script_trapCommand12(s32 cmdId, s32 opcode, s32 cmd);

/*
 * The opcodes of the script commands of class 3 (command word 0x3000 | WorldObject.unique_id;
 * script_worldObjectCommand). "Touch" means two things: SET_TOUCH_* and GET_TOUCH_* are the scratch words of
 * the field WorldObject.touch, IS_TOUCHED* is an actor in contact with the object (gfx_isObjectTouchedBy).
 * 0x7FFFFFFF in a coordinate argument keeps that coordinate.
 */
enum ObjectCmd {
    OBJECT_CMD_ACTIVATE = 0,                 // inactive = 0; with a moveProc also visible in views 0-3
    OBJECT_CMD_DEACTIVATE = 1,               // inactive = 1
    OBJECT_CMD_SET_POSITION = 2,             // x, y, z = a[0..2]
    OBJECT_CMD_SET_TOUCH_FLOAT = 3,          // touch.f.a/b/c = a[0..2] (16.16; 0x78000000 keeps one)
    OBJECT_CMD_SET_TOUCH_INT = 4,            // touch.i.a/b/c = a[0..2]
    OBJECT_CMD_SET_MOVE_DATA = 5,            // moveData.word = a[0]
    OBJECT_CMD_SET_TASK_STATE = 6,           // the TASK_FLAG_STATE bits of task_flag = a[0]
    OBJECT_CMD_SET_LOCKED = 7,               // a[0] != 0 sets, else clears, TASK_FLAG_LOCKED
    OBJECT_CMD_SET_MOVE_DATA_HI_TOUCH_A = 8, // moveData.half.hi = a[0], touch.i.a = a[1]
    OBJECT_CMD_SPAWN_SURFACE_IMPACT = 9,     // effect_spawnGroundImpactsUnder: one material impact on the object's own top surface
    OBJECT_CMD_SET_BEHAVIOR = 10,            // moveProc, onContact, contactNonPlayers from gObjectBehaviors[a[0]]
    OBJECT_CMD_FADE_VTX_COLOURS = 11,        // env_fadePropVtxColours(blend a[0], group a[1], unique_id)
    OBJECT_CMD_MOVE_TO_PATH_NODE = 12,       // x, z = path node a[0], y = its y + a[1] (no check that the node exists)
    OBJECT_CMD_SET_STATUS_BITS = 13,         // object_status = (object_status & ~a[1]) | a[0]
    OBJECT_CMD_SET_MOVE = 14,                // moveX, moveY, moveZ = a[0..2] (the translation per frame)
    OBJECT_CMD_SET_SPIN = 15,                // spinX, spinY, spinZ = a[0..2] (the rotation per frame, degrees)
    OBJECT_CMD_SET_ROTATION = 16,            // t, u, v = a[0..2] (degrees)
    OBJECT_CMD_SET_FADE_DISTANCE = 17,       // fadeDistance = a[0]
    OBJECT_CMD_SET_ALPHA = 18                // alpha = a[0]
};

/* The opcodes of the script queries of class 3 (script_worldObjectQuery). They continue the numbering of the
 * commands. Query 22 (object_status & 4) stays a number: the code does not show how it differs from 19. */
enum ObjectQuery {
    OBJECT_QUERY_IS_TOUCHED = 19,          // an actor touches the object this frame (object_status & 0x80)
    OBJECT_QUERY_IS_TOUCHED_BY_ACTOR = 20, // object a[0] touches it (a missing object answers for any actor)
    OBJECT_QUERY_IS_TOUCHED_BY_TYPE = 21,  // an actor of type a[0] (enum ActorType) touches it
    OBJECT_QUERY_GET_TOUCHING_ACTOR = 23,  // the slot of the touching actor | 0x2000 (0x2000 also when none)
    OBJECT_QUERY_GET_STATUS = 24,          // object_status
    OBJECT_QUERY_IS_TOUCH_C_EQUAL_A = 25,  // touch.i.c == touch.i.a
    OBJECT_QUERY_GET_MOVE_DATA = 26,       // moveData.word
    OBJECT_QUERY_GET_TASK_STATE = 27,      // task_flag & TASK_FLAG_STATE
    OBJECT_QUERY_IS_ACTIVE = 28,           // inactive == 0
    OBJECT_QUERY_GET_X = 29,               // x
    OBJECT_QUERY_GET_Y = 30,               // y
    OBJECT_QUERY_GET_Z = 31,               // z
    OBJECT_QUERY_GET_ROTATION_Z = 32,      // v (z rotation, degrees)
    OBJECT_QUERY_GET_TOUCH_INT = 33,       // touch.i.a/b/c by a[0] (0-2)
    OBJECT_QUERY_GET_TOUCH_FLOAT = 34,     // touch.f.a/b/c by a[0] (0-2), truncated, not 16.16
    OBJECT_QUERY_IS_LOCKED = 35            // task_flag & TASK_FLAG_LOCKED
};

/* The opcodes of the script commands of class 7 (script_actorSoundCommand). The command word is the value that
 * script_playSound returned ((handle << 16) | 0x7000); a[0] is the actor's spawn index. */
enum ActorSoundCmd {
    ACTOR_SOUND_CMD_STOP_SLOT1 = 0,   // sound_stopActorSound1 (soundHandle1)
    ACTOR_SOUND_CMD_STOP_SLOT2 = 1,   // sound_stopActorSound2 (soundHandle2)
    ACTOR_SOUND_CMD_MOVE_TO_ACTOR = 2 // script_moveSoundToActor(handle, a[0], cents a[1], near a[2], far a[3])
};

/* game/Script/TaskCmd/taskcmd.c */
s32 script_taskCommand(s32 id, s32 opcode, ScriptCmd *cmd);
s32 script_taskQuery(s32 id, s32 opcode, ScriptCmd *cmd);

/* The opcodes of the script commands of class 5 (command word 0x5000 | task id; script_taskCommand). The done
 * bit of a task is its bit of gTaskDoneBits. Command 21 stays a number: func_151E4DC4 has no name. */
enum TaskCmd {
    TASK_CMD_SET_DONE = 1,              // sets the done bit (autosave), then as 3; does nothing, and clears the
                                        // flag, while D_80087410.unk1 is set
    TASK_CMD_CLEAR_DONE = 2,            // byte &= 7 & bit, as the game does: bit 0-2 clears the other 7 tasks, 3-7 the whole byte
    TASK_CMD_FINISH = 3,                // TASK_FINISHED; script_exitTask when it is the calling task
    TASK_CMD_RERUN_INIT = 4,            // TASK_INIT_PENDING: script_runTasks runs TASK_ENTRY_INIT again
    TASK_CMD_CLEAR_BSS = 5,             // zeroes the task's BSS
    TASK_CMD_LOAD = 6,                  // script_getTask(id, 0): loads and starts it unless it is done
    TASK_CMD_CHANGE_LEVEL = 7,          // game_requestLevelChange to level a[0], spawn point a[1]
    TASK_CMD_WARP_PLAYER = 8,           // player_startWarp of player 0 to level a[0], spawn point a[1]
    TASK_CMD_SET_SEEN_TEXT_BIT = 9,     // a[0] != 0 sets, else clears (same &= 7 & bit form), bit a[1] of gSeenTextBits
    TASK_CMD_END_MATCH = 10,            // save_endMatch(a[0])
    TASK_CMD_SET_DONE_END_MATCH = 11,   // sets the done bit, TASK_FINISHED, save_endMatch(0), script_exitTask
    TASK_CMD_TIMER_LAP = 12,            // gTaskTimerLap = osGetCount(); a[0] < 0 also restarts gTaskTimerStart
    TASK_CMD_SKIP_LEVEL_OPENING = 13,   // gLevelOpeningMode = 1: game_loadLevel starts no level opening
    TASK_CMD_SET_CODE_FLAGS = 14,       // D_800E9D00 |= a[0] (the code flags of hud_updateCodeEntry)
    TASK_CMD_DISABLE_SPAWN = 15,        // clears bit a[0] of gTeam0SpawnMask (a[1] == 0) or gTeam1SpawnMask
    TASK_CMD_ENABLE_SPAWN = 16,         // sets bit a[0] of gTeam0SpawnMask (a[1] == 0) or gTeam1SpawnMask
    TASK_CMD_CUT_TO_BLACK = 17,         // view 0 goes black at once (screen_startViewFade, duration 0)
    TASK_CMD_FADE_VIEWS = 18,           // screen_startViewFade(r, g, b, duration, toColor = a[0..4]) of every view
    TASK_CMD_SET_CHECKPOINT = 19,       // gCheckpointLevel = gNextLevel = a[0], gCheckpointSpawn = a[1]
    TASK_CMD_START_CREDITS = 20,        // save_startCredits()
#if VERSION >= VERSION_US
    TASK_CMD_SET_AUTOSAVE_DISABLED = 23, // gAutoSaveDisabled = a[0] != 0 (debug does not have it)
#endif
    TASK_CMD_PRINT_NUMBER = 22          // text_print("%d", a[0])
};

/* The opcodes of the script queries of class 5 (script_taskQuery); the numbers in the comments are US's (debug's are 1
 * lower). Character value 10 (query 29) is a partner: save_addPartnerPlayers is its only writer. */
enum TaskQuery {
#if VERSION >= VERSION_US
    TASK_QUERY_IS_DONE = 26,               // the done bit of task id
#else
    TASK_QUERY_IS_DONE = 25,               // debug: every query is 1 lower
#endif
    TASK_QUERY_LOAD_SECTION,               // 27: LoadSection of the loaded task (not checked)
    TASK_QUERY_LEVEL,                      // 28: level
    TASK_QUERY_REMAINING_PLAYER_MASK,      // 29: a bit per player j < gPlayerCount whose gDefaultCharacters[j] is not 10 (a partner), less gEliminatedPlayers
    TASK_QUERY_PLAYER_TEAM,                // 30: save_getTeam(a[0])
    TASK_QUERY_PREV_LEVEL,                 // 31: gPrevLevel
    TASK_QUERY_CHECKPOINT_LEVEL,           // 32: gCheckpointLevel
    TASK_QUERY_CHECKPOINT_SPAWN,           // 33: gCheckpointSpawn
    TASK_QUERY_WEIGHTED_RANDOM,            // 34: a random index below a[0], weighted by a[1..a[0]]
    TASK_QUERY_HUMAN_COUNT,                // 35: gHumanCount
    TASK_QUERY_TEAM_SIZE,                  // 36: gTeamSize
    TASK_QUERY_MATCH_FLAG_BIT_4,           // 37: gMatchFlags & 0x10
    TASK_QUERY_PLAYER_COUNT,               // 38: gPlayerCount
    TASK_QUERY_BUTTONS_PRESSED,            // 39: gMenuButtonsPressed[a[0]]
    TASK_QUERY_BUTTONS_HELD,               // 40: gMenuPads[a[0]].button
    TASK_QUERY_IS_DEMO_PLAYBACK,           // 41: gFrontEndState == 2 (the demo plays: os_playDemoInput)
    TASK_QUERY_CODE_FLAGS,                 // 42: a[0] & D_800E9D00 (command 14)
    TASK_QUERY_RUNS_IN_ALL_SECTIONS,       // 43: the loaded task lacks SUSPEND_BETWEEN_SECTIONS; 0 when not loaded
    TASK_QUERY_IS_FADED_OUT,               // 44: screen_isViewFadedOut(view a[0] with 3 words, else 0)
    TASK_QUERY_STARTED_FROM_LIST           // 45: gStartedFromListSelection
};

/* game/Script/TimerCmd/timercmd.c */
void script_resetTimers(void);
void script_updateTimers(void);
s32 script_startTimer(s32 timer, ScriptCmd *cmd);
s32 script_timerCommand(s32 timer, s32 opcode, ScriptCmd *cmd);
s32 script_timerQuery(s32 timer, s32 opcode, s32 cmd);

/* The opcodes of the script commands and queries of class 11 (command word 0xB000 | timer). The start handler
 * script_startTimer claims a timer stopped; TIMER_CMD_RUN starts its count. */
enum TimerCmd {
    TIMER_CMD_RUN = 0,      // running = 1 (script_updateTimers counts it)
    TIMER_CMD_STOP = 1,     // running = 0
    TIMER_CMD_SET_COUNT = 2 // count = a[0]
};

enum TimerQuery {
    TIMER_QUERY_COUNT = 3 // count
};

/* game/Script/ZoneCmd/zonecmd.c */
s32 script_zoneCommand(s32 zone, u32 opcode, ScriptCmd *cmd);
s32 script_zoneQuery(s32 zone, s32 opcode, ScriptCmd *cmd);

/* The opcodes of the script commands of class 4 (command word 0x4000 | zone index; script_zoneCommand). */
enum ZoneCmd {
    ZONE_CMD_ENABLE = 0,         // zone_setDisabled(0)
    ZONE_CMD_DISABLE = 1,        // zone_setDisabled(1): also clears its bit in gActorZoneBits
    ZONE_CMD_SET_DATA1 = 2,      // zone_setData1(a[0], a[1]): data1, subTypeData (-1 keeps), data2 = 0
    ZONE_CMD_SET_POSITION = 3,   // zone_setPosition(a[0..2])
    ZONE_CMD_SET_PARAMS = 4,     // zone_setParams(mask a[0], a[1..4]): 1 subTypeData, 2 data1, 4 data2, 8 data3
    ZONE_CMD_SET_SIGHT_BEAMS = 5 // the sight beams of this zone: a[0] != 0 on, 0 off, 999 break (sight_sendBeamCommand)
};

/* The opcodes of the script queries of class 4 (script_zoneQuery). They continue the numbering of the commands.
 * An id argument is an object (0x2nnn) or a camera (0x9nnn). Queries 8 and 9 read the cutscene state with data2,
 * which a ZONE_TYPE_CUTSCENE zone counts up when it starts its cutscene (zone_updateActor), so they answer whether the
 * zone's cutscene has played (8) or plays now (9). */
enum ZoneQuery {
    ZONE_QUERY_CONTAINS = 6,               // object or camera a[0] is inside the zone
    ZONE_QUERY_IS_DISABLED = 7,            // inactive
    ZONE_QUERY_CUTSCENE_DONE = 8,          // data2 != 0 and gCutsceneStates[0] == 0
    ZONE_QUERY_CUTSCENE_PLAYING = 9,       // data2 != 0 and gCutsceneStates[0] == 1
    ZONE_QUERY_GET_POSITION_XZ = 10,       // (x << 16) | (z & 0xFFFF)
    ZONE_QUERY_FIND_ACTOR_OF_TYPE = 11,    // listpos | 0x2000 of the first actor of type a[0] inside, 0 when none
#if VERSION >= VERSION_US
    ZONE_QUERY_FIND_ACTOR_ID_OF_TYPE = 12, // as 11, its unique_id (debug does not have it)
#endif
    ZONE_QUERY_IS_BEHIND_GATE,             // 13 (debug 12): object or camera a[0] is behind a ZONE_AREA_GATE zone
    ZONE_QUERY_GET_Y,                      // 14: y
    ZONE_QUERY_HAS_ACTOR,                  // 15: zone_findActorInZone finds an actor
    ZONE_QUERY_HAS_ACTOR_OR_CAMERA,        // 16: an actor or a player camera is inside (a[1] != 0: that camera also in zone a[0]; debug: any camera inside unless its player is pissing)
    ZONE_QUERY_GET_PARAM,                  // 17: subTypeData, data1, data2 or data3 by a[0] (0-3)
    ZONE_QUERY_GET_YAW                     // 18: yaw (degrees)
};

/* game/Script/ScriptInterp/scriptinterp.s */
extern s32 gScriptCmdWordCount;
extern s32 gScriptSavedSp;

#endif
