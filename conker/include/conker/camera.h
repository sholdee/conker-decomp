#ifndef CONKER_CAMERA_H
#define CONKER_CAMERA_H

#include <ultra64.h>
#include "structs.h"
#include "effects.h"
#include "version.h"

/*
 * Subsystem "camera": prototypes of the non-static functions and declarations of the globals
 * that these files define, grouped by file in address order:
 *   game/Camera/CameraViews/cameraviews.c
 *   game/Camera/LevelCamSetup/levelcamsetup.c
 *   game/Camera/LevelCamSetup01/levelcamsetup01.c
 *   game/Camera/LevelCamSetupDogFish/levelcamsetupdogfish.c
 *   game/Camera/LevelCamSetupTankFactory/levelcamsetuptankfactory.c
 *   game/Camera/LevelCamSetupBarnOutside/levelcamsetupbarnoutside.c
 *   game/Camera/LevelCamSetupDinoArena/levelcamsetupdinoarena.c
 *   game/Camera/LevelCamSetupBarnInside/levelcamsetupbarninside.c
 *   game/Camera/LevelCamSetupHeist/levelcamsetupheist.c
 *   game/Camera/LevelCamSetup09/levelcamsetup09.c
 *   game/Camera/LevelCamSetup10/levelcamsetup10.c
 *   game/Camera/LevelCamSetup12/levelcamsetup12.c
 *   game/Camera/LevelCamSetupPooCabin/levelcamsetuppoocabin.c
 *   game/Camera/LevelCamSetupWarboss/levelcamsetupwarboss.c
 *   game/Camera/LevelCamSetupArena/levelcamsetuparena.c
 *   game/Camera/LevelCamSetupVolcanoRace/levelcamsetupvolcanorace.c
 *   game/Camera/LevelCamSetupTraining/levelcamsetuptraining.c
 *   game/Camera/LevelCamSetup19/levelcamsetup19.c
 *   game/Camera/LevelCamSetup20/levelcamsetup20.c
 *   game/Camera/LevelCamSetupUBend/levelcamsetupubend.c
 *   game/Camera/LevelCamSetupHorrorIntro/levelcamsetuphorrorintro.c
 *   game/Camera/LevelCamSetupRaptor/levelcamsetupraptor.c
 *   game/Camera/LevelCamSetup24/levelcamsetup24.c
 *   game/Camera/LevelCamSetup26/levelcamsetup26.c
 *   game/Camera/LevelHookTheWindmill/levelhookthewindmill.c
 *   game/Camera/LevelHookBarnInside/levelhookbarninside.c
 *   game/Camera/LevelHookBarnOutside/levelhookbarnoutside.c
 *   game/Camera/LevelHookBullPaddock/levelhookbullpaddock.c
 *   game/Camera/LevelHookDogFish/levelhookdogfish.c
 *   game/Camera/LevelHookDogFishNurseryPart1/levelhookdogfishnurserypart1.c
 *   game/Camera/LevelHookCogLand/levelhookcogland.c
 *   game/Camera/LevelHookDinoArena/levelhookdinoarena.c
 *   game/Camera/LevelHookInsideSafe/levelhookinsidesafe.c
 *   game/Camera/LevelHookTraining/levelhooktraining.c
 *   game/Camera/SpeedDistance/speeddistance.c
 *   game/Camera/LevelHookHarbour/levelhookharbour.c
 *   game/Camera/LevelHookMachineGunNest/levelhookmachinegunnest.c
 *   game/Camera/LevelHookOutsideMolehole/levelhookoutsidemolehole.c
 *   game/Camera/LevelHookTankFactory/levelhooktankfactory.c
 *   game/Camera/LevelHookTankTunnel/levelhooktanktunnel.c
 *   game/Camera/LevelHookHorrorIntro/levelhookhorrorintro.c
 *   game/Camera/LevelHookBankEntrance/levelhookbankentrance.c
 *   game/Camera/SegmentProgress/segmentprogress.c
 *   game/Camera/LevelHookEndArena/levelhookendarena.c
 *   game/Camera/LevelHookArena/levelhookarena.c
 *   game/Camera/LevelHook15/levelhook15.c
 *   game/Camera/DistanceReset/distancereset.c
 *   game/Camera/LevelHookRaptor/levelhookraptor.c
 *   game/Camera/CameraData/cameradata.c (data only, linked after game/Prop/PropLinks/proplinks)
 *   game/Camera/AimCamera/aimcamera.c
 *   game/Camera/GroupFraming/groupframing.c
 *   game/Camera/YawSpring/yawspring.c
 *   game/Camera/YawBehind/yawbehind.c
 *   game/Camera/Heading/heading.c
 *   game/Camera/HeadingToPoint/headingtopoint.c
 *   game/Camera/OrbitEye/orbiteye.c
 *   game/Camera/YawFollow/yawfollow.c
 *   game/Camera/camera_camera.c
 *   game/Camera/TiltPresets/tiltpresets.c
 *   game/Camera/CameraMessages/cameramessages.c
 *   game/Camera/CameraPoses/cameraposes.c
 *   game/Camera/FreeFlyCamera/freeflycamera.c
 *   game/Camera/CameraOcclusion/cameraocclusion.c
 *   game/Camera/ViewMatrix/viewmatrix.c
 *   game/Camera/CameraStub/camerastub.c
 *   game/Camera/ManualOrbit/manualorbit.c
 *   game/Camera/MessageQueue/messagequeue.c
 *   game/Camera/ViewEnvelope/viewenvelope.c
 *   game/Camera/RailCamera/railcamera.c
 *   game/Camera/HeightEasing/heighteasing.c
 *   game/Camera/AimAtObject/aimatobject.c
 *   game/Camera/ZRowCopy/zrowcopy.c
 *   game/Camera/CameraCommands/cameracommands.c
 *   game/Camera/CameraWobble/camerawobble.c
 */

