#ifndef CONKER_ACTOR_H
#define CONKER_ACTOR_H

#include <ultra64.h>
#include "structs.h"
#include "version.h"

/*
 * Subsystem "actor": prototypes of the non-static functions and declarations of the globals
 * that these files define, grouped by file in address order:
 *   game/Actor/ClearModelTables/clearmodeltables.c
 *   game/Actor/ClearActors/clearactors.c
 *   game/Actor/DefaultSize/defaultsize.c
 *   game/Actor/ObjectUpdate/objectupdate.c
 *   game/Actor/Movement/movement.c
 *   game/Actor/ActorMotion/actormotion.c
 *   game/Actor/ActorActions/actoractions.c
 *   game/Actor/MovementHit/movementhit.c
 *   game/Actor/ObjectSize/objectsize.c
 *   game/Actor/KillRespawn/killrespawn.c
 *   game/Actor/HoverUpdates/hoverupdates.c
 *   game/Effects/Greyscale/greyscale.s
 *   game/Actor/Follower/follower.c
 *   game/Actor/SpinDown/spindown.c
 */


// 3-byte entries of D_80099140
typedef struct {
    s8 unk0;
    s8 unk1;
    s8 unk2;
} Struct80099140;

/* The two owner animations (Actor.animseq) a flamethrower flame stays alive in (FlamethrowerController.aliveState). */
typedef struct {
    s32 anims[2];
} FlameAliveAnims;

/* Hit-handler argument of func_1506AB7C / func_1506ABC4 (gActorHitHandlers[0xB] / [0xE]; the same layout as
   actoractions.c's ThrowPacket; game/Particle/SprayObjects/sprayobjects.c sends one too). */
typedef struct {
    /* 0x00 */ Actor *source; // the thrower (actor_throwGrenade) or the spray object's owner (sprayobjects.c)
    /* 0x04 */ Vec3f pos;     // where the blast happens
#if VERSION >= VERSION_US
    /* 0x10 */ s32 unk10;
#endif
} ImpactBlastArgs;

/* game/Actor/ClearModelTables/clearmodeltables.c */
void actor_clearModelTables(void);

/* game/Actor/ClearActors/clearactors.c */
void actor_clearAll(void);

/* game/Actor/DefaultSize/defaultsize.c */
void actor_setDefaultSizes(void);

/* game/Actor/ObjectUpdate/objectupdate.c */
Gfx *actor_drawPass(Gfx *gdl, s32 mode, s16 player);
void actor_updateObject(Actor *actor, s32 index);
void actor_updateObjects(void);
void actor_updateBlobShadows(void);
void actor_resetBonePool(void);
s32 actor_getSpriteTexture(s32 index);
Gfx *actor_drawSprite(Gfx *gdl, s32 index);
void actor_scrollSpriteTexture(s32 index);
void actor_selectLod(s32 index, s16 player, s32 mode);
Gfx *actor_drawModel(Gfx *gdl, s32 index, s32 player, s32 mode, s32 wrap);
void actor_getDrawColours(Actor *actor, s32 player, s32 alpha, s32 *colour, s32 *primR, s32 *primG, s32 *primB, s32 *envR,
                   s32 *envG, s32 *envB, s32 *fogR, s32 *fogG, s32 *fogB, s32 *fogA);