/* State of one z-buffer occlusion scan (see camera_testZPixel). */
typedef struct ZScan {
    u8 state;        // 0 none, 1 occluder outside mid, 2 inside mid, 4 (camera_checkOcclusion)
    u8 movingIn;     // the last hit was not farther out than the one before it
    u8 prevMovingIn; // movingIn before the last hit
    u8 unk3;
    s32 offset; // distance from the scan centre of the last occluder
    s32 gap;    // its depth in front of the target
} ZScan;

/* One flag per axis: 1 while that wave's phase is below pi (its sine is positive). */
typedef struct {
    u8 v[3];
} CamWobbleHalves;

/* A camera wobble (game/Camera/CameraWobble/camerawobble.c): six sine waves summed into a player's camera offset. */
typedef struct CamWobble {
    /* 0x00 */ EffectHeader header;
    /* 0x10 */ CamWobbleDef def;
    /* 0x48 */ f32 phase[6];
#if VERSION >= VERSION_US
    /* 0x60 */ CamWobbleHalves posHalf; // US added the halves (debug's camera_createWobble and camera_updateWobble have none)
    /* 0x63 */ CamWobbleHalves rotHalf;
#endif
} CamWobble; // size 0x68 (debug 0x60)

/* The amplitudes and speeds of CamWobbleDef seen as four vectors. */
typedef struct {
    /* 0x00 */ Vec3f ampPos;
    /* 0x0C */ Vec3f ampRot;
    /* 0x18 */ Vec3f speedPos;
    /* 0x24 */ Vec3f speedRot;
} CamWobbleShape;

/* A wobble that ramps up to peak over riseTime, holds it for holdTime and ramps down over fallTime. */
typedef struct CamWobblePreset {
    /* 0x00 */ CamWobbleShape peak;
    /* 0x30 */ f32 riseTime;
    /* 0x34 */ f32 holdTime;
    /* 0x38 */ f32 fallTime;
} CamWobblePreset;

typedef struct {
    /* 0x00 */ CamWobbleShape riseRate; // peak / riseTime
    /* 0x30 */ CamWobbleShape fallRate; // peak / fallTime, with the pos and rot vectors swapped
    /* 0x60 */ CamWobbleShape peak;
    /* 0x90 */ f32 riseTime;
    /* 0x94 */ f32 holdTime;
    /* 0x98 */ f32 fallTime;
    /* 0x9C */ f32 time;
} CamWobbleEnvelope; // size 0xA0

/* Distance falloff used by scaleFn 1 (camera_getWobbleFalloff). */
typedef struct CamWobbleFalloff {
    /* 0x00 */ Vec3f origin;
    /* 0x0C */ f32 radius;       // full strength within this distance of origin
    /* 0x10 */ f32 fadeRange;    // then fades to nothing over this distance
    /* 0x14 */ f32 invFadeRange; // 1 / fadeRange
} CamWobbleFalloff; // size 0x18

/* A CamWobble made by camera_startEnvelopeWobble, with its envelope and room for a falloff after it. */
typedef struct CamWobbleEnv {
    /* 0x00 */ EffectHeader header;
    /* 0x10 */ u8 pad10[0x8];
    /* 0x018 */ CamWobbleShape shape; // CamWobble.def.amplitude and .speed
#if VERSION >= VERSION_US
    /* 0x048 */ u8 pad48[0x20];       // rest of the CamWobble
#else
    /* 0x048 */ u8 pad48[0x18];       // debug: the CamWobble has no halves
#endif
    /* 0x068 */ CamWobbleEnvelope envelope;
    /* 0x108 */ CamWobbleFalloff falloff; // only with extraSize 24
} CamWobbleEnv;

/* game/Camera/CameraViews/cameraviews.c */
void camera_initViews(s32 resource, s32 mode);
void camera_resetView(Camera *view, s32 index, s16 resource, s32 mode);
void camera_placeAt(Camera *view, Actor *actor, Vec3f *eye);

/* game/Camera/LevelCamSetup/levelcamsetup.c */
void camera_runLevelSetup(Camera *camera, s32 resource);

/* game/Camera/LevelCamSetup01/levelcamsetup01.c */
void camera_levelSetupCogLand(Camera *camera);
void camera_emptyLevelSetupTheWindmill(Camera *camera);

/* game/Camera/LevelCamSetupDogFish/levelcamsetupdogfish.c */
void camera_emptyLevelSetupDogFish(Camera *camera);

/* game/Camera/LevelCamSetupTankFactory/levelcamsetuptankfactory.c */
void camera_levelSetupTankFactory(Camera *camera);

/* game/Camera/LevelCamSetupBarnOutside/levelcamsetupbarnoutside.c */
void camera_emptyLevelSetupBarnOutside(Camera *camera);

/* game/Camera/LevelCamSetupDinoArena/levelcamsetupdinoarena.c */
void camera_emptyLevelSetupDinoArena(Camera *camera);

/* game/Camera/LevelCamSetupBarnInside/levelcamsetupbarninside.c */
void camera_levelSetupBarnInside(Camera *camera);

/* game/Camera/LevelCamSetupHeist/levelcamsetupheist.c */
void camera_levelSetupHeist(Camera *camera);

/* game/Camera/LevelCamSetup09/levelcamsetup09.c */
void camera_levelSetup09(Camera *camera);

/* game/Camera/LevelCamSetup10/levelcamsetup10.c */
void camera_levelSetupTank(Camera *camera);
void camera_emptyLevelSetupCanyon(Camera *camera);

/* game/Camera/LevelCamSetup12/levelcamsetup12.c */
void camera_levelSetup12(Camera *camera);

/* game/Camera/LevelCamSetupPooCabin/levelcamsetuppoocabin.c */
void camera_levelSetupPooCabin(Camera *camera);

/* game/Camera/LevelCamSetupWarboss/levelcamsetupwarboss.c */
void camera_emptyLevelSetupWarboss(Camera *camera);

/* game/Camera/LevelCamSetupArena/levelcamsetuparena.c */
void camera_levelSetupArena(Camera *camera);

/* game/Camera/LevelCamSetupVolcanoRace/levelcamsetupvolcanorace.c */
void camera_levelSetupVolcanoRace(Camera *camera);

/* game/Camera/LevelCamSetupTraining/levelcamsetuptraining.c */
void camera_levelSetupTraining(Camera *camera);
void camera_levelSetup18(Camera *camera);

/* game/Camera/LevelCamSetup19/levelcamsetup19.c */
void camera_levelSetup19(Camera *camera);

/* game/Camera/LevelCamSetup20/levelcamsetup20.c */
void camera_levelSetup20(Camera *camera);

/* game/Camera/LevelCamSetupUBend/levelcamsetupubend.c */
void camera_levelSetupUBend(Camera *camera);

/* game/Camera/LevelCamSetupHorrorIntro/levelcamsetuphorrorintro.c */
void camera_emptyLevelSetupHorrorIntro(Camera *camera);

/* game/Camera/LevelCamSetupRaptor/levelcamsetupraptor.c */
void camera_levelSetupRaptor(Camera *camera);

/* game/Camera/LevelCamSetup24/levelcamsetup24.c */
void camera_levelSetup24(Camera *camera);
void camera_levelSetupDogFishNurseryPart1(Camera *camera);

/* game/Camera/LevelCamSetup26/levelcamsetup26.c */
void camera_levelSetup26(Camera *camera);

/* game/Camera/LevelHookTheWindmill/levelhookthewindmill.c */
void camera_levelHookTheWindmill(Camera *camera);