Gfx *actor_emitModel(Gfx *gdl, s32 index, s32 player, void *model, s32 alpha, s32 *colour, s32 mode, s32 wrap);
void func_1502D54C(s32 index, s32 *colour);
/* (Actor *obj, s32 *colour, s32 player); declared without a prototype: game/Attach/Attachment/attachment.c passes 4 arguments */
void actor_getFogAlpha();
void actor_loadAnimFrames(AnimInstance *anim, Actor *actor, u8 *buf);
s32 actor_getBoneMatrixCount(s32 id);
void actor_computeBones(MtxF mtx, s32 index);
void actor_buildRootMatrix(s32 index, s32 rootOnly);
void actor_flushBoneMatrices(void);
void actor_updateCulling(s32 index);
void func_1502E9FC(Actor *actor, s32 dist);
void actor_startFogPulse(Actor *actor, s32 r, s32 g, s32 b, s32 a, s32 rate);
void actor_fadeFogPulse(Actor *actor);
void actor_startFogFadeOut(Actor *actor, s32 rate);
void actor_startFogFadeIn(Actor *actor, s32 rate);
void actor_flashFog(Actor *actor, s32 r, s32 g, s32 b, s32 a, s32 instant, s32 rate);
void actor_updateFog(Actor *actor);
/* (Actor *obj, s32 *r, s32 *g, s32 *b, s32 *a); declared without a prototype: game/Effects/HoltenRope/holtenrope.c passes a u32 *a */
void actor_getFogColour();
s32 actor_getEyeTarget(s32 index, s32 slot);
void actor_updateEyes(s32 index);
Gfx *actor_bindSwapTextures(Gfx *gdl, s32 index);
void actor_followParent(s32 index);
void actor_carryStandingObjects(void);
void actor_movePointWithPlatform(Actor *platform, f32 *x, f32 *y, f32 *z, s32 tri);
void actor_savePrevBones(Actor *actor);
Gfx *actor_setTextureScroll(Gfx *gdl, s32 index);
void actor_applyForcedLod(Actor *actor);
void actor_refreshModelUnload(Actor *actor);
extern Gfx gObjectPassBeginDL[]; // opens a pass: modelview matrix gIdentityMtx, lit smooth shading
extern Gfx gObjectPassEndDL[]; // closes a pass: clears the lighting modes and the prim/env colours
extern u8 dc_glbl_CharNum;
extern u16 gBoneMatricesUsed; // bone matrices used this frame
extern u16 gBonePoolSize; // bone-matrix pool size, in 0x40-byte matrices
/* The bone-matrix pool of each frame buffer. Bones are built in it as MtxF; actor_flushBoneMatrices converts them in
   place to Mtx for drawing. The cursors move in bytes. */
extern u8 *gBonePools[2];
extern u8 *gBonePoolCursor; // bone-matrix pool cursor
extern u8 *gBonePoolStart; // bone-matrix pool start
extern u8 gBoneMatricesFlushed;

/* game/Actor/Movement/movement.c */
void actor_updateAll(void);
void actor_hideTanksInSniperView(void);
s32 actor_resolveAttachId(s32 id, s32 *index);
void actor_updateAttachedObject(Actor *obj, s32 force, s32 release);
f32 actor_updateSwim(Actor *obj, f32 surfaceDelta);
void func_1504BA38(Actor *obj);
void actor_dropLiftedObject(Actor *obj);
void actor_applyTaskAttrib(Actor *obj);
void actor_tickTimers(Actor *obj);
void actor_updatePissed(Actor *obj, u16 *moveAngle, f32 *moveSpeed, s8 *arg3);
s32 actor_updateIdleAnim(void);
s32 actor_getDuckWalkAnim(void);
void actor_updateWalkAnim(Actor *obj, s32 pushAnim, f32 moveSpeed);
void actor_updateButtonTimers(Actor *obj);
s32 actor_interleaveUpdate(Actor *obj);
void actor_stepAimPitch(Actor *obj, s8 target, u8 mode);
void func_1504CA60(Actor *actor);
void actor_updatePlayer(Actor *actor);
void actor_tiltToGround(Actor *actor);
void actor_updateSlopeTilt(Actor *actor, f32 x, f32 z, u16 facing);
f32 actor_slopeToAngles(Actor *actor, f32 slopeX, f32 slopeZ, f32 *pitch, f32 limit);
void func_15052260(Actor *actor);
void actor_leaveWater(Actor *actor);
void func_15052458(Actor *unused);
void actor_removeIfDead(Actor *actor);
void func_15052490(Actor *actor, u16 angle, f32 amount, f32 scale);
void func_1505250C(Actor *actor, s32 unused);
void actor_updateCommon(Actor *obj);
void actor_leanIntoTurn(Actor *obj, s16 prevAngle);
void actor_updatePathFollower(Actor *obj);
void func_15052EF0(Actor *obj);
Actor *actor_setIntelWalk(s32 index, s32 walk);
/* void actor_seatRider(Actor *, f32 height, ...) is declared in the files that call it:
   game/Effects/TintedObject/tintedobject.c was compiled with an s32 return. */
void actor_startRiderJump(Actor *mount, f32 yVelocity, f32 gravity, s32 mountWalk, s32 mtxIndex);
s32 actor_handleDeath(Actor *obj);
s32 actor_checkDeath(Actor *obj);
void actor_fadeOutAndRemove(Actor *obj);
void actor_keepForDeathEffect(Actor *obj);
void actor_updateDeathEffect(Actor *obj);
void actor_updateFadingOut(Actor *obj);
void actor_stepScale(Actor *obj);
void func_15053894(Actor *obj);
void actor_updateProjectile(Actor *obj);
void actor_updateInert(Actor *obj);
void actor_triggerOwnerWhenStoodOn(Actor *obj);
void actor_removeAtAnimEnd(Actor *obj);
void actor_removeWeaponProp(Actor *obj, Actor *other);
void actor_updateWeaponProp(Actor *obj);
void actor_updateCharacterSpecials(Actor *obj);
void actor_stickToTarget(Actor *obj, Actor *target, s32 hitIndex);
void actor_updateAnimProjectile(Actor *obj);
void actor_playImpactSound(s32 arg0, f32 x, f32 y, f32 z, s32 arg4);
void actor_freezeUntilRemoval(Actor *obj, s32 duration);
void actor_updateFrozenRemoval(Actor *obj);
void actor_updateSinkAway(Actor *obj);
void actor_startOverEdge(Actor *obj);
void actor_updateOverEdge(Actor *obj);
extern s32 D_80086000;
extern void (*gActorUpdateHandlers[])(Actor *); // per-type update handlers
extern s32 gActorClock;
extern f32 gPreCollisionX; // object position saved at the hit test (x, y, z)
extern f32 gPreCollisionY;
extern f32 gPreCollisionZ;
extern s32 gAttackHitMask;
extern s16 gActorStepPercent; // frame speed in percent
extern s32 gCollidedActors;
extern u8 gPushedActorIndex;
extern u8 gLiftableActorId;
extern u8 D_800CC26E;
extern f32 gHitAttackerX; // attacker position saved at the hit (x, z, y)
extern f32 gHitAttackerZ;
extern f32 gHitAttackerY;
extern u8 gFloorMaterialClass; // floor material class of the object being updated
extern u16 gPlayerMoveAngle;
extern s32 gCameraYawAngle;
extern OSContPad *gCurrentPad; // the current player's controller input
extern s32 gActorPressedButtons;
extern s32 gActorNewButtons;
extern s32 gActorHeldButtons;
extern s32 D_800CC294; // not referenced by any code
extern TexAnimState D_800CC298;
extern u8 gActionsPending;
extern u8 D_800CC2B1;
extern s16 gWaistTiltTarget;
extern f32 gWaistTiltDamping;
extern u8 gActorUpdateParity;
extern u16 gSavedFrameStep; // frame step of the actor being updated
extern s32 D_800CC2BC;
/* matching: second names for gCameraYawAngle and D_800CC2BC (aliases in undefined_syms.us.txt), used by the later functions of
 * game/Actor/Movement/movement.c: as separate symbols IDO neither shares their %hi nor reuses loads across them */
extern s32 D_800cc280;
extern s32 D_800cc2bc;
extern f32 gHitPointX;
extern f32 gHitPointY;
extern f32 gHitPointZ;
extern Actor movement_obj[26]; // the actors
extern s32 gActorFrameCount;
extern Actor *gCurrentActor; // the actor being updated
extern f32 gActorTimeStep; // frame time step
#if VERSION == VERSION_DEBUG
extern s32 debug_conker; // debug only; actor_updateAll clears it, and the movement_move dumper shows it by this name
#endif

/* game/Actor/ActorMotion/actormotion.c */
void actor_clampToZoneSet(Actor *actor, s32 zoneSetId);
void actor_clampToPathRange(Actor *actor);
void actor_followWaterLevel(Actor *actor);
void actor_moveToHost(Actor *actor);
s32 actor_isTargetInPathArea(Actor *actor, s32 targetIdx);
void actor_startTurnAnim(Actor *actor, u8 turn, u8 row);
void actor_updateChaseAi(Actor *actor);
void actor_playMoveAnim(Actor *actor, f32 idleRate);
void actor_updateStunned(Actor *actor, f32 decel);
void actor_updateFloorAndWalls(Actor *actor, f32 prevY);
void actor_setHoverGravity(Actor *actor, f32 maxY, f32 gravityAbove, f32 minY, f32 gravityBelow, f32 maxVelY, f32 minVelY);
void actor_floatOnWater(Actor *actor, f32 depth, f32 arg2);
void actor_updatePhysics(Actor *actor);
void actor_easePushVelocity(Actor *actor, u16 angle, f32 speed, f32 rate);
void actor_applyWaterCurrent(Actor *actor);
void actor_attachToHost(Actor *actor, s32 hostIdx);
void actor_checkGrab(Actor *actor);
u8 actor_turnFacing(Actor *actor, u8 turnRate, u16 targetAngle);
u8 actor_turnMoving(Actor *actor, u16 maxStep);
void actor_moveHorizontal(Actor *actor);
void actor_splitVelocity(u16 angle, f32 speed, f32 pitch, f32 *outX, f32 *outZ, f32 *outY);
void actor_stepVector2D(f32 targetX, f32 targetZ, f32 rate, f32 *x, f32 *z);
void actor_accelerate(f32 targetSpeed, Actor *actor, f32 accel, f32 decel, u8 turnDiff);
f32 actor_getStickDeflection(OSContPad *pad);
u16 actor_getDirectionAngle(f32 x, f32 z, s32 unused);
f32 actor_distanceXZ(Actor *a, Actor *b);
f32 actor_distance3D(Actor *a, Actor *b);
void actor_applyGravity(Actor *actor);
void actor_landPlayer(Actor *actor, f32 floorY);
void actor_landNonPlayer(Actor *actor, f32 floorY);
void actor_applyHit(Actor *attacker, Actor *victim, const HitReaction *base, const HitReaction *hit, u8 index, s32 victimSlot,
                   u8 damageMask);