/* game/Camera/LevelHookBarnInside/levelhookbarninside.c */
void camera_levelHookBarnInside(Camera *camera);

/* game/Camera/LevelHookBarnOutside/levelhookbarnoutside.c */
void camera_levelHookBarnOutside(Camera *camera);

/* game/Camera/LevelHookBullPaddock/levelhookbullpaddock.c */
void camera_levelHookBullPaddock(Camera *camera);

/* game/Camera/LevelHookDogFish/levelhookdogfish.c */
void camera_levelHookDogFish(Camera *camera);

/* game/Camera/LevelHookDogFishNurseryPart1/levelhookdogfishnurserypart1.c */
void camera_levelHookDogFishNurseryPart1(Camera *camera);

/* game/Camera/LevelHookCogLand/levelhookcogland.c */
void camera_levelHookCogLand(Camera *camera);

/* game/Camera/LevelHookDinoArena/levelhookdinoarena.c */
void camera_levelHookDinoArena(Camera *camera);

/* game/Camera/LevelHookInsideSafe/levelhookinsidesafe.c */
void camera_levelHookInsideSafe(Camera *camera);

/* game/Camera/LevelHookTraining/levelhooktraining.c */
void camera_levelHookTraining(Camera *camera);

/* game/Camera/SpeedDistance/speeddistance.c */
void camera_scaleBySpeed(Camera *camera);

/* game/Camera/LevelHookHarbour/levelhookharbour.c */
void camera_levelHookHarbour(Camera *camera);

/* game/Camera/LevelHookMachineGunNest/levelhookmachinegunnest.c */
void camera_levelHookMachineGunNest(Camera *camera);

/* game/Camera/LevelHookOutsideMolehole/levelhookoutsidemolehole.c */
void camera_levelHookOutsideMolehole(Camera *camera);

/* game/Camera/LevelHookTankFactory/levelhooktankfactory.c */
void camera_levelHookTankFactory(Camera *camera);

/* game/Camera/LevelHookTankTunnel/levelhooktanktunnel.c */
void camera_levelHookTankTunnel(Camera *camera);

/* game/Camera/LevelHookHorrorIntro/levelhookhorrorintro.c */
void camera_levelHookHorrorIntro(Camera *camera);

/* game/Camera/LevelHookBankEntrance/levelhookbankentrance.c */
void camera_levelHookBankEntrance(Camera *camera);
void camera_levelUpdateWaveChains(s32 unused);

/* game/Camera/SegmentProgress/segmentprogress.c */
void camera_levelHookBank(Camera *camera);

/* game/Camera/LevelHookEndArena/levelhookendarena.c */
void camera_levelHookEndArena(Camera *camera);

/* game/Camera/LevelHookArena/levelhookarena.c */
void camera_levelHookArena(Camera *camera);

/* game/Camera/LevelHook15/levelhook15.c */
void camera_levelHook15(Camera *camera);

/* game/Camera/DistanceReset/distancereset.c */
void camera_resetDistances(Camera *camera);

/* game/Camera/LevelHookRaptor/levelhookraptor.c */
void camera_levelHookRaptor(Camera *camera);

/* game/Camera/CameraData/cameradata.c (data only, linked after game/Prop/PropLinks/proplinks) */
extern Camera *camera_global_Cameras; // original name (Oct 2000 debugger); one Camera per player
extern u8 gCameraSnapTimers[4]; // per-player camera hold timers; *(s32 *)gCameraSnapTimers tests all four at once
extern Mtx gIdentityMtx; // the identity, loaded as a fixed modelview matrix
extern Mtx D_89470; // gIdentityMtx's physical address (undefined_syms.us.txt): static display lists load it through segment 0
extern s32 gCameraFrames; // camera frames

/* game/Camera/AimCamera/aimcamera.c */
void camera_enterAim(Camera *camera);
void camera_updateAim(Camera *camera);
void camera_publishAimRay(Actor *player, OSContPad *pad);
void camera_setAimDistance(Camera *camera);
void camera_leaveAim(Camera *camera);

/* game/Camera/GroupFraming/groupframing.c */
void camera_frameGroup(Camera *camera);

/* game/Camera/YawSpring/yawspring.c */
void camera_springYaw(Camera *camera, f32 targetYaw, s32 unused, f32 speedGain, f32 accelGain);
void func_15121C64(s32 arg0, s32 arg1, s32 arg2, s32 arg3);

/* game/Camera/YawBehind/yawbehind.c */
void camera_easeYawBehind(Camera *camera, f32 yawOffset);

/* game/Camera/Heading/heading.c */
void camera_updateHeading(Camera *camera);

/* game/Camera/HeadingToPoint/headingtopoint.c */
void camera_turnHeadingToPoint(Camera *camera);

/* game/Camera/OrbitEye/orbiteye.c */
void camera_placeOrbitEye(Camera *camera);

/* game/Camera/YawFollow/yawfollow.c */
void camera_followYaw(Camera *camera);

/* game/Camera/camera_camera.c */
void camera_updateAll(void);
void camera_update(Camera *camera);
void camera_updatePlayerAngle(Camera *camera);
void camera_updateAimTrigger(Camera *camera);
void camera_readOrbitButtons(Camera *camera);
void camera_stepDistancePreset(Camera *camera);
void camera_updateStatus(Camera *camera);
s32 camera_pushMode(Camera *camera, s32 newMode, s32 newMotion, s32 newTightness, CameraMode slot);
s32 camera_popMode(Camera *camera, CameraMode slot);
void camera_updateFollow(Camera *camera);
void camera_setPairObject(Camera *camera, s32 index);
void camera_updateFocus(Camera *camera);
void camera_updateViewDir(Camera *camera);
void camera_loadDistancePreset(Camera *camera);
void camera_getTargetHeight(Camera *camera, f32 *outY);
void camera_updatePitch(Camera *camera);
void camera_updateYaw(Camera *camera);
void camera_updateModeIndex(Camera *camera);
s32 camera_updateFixed(Camera *camera);
s32 camera_isInDeepWater(Camera *camera);
void camera_attachToObject(Camera *camera, s32 index);
void camera_updateAngles(Camera *camera);
void camera_setDistSpeeds(Camera *camera);
void camera_tickSnapTimers(void);
void camera_raiseSnapTimer(Camera *camera, s32 frames);
void camera_updateSway(Camera *camera);
void camera_updateDeepWater(Camera *camera);
void camera_startZoneShot(Camera *camera);
void camera_forceZoneRTrigger(Camera *camera);
void camera_filterButtons(Camera *camera);
void camera_moveFocus(Camera *camera);
void camera_getAimEye(Actor *obj, ActorCtl *ext, s32 zone, f32 *outX, f32 *outY, f32 *outZ, s32 lowView);
s32 camera_updateFirstPersonAim(Camera *camera);
s32 camera_onZoomSound(SoundRecord *sound, s32 *active, u32 *volume, s32 *pan, s32 *cents, s32 *mix, u16 *soundId);
s32 camera_onLookSound(SoundRecord *sound, s32 *active, u32 *volume, s32 *pan, s32 *cents, s32 *mix, u16 *soundId);
s32 camera_updateObjectAim(Actor *obj, OSContPad *contPad);
void camera_leaveFirstPersonAim(Camera *camera);
void camera_startTransition(Camera *camera, s32 duration, f32 yaw);
s32 camera_updateTransition(Camera *camera);
void camera_runModeHandler(Camera *camera);
void camera_endUpdate(Camera *camera);
s32 camera_runSpecialModes(Camera *camera);
void camera_emptyUpdateHook(Camera *camera);
void camera_reset(Camera *camera);
void camera_placeAtObject(Camera *camera, Actor *obj);
extern const f32 gCameraDistancePresets[4][2];
extern f32 gCameraTransitionHeight; // camera transition height (see camera_updateTransition)

/* game/Camera/TiltPresets/tiltpresets.c */
void camera_updateAngleOffsets(Camera *camera, f32 *outYawAngle, f32 *outPitchAngle);

/* game/Camera/CameraMessages/cameramessages.c */
void camera_processMessages(Camera *cam);
extern s32 gCameraCutsceneExitSkips;
extern s32 gSavedSniperStates[4];
extern s32 gSavedAimStates[4];
extern Camera *gSavedCameras;

/* game/Camera/CameraPoses/cameraposes.c */
/* (Camera *cam, s32 resource); declared without a prototype: game/Camera/CameraViews/cameraviews.c also passes the actor */
void func_151298C0();
void camera_updatePoseEye(Camera *cam);
extern s16 gNumCameraPoses;
extern CamPose *gCameraPoses;
extern CamPose *gTargetCameraPose;

/* game/Camera/FreeFlyCamera/freeflycamera.c */
void camera_updateFreeFly(Camera *cam);
void camera_updateFrontEndPath(Camera *cam);