s16 actor_getAttackAngle(Actor *attacker, Actor *victim);
const HitReaction *actor_getHitReactions(Actor *actor);
s32 actor_resolveHit(Actor *attacker, Actor *victim, const HitReaction *table, s32 index, s32 victimSlot, s32 hitMask,
                  s32 damageMask);
s32 actor_testAttack(Actor *attacker, s32 selfSlot);
s32 actor_hitScripted(Actor *victim, s32 flags, u16 angle, s32 sourceSlot);
/* losOrigin is a Vec3f * passed as an integer, as in the original: particle_runAttackPairAt passes (s32)&point twice,
 * and IDO keeps that integer in one temp only with an int parameter. */
s32 actor_runAttackAt(f32 x, f32 y, f32 z, s32 attackId, s32 sourceSlot, u16 angle, s32 losSkipSlot, s32 losOrigin);
void actor_startKnockback(Actor *actor, u8 entryIdx);
f32 actor_rotateOffset(f32 angleDeg, f32 a, f32 b, f32 scale, f32 *outZ);
void actor_pushOut(Actor *actor, Actor *other, f32 nx, f32 ny, f32 nz, f32 distSq, f32 minDist, s32 otherSlot);
void actor_pushOutCylinder(Actor *actor, Actor *other, f32 x, f32 y, f32 z, f32 ratio, f32 radius, s32 otherSlot,
                   f32 extraRadius, f32 extraHeight, f32 extraY, f32 offsetA, f32 offsetB);
void actor_resolveCollisions(Actor *actor, s32 selfIdx);
u8 actor_findTargetInCone(Actor *actor, u16 *outAngle, u8 pitch, u8 skipIdx, u8 halfCone);
s8 actor_findPlayerAhead(Actor *actor, s32 unused, u16 cone, f32 time);
#if VERSION == VERSION_DEBUG
u8 func_debug_1505E4D8(Actor *actor, u16 *outAngle);
#endif
f32 actor_getDistSqTo(Actor *actor, u8 otherIdx, u16 *outAngle, f32 *outDistSqXZ, f32 *outDy, s32 unused);
void actor_stopAnim(Actor *actor);
void actor_saveBlendAnim(AnimInstance *state);
void actor_startAnimState(Actor *actor, u16 *animEntry, AnimInstance *state, s32 arg3, s32 restart, s32 anim,
                   s32 bank, f32 speed, f32 blendFrames, f32 startFrame, f32 loopStart, s32 flag8000);
void actor_playAnim(Actor *actor, u16 anim, f32 speed, f32 blend, f32 startFrame, f32 loopStart, s32 flag8000);
u32 actor_findReaction(s32 kind, Actor *actor);
void actor_advanceReaction(s32 sourceIdx, Actor *actor);
Actor *actor_alloc(void);
Actor *actor_findByState(s32 state, s32 *outIdx);
Actor *actor_findOnPath(s32 pathIdx);
Actor *actor_findByPlayerNumber(s32 key);
Actor *actor_findByType(s32 id);
void actor_clearSlot(Actor *actor);
void actor_updatePlayerControls(Actor *actor, OSContPad *pad);
void actor_runPlayerAction(Actor *actor, s32 buttons, s32 pressed, f32 height, s32 nested);
void actor_playPlayerSound(s32 sound, Actor *actor, u16 rate, s32 volume, s32 minDist, s32 maxDist, s32 flags);
void actor_playSound(s32 sound, Actor *actor);
void actor_playUntrackedSound(s32 sound, Actor *actor);
void actor_playUntrackedSoundRate(s32 sound, Actor *actor, s32 rate);
void func_15060B70(s32 sound, void *actor);
s32 actor_addHealth(Actor *actor, s32 amount);
void actor_updateHeadPos(Actor *actor);
void actor_releaseCarried(Actor *actor);
void actor_remove(Actor *actor, s32 mode);
void actor_driftOnCurrent(Actor *actor, s32 pathIdx);
void actor_resetFade(Actor *actor);
void actor_fadeCommand(Actor *actor, u8 cmd, u8 value, u8 step, s32 player);
void actor_updateFade(Actor *actor);
s32 actor_getAlpha(Actor *actor, s32 player);
void actor_updateVisibility(void);
void actor_updateTypeAnims(void);
s32 actor_isVisible(Actor *actor);
void actor_releaseCarriedNonPlayers(Actor *actor, s32 mode);
void actor_onAnimChanged(Actor *actor);
void actor_swapSlots(Actor *a, Actor *b);
void actor_updateBodyRatios(Actor *actor);
void actor_setBodyRadius(Actor *actor, f32 radius);
void actor_setBodyHeight(Actor *actor, f32 height);
void actor_updateHitRatios(Actor *actor);
void actor_setScale(Actor *actor, f32 xzScale, f32 yScale);
void actor_scrollTypeTexture(s32 type, s32 tile, s32 ds, s32 dt, s32 set, s32 absolute);
void actor_rotateModelTexCoords(s32 type, s32 firstVtx, s32 count, s32 firstCoord, s32 angle, s32 set, s32 doubleSize);
void actor_scrollVertexTexCoords(Actor *actor, s32 group, s32 arg2, s32 wrapS, s32 wrapT, s32 count, s32 ds, s32 dt);
void actor_igniteTouching(Actor *actor);
void actor_respawnInPlace(Actor *actor, s32 type, s32 interaction_state, f32 scale);
extern const u16 gLongAnimFrameCounts[4];
extern const u16 D_80099428[2];
extern const s32 gEyeCodeFrames[3];

/* game/Actor/ActorActions/actoractions.c */
s16 actor_getAngleToLinked(Actor *actor);
void actor_equipContext9Weapon(Actor *actor);
void actor_unequipContext9Weapon(Actor *actor);
void actor_equipContext3BWeapon(Actor *actor);
void actor_castAimRay(Actor *actor, f32 maxDist);
void actor_markRayTargetSniped(Actor *actor);
void actor_runPending(void);
s32 actor_getWaistOffsetToLinked(Actor *actor);
s32 actor_turnWaist(Actor *actor, s32 buttons, s32 mask);
#if VERSION == VERSION_EU
void actor_throwGrenade(Actor *actor, s32 force);
#else
void actor_throwGrenade(Actor *actor);
#endif
Actor *actor_findLinked(Actor *actor, s32 id);
s32 actor_tryStartBAction(Actor *actor, u16 anim, u16 flags, s32 action, s32 buttons);
void actor_fireShot(Actor *actor, s32 kind);
u16 actor_pickRandomAnim(Actor *obj, u16 animA, u16 animB, u16 animC);
void actor_runInstContextAndBMove(Actor *actor, s32 buttons, f32 height, s32 noPlay, s32 lockB);
void actor_copyAnimPosition(s32 srcIndex, s32 dstIndex);
void actor_syncAnimToLinked(Actor *actor);
s32 actor_updateMoveAnim(Actor *actor, f32 vel, f32 arg2, s32 overrideAnim, f32 moveSpeed);
s32 actor_updateContextB(Actor *actor, s32 heldButtons, s32 pressedButtons, f32 height, s32 nested, s32 act, s32 isStunned,
                  s32 expired, s32 noPlay);