/* game/Camera/CameraOcclusion/cameraocclusion.c */
void camera_updateFloorHeights(Camera *camera);
void camera_resetZScans(void);
void camera_checkOcclusion(Camera *camera);
void camera_updateOcclusion(Camera *camera);
void camera_scanZRow(Camera *camera, s32 screenX, s32 screenY, s32 depth);
s32 camera_clearZRow(Camera *camera);
void camera_recordZHit(ZScan *scan, s32 offset, s32 gap);
s32 camera_testZPixel(Camera *camera, ZScan *scan, s32 gap, s32 offset, s32 mid, s32 useAltThreshold);
s32 camera_getOcclusionOffset(Camera *camera, f32 *offset, f32 *unused);
void camera_collide(Camera *camera);
void camera_swingIfTooClose(Camera *camera);
void camera_blendYaw(Camera *camera);
void func_1512C200(Camera *camera);
void camera_keepOutsideCircle(Camera *camera);
s32 func_1512C47C(Camera *camera);
extern f32 gCameraAvoidTargetDist;

/* game/Camera/ViewMatrix/viewmatrix.c */
void camera_buildViewMatrix(Camera *camera);
void camera_applyBreathing(Camera *camera);
void camera_loadShakeTables(void);
void camera_startShake(Camera *camera, s32 index);
void camera_updateShake(Camera *camera);
void camera_emptyViewMatrixHook(Camera *camera);
extern Mtx *gViewMtxBuffers[2];

/* game/Camera/CameraStub/camerastub.c */
void camera_emptySpecialModeHook(Camera *camera);

/* game/Camera/ManualOrbit/manualorbit.c */
void camera_updateManualOrbit(Camera *camera);

/* game/Camera/MessageQueue/messagequeue.c */
void camera_queueMessage(Camera *camera, s32 type, void *arg);
CamMsg *camera_popMessage(); /* (Camera *camera): the definition has a second, scratch parameter */
void camera_clearMessages(Camera *camera);
s32 camera_isQueueEmpty(Camera *camera);
extern CamMsgQueue *gCameraMsgQueues;

/* game/Camera/ViewEnvelope/viewenvelope.c */
void camera_stopEnvelope(Camera *view);
void camera_startEnvelope(Camera *view, s32 presetIndex, s32 mode);
void camera_updateEnvelope(Camera *view);
extern ViewEnvelope gViewEnvelopes[4];

/* game/Camera/RailCamera/railcamera.c */
void camera_buildRail(Camera *camera);
void camera_updateRail(Camera *camera);

/* game/Camera/HeightEasing/heighteasing.c */
void camera_easeHeight(Camera *camera);

/* game/Camera/AimAtObject/aimatobject.c */
void camera_aimAtObject(Camera *camera);

/* game/Camera/ZRowCopy/zrowcopy.c */
Gfx *camera_copyZRow(Gfx *gfx, Camera *camera);
extern ZDecode gZDecodeTable[8];

/* game/Camera/CameraCommands/cameracommands.c */
void camera_runCommand(Camera *camera);
void camera_startCommandMode(Camera *camera, s32 action);

/* game/Camera/CameraWobble/camerawobble.c */
extern CamOffset gCameraOffsets[4]; // per-player camera offset (position, rotation), summed from the wobbles
CamWobble *camera_createWobble(CamWobbleDef *def, s32 extraSize, u8 owner, s32 list);
#if VERSION == VERSION_DEBUG
/* Debug only: the menu camera's wobble, in debug data that no US object has (0x800612C0). func_debug_151074E8
 * starts it, func_debug_151074B0 destroys it, and level_setupFrontEnd clears it. */
extern CamWobble *D_debug_800612C0;
#endif
void camera_stopWobble(CamWobble *wobble);
void camera_updateWobble(CamWobble *wobble);
void camera_clearOffsets(void);
CamWobbleEnv *camera_startWobblePreset(u8 presetIndex, u8 playerIndex, CamWobbleFalloff *falloff, u8 owner, s32 list);
CamWobbleEnv *camera_startEnvelopeWobble(CamWobblePreset *preset, u8 playerIndex, s8 scaleFn, s32 extraSize, u8 owner, s32 list);
s32 camera_updateWobbleEnvelope(CamWobbleEnv *wobble);
f32 camera_getWobbleFalloff(CamWobbleEnv *wobble);
f32 camera_getFalloffScale(CamWobble *wobble, Vec3f *origin, f32 radius, f32 fadeRange, f32 invFadeRange);

#endif