/* game/Actor/MovementHit/movementhit.c */
void actor_hitBurstDebris(Actor *obj, s32 arg);
void actor_hitAttachBloodDrip(Actor *obj, s32 arg);
void actor_hitShotImpact(Actor *obj, s32 arg);
void actor_hitMidpointImpact(Actor *obj, s32 arg);
void func_1506A79C(Actor *obj, s32 arg);
void func_1506A83C(Actor *obj, s32 arg);
void actor_hitSpawnFlash(Actor *obj, s32 arg);
void func_1506A968(Actor *obj, s32 arg);
void actor_hitSpawnTrails(Actor *obj, s32 arg);
void actor_hitSpawnFlamethrower(Actor *obj, FlameAliveAnims *arg);
void actor_hitBloodImpacts(Actor *obj, s32 arg);
void func_1506AB7C(Actor *obj, ImpactBlastArgs *arg);
void func_1506ABC4(Actor *obj, ImpactBlastArgs *arg);
void actor_hitSpawnRibbon(Actor *obj, s32 arg);
void actor_hitSpawnWaveTrail(Actor *obj, s32 arg);
/* The movement-hit handler slots of gActorHitHandlers (movementhit.c), named after their handlers. Debug has
   func_debug_1506A798 at slot 7 and no func_1506ABC4, so the slots after 6 are one higher in debug. */
enum ActorHitHandler {
    ACTOR_HIT_BURST_DEBRIS,
    ACTOR_HIT_BLOOD_DRIP,
    ACTOR_HIT_SHOT_IMPACT,
    ACTOR_HIT_MIDPOINT_IMPACT,
    ACTOR_HIT_1506A79C,
    ACTOR_HIT_1506A83C,
    ACTOR_HIT_FLASH,
#if VERSION == VERSION_DEBUG
    ACTOR_HIT_DEBUG_1506A798,
#endif
    ACTOR_HIT_1506A968,
    ACTOR_HIT_TRAILS,
    ACTOR_HIT_FLAMETHROWER,
    ACTOR_HIT_BLOOD_IMPACTS,
    ACTOR_HIT_1506AB7C,
    ACTOR_HIT_RIBBON,
    ACTOR_HIT_WAVE_TRAIL,
#if VERSION >= VERSION_US
    ACTOR_HIT_1506ABC4,
#endif
    ACTOR_HIT_COUNT
};
void actor_runHitHandler(Actor *obj, s32 type, void *arg);

/* game/Actor/ObjectSize/objectsize.c */
void actor_updateSizes(void);
void actor_computeSize(Actor *obj, s16 *outHeight, s16 *outWidth, s16 *outDepth);

/* game/Actor/KillRespawn/killrespawn.c */
void actor_startDeathCountdown(Actor *actor, s32 timer);
void actor_updatePlayerStates(void);
void actor_closeDeathIris(Actor *actor);
void actor_kill(Actor *actor, s32 cause);
void func_1507D158(s32 slot, s32 arg, s32 extra0, s32 extra1, s32 extra2);
void actor_respawn(Actor *actor);
void actor_finishDeath(s32 slot);
s32 actor_runDeathEffect(Actor *actor);
void func_1507DB34(void);
void func_1507DB3C(void);
void actor_breakIntoParts(Actor *actor, s32 kind);
void func_1507DB64(void);
Gfx *actor_drawEliminatedSquare(Gfx *gfx, s32 player);
void actor_applyHeadShot(Actor *actor);
void actor_applyPartHit(Actor *actor, s32 part);
void actor_startSpawnCutscene(s32 resource, s32 arg1);
s32 actor_resumeAtCheckpoint(s32 *arg0);
void actor_getTrackPoint(Actor *actor, f32 *x, f32 *y, f32 *z);
extern u16 gEliminatedPlayers;
extern u16 gTakeoverPlayers;
extern u8 gEliminatedSquareSizes[4]; // per player: half-size of the square, minus 4
extern u8 gRespawnPending;
extern u8 gLastDeathKind;

/* game/Actor/HoverUpdates/hoverupdates.c */
void actor_updateWhirlpool(Actor *actor);
void func_150B12FC(Actor *actor);
void actor_updateFlyer(Actor *actor);
void func_150B17DC(Actor *actor);
void func_150B19E0(Actor *actor);

/* game/Effects/Greyscale/greyscale.s: rearranges the 64-bit words from start up to end */
void colourfb_toGreyscale(void *start, void *end);

/* game/Actor/Follower/follower.c */
void actor_updateFollower(Actor *self);

/* game/Actor/SpinDown/spindown.c */
void actor_updateSpinDown(Actor *arg0);

#if VERSION == VERSION_DEBUG
/* debug_1508DC90 (only debug has this object) */
void func_debug_1508DDEC(s32 index, s16 x, s16 y, s16 z);
#endif

#endif
