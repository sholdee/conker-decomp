#ifndef STRUCTS_H
#define STRUCTS_H

#include "version.h"

typedef struct SndState SndState;
typedef struct Actor Actor;
typedef struct Camera Camera;
struct Rope;
struct BoneChain;
typedef struct ObjScriptCmd ObjScriptCmd;
typedef struct BlockDebris BlockDebris;
/* Effect objects (include/effects.h), named here for the prototypes in the subsystem headers. */
struct DefParticleHead;
struct ParticleDesc;
struct QuadSprite;
struct BillboardParticle;
union ActorMsg;

/*
  union convention
  ================
  b  -> (signed) byte (s8)
  ub -> unsigned byte (u8)
  h  -> (signed) short (s16)
  uh -> unsigned short (u16)
  w  -> (signed) word (s16)
  uw -> unsigned word (u16)
*/

/* The game's graphics microcode loads the vertex normals with G_MOVEMEM index 14 (64 bytes to DMEM 0x510;
 * docs/formats/displaylist.md, section 2). The SDK's gbi.h calls this index G_MV_MATRIX. */
#define G_MV_NORMALS 14

/* The opcode byte of a display list command. */
/* port: a command is two host-order words, so its opcode is the top byte of the first word, not byte 0 */
#ifndef NATIVE_PORT
#define GFX_OPCODE(cmd) (*(s8 *)&(cmd))
#else
#define GFX_OPCODE(cmd) ((s8)(((Gfx *)&(cmd))->words.w0 >> 24))
#endif

/* Three-float vector: positions, directions, velocities, scales. */
typedef struct Vec3f {
    /* 0x0 */ f32 x;
    /* 0x4 */ f32 y;
    /* 0x8 */ f32 z;
} Vec3f; // size 0xC

/* A triangle's three vertex positions, passed by value to the triangle tests of game/Math/TriBox/tribox.c
 * (math_testTriBox, math_computeTriPlane). */
typedef struct Tri3f {
    /* 0x00 */ Vec3f pts[3];
} Tri3f; // size 0x24

/* 4x4 float matrix (row-major, the guMtxF2L layout) for bone and camera transforms. */
typedef f32 MtxF[4][4];

/* Three-short vector: packed positions, angles. */
typedef struct Vec3s {
    /* 0x0 */ s16 x;
    /* 0x2 */ s16 y;
    /* 0x4 */ s16 z;
} Vec3s; // size 0x6

/* Two-float vector: screen or texture positions and velocities. */
typedef struct Vec2f {
    /* 0x0 */ f32 x;
    /* 0x4 */ f32 y;
} Vec2f; // size 0x8

/* Two-float vector on the ground plane (world x and z). */
typedef struct Vec2fXZ {
    /* 0x0 */ f32 x;
    /* 0x4 */ f32 z;
} Vec2fXZ; // size 0x8

/* Three-int vector. */
typedef struct Vec3i {
    /* 0x0 */ s32 x;
    /* 0x4 */ s32 y;
    /* 0x8 */ s32 z;
} Vec3i; // size 0xC

// size 0x44

/* Actor effect gActorEffects[handler] (game/Effects/ActorEffects/actoreffects.c): its handler runs once, or every frame while it is
 * attached to the actor as a timed effect of `duration` frames. */
typedef struct ActorEffectDef {
    /* 0x0 */ void (*handler)(); /* (actor, side, timer); declared without a prototype: the game/Effects/ActorDamageFx/actordamagefx.c
                                   handlers take the actor as an s32 */
    /* 0x4 */ s32 duration;  // > 0: attached as a timed effect
} ActorEffectDef;

/* A sound player voice record: the SndState of src/libultra/audio/n_sndplayer.c (the audio library's sound state), as seen by game code
 * that cannot include n_libaudio.h; the sound slots of init/Audio/DynamicSound/dynamicsound.c (gVoiceSlots) point at one. */
struct SndState {
    /* 0x00 */ struct SndState *next;
    /* 0x04 */ struct SndState *prev;
    /* 0x08 */ u8 pad8[0x4];
    /* 0x0C */ ALSound *snd;
#ifdef NATIVE_PORT /* port: phase 6, view padded by real offsets (question 49): match the link, four pointers and four shorts of N_ALVoice so flags follows the full voice record */
    u8 voice[sizeof(ALLink) + 4 * sizeof(void *) + 4 * sizeof(s16)];
#else
    /* 0x10 */ u8 voice[0x20];       /* N_ALVoice */
#endif
    /* 0x30 */ f32 ratio;            /* key-map cents ratio */
    /* 0x34 */ f32 pitch;            /* pitch requested by the client */
    /* 0x38 */ struct SndState **owner;
    /* 0x3C */ ALBank *bank;
    /* 0x40 */ s32 retries;
    /* 0x44 */ s16 volume;           /* client volume */
    /* 0x46 */ s16 envVolume;        /* envelope volume */
    /* 0x48 */ s32 segEnd;
    /* 0x4C */ s16 soundIndex;       /* within the instrument */
    /* 0x4E */ u8 priority;
    /* 0x4F */ u8 pan;
    /* 0x50 */ u8 fxMix;
    /* 0x51 */ u8 fxBus;
    /* 0x52 */ u8 unk52;
    /* 0x53 */ u8 flags;             /* bit 0: allocated, bit 1: looping, bit 2: stopping; 0x10/0x20 from keyMax */
    /* 0x54 */ u8 state;             /* play state */
    /* 0x55 */ u8 pad55[3];
}; /* size 0x58 */

typedef struct {
    s16 unk0;   // used
    s16 unk2;   // used
    s32 unk4;
    u16 *unk8; // used
    s32 unkC;
    s32 unk10;
    s32 unk14; // used
    s32 unk18; // used
    s32 unk1C;
    s32 unk20;
    s32 unk24;
    void *unk28;
    s32 unk2C;
    s32 unk30; // used
    s32 unk34; // used
    s32 unk38;
    s32 unk3C;
    s32 unk40; // used
    s32 unk44; // used
    s32 unk48; // used
    f32 unk4C; // used
    s32 unk50; // used
    f32 unk54; // used
    s32 unk58; // used
    s32 unk5C; // used
    u16 unk60; // used
    u16 unk62; // used
    u16 unk64; // used
    u16 unk66; // used
    s16 unk68; // used
    s16 unk6A; // used
    u16 unk6C; // used
    u16 unk6E; // used
    u16 unk70; // used
    u16 unk72;
    u16 unk74;
    u16 unk76; // used
    s32 unk78; // used
    s32 unk7C; // used
    s32 unk80; // used
    s32 unk84; // used
    s32 unk88; // used
    s32 unk8C; // used
    s32 unk90;
    s16 unk94;
    s16 unk96;
    u8  unk98;
    u8  unk99; // used
    u16 unk9A;
    s16 unk9C;
    s16 unk9E;
    u16 unkA0; // used
    u16 unkA2; // used
    s16 unkA4;
    s16 unkA6;
    s32 unkA8;
    s32 unkAC;
    s32 unkB0;
    s32 unkB4;
    s32 *unkB8; // used
    s32 unkBC;
    s32 unkC0;
    s32 unkC4;
    s32 unkC8; // used
    s32 unkCC; // used
} struct42;

/* Common head of every object in the object lists gObjectLists[list][type] (game/Effects/ObjectList/objectlist.c): effects, particles,
 * sprites, timed effects. effect_newObject allocates one and links it in (effect_linkObject); effect_destroyObject destroys it
 * (the type's destroy hook, by default a move to type 1) and effect_freeObject frees it. */
typedef struct EffectHeader {
    /* 0x00 */ u8 type;     /* index into gObjectTypes (ObjType); 1 = pending free */
    /* 0x01 */ u8 kind;     /* the object list (0 or 1) it is linked into */
    /* 0x02 */ u8 pad2[2];
    /* 0x04 */ struct EffectHeader *prev;
    /* 0x08 */ struct EffectHeader *next;
    /* 0x0C */ u8 owner;    /* events MSG_0F / MSG_10 naming this id destroy the object (effect_handleOwnerEvent) */
    /* 0x0D */ u8 flags;    /* TimedEffect: bit 0 = state counts down, bit 1 = allocated as type 95 (else 35) */
    /* 0x0E */ s16 state;   /* -1 frees the object; a TimedEffect's timer (it expires below 0) */
} EffectHeader; /* size 0x10 */

/* Timed effect object (type 35, or 95 with flag 2), allocated by effect_newTimedEffect with dataSize bytes of
 * per-effect data after it; game/Effects/TimedEffect/timedeffect.c runs its callbacks. */
typedef struct TimedEffect {
    /* 0x00 */ EffectHeader header;
    /* 0x10 */ s8 expireCallback; /* gTimedEffectExpireFuncs index, run once the timer goes negative; -1 = none */
    /* 0x11 */ s8 tickCallback;   /* gTimedEffectTickFuncs index, run every frame; -1 = none */
    /* 0x12 */ s8 drawCallback;   /* gTimedEffectDrawFuncs index; -1 = none */
    /* 0x13 */ u8 callbackSet;    /* index into gTimedEffectDestroyFuncs / gTimedEffectFreeFuncs / gTimedEffectMessageFuncs (74 sets) */
    /* 0x14 */ Vtx *buffers[4];   /* per-view vertex buffers (particle_getViewBuffer), released by particle_freeViewBuffers */
    /* 0x24 */ u8 pad24[4];
} TimedEffect; /* size 0x28; the effect's data follows */

/* Position data of an object emitter (a TimedEffect from effect_newTimedEffectNoDraw whose expire callback
 * effect_dropFallingObject, game/Effects/FallingObject/fallingobject.c, spawns object type 0x45 there). */
typedef struct EmitterPos {
    /* 0x00 */ s16 x;
    /* 0x02 */ s16 y;
    /* 0x04 */ s16 z;
    /* 0x06 */ s16 floorY; // -10000 = no floor
    /* 0x08 */ u8 markOnLanding;
} EmitterPos;

typedef struct ObjectEmitter {
    /* 0x00 */ TimedEffect base;
    /* 0x28 */ EmitterPos pos;
} ObjectEmitter;

/* Music settings of a level (LevelHeader.music), applied by music_startLevelMusic: up to two songs, each with
 * two parameters (music_setVolume / music_fadeChannelVolume). */
typedef struct LevelMusic {
    /* 0x0 */ s16 song;     // -1 = none
    /* 0x2 */ u16 volume;         // base volume of song (music_setVolume)
    /* 0x4 */ u16 mutedChannels;  // channels of song set to 0%, the others to 100% (music_fadeChannelVolume)
    /* 0x6 */ s16 song2;    // -1 = none
    /* 0x8 */ u16 volume2;        // base volume of song2
    /* 0xA */ u16 mutedChannels2; // muted channels of song2
    /* 0xC */ u8  mode;
    /* 0xD */ u8  unkD;
} LevelMusic; // size 0xE

/* The current level's settings resource, gLevelHeader (loaded by func_15000F04 in game/Collision/MapBackground/mapbackground). The
 * one-byte callback fields index handler tables; 0 means none. */
typedef struct LevelHeader {
    /* 0x00 */ u16 farPlane;        // fog (gFogPresets.farPlane), gDefaultFar
    /* 0x02 */ u16 nearPlane;       // fog (gFogPresets.nearPlane), gDefaultNear, Camera.NearPlane
    /* 0x04 */ u8  unk4;
    /* 0x05 */ u8  backgroundRed;   // background colour (gBackgroundColour)
    /* 0x06 */ u8  backgroundGreen;
    /* 0x07 */ u8  backgroundBlue;
    /* 0x08 */ u8  skyMode;         // sky mode (gSkyDrawFuncs); 4 = textured sky
    /* 0x09 */ u8  skyTextureSet;   // sky texture set (gSkyTextureSets)
    /* 0x0A */ u8  setupCallback;   // gLevelSetupFuncs
    /* 0x0B */ u8  updateCallback;  // gLevelUpdateHooks
    /* 0x0C */ u8  drawCallback1;   // gLevelDrawHooks1
    /* 0x0D */ u8  drawCallback2;   // gLevelDrawHooks2
    /* 0x0E */ u8  cameraSetupCallback; // gLevelCameraSetups
    /* 0x0F */ u8  hookCallback;    // gLevelHooks
    /* 0x10 */ u8  sunPosition;     // index into gSunPositions
#if VERSION >= VERSION_US
    /* 0x11 */ s8  unk11;           // game/Game/LevelStart/levelstart adds it to 0xEB. US added it: in debug, taskCount..hasCameraLimit are 1 lower (0x11..0x13) and cameraLimitY stays at 0x16
#endif
    /* 0x12 */ u8  taskCount;
    /* 0x13 */ u8  unk13;           // landing step (game/Actor/ActorMotion/actormotion)
    /* 0x14 */ u8  hasCameraLimit;
    /* 0x15 */ u8  pad15;
    /* 0x16 */ s16 cameraLimitY;
    /* 0x18 */ u16 maxParticles;    // level-triangle sprites (game/Sprite/LevelSpriteSetup/levelspritesetup)
    /* 0x1A */ u16 bonePoolSize;    // gBonePoolSize, a count of 0x40-byte entries
    /* 0x1C */ u16 gfxCount;        // display list length in Gfx (gfx_allocDisplayLists adds 400)
    /* 0x1E */ u16 unk1E;           // game/Shadow/RealTimeShadow/realtimeshadow
    /* 0x20 */ u8  pad20;
    /* 0x21 */ u8  vtxColorFlags;   // game/Env/VtxColourFade/vtxcolourfade
    /* 0x22 */ u8  pad22[7];
    /* 0x29 */ u8  tintPreset;      // index into gTintPresets (level_initTintWaves)
    /* 0x2A */ u8  flags;           // bit 0 checked by init/Audio/MixSelector/mixselector
    /* 0x2B */ u8  ucode;           // cutscene_loadMicrocodes: 0 = gUcodeRomTable entries 0 + 4 (main + alt task), 1 = entries
                                    // 1 + 5, 2/3 = entry 0/1 for both tasks (gUcodeNearClip adds 2 to the entry)
    /* 0x2C */ LevelMusic music;
    /* 0x3A */ s16 fogStart;        // copied to gFogPresets[0].fogStart
    /* 0x3C */ s16 unk3C;
    /* 0x3E */ s16 fogEnd;          // copied to gFogPresets[0].fogEnd; nonzero: level fog on objects
    /* 0x40 */ s16 unk40;
    /* 0x42 */ u8  fogColour[4];
    /* 0x46 */ s8  fogPreset;       // fog preset (env_blendFog), -1 = none
    /* 0x47 */ u8  pad47[2];
    /* 0x49 */ u8  preUpdateCallback;  // gLevelPreUpdateFuncs
    /* 0x4A */ u8  postUpdateCallback; // gLevelPostUpdateFuncs
    /* 0x4B */ u8  assetList;       // index into gLevelAssetLists, 0 = none
} LevelHeader; // size 0x4C

/* The level settings resource as returned by rom_loadPathTable (table 21, collision_loadMapSettings): the
 * LevelHeader and the id list published as gLevelTaskIds. */
typedef struct LevelSettingsAsset {
    /* 0x00 */ LevelHeader *header;
    /* 0x04 */ s32 unk4;     // low 24 bits nonzero when present
    /* 0x08 */ u16 *idList;  // gLevelTaskIds, LevelHeader.taskCount entries
} LevelSettingsAsset;

/* A ring buffer of length-prefixed messages (game/Text/MsgRing/msgring.c: text_ringInit / text_ringPush / text_ringPop). */
typedef struct MsgRing {
    /* 0x0 */ u8 *buffer;
    /* 0x4 */ s32 capacity;
    /* 0x8 */ s32 readOffset;
    /* 0xC */ s32 writeOffset;  /* equal to readOffset when empty */
} MsgRing;

/* One simulated bone of an object broken into parts (game/Model/ObjParts/objparts; size 0x68). */
typedef struct ObjPart {
    /* 0x00 */ f32 initPos[3];
    /* 0x0C */ f32 initRot[3];   /* degrees */
    /* 0x18 */ f32 initScale[3];
    /* 0x24 */ f32 pos[3];
    /* 0x30 */ f32 rot[3];
    /* 0x3C */ f32 scale[3];
    /* 0x48 */ f32 vel[3];
    /* 0x54 */ f32 rotVel[3];
    /* 0x60 */ f32 gravity;
    /* 0x64 */ u8 active;
    /* 0x65 */ u8 pad65[3];
} ObjPart;

/* Per-object parts state (gObjPartsStates[objIndex]; game/Model/ObjParts/objparts). */
typedef struct ObjPartsState {
    /* 0x00 */ ObjPart *parts;
    /* 0x04 */ s32 partMaskLo;   /* bit i selects part i, parts 0..31 */
    /* 0x08 */ s32 partMaskHi;   /* parts 32..63 (shift count taken mod 32) */
    /* 0x0C */ s16 timer;
    /* 0x0E */ u8 kind;          /* index into the gPartInitFuncs.. per-kind tables */
    /* 0x0F */ u8 state;         /* PARTS_STATE_* */
} ObjPartsState;

/*
 * The object types: the index of gObjectTypes and of the gObjectLists rows (game/Effects/ObjectList/objectlist.c),
 * the type of effect_newObject and of EffectHeader.type. The values follow from the order. What the debug ROM's
 * gObjectTypes shows (its rows have the same handlers as the US rows):
 * - 0x00..0x26 have the same value in both builds.
 * - Debug has the player marker type (US 0x50) at 0x27, so US 0x27..0x4D are debug 0x28..0x4E.
 * - US 0x4E (the rope type: rope_update, rope_draw, rope_message) is not in debug.
 * - US 0x4F is 0x4F in both; US 0x51 on are debug 0x50 on. Debug has 0x67 types, US 0x68.
 * A name is OBJ_TYPE_<US type> until the type has a descriptive name.
 * The list belongs to the object lists, but it is here and not in conker/effect.h: objectlist.c defines its .bss
 * (gObjectLists[2][OBJ_TYPE_COUNT]) before conker/effect.h declares it, because IDO's .bss order depends on the
 * declarations before the .bss (see init/Sched/SchedInit/schedinit.c).
 */
enum ObjTypeId {
    OBJ_TYPE_00,
    OBJ_TYPE_01,
    OBJ_TYPE_02,
    OBJ_TYPE_03,
    OBJ_TYPE_04,
    OBJ_TYPE_05,
    OBJ_TYPE_06,
    OBJ_TYPE_07,
    OBJ_TYPE_08,
    OBJ_TYPE_09,
    OBJ_TYPE_0A,
    OBJ_TYPE_0B,
    OBJ_TYPE_0C,
    OBJ_TYPE_0D,
    OBJ_TYPE_0E,
    OBJ_TYPE_0F,
    OBJ_TYPE_10,
    OBJ_TYPE_11,
    OBJ_TYPE_12,
    OBJ_TYPE_13,
    OBJ_TYPE_14,
    OBJ_TYPE_15,
    OBJ_TYPE_16,
    OBJ_TYPE_17,
    OBJ_TYPE_18,
    OBJ_TYPE_19,
    OBJ_TYPE_1A,
    OBJ_TYPE_1B,
    OBJ_TYPE_1C,
    OBJ_TYPE_1D,
    OBJ_TYPE_1E,
    OBJ_TYPE_TRAIL_EMITTER, /* 0x1F */
    OBJ_TYPE_20,
    OBJ_TYPE_21,
    OBJ_TYPE_22,
    OBJ_TYPE_23,
    OBJ_TYPE_24,
    OBJ_TYPE_25,
    OBJ_TYPE_26,
#if VERSION < VERSION_US
    OBJ_TYPE_PLAYER_MARKER, /* debug type 0x27; US moved it to 0x50 */
#endif
    OBJ_TYPE_27,
    OBJ_TYPE_28,
    OBJ_TYPE_29,
    OBJ_TYPE_2A,
    OBJ_TYPE_2B,
    OBJ_TYPE_2C,
    OBJ_TYPE_2D,
    OBJ_TYPE_2E,
    OBJ_TYPE_2F,
    OBJ_TYPE_30,
    OBJ_TYPE_31,
    OBJ_TYPE_32,
    OBJ_TYPE_33,
    OBJ_TYPE_SCREEN_EFFECT, /* 0x34: the screen effects (game/Effects/ColourFrameBuffer/colourframebuffer.c) */
    OBJ_TYPE_35,
    OBJ_TYPE_36,
    OBJ_TYPE_37,
    OBJ_TYPE_38,
    OBJ_TYPE_39,
    OBJ_TYPE_3A,
    OBJ_TYPE_3B,
    OBJ_TYPE_3C,
    OBJ_TYPE_3D,
    OBJ_TYPE_3E,
    OBJ_TYPE_3F,
    OBJ_TYPE_40,
    OBJ_TYPE_41,
    OBJ_TYPE_42,
    OBJ_TYPE_43,
    OBJ_TYPE_44,
    OBJ_TYPE_45,
    OBJ_TYPE_46,
    OBJ_TYPE_47,
    OBJ_TYPE_48,
    OBJ_TYPE_49,
    OBJ_TYPE_4A,
    OBJ_TYPE_4B,
    OBJ_TYPE_4C,
    OBJ_TYPE_4D,
#if VERSION >= VERSION_US
    OBJ_TYPE_4E, /* a second rope row (as 0x2F): not in debug */
#endif
    OBJ_TYPE_4F,
#if VERSION >= VERSION_US
    OBJ_TYPE_PLAYER_MARKER, /* 0x50 */
#endif
    OBJ_TYPE_TEXTBOX, /* 0x51: the text boxes (game/Text/TextBox/textbox.c) */
    OBJ_TYPE_52,
    OBJ_TYPE_53,
    OBJ_TYPE_54,
    OBJ_TYPE_55,
    OBJ_TYPE_56,
    OBJ_TYPE_57,
    OBJ_TYPE_58,
    OBJ_TYPE_59,
    OBJ_TYPE_5A,
    OBJ_TYPE_5B,
    OBJ_TYPE_5C,
    OBJ_TYPE_5D,
    OBJ_TYPE_5E,
    OBJ_TYPE_5F,
    OBJ_TYPE_60,
    OBJ_TYPE_61,
    OBJ_TYPE_62,
    OBJ_TYPE_63,
    OBJ_TYPE_64,
    OBJ_TYPE_65,
    OBJ_TYPE_66,
    OBJ_TYPE_67,
    OBJ_TYPE_COUNT /* gObjectTypes entries, lists per gObjectLists row */
};

/*
 * Object type descriptor, gObjectTypes[type] (game/Effects/ObjectList/objectlist). Each type's handlers take that type's own object
 * struct, so the one-argument handlers (unk0, unk4, unkC, destroy, free: the object) are declared without a
 * prototype. draw, drawBegin, drawEnd and handleEvent keep theirs: their calls pass an s16 view or a u8
 * event type, and the calls only match with those parameter types in scope.
 * So IDO warns (709) at the entries of those four fields whose handler takes a more specific object type
 * than EffectHeader *. This is expected: it is the original form (IDO accepts it, and the ROM matches), and
 * a cast in each handler only hides it. tools/warncheck.py keeps the total number of warnings from rising.
 */
typedef struct ObjType {
    /* 0x00 */ void (*update)();
    /* 0x04 */ void (*preUpdate)();
    /* 0x08 */ Gfx *(*draw)(Gfx *gfx, EffectHeader *obj, s16 view);
#if VERSION >= VERSION_US
    /* 0x0C */ void (*preDraw)(); /* added after the debug build: the offsets below are 4 less there */
#endif
    /* 0x10 */ Gfx *drawBeginDL;
    /* 0x14 */ Gfx *(*drawBegin)(Gfx *gfx, s32 type, s32 list, s16 view);
    /* 0x18 */ void (*unk18)(void);
    /* 0x1C */ void (*handleEvent)(EffectHeader *obj, s32 event, u8 eventType);
    /* 0x20 */ Gfx *(*drawEnd)(Gfx *gfx, s32 type, s16 view);
    /* 0x24 */ Gfx *drawEndDL;
    /* 0x28 */ void (*destroy)();
    /* 0x2C */ void (*free)();
    /* 0x30 */ s8 drawMode;
    /* 0x31 */ u8 pad31[3];
} ObjType; // size 0x34 (debug 0x30)

/* A positional sound slot of init/Audio/DynamicSound/dynamicsound.c (gVoiceSlots); a handle's low 4 bits are its slot. */
typedef struct {
    /* 0x0 */ u16 handle;
#if VERSION >= VERSION_US
    /* 0x2 */ u16 nextHandle;  /* handed out next, then advanced by 16 */
#endif
    /* 0x4 */ u16 sound;       /* bit 15: reserved (debug: 0x2) */
#if VERSION >= VERSION_US
    /* 0x6 */ u16 unk6;
#endif
    /* 0x8 */ SndState *voice; /* debug: 0x4 */
} SoundSlot;

/* Positional sound records (init/Audio/DynamicSound/dynamicsound.c). A record callback runs each update with the values about to be
 * applied and may change them; returning nonzero stops the record. */
typedef struct SoundRecord SoundRecord;
typedef s32 (*SoundRecordCallback)(SoundRecord *record, s32 *active, u32 *volume, s32 *pan, s32 *cents, s32 *mix,
                                   u16 *sound);

/* A positional sound being tracked by sound_updateRecords (dynamicSounds, up to 32).
 * original: struct AlSSound (rom_debug_struct.c); field names are Rare's labels with spaces as underscores,
 * except mix and the members of the two callback parameter unions. */
struct SoundRecord {
    /* 0x00 */ u16 sample;
    /* 0x02 */ s16 x;
    /* 0x04 */ s16 y;
    /* 0x06 */ s16 z;
    /* 0x08 */ u16 distance_max;
    /* 0x0A */ s16 distance_loudest;
    /* 0x0C */ s32 max_volume;
    /* 0x10 */ u32 flags; /* see init/Audio/DynamicSound/dynamicsound.c */
    /* 0x14 */ SoundRecordCallback callback_ptr;
    /* 0x18 */ union {
        void *ptr;
        Actor *owner;   /* the object the sound follows (sound_followOwnerCallback, sound_followOwnerAnimsCallback,
                         * effect_updateTankSound) */
        s32 timer;      /* countdown (sound_chirpCallback, sound_fadeOutCallback) */
        s32 delay;      /* low half: countdown; high half: the sound held back meanwhile */
        u16 half[2];
        Camera *camera; /* the aiming camera (camera_onZoomSound, camera_onLookSound) */
        struct Bullet *bullet; /* weapon_bulletSoundCallback */
    } callback_param1;
    /* 0x1C */ union {
        s32 val;        /* sound_followOwnerCallback: the owner's unique_id in the low byte */
        Actor *obj;     /* the object the delayed sound plays on (sound_actorSound1DelayCallback, game/Audio/ObjectSound/objectsound.c) */
        u16 *ids;       /* sound_followOwnerAnimsCallback: 0-terminated list of the owner's animation ids (Actor.unk84) */
        u32 bits;       /* camera_onZoomSound: bit 31 the sound kind, bits 0-23 the last zoom; camera_onLookSound: bits 24-31 a
                         * frame count, bits 0-23 the last aim key; effect_updateTankSound: bits 0-6 the state, 7 fading in,
                         * 8-15 the fade volume, 16-27 a timer */
    } callback_param2;
    /* 0x20 */ s16 pitch_shift_cent;
    /* 0x22 */ u8 pan;     /* last pan sent to the voice; bit 7 is the fx-mix bit */
    /* 0x23 */ u8 mix;
    /* 0x24 */ u16 sound_id; /* voice handle */
    /* 0x26 */ u16 current_volume; /* u16: the Oct 2000 struct viewer loads it with lhu */
    /* 0x28 */ u16 distance_current; /* the same */
    /* 0x2A */ u8 pad2A[2];
    /* 0x2C */ f32 pitch;
}; /* size 0x30 */

struct SHORTS {
    s16 unk0;
    s16 unk2;
};

struct WORD {
    s32 unk0;
};

/* Per model-type definition, gModelDefs[id] (loaded by model_loadDef; freed by collision_freeObjectModels with its
 * allocation starting 0x10 bytes earlier). An ExpressionTableHeader (game/Face/Expression/expression) sits 8 bytes before it.
 * Only the fields the code reads are typed; the full size is unknown (at least 0x40). */
typedef struct ModelDef {
    /* 0x00 */ s16 aimHeight;       // aim top point, above the aim bone (aim_updatePoints)
    /* 0x02 */ s16 shadowSize;
    /* 0x04 */ u8  subModelCount;
    /* 0x05 */ u8  subModelList;    // index into gSubModelLists
    /* 0x06 */ s16 rootOffsetY;
    /* 0x08 */ u8  texture[2][3];   // texture per eye slot (Actor.unk6C) and state
    /* 0x0E */ u16 bodyRadius;
    /* 0x10 */ s16 bodyHeight;
    /* 0x12 */ u8  drawType;
    /* 0x13 */ u8  pad13;
    /* 0x14 */ s16 headHeight;
    /* 0x16 */ u8  pad16;
    /* 0x17 */ u8  viewAngle;       // width of the spotting cone, in 1/256 turns
    /* 0x18 */ u8  unk18;
    /* 0x19 */ u8  unk19;
    /* 0x1A */ s16 unk1A;           // unscaled body cylinder, with unk1C/unk1E (actor_setScale: Actor.bodyRadius/bodyHeight/bodyOffsetY)
    /* 0x1C */ s16 unk1C;
    /* 0x1E */ s16 unk1E;
    /* 0x20 */ s16 hitRadius;       // unscaled hit cylinder (actor_setScale: Actor.hitRadius/hitHeight/hitOffsetY)
    /* 0x22 */ s16 hitHeight;
    /* 0x24 */ s16 hitOffsetY;
    /* 0x26 */ u8  aimBone;
    /* 0x27 */ u8  headBone;
    /* 0x28 */ u8  flags;
    /* 0x29 */ u8  boneRemapList;   // 1-based index into gBoneRemapLists, 0 = none
    /* 0x2A */ u16 defaultCullDistance; // Actor.cullDistance when SpawnRecord.cullDistance is 0
    /* 0x2C */ s8  headYaw[2];      // head turn range: yaw one way / the other (aim_turnHead)
    /* 0x2E */ s8  headPitch[2];    // pitch up / down
    /* 0x30 */ s8  aimReach;        // aim point along the aim bone's z axis
    /* 0x31 */ u8  pad31[2];
    /* 0x33 */ s8  bouncePercent;
    /* 0x34 */ s32 impactSound;
    /* 0x38 */ u8  extraModelCount;
    /* 0x39 */ u8  unk39;
    /* 0x3A */ u8  aimHalfWidth;    // aim side points along the aim bone's x axis
    /* 0x3B */ u8  swapTextureDefault[2]; // default Actor.swapTexture[0..1]
    /* 0x3D */ u8  pad3D;
    /* 0x3E */ u16 cullDistance;    // actor_updateCulling: out of the view, the actor still counts as in view while
                                    // view_testCylinderInView's distance is at most this (0 = Actor.bodyRadius, 1 = 0, else this * scale_xz)
} ModelDef;

/* Idle animation state of an ActorCtl (ActorCtl.idle, 0x58). While an actor stands still it plays
 * short "sequences" of frames, picked at random while avoiding the ones played most recently. */
typedef struct {
    /* 0x0 */ u8  active;
    /* 0x1 */ u8  holdFrames;  // frames left before the next sequence frame
    /* 0x2 */ u16 timer;       // time spent idle in the current phase
    /* 0x4 */ u8  sequence;    // index into gIdleSequences, 0 = none
    /* 0x5 */ u8  frame;       // position within the sequence
    /* 0x6 */ u8  frameFlags;  // flags of the frame applied last
    /* 0x7 */ u8  recent[5];   // most recently played sequences, newest first
    /* 0xC */ u8  phase;
    /* 0xD */ u8  phaseCount;  // sequences played in the current phase
    /* 0xE */ s16 delay;
} IdleState; // size 0x10

/* A triangle of three s16 vertices: an actor's floor triangle, collision hits (game/Collision/Probe/probe). */
typedef struct CollisionTri {
    /* 0x00 */ Vec3s v[3];
} CollisionTri; // size 0x12

/* Result of a ray cast: collision_castRay (level mesh, then the actors' collision cylinders or models). */
typedef struct RayHit {
    /* 0x00 */ Actor *obj;                  // actor hit (hitType 2/3), else NULL
    /* 0x04 */ f32 dist;                    // distance from origin to pos; -1.0f: no hit
    /* 0x08 */ Vec3f pos;                   // hit point (entry point on an actor)
    /* 0x14 */ Vec3f centre;                // model hit (hitType 3): centre of the part hit
    /* 0x20 */ Vec3f far;                   // exit point on an actor; = pos on a level-mesh hit
    /* 0x2C */ Vec3f origin;                // the ray
    /* 0x38 */ Vec3f dir;
    /* 0x44 */ CollisionTri tri;            // level triangle hit (hitType 1)
    /* 0x56 */ u16 bone;                    // model hit: bone of the part hit
    /* 0x58 */ u8 part;                     // model hit: part hit
    /* 0x59 */ u8 hitType;                  // 0 none, 1 level mesh, 2 actor cylinder, 3 actor model
    /* 0x5A */ u8 index;                    // model hit: index from collision_rayHitSpheres
    /* 0x5B */ u8 pad5B;
    /* 0x5C */ struct WorldObject *surface; // level-mesh hit on an object surface, else NULL
    /* 0x60 */ s32 material;                // level-mesh hit: surface material
} RayHit; // size 0x64

/* Per-character control block (Actor.mv, 0x1C0 bytes, allocated for player-controlled and
 * scripted characters): movement state, controller input, rope riding, idle animation and the
 * first-person aim state.
 * original: mv_struct (rom_debug_struct.c, reached through movement_move "->mv"); the Oct 2000
 * layout equals US. Field names in Rare's spelling come from that viewer. */
typedef struct {
    /* 0x000 */ f32 actual_speed;
    /* 0x004 */ s32 duck_tilt;       // nonzero suppresses the walk lean (game/Actor/Movement/movement.c)
    /* 0x008 */ s16 pissed_up;
    /* 0x00A */ u8  pissed_amount;   // not accessed by US code
    /* 0x00B */ u8  pissed_cycle;
    /* 0x00C */ u8  pissed_stumble;
    /* 0x00D */ u8  pssd_is_pissing;
    /* 0x00E */ u16 pissed_walk;
    /* 0x010 */ u16 pissed_angle;   // the debug viewer reads it unsigned (lhu)
    /* 0x012 */ s16 pssd_waist_tilt;
    /* 0x014 */ u16 pssd_waist_wobble;
    /* 0x016 */ u8  pissed_hangover;
    /* 0x017 */ u8  env_suit;
    /* 0x018 */ s16 unk18;
    /* 0x01A */ u8  injured;
    /* 0x01B */ u8  ind_cnt;         // original label "ind.cnt."
    /* 0x01C */ f32 water_up;
    /* 0x020 */ u8  water_attribs;
    /* 0x021 */ u8  unk21;
    /* 0x022 */ s8  unk22;
    /* 0x023 */ s8  door_walkf_time;
    /* 0x024 */ s16 gun_before_reload;
    /* 0x026 */ u8  break_stun;
    /* 0x027 */ u8  jump_on_char;
    /* 0x028 */ f32 swing_xvel;
    /* 0x02C */ f32 swing_zvel;
    /* 0x030 */ s8  gpoint;
    /* 0x031 */ u8  prop;
    /* 0x032 */ u16 walk_attrib;
    /* 0x034 */ u16 lockAngle;   // walk_attrib & 2: the input angle snaps to this axis (binary angle)
    /* 0x036 */ u8  over_edge;
    /* 0x037 */ u8  dwalk;
    /* 0x038 */ s32 old_keys;
    /* 0x03C */ u8  turn;
    /* 0x03D */ u8  pad3D;
    /* 0x03E */ u16 xslopeangle;
    /* 0x040 */ f32 lean_last;
    /* 0x044 */ s8  camjolt;
    /* 0x045 */ u8  pad45;
    /* 0x046 */ s16 bitten;
    /* 0x048 */ s16 lockout;
    /* 0x04A */ s8  chased;
    /* 0x04B */ s8  chasing;
    /* 0x04C */ u16 press_angle;
    /* 0x04E */ u8  transport;
    /* 0x04F */ u8  transport_surface;
    /* 0x050 */ s8  unk50;
    /* 0x051 */ u8  land_floor;
    /* 0x052 */ u8  use_cam_butt;
    /* 0x053 */ u8  hang_ledge;
    /* 0x054 */ s8  side;
    /* 0x055 */ s8  save_done;
    /* 0x056 */ u8  unk56;
    /* 0x057 */ u8  unk57;
    /* 0x058 */ IdleState idle;
    /* 0x068 */ u16 unk68;
    /* 0x06A */ u8  unk6A;          // read by debug only: actor_updateSlopeTilt returns at once while set
    /* 0x06B */ u8  grabState;      // stage of being held by a grabbing prop (prop_grabAndSwingCharacter, prop_grabAndLowerCharacter); 0 = not held
    /* 0x06C */ s16 holdX;      // held position (s16 world units)
    /* 0x06E */ s16 holdY;
    /* 0x070 */ s16 holdZ;
    /* 0x072 */ u16 context_exclude_time;
    /* 0x074 */ u8  context_a;
    /* 0x075 */ u8  context_b;
    /* 0x076 */ u8  context_z;
    /* 0x077 */ u8  rt_context_a;
    /* 0x078 */ u8  rt_context_b;
    /* 0x079 */ u8  rt_context_z;
    /* 0x07A */ u8  cont_zone_ind;
    /* 0x07B */ u8  inst_context;
    /* 0x07C */ u8  defaultContext; // the context used while context_b (without bit 0x80) is 0
    /* 0x07D */ u8  matrix_physics;
    /* 0x07E */ u16 unk7E;
    /* 0x080 */ s16 unk80;
    /* 0x082 */ s16 unk82;
    /* 0x084 */ u8  bot;
    /* 0x085 */ s8  stick_x;    // this frame's controller input
    /* 0x086 */ s8  stick_y;
    /* 0x087 */ u8  pad87;
    /* 0x088 */ u16 prevButtons;  // buttons of the previous frame
    /* 0x08A */ u16 buttons;
    /* 0x08C */ u16 pressedButtons;  // bot/scripted newly pressed buttons (copied to gActorPressedButtons)
    /* 0x08E */ s8  buttonsTimer;    // frames until a bot's scripted `buttons` are released
    /* 0x08F */ s8  pressedButtonsTimer; // frames until pressedButtons is cleared
    /* 0x090 */ f32 unk90;
    /* 0x094 */ u8  wearingGasMask;  // 1 while the gas mask is on (event_setWearingGasMask)
    /* 0x095 */ u8  ladder;
    /* 0x096 */ u8  unk96;
    /* 0x097 */ u8  ladderFromTop;   // the ladder was grabbed from its top (game/Zone/ZoneState/zonestate.c)
    /* 0x098 */ u8  rope;            // rope index (rope_findById), 0 = none
    /* 0x099 */ u8  pad99[3];
    /* 0x09C */ struct Rope *ropePtr;     // rope being ridden, or NULL
    /* 0x0A0 */ f32 ropeProgress;      // 0..1 along the rope
    /* 0x0A4 */ u8  padA4[4];
    /* 0x0A8 */ f32 ropeSwingForce;
    /* 0x0AC */ u8  ropeSwingAngle;
    /* 0x0AD */ u8  ropeSwingTimer;
    /* 0x0AE */ u8  ropeNode;
    /* 0x0AF */ u8  aimTargetTimer; // 0x78 while aiming at a character (multiplayer), counted down by gFrameTicks
    /* 0x0B0 */ RayHit rayHit;    // last aim or shot ray cast (collision_castRay)
    /* 0x114 */ s16 height;      // cached size from actor_computeSize
    /* 0x116 */ s16 width;
    /* 0x118 */ s16 depth;
    /* 0x11A */ u8  weapon_status;
    /* 0x11B */ u8  spawnIndex;
    /* 0x11C */ struct BoneChain *boneChain;
    /* 0x120 */ u8  death_State;
    /* 0x121 */ u8  unk121;
    /* 0x122 */ u8  respawnReady; // multiplayer: the dead player may respawn now (A pressed, a bot after 181 ticks, ...)
    /* 0x123 */ u8  unk123;
    /* 0x124 */ s16 deathTimer;      // countdown for death_State 2 and 7 (game/Actor/KillRespawn/killrespawn.c)
    /* 0x126 */ s16 deathTime;       // ticks since death_State left 0
    /* 0x128 */ u8  tankFlags;    // tank (the tank match (LEVEL_WMP_TANK) and the camera-aim path; tank.c:572-575 sets and clears 0x40): bits that mp_updatePickups, tank.c and command 0x70 (ACTOR_CMD_CHANGE_TANK_FLAGS) use
    /* 0x129 */ s8  targetIndex;  // index into movement_obj, < 0 for none
    /* 0x12A */ s8  aimMiss;      // bot: 1 while its shots miss on purpose (mp_updateBotAttack; tank.c leads the target short)
    /* 0x12B */ u8  pad12B;
    /* 0x12C */ u16 itemRemaining; // what is left of the current pickup: ticks, or shells for item 0x10
    /* 0x12E */ u8  pad12E[2];
    /* 0x130 */ Vec3f aimDir;
    /* 0x13C */ Vec3f aimEye;
    /* 0x148 */ Vec3f aimTarget;
    /* 0x154 */ u8  pad154[0xC];
    /* 0x160 */ Vec3f savedCameraEye;                /* the first-person eye (Camera.eye just placed by camera_getAimEye) saved on entering first-person aim; restored on the next snap by camera_easeYawBehind */
    /* 0x16C */ f32 aimYaw;
    /* 0x170 */ f32 aimPitch;
    /* 0x174 */ f32 aimYawTarget;
    /* 0x178 */ f32 aimPitchTarget;
    /* 0x17C */ f32 aimYawVel;
    /* 0x180 */ f32 aimPitchVel;
    /* 0x184 */ f32 aimZoom;
    /* 0x188 */ f32 aimZoomY;
    /* 0x18C */ f32 savedCameraYaw;                  /* degrees: Camera.CameraAngle saved with savedCameraEye; 999.0f = none saved */
    /* 0x190 */ s32 aimZone;
    /* 0x194 */ u8  aimReset;
    /* 0x195 */ s8  being_sniped;
    /* 0x196 */ s8  being_s_char;
    /* 0x197 */ u8  SniperState;      // nonzero while aiming in first person (our earlier name: aimState)
    /* 0x198 */ u8  AimState;        // copied from Camera.DoingAim (game/Camera/camera_camera.c)
    /* 0x199 */ u8  shotCount;
    /* 0x19A */ u8  numGrenades;
    /* 0x19B */ u8  GrenadeThrowState;
    /* 0x19C */ u16 GrenadeTimer;
    /* 0x19E */ u16 ReloadTimer;
    /* 0x1A0 */ u16 unk1A0;
    /* 0x1A2 */ u16 gunRecoil;       // >> 8 = recoil pitch kick (Camera.LastGunRecoil, walk lean)
    /* 0x1A4 */ u16 gunRecoilVel;    // added to gunRecoil each tick while firing
    /* 0x1A6 */ u16 extraHeight;     // collision height an attachment adds (attach_applyOwnerEffects; actor_computeSize)
    /* 0x1A8 */ u8  skippedTime;
    /* 0x1A9 */ u8  unk1A9;
    /* 0x1AA */ s16 shotsfired;
    /* 0x1AC */ u8  on_fire;
    /* 0x1AD */ u8  headShot;
    /* 0x1AE */ s8  ammo_count;
    /* 0x1AF */ s8  touchRadiusScale; // in 1/64: prop_pulseUntilTouched's touch radius is 100 * touchRadiusScale / 64
    /* 0x1B0 */ s8  lastSpawnIndex;   // last multiplayer spawn point used
    /* 0x1B1 */ u8  unk1B1;
    /* 0x1B2 */ u8  unk1B2;
    /* 0x1B3 */ u8  unk1B3;
    /* 0x1B4 */ u8  deferredActions; // requests run, then cleared, by the per-frame loop in game/Actor/ActorActions/actoractions.c: 1 actor_castAimRay, 2 fire (by rt_context_b), 4/8 particle_castGunRay(0/1)
    /* 0x1B5 */ u8  pad1B5[3];
    /* 0x1B8 */ f32 gunPitch;        // tracked vehicle gun elevation, degrees (game/Weapon/Tank/tank.c)
    /* 0x1BC */ f32 gunYaw;          // tracked vehicle gun heading, degrees in [0, 360)
} ActorCtl; // size 0x1C0

/*
 * ActorCtl.weapon_status (original name): the state of the item that the character takes out, holds and puts away
 * (the weapons, and the gas mask). actor_tryStartBAction sets 1 with a draw anim and 3 with a put-away anim; the
 * grenade context also sets 3 with its throw anim. The anim's event_createPartSet moves 1 to 2, and its
 * event_removePartSet sets 0. Most interruptions (stun, water, an item change) set 0; some keep 3 so the remove event
 * still runs. event_setWeaponStatus and actor command 0x8C set the value from data (event 157 seen with 1, 2, 3).
 */
enum WeaponStatus {
    WEAPON_STATUS_NONE = 0,         // nothing held and no change in progress
    WEAPON_STATUS_DRAWING = 1,      // the draw anim plays; its event_createPartSet attaches the item
    WEAPON_STATUS_READY = 2,        // the item is attached and usable (aim, fire, sniper view)
    WEAPON_STATUS_PUTTING_AWAY = 3  // the item leaves the hand under an anim (put away, or a grenade thrown); B is masked;
                                    // the anim's event_removePartSet takes the item off
};

/*
 * ActorCtl.context_b, rt_context_b and defaultContext (original names): the B-button context. A zone or a script sets
 * context_b (bit 0x80 locks it against zones: text_queueObjectText, text_lockObjectText); the per-frame caller in
 * game/Actor/ActorMotion/actormotion.c picks the context (it forces some of them) and actor_updateContextB runs it;
 * rt_context_b is the context in progress. A context id is a text id too (text_queueObjectText, text_isAvailable).
 * In multiplayer each held item is a context (mp_getItemAttachSet). A value without a clear meaning stays a number.
 */
enum ContextB {
    CONTEXT_B_NONE = 0x00,
    CONTEXT_B_PISS = 0x03,            // B starts pissing (pssd_is_pissing, trail_spawnPissTrail); B again stops
    CONTEXT_B_TEXT = 0x1A,            // B opens text gContextTextId (text_openContextText(0)); 0x2A is another text context
    CONTEXT_B_TURRET = 0x1B,          // forced while attached to MODEL_BEEHIVE_TURRET or MODEL_MACHINE_GUN_TURRET
    CONTEXT_B_SWORD = 0x21,           // the item is PART_SET_SWORD: draw anim 0x120, put-away anim 0x121
    CONTEXT_B_CHAINSAW = 0x22,        // the item is PART_SET_CHAINSAW: draw anim 0x15D, put-away anim 0x15E
    CONTEXT_B_GRENADE = 0x26,         // GrenadeThrowState 1-4: PART_SET_GRENADE, or PART_SET_STICK_GRENADE for two Tediz models
    CONTEXT_B_PUT_ON_ENV_SUIT = 0x27, // sets env_suit and forced_lod 6 once; from then the caller forces CONTEXT_B_ENV_SUIT
    CONTEXT_B_BOMB = 0x3A,            // GrenadeThrowState 5-7: carries and throws PART_SET_BOMB_BLACK (set 0x9F in LEVEL_WMP_RAPTOR)
    CONTEXT_B_ENV_SUIT = 0x3C         // forced while env_suit is set
};

/* One 0x30-byte entry of the level's spawn table gSpawnRecords; Actor.spawn points at the one it came from. */
typedef struct SpawnRecord {
    /* 0x00 */ u16 flags;
    /* 0x02 */ u8  removed;      // 1: removed, collision_trySpawnRecord does not spawn it
    /* 0x03 */ u8  interaction_state;
    /* 0x04 */ u8  type;         // model id, 0xFF for none
    /* 0x05 */ u8  unk5;
    /* 0x06 */ s16 x;
    /* 0x08 */ s16 y;
    /* 0x0A */ s16 z;
    /* 0x0C */ u8  angle;        // high byte of the facing angle
    /* 0x0D */ u8  intelwalk;
    /* 0x0E */ u8  unkE;         // low nibble: starting energy; 0x80: no fall damage (actor_landNonPlayer)
    /* 0x0F */ u8  turnRate;     // the spawned actor's moveTurnRate and faceTurnRate
    /* 0x10 */ u8  drawFlags;    // copied to Actor.drawFlags; bits 0-1: the model data mode (collision_initModelData)
    /* 0x11 */ u8  family;
    /* 0x12 */ u8  unk12;
    /* 0x13 */ u8  attachedObject; // packed Actor.attachedObject: bit 7 -> 0x8000, low 7 bits the object
    /* 0x14 */ s16 unk14;
    /* 0x16 */ u8  pad16[0x2];
    /* 0x18 */ s32 objFlags;     // copied to the object's noshove
    /* 0x1C */ u8  nearRangeDefault;
    /* 0x1D */ u8  sightRange;
    /* 0x1E */ u8  pad1E[0x2];
    /* 0x20 */ f32 xz_scale;
    /* 0x24 */ f32 y_scale;
    /* 0x28 */ u8  unique_id;
    /* 0x29 */ u8  partSet;      // 1-based index into gPartSets, 0 for none
    /* 0x2A */ u16 cullRadius;   // 0 = always drawn (actor_isVisible)
    /* 0x2C */ u16 cullDistance; // Actor.cullDistance: 0 = the model's default, 1 = 0 (collision_applyModelDefaults)
    /* 0x2E */ u8  keepTime;     // seconds (x30 frames) to keep the model's gModelUnloadTimers counter; 0xFF = never set
    /* 0x2F */ u8  maxLights;    // 0: 5 for player 0, else 3 (collision_allocActorLights)
} SpawnRecord; // size 0x30

/* One point of a level path (8 bytes). gSpawnPaths[n] points at path n: a centre point followed by
 * gSpawnPathCounts[n] - 1 waypoints. */
typedef struct PathPoint {
    /* 0x0 */ s16 x;
    /* 0x2 */ s16 y;
    /* 0x4 */ s16 z;
    /* 0x6 */ u16 param; /* point 0: radius / 8 of the path's area; later points: speed */
} PathPoint; // size 0x8

/* Per-player stats, read and written through player_getStat / player_setStat (game/Player/PlayerStats/playerstats). */
typedef struct PlayerStats {
    /* 0x00 */ s32 character; /* the player's character choice (it picks the spawn type, game/Level/SpawnTable/spawntable) */
    /* 0x04 */ s32 unk4;
    /* 0x08 */ s8 lives;  /* 0..100; one is lost on each death (game/Actor/KillRespawn/killrespawn) */
    /* 0x09 */ s8 health; /* 0..99 */
    /* 0x0A */ u8 unkA;
    /* 0x0B */ u8 padB;
    /* 0x0C */ s32 score; /* >= 0; multiplayer: kills and points; single player: Conker's cash */
    /* 0x10 */ u8 pad10[0xC];
} PlayerStats; // size 0x1C

/* gMatchState (0x20C bytes, defined in game/Player/PlayerStats/playerstats, cleared by player_initMatch): match state. */
typedef struct MatchState {
    /* 0x000 */ s32 mode;      /* indexes gModePlayerCounts (player count); 1 = two views */
    /* 0x004 */ PlayerStats players[18]; /* indexed by player number; 18 fit before playerMask */
    /* 0x1FC */ u8  pad1FC[0xC];
    /* 0x208 */ u16 playerMask; /* bit per player */
    /* 0x20A */ u8  pad20A[2];
} MatchState; // size 0x20C

/* Text resource loaded by rom_loadPathTable: the text, then the MP3 track ids (bank 0x16, see mp3_startTrack) played one per page. */
typedef struct TextResource {
    /* 0x0 */ char *text;
    /* 0x4 */ s32 textSize;   /* in bytes */
    /* 0x8 */ u16 *sounds;
    /* 0xC */ u32 soundsSize; /* in bytes */
} TextResource;

/* Text box setup: a message-table entry, or one supplied by the caller (see text_createBox). */
typedef struct TextBoxConfig {
    /* 0x00 */ s32 flags;
    /* 0x04 */ s32 text;            /* message table index, or the string itself when supplied */
    /* 0x08 */ u8 numPages;         /* strings in the text, separated by NULs */
    /* 0x09 */ u8 objIndex;         /* movement_obj object the box belongs to */
    /* 0x0A */ u8 unkA;
    /* 0x0B */ u8 padB;
    /* 0x0C */ f32 worldX;          /* projected to screen when not TEXTBOX_SCREEN_POS */
    /* 0x10 */ f32 worldY;
    /* 0x14 */ f32 worldZ;
    /* 0x18 */ f32 *screenXPercent; /* TEXTBOX_SCREEN_POS placement */
    /* 0x1C */ f32 *screenYPercent;
    /* 0x20 */ f32 *anglePercent;
    /* 0x24 */ s16 unk24;
    /* 0x26 */ u16 duration;
    /* 0x28 */ u8 r;
    /* 0x29 */ u8 g;
    /* 0x2A */ u8 b;
    /* 0x2B */ u8 cutsceneOnly;     /* box is removed unless gCutsceneStates[0] == 1 */
    /* 0x2C */ void (*callback)(struct TextBoxConfig *config, s32 page, s32 state);
} TextBoxConfig; // size 0x30

/* Object type OBJ_TYPE_TEXTBOX, 0x74 bytes. */
typedef struct {
    /* 0x00 */ u8 type;
#ifdef NATIVE_PORT /* port: phase 6, view padded by real offsets (question 49): a game view of EffectHeader, padded by the real offset of flags, so source stays on EffectHeader.flags and config lands after the header */
    /* 0x01 */ u8 pad1[(int)__builtin_offsetof(EffectHeader, flags) - 1];
#else
    /* 0x01 */ u8 pad1[0xC];
#endif
    /* 0x0D */ u8 source;           /* 0: D_800DD254 text, 1: D_800DD258 text, 2: caller string */
    /* 0x0E */ u8 visible;
    /* 0x0F */ u8 unkF;
    /* 0x10 */ TextBoxConfig *config;
    /* 0x14 */ u8 noInput;          /* set for caller-supplied configs; disables button input */
    /* 0x15 */ u8 state;            /* TEXTBOX_STATE_* */
    /* 0x16 */ s16 timer;
    /* 0x18 */ s16 fadeTimer;
    /* 0x1A */ u8 textAlpha;
    /* 0x1B */ u8 bubbleAlpha[3];
    /* 0x1E */ u8 bubbleIndex;
    /* 0x1F */ u8 placed;           /* screen position taken from the world point */
    /* 0x20 */ s8 page;
    /* 0x21 */ u8 pad21[3];
    /* 0x24 */ u8 *text;            /* current page */
    /* 0x28 */ f32 scale;
    /* 0x2C */ f32 scaleSpeed;
    /* 0x30 */ f32 halfTextWidth;
    /* 0x34 */ f32 halfTextHeight;
    /* 0x38 */ f32 width;
    /* 0x3C */ f32 height;
    /* 0x40 */ f32 x;               /* anchor (tip of the tail) */
    /* 0x44 */ f32 y;
    /* 0x48 */ f32 bodyX;           /* scaled body position */
    /* 0x4C */ f32 bodyY;
    /* 0x50 */ f32 centerX;         /* unscaled body position: the text origin */
    /* 0x54 */ f32 centerY;
    /* 0x58 */ f32 angle;           /* direction from the anchor to the body, radians */
    /* 0x5C */ f32 anchorX;
    /* 0x60 */ f32 anchorY;
    /* 0x64 */ f32 baseX;
    /* 0x68 */ f32 baseY;
    /* 0x6C */ f32 yaw;             /* object heading relative to the camera, degrees */
    /* 0x70 */ f32 bubbleX;
} TextBox;

/* Animation playback state (Actor.anim, ModelAttachment.anim). Every field pair is indexed by
 * channel: [0] is the current animation, [1] the previous one, kept for blending (actor_loadAnimFrames loads
 * the frames of both channels in one loop). Actors allocate only the first 0x3E0 bytes (game/Collision/RayCast/raycast);
 * animated models (game/Anim/AnimInstance/animinstance, used by ModelAttachment) also use the fields past that (size 0x3F8). */
typedef struct AnimInstance {
    /* 0x000 */ void (*callback)(void); // called once when playback reaches the last frame
    /* 0x004 */ u16 anim[2];        // bit 15: hold on the last frame
    /* 0x008 */ f32 frame[2];
    /* 0x010 */ f32 speed[2];
    /* 0x018 */ f32 numFrames[2];   // playback end
    /* 0x020 */ f32 start[2];       // playback start (loop point)
    /* 0x028 */ s32 frameRom[2];    // ROM address of the frame data; 0: no animation loaded
    /* 0x030 */ u8 *frameBuf[2];    // this frame's data, DMAed by actor_loadAnimFrames
    /* 0x038 */ s8  nextFrameOffset[2]; // offset of the next frame in frameBuf (0: none)
    /* 0x03A */ s16 blendStep;      // blend step: 500 / blend frames
    /* 0x03C */ s16 blendTimer;     // blend countdown from 0x3FF; both channels are used while > 0
    /* 0x03E */ u8  pad3E[2];
    /* 0x040 */ u8  header[2][0x1D0]; // the animation's data header: [3] frame count, [5] frame size, [8] frame step - 1
    /* 0x3E0 */ f32 (*matrices[2])[4]; // model transform, one per frame buffer; set by the owner
    /* 0x3E8 */ Mtx *partMtx[2];    // numParts matrices, one array per frame buffer
    /* 0x3F0 */ void *bones;      // bone table (AttachModelHeader.bones; anim_buildBoneMatrices)
    /* 0x3F4 */ u8  numParts;
    /* 0x3F5 */ u8  bank;           // animation bank passed to actor_startAnimState
    /* 0x3F6 */ u8  partMtxReady;   // set once the part matrices have been built
} AnimInstance; // size 0x3F8

/* One animation of a model's animation table (gModelAnimTables[id]); assetId == 999 ends the table. */
typedef struct ActorAnim {
    /* 0x0 */ u16 assetId; // the clip's entry in its bank; >= 30000 stops the anim
    /* 0x4 */ s32 offset; // relative to the table until model_relocateAnimTable relocates it
} ActorAnim; // size 0x8

/* The 16 bytes before a model's animation table (loaded as offsets, made absolute by model_loadAnimTable). */
typedef struct AnimHeader {
    /* 0x0 */ struct ScriptEntry *scripts;            // A28B0: script id -> script
    /* 0x4 */ const struct HitReaction *hits;           // 83300: hit-reaction table (actor_getHitReactions)
    /* 0x8 */ struct ActorReaction *reactions;   // 83300: reaction entries
    /* 0xC */ u32 reactionsSize;                      // byte size of reactions
} AnimHeader; // size 0x10

/* A path keyframe: a point the track's actor moves through (gSeqPathKeys[scene][track][key]). */
typedef struct {
    /* 0x0 */ s16 x;
    /* 0x2 */ s16 y;
    /* 0x4 */ s16 z;
    /* 0x6 */ u16 linear;  // nonzero: straight segment to the next key, else Catmull-Rom curve
} SeqPathKey; // size 0x8

/* What a scene track drives (gSeqTrackInfos[scene][track]). */
typedef struct SeqTrackInfo {
    /* 0x0 */ u16 type;     // 1 = camera, 2 = an object (collision_findObjectById), 3 = an actor (gfx_findObjectById)
    /* 0x2 */ u8 targetId;  // object / actor id for types 2 and 3
    /* 0x3 */ u8 refId;     // types 1 and 6: the track index, object id or actor id that targetId selects
    /* 0x4 */ s16 yOffset;
    /* 0x6 */ s16 unk6;
} SeqTrackInfo; // size 0x8

/* The header in front of an animation table from gModelAnimTables. */
#define ANIM_HEADER(anims) ((AnimHeader *)(anims) - 1)

/*
 * Part set ids: the 1-based index into gPartSets that collision_createPartSet, collision_removePartSet, attach_find
 * and ModelAttachment.setId take. A name rests on the code that uses the set and on its picture in the part-set
 * gallery (tools/dyntrace --gallery). A set without a clear identity stays a number.
 */
enum PartSetId {
    PART_SET_GAS_MASK = 0x17,       // model 0x42 at bone 12 (the head)
    PART_SET_ARMY_HELMET = 0x23,    // model 0x85 at bone 12; hides bones 0x6000 (effect_attachArmyHelmet)
    PART_SET_KNIFE = 0x28,          // model 0x21 at bone 9 (the hand); the item of context 0x14, whose thrown knife is set 0x2A
    PART_SET_GRENADE = 0x2C,        // model 0x4C at bone 4; the grenade of CONTEXT_B_GRENADE (actor_throwGrenade)
    PART_SET_CIGAR = 0x44,          // model 0x1D at bone 12; worn with PART_SET_ARMY_HELMET
    PART_SET_CHAINSAW = 0x56,       // model 0x37 at bone 9; the item of CONTEXT_B_CHAINSAW
    PART_SET_SWORD = 0x58,          // model 0x3A at bone 9; the item of CONTEXT_B_SWORD
    PART_SET_STICK_GRENADE = 0x64,  // model 0x4B at bone 4; the grenade of MODEL_TEDIZ_VARIANT_2 and MODEL_TEDIZ_BROAD_SHOULDERED_VARIANT
    PART_SET_BOMB_BLACK = 0x86      // a MODEL_BOMB child object (ACTOR_TYPE_BOMB) at bone 9; CONTEXT_B_BOMB
};

/* Position/rotation offset of a ModelAttachment from its owner's joint. */
typedef struct AttachmentOffset {
    /* 0x00 */ f32 x;
    /* 0x04 */ f32 y;
    /* 0x08 */ f32 z;
    /* 0x0C */ f32 rotX;
    /* 0x10 */ f32 rotY;
    /* 0x14 */ f32 rotZ;
} AttachmentOffset;

/* A model attached to a game object; doubly linked list headed by gAttachments (game/Attach/Attachment/attachment). */
typedef struct ModelAttachment {
    /* 0x00 */ u8 ownerId;            // unique_id of the owning Actor
    /* 0x01 */ u8 model;              // model id; also selects the per-model hooks
    /* 0x02 */ u8 bone;               // owner joint matrix the model follows
    /* 0x03 */ u8 alpha;
    /* 0x04 */ u8 flags;
    /* 0x05 */ u8 updated;            // set by the update pass; not drawn before that
    /* 0x06 */ u8 setId;              // attachment set id (see collision_createPartSet)
    /* 0x07 */ u8 handler;            // index into the gAttachHooks per-frame callbacks
    /* 0x08 */ u8 ownsVtx;            // vtx[] are private copies that must be freed
    /* 0x09 */ u8 loaded;
    /* 0x0A */ u16 ownerStates[3];    // if set, kept only while owner->unk84 is one of these
    /* 0x10 */ u8 pad10[3];
    /* 0x13 */ u8 hiddenDLists;       // bit i set: display list i is not drawn
    /* 0x14 */ u8 numDLists;
    /* 0x15 */ u8 unk15;
    /* 0x16 */ u8 unk16;
    /* 0x17 */ s8 animBank;           // -1, or the animation set passed to anim_createInstance
    /* 0x18 */ u16 seg6Id;            // resolved by texture_getAddress into segment 6
    /* 0x1A */ u16 seg7Id;            // resolved by texture_getAddress into segment 7
    /* 0x1C */ u16 timer;             // frames left to live; 0xFFFF = forever
    /* 0x1E */ u16 parentSet;         // nonzero: follows a matrix of another attachment set
    /* 0x20 */ u16 parentMtx;
    /* 0x22 */ s16 rotZ;
#ifdef NATIVE_PORT /* port: phase 6, four-byte slot (question 7): the model file stores one word per display list */
    /* 0x24 */ u32 *dlists;
#else
    /* 0x24 */ Gfx **dlists;
#endif
    /* 0x28 */ void *vtx[2];          // segment 1 data, one per frame buffer
    /* 0x30 */ s32 normals;           // the model's vertex normals (AttachModelHeader.normals)
    /* 0x34 */ Mtx *mtx;              // two matrices, one per frame buffer
    /* 0x38 */ s32 hookState;         // per-model hook state (F4890 flash: frames left)
    /* 0x3C */ s32 hookState2;        // per-model hook state (F4890 flash: brightness 0..255)
    /* 0x40 */ f32 scale;
    /* 0x44 */ AttachmentOffset *offset;
    /* 0x48 */ AnimInstance *anim;
    /* 0x4C */ void *reflMtx[2];      // mirrored matrices, one per frame buffer (game/Model/Reflection/reflection)
    /* 0x54 */ struct ModelAttachment *next;
    /* 0x58 */ struct ModelAttachment *prev;
} ModelAttachment; // size 0x5C

/* Node of the attachment list an actor keeps at 0x2F4 (game/Effects/ActorAttachments/actorattachments.c: effect_attach attaches,
 * effect_findAttachmentByType finds by type, effect_findAttachmentByHandle finds by handle). */
typedef struct Attachment {
    /* 0x00 */ EffectHeader header;         // object-list node (effect_newObject)
    /* 0x10 */ void *handle;                // the attached thing; what it is depends on `type`
    /* 0x14 */ struct Attachment *next;
    /* 0x18 */ struct Attachment *prev;
    /* 0x1C */ s16 type;                    // index into gAttachmentTypes
} Attachment;

/* Attachment types form a tree (first child / next sibling), so a message sent to a type
 * also reaches attachments of its subtypes. gAttachmentTypes holds one per type. */
typedef struct AttachmentType {
    /* 0x0 */ s16 messageHandler;           // index into gAttachMessageFuncs, or -1
    /* 0x2 */ s16 destroyHandler;           // index into gAttachDestroyFuncs, or -1
    /* 0x4 */ s16 firstChild;               // -1 terminates
    /* 0x6 */ s16 nextSibling;              // -1 terminates
} AttachmentType;

/* Defined by the files that use them. */
struct CamData;
struct TimedEvent;

/* Aim and trail points an actor keeps at 0x1A4 (filled in by aim_updatePoints). */
typedef struct ActorAimPoints {
    /* 0x00 */ s16 x;
    /* 0x02 */ s16 y;
    /* 0x04 */ s16 z;
    /* 0x06 */ s16 topY;
    /* 0x08 */ s16 side[2][3]; // points pushed out to either side (trails are emitted from them)
    /* 0x14 */ s8  dir[3];     // facing direction in 1/256 units
} ActorAimPoints; // size 0x18

/* Result of a floor/ceiling probe: collision_probeFloorSurfABSet0Cached (probe down from a point) / collision_initHitFromObject (an actor's floor). */
typedef struct CollisionHit {
    /* 0x00 */ f32 height;            // y of the surface hit
    /* 0x04 */ CollisionTri tri;      // the triangle hit
    /* 0x16 */ u8 pad16[2];
    /* 0x18 */ s32 material;
    /* 0x1C */ u8 flags;              // 1: solid (level mesh, or object surface with viewFlags 0x80), 2: height within the probe's limit, 4: tri is valid
    /* 0x1D */ u8 source;             // collision set that produced the hit: 1 level mesh, 2-4 object surface sets (3: particles splash)
    /* 0x1E */ u8 pad1E[2];
    /* 0x20 */ struct WorldObject *surface; // object surface hit (source 2-4), else NULL
} CollisionHit; // size 0x24

/* Per-actor vertex morph state (Actor.morph): blends from keyframe `prev` to keyframe `cur`. */
typedef struct VtxMorphState {
    /* 0x0 */ f32 blend; // 0.0f (prev) .. 1.0f (cur)
    /* 0x4 */ f32 rate;  // blend increase per tick
    /* 0x8 */ u8  prev;
    /* 0x9 */ u8  cur;
    /* 0xA */ u8  hold;  // counts down once the blend has reached 1.0f
} VtxMorphState; // size 0xC

/*
 * Actor.character_type: the model id, also in baseCharacterType and modelIds. It is the index of gModelDefs and of
 * the other per-model tables (187 models); 0xFF is no model. Only some ids have a name; the others stay numbers.
 * Hex, as the code tests them.
 * The census of 2026-11-28 (tools/dyntrace --focus) took screenshots of the models. The maintainer reviewed every
 * model id with these screenshots (2026-11-29) and gave the names from his knowledge of the game. He named and
 * corrected more ids from their Conker Explorer views (viewer/, 2026-11-29). The evidence that a reviewer can run
 * again is the census rerun command or the explorer view link `#/a/t/1/<id>` of each model (in the PRs).
 * MODEL_CONKER_LOD1-4: Conker's sub-model list D_8009CDD0 (game/Collision/PartSets/partsets.c) is 0x00-0x04, 0x82,
 * 0x96, so 0x01-0x04 are Conker's LOD models 1-4. MODEL_CONKER_MECH_SUIT (0x82) is an extra model in that list and in
 * the list of 0x96; the census shows Conker's head in its cockpit.
 * Pairs that the census separated by hiding one model: MODEL_RON_THE_PAINTPOT (0x2C) and MODEL_REG_THE_PAINTBRUSH
 * (0x2D; aim_findTarget: the paintbrush does not target the paint pot), and MODEL_EARTHWORM (0x3E) and MODEL_MR_BARREL
 * (0x7F).
 * Notes on names that the pictures do not fully show:
 * - MODEL_TEDIZ_VARIANT_2 (0x75): a plain teddy bear with no uniform.
 * - MODEL_TEDIZ_VARIANT_1 (0x74) and MODEL_TEDIZ_VARIANT_3 (0x7A): not photographed. The game swaps 0x74 to 0x5A
 *   within frames, and 0x7A draws only a shadow. Their names come from the Tediz group (gCharacterTypeGroups row 1).
 * - MODEL_LAVA_BALL (0x33): a small glowing orange lump. The piss trail puts it out as it puts out the flames of
 *   MODEL_FIRE_IMP (trail_spawnPissImpact).
 * - MODEL_ENEMY_BAT (0x9B): dark pictures of a black winged creature with yellow eyes. The code puts it in a spawn
 *   group with the brown bat 0x50 and MODEL_CONKER_BAT (gCharacterTypeGroups row 3).
 */
enum CharacterType {
    MODEL_CONKER = 0x00,
    MODEL_CONKER_LOD1 = 0x01,
    MODEL_CONKER_LOD2 = 0x02,
    MODEL_CONKER_LOD3 = 0x03,
    MODEL_CONKER_LOD4 = 0x04,
    MODEL_WASP = 0x05, // first id of the wasp group (gModelAnimGroup4); 0xAD-0xAF are wasps too
    MODEL_RAREWARE = 0x06,
    MODEL_QUEEN_BEE = 0x07,
    MODEL_BULLFISH_BRUTE = 0x08,
    MODEL_VAULT_DOOR = 0x09,
    MODEL_CATFISH = 0x0A,
    MODEL_FRANKY_PITCHFORK = 0x0C,
    MODEL_HAYSTACK = 0x0D,
    MODEL_CORN_BAG = 0x0E,
    MODEL_RED_LADY_COG = 0x0F,
    MODEL_ROCKMAN = 0x10,
    MODEL_WEASEL_GUARD_TALL_VARIANT = 0x11,
    MODEL_TURRET_SEARCHLIGHT = 0x12,
    MODEL_BEEHIVE = 0x13,
    MODEL_WEASEL_GUARD_SHORT_SHIELD_VARIANT = 0x14,
    MODEL_WOODEN_CRATE = 0x15,
    MODEL_UGA_BUGA_BLUE_HEADGEAR = 0x16,
    MODEL_MR_BIG_COG = 0x17,
    MODEL_METAL_BOX = 0x18,
    MODEL_GRIM_REAPER_SCROLL = 0x19,
    MODEL_CATFISH_REMAINS = 0x1A,
    MODEL_FRAYED_ROPE = 0x1C,
    MODEL_CROSSBOW = 0x1D,
    MODEL_GIANT_FEMALE_BOX = 0x1E,
    MODEL_COLLAPSING_WOODEN_PLANK_BRIDGE = 0x1F,
    MODEL_CHEESE = 0x20,
    MODEL_BULL = 0x21,
    MODEL_MARVIN_THE_MOUSE = 0x22,
    MODEL_BEEHIVE_TURRET = 0x23,
    MODEL_WHIRLPOOL = 0x24,
    MODEL_POO_BALL = 0x25,
    MODEL_MARVINS_BONES = 0x26,
    MODEL_MARVINS_BODY = 0x27,
    MODEL_TANK = 0x28,
    MODEL_CLANG_GOBLIN = 0x29,
    MODEL_THE_BOILER = 0x2B,
    MODEL_RON_THE_PAINTPOT = 0x2C,
    MODEL_REG_THE_PAINTBRUSH = 0x2D,
    MODEL_ROLLED_UP_ROCKMAN = 0x2E,
    MODEL_BONE_CROSSBOW = 0x2F,
    MODEL_MONK_GOBLIN_STONE_TABLET = 0x30,
    MODEL_MONK_GOBLIN = 0x31,
    MODEL_UGA_DEITY_TONGUE = 0x32,
    MODEL_LAVA_BALL = 0x33,
    MODEL_TNT_IMP = 0x34,
    MODEL_SKELETAL_HAND = 0x35,
    MODEL_DINO_BABY = 0x36,
    MODEL_FRANKY_PITCHFORK_HUNG_ON_ROPE = 0x37,
    MODEL_ROCKMAN_BOW_TIE = 0x38,
    MODEL_WOODEN_BAR_STOOL = 0x39,
    MODEL_FIRE_IMP = 0x3A,
    MODEL_WEASEL_PATTERNED_SHIRT = 0x3B,
    MODEL_MONEY = 0x3C,
    MODEL_EXTINGUISHED_FIRE_IMP = 0x3D,
    MODEL_EARTHWORM = 0x3E,
    MODEL_GREEN_HANGING_OOZE = 0x3F,
    MODEL_MONEY_ALTERNATE = 0x40,
    MODEL_ANVIL = 0x41,
    MODEL_FLAMETHROWER_IMP = 0x42,
    MODEL_DUNG_BEETLE = 0x44,
    MODEL_HAYBOT_COMBAT_EYE = 0x45,
    MODEL_BLUE_LADY_COG = 0x46,
    MODEL_ROBO_SPIDER = 0x47,
    MODEL_HIGGINS_BOAT = 0x49,
    MODEL_SUBMARINE = 0x4A,
    MODEL_HAYBOT_COMBAT_ARMOR = 0x4B,
    MODEL_GREEN_LADY_COG = 0x4C,
    MODEL_AERIAL_BOMB = 0x4D,
    MODEL_TURRET_BARRELS = 0x4E,
    MODEL_TEDIFUNKIN_U47_ICBM = 0x4F,
    MODEL_BAT_BROWN = 0x50,
    MODEL_SEVERED_HAYBOT_TORSO = 0x51,
    MODEL_CARL_AND_QUENTIN = 0x52,
    MODEL_RAPTOR = 0x53,
    MODEL_BUGA_THE_KNUT = 0x54,
    MODEL_NINTENDO = 0x56,
    MODEL_MONEY_BAG = 0x57,
    MODEL_SHC_SOLDIER = 0x58,
    MODEL_RED_LEOPARD_LOINCLOTH = 0x59,
    MODEL_TEDIZ = 0x5A,
    MODEL_PRIVATE_RODENT = 0x5B,
    MODEL_MILITARY_PARACHUTE = 0x5C,
    MODEL_MILITARY_PLANE_TAIL_SECTION = 0x5D,
    MODEL_HEINRICH = 0x5E,
    MODEL_TEDIZ_AMMUNITION_BELT = 0x5F,
    MODEL_HANGING_METAL_BOX = 0x60,
    MODEL_SMALL_METAL_BOX = 0x61,
    MODEL_SEVERED_HAYBOT_HAND = 0x63,
    MODEL_SEVERED_UGA_BUGA_TORSO = 0x64,
    MODEL_SEVERED_UGA_BUGA_LEGS = 0x65,
    MODEL_AMMO_BOX = 0x66,
    MODEL_MILITARY_PLANE = 0x67,
    MODEL_JUGGA = 0x69,
    MODEL_BONE = 0x6A,
    MODEL_ELECTRIC_EEL = 0x6B,
    MODEL_SUNFLOWER = 0x6C,
    MODEL_MR_KING_BEE = 0x6D,
    MODEL_CROSSBOW_WITH_LASER = 0x6E,
    MODEL_NINTENDO_CHAINSAWED = 0x6F,
    MODEL_GREGG_THE_GRIM_REAPER_SCYTHE = 0x70,
    MODEL_BROWN_SACK = 0x71,
    MODEL_BERRI = 0x72,
    MODEL_CANNON_BARREL = 0x73,
    MODEL_TEDIZ_VARIANT_1 = 0x74,
    MODEL_TEDIZ_VARIANT_2 = 0x75,
    MODEL_PANTHER_KING = 0x76,
    MODEL_TANK_LARGE = 0x77,
    MODEL_WASP_LARVA = 0x78,
    MODEL_COW = 0x79,
    MODEL_TEDIZ_VARIANT_3 = 0x7A,
    MODEL_REAGAN = 0x7B,
    MODEL_POPPET = 0x7C,
    MODEL_FRANKY_PITCHFORK_SEVERED_HEAD = 0x7D,
    MODEL_FLASHLIGHT = 0x7E,
    MODEL_MR_BARREL = 0x7F,
    MODEL_SHC_SOLDIER_VARIANT = 0x80,
    MODEL_MECHANICAL_IRIS_DOOR = 0x81,
    MODEL_CONKER_MECH_SUIT = 0x82,
    MODEL_BAZOOKA_ROCKET = 0x83,
    MODEL_DO_NOT_PUSH_BUTTON = 0x84,
    MODEL_FIRST_AID_BOX = 0x85,
    MODEL_DON_WEASO = 0x86,
    MODEL_SHC_SERGEANT = 0x87,
    MODEL_UGA_BUGA_RED_TUNIC = 0x88,
    MODEL_BOMB = 0x89,
    MODEL_MACHINE_GUN_TURRET = 0x8A,
    MODEL_SCARECROW = 0x8B,
    MODEL_KEY = 0x8C,
    MODEL_TEDIZ_DOCTOR = 0x8D,
    MODEL_THE_GROTESQUE = 0x8E,
    MODEL_BRONTOSAURUS = 0x8F,
    MODEL_UGA_BUGA_SUNGLASSES = 0x90,
    MODEL_ROCKWOMAN = 0x91,
    MODEL_MIGHTY_POO = 0x92,
    MODEL_SWEET_CORN = 0x93,
    MODEL_DANGLING_ELECTRICAL_CABLE = 0x94,
    MODEL_POO_HAND = 0x95,
    MODEL_CONKER_MATRIX_OUTFIT = 0x96,
    MODEL_BERRI_MATRIX_OUTFIT = 0x97,
    MODEL_WEASEL_BLACK_HELMET_AND_UNIFORM = 0x98,
    MODEL_PROFESSOR_VON_KRIPLESPAC = 0x99,
    MODEL_CONKER_BAT = 0x9A,
    MODEL_ENEMY_BAT = 0x9B,
    MODEL_VILLAGER_BROWN_HAT = 0x9C,
    MODEL_VILLAGER_STRIPED_BONNET = 0x9D,
    MODEL_MECHANICAL_FISH_BOMB = 0x9E,
    MODEL_ZOMBIE_DARK_SUIT = 0x9F,
    MODEL_ZOMBIE_PURPLE_DRESS = 0xA0,
    MODEL_HEINRICH_INNER_JAW = 0xA1,
    MODEL_COUNT_BATULA_BAT = 0xA2,
    MODEL_FRAYED_TRAPEZE_ROPE_SWING = 0xA3,
    MODEL_COUNT_BATULA = 0xA4,
    MODEL_RAPTOR_RED = 0xA5,
    MODEL_BONE_WORM = 0xA6,
    MODEL_CONKER_BOUND_IN_ROPE = 0xA7,
    MODEL_FLAG_GREEN = 0xA8,
    MODEL_FLAG_RED = 0xA9,
    MODEL_LIGHTNING_BOLT = 0xAA,
    MODEL_RAPTOR_EGG = 0xAB,
    MODEL_BRASS_BALL = 0xAC,
    MODEL_WASP_WAYNE = 0xAD,
    MODEL_LARGE_WASP = 0xAE,
    MODEL_THIN_WASP = 0xAF,
    MODEL_SHC_SERGEANT_VARIANT = 0xB0,
    MODEL_TEDIZ_BROAD_SHOULDERED_VARIANT = 0xB1,
    MODEL_GREGG_THE_GRIM_REAPER_HOODED = 0xB2,
    MODEL_MARVIN_THE_MOUSE_PATCHED_UP = 0xB3,
    MODEL_GREGG_THE_GRIM_REAPER_WITHOUT_ROBE = 0xB4,
    MODEL_BARTENDER = 0xB5,
    MODEL_COW_RIB_CAGE = 0xB6,
    MODEL_WEASEL_BAND_DOUBLE_BASS = 0xB7,
    MODEL_WEASEL_BAND_CLARINET = 0xB8,
    MODEL_WEASEL_BAND_DRUMMER = 0xB9,
    MODEL_BOMB_SILVER = 0xBA
};

/*
 * Actor.moveMode: how actor_updateChaseAi (game/Actor/ActorMotion/actormotion.c) moves the actor. The script
 * move commands (game/Script/ObjScript/objscript.c) set it. The AI treats 14-16 as MOVE_MODE_CHASE and 17 as
 * MOVE_MODE_WAYPOINT, plus their own differences. 6, 7, 8 and 12 have no name yet.
 */
enum MoveMode {
    MOVE_MODE_WAYPOINT = 0,               // to the current waypoint; on arrival steps waypoint by waypointStep and ends the move
    MOVE_MODE_CHASE = 1,                  // at movement_obj[targetIndex]; gives up beyond sightRange, sets the target's mv->chased
    MOVE_MODE_FLEE = 2,                   // away from the target, weaving; sets the target's mv->chasing
    MOVE_MODE_FOLLOW = 3,                 // at the target, without the chase give-up, chased flag or near trigger
    MOVE_MODE_LEAP_TO_WAYPOINT = 4,       // aimed at the waypoint, no turn rate or acceleration (script_leapToWaypoint)
    MOVE_MODE_ORBIT_WAYPOINT = 5,         // circles the waypoint: offset orbitRadius * 16 along unk86, which steps by orbitStep
    MOVE_MODE_TO_TARGET = 9,              // straight at the target, without the target checks (leash, near trigger, give-up)
    MOVE_MODE_WAYPOINT_WATCH_TARGET = 10, // as MOVE_MODE_WAYPOINT, and the near trigger and leash run against the target
    MOVE_MODE_WAYPOINT_NO_ADVANCE = 11,   // to the waypoint; arrival neither steps the waypoint nor ends the move
    MOVE_MODE_TURN_ANIM = 13,             // playing a turn animation (actor_startTurnAnim)
    MOVE_MODE_CHASE_3D = 14,              // chase that also follows the target's height (flyers, path followers)
    MOVE_MODE_CHASE_NO_LEASH = 15,        // chase that goes on when the target leaves the path area
    MOVE_MODE_INTERCEPT = 16,             // chase at the target's position ahead by its speed (interceptSpeed)
    MOVE_MODE_WAYPOINT_WEAVE = 17         // waypoint move that weaves from side to side by scriptTimer
};

/*
 * Actor.type (original name `type`): the index into gActorUpdateHandlers (game/Actor/Movement/movement.c), which
 * holds 43 handlers (0-42). A spawn record's interaction_state gives the first value. Each name comes from its
 * update handler and from the code that sets or tests the value; the census of 2026-11-28 (tools/dyntrace --census
 * and --focus) shows the models that use the runtime values. A value without a clear meaning stays a number:
 * 3, 6, 7, 10, 11, 14, 15, 17-20, 22, 23, 26, 29, 32, 34, 36, 37, and 44 and 46 (past the end of the table).
 */
enum ActorType {
    ACTOR_TYPE_NONE = 0,                  // a free movement_obj slot: no handler, every actor loop skips it
    ACTOR_TYPE_PLAYER = 1,                // actor_updatePlayer: a pad-driven player
    ACTOR_TYPE_COMMON = 2,                // actor_updateCommon: the common NPC and object update
    ACTOR_TYPE_PROJECTILE = 4,            // event_spawnProjectile; homes on homingTarget
    ACTOR_TYPE_INERT = 5,                 // empty handler: kept, not updated (an eliminated player; func_15145A50)
    ACTOR_TYPE_FADING_OUT = 8,            // actor_fadeOutAndRemove: fade command 6 removes it
    ACTOR_TYPE_FLYER = 9,                 // holds a hover height and chases (wasps, bats); type 7 (func_150B12FC) also hovers
    ACTOR_TYPE_PATH_FOLLOWER = 12,        // actor_updatePathFollower; also the race bots
    ACTOR_TYPE_DEATH_EFFECT = 13,         // actor_handleDeath: its model's death effect keeps the actor
    ACTOR_TYPE_WHIRLPOOL = 16,            // drags a swimming player down and round its centre
    ACTOR_TYPE_FLYING_PLAYER = 21,        // player_updateFlying: a pad-steered flying player
    ACTOR_TYPE_ROLLING = 24,              // turns the distance moved into tilt, with a rolling sound
    ACTOR_TYPE_REMOVE_IF_DEAD = 25,       // actor_removeIfDead
    ACTOR_TYPE_REMOVE_AT_ANIM_END = 27,   // actor_removeAtAnimEnd
    ACTOR_TYPE_WEAPON_PROP = 28,          // actor_updateWeaponProp: follows its holder (attach_char)
    ACTOR_TYPE_TANK = 30,                 // weapon_updateTank
    ACTOR_TYPE_MOUNT = 31,                // actor_updateMount: a ridden animal
    ACTOR_TYPE_ANIM_PROJECTILE = 33,      // event_spawnAnimProjectile
    ACTOR_TYPE_HIDDEN = 35,               // weapon_updateHidden: hidden, then actor_updateCommon
    ACTOR_TYPE_BOMB = 38,                 // counts down taskint[0], then blasts and removes itself
    ACTOR_TYPE_FROZEN_UNTIL_REMOVAL = 39, // actor_freezeUntilRemoval
    ACTOR_TYPE_SPIN_DOWN = 40,            // effect_killAndSplitActor, actor_updateSpinDown
    ACTOR_TYPE_OVER_EDGE = 41,            // actor_startOverEdge, actor_updateOverEdge
    ACTOR_TYPE_SINK_AWAY = 42,            // actor_updateSinkAway
    ACTOR_TYPE_CAMERA_PROBE = 45          // the stack Actor of the camera's wall probe (cameraocclusion.c); no handler
};

/* The game actor: the 0x32C-byte entries of movement_obj (D_800CC2D0). original: movement_move (rom_debug_struct.c);
 * Oct 2000 had it 4 bytes shorter (the insertion is somewhere in 0x174-0x1C3). */
struct Actor {
    /* 0x000 */ s32 type;                   // enum ActorType
    /* 0x004 */ u8  character_type;
    /* 0x005 */ u8  drawtype;
    /* 0x006 */ u8  baseCharacterType;
    /* 0x007 */ u8  alpha;
    /* 0x008 */ u8  targetAlpha;
    /* 0x009 */ u8  fadeStep;
    /* 0x00A */ u8  fadeMode;
    /* 0x00B */ u8  playerAlphas[4]; // one per player
    /* 0x00F */ u8  playerFadeBits; // per-player bits (<< 4: seen by player i)
    /* 0x010 */ u16 cullDistance; // from the model definition, or the spawn record override (game/Collision/RayCast/raycast)
    /* 0x012 */ u16 updateCount; // updates while active (actor_updateAll)
    /* 0x014 */ f32 xpos;
    /* 0x018 */ f32 ypos;
    /* 0x01C */ f32 zpos;
    /* 0x020 */ f32 yspd;
    /* 0x024 */ f32 ygrav;
    /* 0x028 */ f32 shad;
    /* 0x02C */ f32 old_xpos;
    /* 0x030 */ f32 old_ypos;
    /* 0x034 */ f32 old_zpos;
    /* 0x038 */ s16 killHeight;
    /* 0x03A */ s8  hopSpeed;
    /* 0x03B */ u8  unique_id;
    /* 0x03C */ f32 speed;
    /* 0x040 */ f32 theta;
    /* 0x044 */ f32 stickspeed;
    /* 0x048 */ f32 speedup;
    /* 0x04C */ f32 animsp;
    /* 0x050 */ f32 wantanimsp;   // not accessed in US code
    /* 0x054 */ f32 bodyLean;     // player lean in degrees, eased by mv->lean_last each update (actor_updatePlayer); drives lean_angle and the body bone commands
    /* 0x058 */ u8 *animBankTable; // ROM table [2][bank] of the animation bank (rom_findPath)
    /* 0x05C */ u32 basemtx;
    /* 0x060 */ s16 texScroll;
    /* 0x062 */ s16 texScrollSpeed;
    /* 0x064 */ s8  eventWaitTimer;
    /* 0x065 */ u8  attach_char;
    /* 0x066 */ u8  drawFlags;  // &0xC light mode, 0x10 no blob shadow, 0x20 never culled, 0x80 not in the inside test (from SpawnRecord.drawFlags)
    /* 0x067 */ u8  pad67;
    /* 0x068 */ u8  swapTexture[2]; // texture bound to segments 10 and 11 (actor_bindSwapTextures)
    /* 0x06A */ u8  eyeClosed[2]; // per eye, toggled by blinking
    /* 0x06C */ u8  eyeCode[2];   // >= 10: set by the current expression
    /* 0x06E */ u8  blinkTimer;
    /* 0x06F */ u8  expression;   // current expression index
    /* 0x070 */ u8  defaultExpression;
    /* 0x071 */ u8  expressionPriority;
    /* 0x072 */ u16 expressionTimer; // 0xFFFF = no timeout, 0xFFFE = frozen
    /* 0x074 */ u8  cullMask;
    /* 0x075 */ s8  pad75;
    /* 0x076 */ u16 angle;  // moving_angle
    /* 0x078 */ u16 fangle;
    /* 0x07A */ u16 langle;  // facing angle
    /* 0x07C */ u16 mod_angle;
    /* 0x07E */ u8  unk7E;
    /* 0x07F */ u8  count1;  // counter
    /* 0x080 */ u8  count2;  // counter
    /* 0x081 */ u8  count3;  // counter
    /* 0x082 */ u8  count4;  // counter
    /* 0x083 */ u8  count5;
    /* 0x084 */ union {
        u16 uh;
        u8  ub[2];
    }   animseq;
    /* 0x086 */ u8  unk86;
    /* 0x087 */ u8  unk87;
    /* 0x088 */ u8  unk88;
    /* 0x089 */ u8  norun;
    /* 0x08A */ u8  nojump;
    /* 0x08B */ u8  pad8B;
    /* 0x08C */ u16 soundHandle1; /* sound handle of slot 1 (sound_playActorSound1) */
    /* 0x08E */ u16 soundHandle2; /* sound handle of slot 2 (sound_playActorSound2) */
    /* 0x090 */ s16 unk90;    // set from SpawnRecord.unk14 (collision_spawnObject); effect_updateRideableActor saves bodyRadius here and restores it
    /* 0x092 */ u16 attachedObject;
    /* 0x094 */ s32 hiddenParts;
    /* 0x098 */ s32 unk98;     // blacked-out display-list mask
    /* 0x09C */ u32 hiddenBones;
#if VERSION >= VERSION_US
    /* 0x0A0 */ u32 fogColor;  // packed ARGB; in fog mode 1 a pointer to an f32 percentage
#else
    /* 0x0A0 */ s32 fogColor;  // packed ARGB; in fog mode 1 a pointer to an f32 percentage
#endif
    /* 0x0A4 */ u8  fogMode;
    /* 0x0A5 */ u8  fogLevel;  // fade level, or pulse phase in modes 4/5
    /* 0x0A6 */ u8  fogRate;
    /* 0x0A7 */ u8  fogFade;   // pulse fade-out, 0xFF = full
    /* 0x0A8 */ u8  unkA8;
    /* 0x0A9 */ u8  unkA9;
    /* 0x0AA */ u8  speedPercent;
    /* 0x0AB */ u8  unkAB;
    /* 0x0AC */ u8  modelLoadFlags;
    /* 0x0AD */ u8  inwater;
    /* 0x0AE */ u8  waterJumpTimer; // player updates left after the jump out of the water (12; actor_tickTimers): less deceleration
    /* 0x0AF */ u8  padAF;
    /* 0x0B0 */ s8  floatDepth;
    /* 0x0B1 */ u8  padB1;
    /* 0x0B2 */ u16 underwaterTime;  // time the head has been under water (drowning past 1560)
    /* 0x0B4 */ f32 lastEventTime; // animation time of the last timed event (event_runTimedEvents)
    /* 0x0B8 */ f32 vtilt;
    /* 0x0BC */ f32 unkBC;
    /* 0x0C0 */ f32 wantspeed;
    /* 0x0C4 */ f32 lean_angle;
    /* 0x0C8 */ f32 rootOffsetY;
    /* 0x0CC */ s16 heightOffset;
    /* 0x0CE */ s16 targetHeightOffset;
    /* 0x0D0 */ u8  doing_hit;
    /* 0x0D1 */ s8  padD1;
    /* 0x0D2 */ s16 hitRadius;   // hit cylinder (actor_setScale, actor_testAttack): radius,
    /* 0x0D4 */ s16 hitHeight;   // ... height,
    /* 0x0D6 */ s16 hitOffsetY;  // ... centre height above the position,
    /* 0x0D8 */ s16 hitOffsetZ;  // ... and centre offset on the actor's local axes (actor_rotateOffset)
    /* 0x0DA */ s16 hitOffsetX;
    /* 0x0DC */ f32 hitRadiusOverHeight;
    /* 0x0E0 */ f32 hitHeightOverRadius;
    /* 0x0E4 */ s16 bodyRadius;  // body cylinder (actor_updateBodyRatios, collisions in game/Actor/ActorMotion/actormotion)
    /* 0x0E6 */ s16 bodyHeight;
    /* 0x0E8 */ s16 bodyOffsetY; // its centre's height above the position (scaled by scale_y)
    /* 0x0EA */ u16 unkEA;
    /* 0x0EC */ f32 bodyRadiusOverHeight;
    /* 0x0F0 */ f32 bodyHeightOverRadius;
    /* 0x0F4 */ s32 mvmt_control;
    /* 0x0F8 */ s32 noshove;
    /* 0x0FC */ s32 hitSound;
    /* 0x100 */ u8  unk100;
    /* 0x101 */ u8  unk101;
    /* 0x102 */ u8  unk102;
    /* 0x103 */ u8  unk103;
    /* 0x104 */ u8  stunned;
    /* 0x105 */ u8  stunnednum;
    /* 0x106 */ u8  stunnedseq;
    /* 0x107 */ u8  ivehitit;
    /* 0x108 */ u8  lastVictim;   // slot of the last actor hit | 0x80
    /* 0x109 */ u8  unk109;
    /* 0x10A */ u8  lastAttacker; // slot of the last attacker | 0x80
    /* 0x10B */ u8  reactionFlags; // hit reaction: 1 no early recovery, 2 keep facing, 4 turn away, 0x20 bitten, 0x40 thrown-up spin, 0x80 immunity (actor_applyHit, actor_advanceReaction)
    /* 0x10C */ s16 reactionTimer; // also the carry height * 100 of a carried actor (actor_moveToHost)
    /* 0x10E */ u8  deathReaction; // 1..0xEF: instead of dying, knockback with reaction kind (& 0x7F), once; >= 0xF0: none, no death puff
    /* 0x10F */ u8  unk10F;
    /* 0x110 */ u8  slideState;
    /* 0x111 */ u8  pad111;
    /* 0x112 */ u16 slopeAngle; // downhill direction of the floor (a binary angle, not a steepness)
    /* 0x114 */ f32 doingHitTimer;
    /* 0x118 */ f32 waterHeight;      // water surface height under the actor; -10000 when there is none
    /* 0x11C */ f32 prevWaterHeight;  // waterHeight of the previous frame
    /* 0x120 */ s16 zoneWaterHeight;
    /* 0x122 */ u8  spriteSize;
    /* 0x123 */ u8  noBlobShadow;
    /* 0x124 */ u8  owner;
    /* 0x125 */ u8  imune;
    /* 0x126 */ u8  homingTarget; // movement_obj index that a homing projectile steers toward
    /* 0x127 */ u8  playernumber;
    /* 0x128 */ u8  team;
    /* 0x129 */ u8  unk129;
    /* 0x12A */ u8  unk12A;
    /* 0x12B */ u8  pad12B;
    /* 0x12C */ s16 unk12C;
    /* 0x12E */ u16 pad12E;
    /* 0x130 */ u32 pad130;
    /* 0x134 */ u8  morphTarget;
    /* 0x135 */ u8  morphDuration;
    /* 0x136 */ u8  spriteTexture;
    /* 0x137 */ u8  ledgeState;    // player: 0 none, 1 hanging from a ledge, 2 climbing up, 0xFF reset to 0 at the start of actor_updatePlayer (actor_updatePlayer, actor_updatePlayerControls)
    /* 0x138 */ u8  speccnt;
    /* 0x139 */ u8  idleRequest;      // requested idle sequence (anim_pickIdleSequence)
    /* 0x13A */ u8  idleRequestTimer; // its countdown
    /* 0x13B */ u8  unk13B;
    /* 0x13C */ u8  lifting;
    /* 0x13D */ u8  carried;
    /* 0x13E */ u8  hostAngleOffset;
    /* 0x13F */ u8  listpos; // index of its spawn record in gSpawnRecords, 0xFF = none
    /* 0x140 */ u8  unk140;
    /* 0x141 */ u8  pad141[0x3];
    /* 0x144 */ SpawnRecord *listpos_ptr; // the spawn record this actor came from
    /* 0x148 */ f32 unk148;
    /* 0x14C */ f32 scale_xz;
    /* 0x150 */ f32 scale_y;
    /* 0x154 */ f32 targetScaleXz;
    /* 0x158 */ f32 targetScaleY;
    /* 0x15C */ f32 scaleStep;
    /* 0x160 */ u16 shadow_size;  // shadow size, scaled by scale_xz (game/Shadow/BlobShadow/blobshadow)
    /* 0x162 */ u8  sliding;
    /* 0x163 */ u8  pad163;
    /* 0x164 */ f32 ob_slopex;
    /* 0x168 */ f32 ob_slopey;
    /* 0x16C */ f32 ob_overslopex;
    /* 0x170 */ f32 ob_overslopey;
    /* 0x174 */ f32 unk174;
    /* 0x178 */ f32 unk178;
#if VERSION >= VERSION_US
    /* 0x17C */ f32 ceilingY; // US added it: in debug, the fields after it are 4 bytes lower (sizeof 0x328)
#endif
    /* 0x180 */ f32 floorY;
    /* 0x184 */ u32 floorMaterial;  // from the floor probe: low 5 bits surface kind, bits 5+ shade
    /* 0x188 */ void *floorTriVerts; // floor triangle found by the floor probe: its three vertex pointers (Vec3s *[3], game/Shadow/BlobShadow/blobshadow)
    /* 0x18C */ CollisionTri floorTri; // the floor triangle under the actor
    /* 0x19E */ u16 floorTriIndex;
    /* 0x1A0 */ u16 propNum;   // db_Object_array index + 1 of the prop stood on, 0 = none
    /* 0x1A2 */ s16 floorType;
    /* 0x1A4 */ ActorAimPoints aim;
    /* 0x1BC */ s16 headPos[3];   // head position (actor_updateHeadPos)
    /* 0x1C2 */ u8  pad1C2[0x2];
    /* 0x1C4 */ struct TimedEvent *events; // timed event list
    /* 0x1C8 */ u8  current_lod;       // current level of detail
    /* 0x1C9 */ u8  forced_lod; // requested LOD + 1, 0xFF = reset to 0
    /* 0x1CA */ u8  energy;
    /* 0x1CB */ u8  unk1CB;
    /* 0x1CC */ f32 fallStartY;
    /* 0x1D0 */ s8  unk1D0;
    /* 0x1D1 */ s8  aimPitch;
    /* 0x1D2 */ u16 pad1D2;
    /* 0x1D4 */ MtxF *ob_matrix_ptr;   // this frame's bone matrices, in the pool gBonePools: MtxF while they are
                                       // built, then Mtx (fixed point) once actor_flushBoneMatrices converts them and sets
                                       // gBoneMatricesFlushed. math_transformOffset and math_transformOffsets read either form.
    /* 0x1D8 */ MtxF *prevBones; // last frame's copy (platforms)
    /* 0x1DC */ u8  unk1DC;
    /* 0x1DD */ u8  ambientColor[3];
    /* 0x1E0 */ u8  unk1E0[3];
    /* 0x1E3 */ u8  textBoxOpen;
    /* 0x1E4 */ u8  family;
    /* 0x1E5 */ u8  moveTurnRate;
    /* 0x1E6 */ u8  faceTurnRate;
    /* 0x1E7 */ u8  moveTurnFrac;
    /* 0x1E8 */ u8  faceTurnFrac;
    /* 0x1E9 */ u8  pad1E9;
    /* 0x1EA */ u16 turnAccel;
    /* 0x1EC */ u16 lastTurnStep;
    /* 0x1EE */ u8  pad1EE[0x2];
    /* 0x1F0 */ u32 pad1F0;
    /* 0x1F4 */ f32 unk1F4;
    /* 0x1F8 */ f32 rootMotionPos; // the root-motion distance so far (gAnimRootMotion / 32768)
    /* 0x1FC */ u8  unk1FC;
    /* 0x1FD */ u8  animEndTurn;
    /* 0x1FE */ u8  level;       // 0..255, moved by levelStep each update (bone_addLevelCommands)
    /* 0x1FF */ u8  levelMode;   // 0: fall, 2: rise, else random walk (3: until levelTimer runs out)
    /* 0x200 */ u8  levelTimer;
    /* 0x201 */ u8  levelRange;
    /* 0x202 */ s8  levelJitter;
    /* 0x203 */ s8  levelStep;
    /* 0x204 */ s16 level2;      // -255..255 (direction set by the sign of level2Range)
    /* 0x206 */ u8  level2Mode;  // same encoding as levelMode
    /* 0x207 */ u8  level2Timer;
    /* 0x208 */ s8  level2Range;
    /* 0x209 */ s8  level2Step;
    /* 0x20A */ u8  widenAmount; // in 1/64: aim_widenMouse scales a bone by 1 + widenAmount / 64
    /* 0x20B */ u8  visibleWith[4]; // unique_ids of actors whose visibility makes this one visible (command 0x59)
    /* 0x20F */ u8  pathNode;
    /* 0x210 */ u8  prevPathNode;
    /* 0x211 */ u8  pathGoal;
    /* 0x212 */ u8  pathAvoid;   // path node to avoid, 0xFF = none
    /* 0x213 */ u8  lastNearNode;
    /* 0x214 */ s16 unk214;
    /* 0x216 */ s16 pathDistance; // route length to the goal (path_search)
    /* 0x218 */ const ObjScriptCmd *scriptCmd; // current script command
    /* 0x21C */ u16 scriptTimer; // script wait * 100 (25500 = forever); some states reuse it (carry frames, an angle)
    /* 0x21E */ u8  waypoint;
    /* 0x21F */ u8  waypointEnd;
    /* 0x220 */ u8  waypointStart;
    /* 0x221 */ s8  waypointStep;
    /* 0x222 */ u8  targetIndex;
    /* 0x223 */ u8  moveMode; // enum MoveMode
    /* 0x224 */ s16 unk224;
    /* 0x226 */ u8  unk226;
    /* 0x227 */ u8  pad227;
    /* 0x228 */ u8  inputLockTimer;
    /* 0x229 */ u8  spotHeight;
    /* 0x22A */ u8  unk22A;
    /* 0x22B */ u8  unk22B;
    /* 0x22C */ u16 unk22C;
    /* 0x22E */ u16 alertCooldown;
    /* 0x230 */ u8  pad230;
    /* 0x231 */ u8  interceptSpeed;
    /* 0x232 */ u8  intelwalk;
    /* 0x233 */ u8  spotScript;
    /* 0x234 */ u8  nearScript;
    /* 0x235 */ u8  spotWideScript;
    /* 0x236 */ u8  nearRange;
    /* 0x237 */ u8  nearCone;
    /* 0x238 */ u8  stunEndScript;
    /* 0x239 */ u8  intelhitroute;
    /* 0x23A */ u8  pendingScript;
    /* 0x23B */ u8  hitReactionOverride; // nonzero: replaces the reaction kind of a hit (actor_applyHit)
    /* 0x23C */ u8  nearRangeDefault;
    /* 0x23D */ u8  sightRange;
    /* 0x23E */ u8  arriveRange;
    /* 0x23F */ u8  typeSpotRange;
    /* 0x240 */ u8  typeSpotKind;
    /* 0x241 */ u8  typeSpotScript;
    /* 0x242 */ u8  typeSpotReplyScript;
    /* 0x243 */ u8  pad243;
    /* 0x244 */ u16 intel_animseq;
    /* 0x246 */ u8  intel_animspd;
    /* 0x247 */ u8  intel_accel;
    /* 0x248 */ u8  intel_decel;
    /* 0x249 */ u8  animSpeedFrac;
    /* 0x24A */ u8  turnStopScript;
    /* 0x24B */ u8  pad24B;
    /* 0x24C */ u8  standOnScript;
    /* 0x24D */ u8  unk24D;
    /* 0x24E */ u8  wallHitScript;
    /* 0x24F */ s8  turnAnimRow;
    /* 0x250 */ u8  turnAnimSpeed;
    /* 0x251 */ u8  scriptVar; // a value that the scripts own: command 0x29 and object-script op func_15078874 set it, query 0xAD reads it; each type reads it in its own way
    /* 0x252 */ u8  fallReaction;
    /* 0x253 */ u8  fallReactionHeight;
    /* 0x254 */ u8  hitPlayerScript;
    /* 0x255 */ u8  fallScript;
    /* 0x256 */ u8  fallScriptDepth;
    /* 0x257 */ u8  orbitStep;
    /* 0x258 */ u8  orbitRadius;
    /* 0x259 */ u8  unk259[3];
    /* 0x25C */ s32 task_attrib;
    /* 0x260 */ VtxMorphState *morph; // vertex morph (game/Anim/VertexMorph/vertexmorph), NULL when the model has none
    // matching: the three hit arrays (allocations freed with the actor) are ints, as in the original: actor_remove's
    // heap_free of an int converts it (lw v0, move a0); a pointer type loads straight into a0
    /* 0x264 */ s32 hit_vtx_array;
    /* 0x268 */ s32 hit_box_array;
    /* 0x26C */ s32 hit_ylimit_array;
    /* 0x270 */ f32 cull_radius_xz;
    /* 0x274 */ u8  stand_on_char; // movement_obj index + 1 of the object stood on, 0 = none
    /* 0x275 */ u8  touching_char;  // movement_obj index + 1
    /* 0x276 */ u8  headEffect;      // head-turn effect kind, 0-6 (func_1503D9B4)
    /* 0x277 */ u8  pad277;
    /* 0x278 */ u16 headEffectState; // effect state
    /* 0x27A */ s16 headYaw[2];   // yaw of head parts 1 and 0
    /* 0x27E */ s16 headPitch[2]; // pitch of head parts 1 and 0
    /* 0x282 */ u16 headEffectTimer; // effect frames left, 0xFFFF = endless
    /* 0x284 */ s8  headEffectOffset[2][2]; // per head part: [0] added to headYaw, [1] to headPitch
    /* 0x288 */ u8  modelTypeIndex;
    /* 0x289 */ u8  pad289[0x3];
    /* 0x28C */ u8 *modelData[7][2]; // per model in modelIds, per frame buffer
    /* 0x2C4 */ const u8 *modelIds;
    /* 0x2C8 */ u8  lodCount;   // models in modelIds that are LODs
    /* 0x2C9 */ u8  modelCount; // lodCount + extra sub-models
    /* 0x2CA */ s8  lookYaw;
    /* 0x2CB */ s8  bouncePercent;
    /* 0x2CC */ s32 impactSound;
    /* 0x2D0 */ AnimInstance *anim;
    /* 0x2D4 */ EffectHeader *blobShadow;
    /* 0x2D8 */ f32 taskFloat[3]; // per-type state, the float twin of taskint: script command 0x22 (ACTOR_CMD_SET_TASK_FLOATS)
                                  // sets it from 16.16 words. event_launchPlayer reads the launch velocity (y, gravity, xz);
                                  // cutscene event 15 sets [0]/[1] as a fade timer/rate (func_150DFDD0, game/Effects/PulseEffect/pulseeffect)
    /* 0x2E4 */ s32 taskint[3]; // per-type state; game/Effects/DebrisSplash/debrissplash.c (effect_buildBullCommands) saves [0]/[1] as commands 0xE/0x68;
                                // [2] is nonzero while the taskFloat[0]/[1] fade runs
    /* 0x2F0 */ u32 pad2F0;
    /* 0x2F4 */ Attachment *attachments; // head of the attachment list
    /* 0x2F8 */ u16 unk2F8; // wait animation?
    /* 0x2FA */ u8  activeFlags;
    /* 0x2FB */ u8  animFlags;
    /* 0x2FC */ u8  forcedCullMask;
    /* 0x2FD */ u8  snapTimer;
    /* 0x2FE */ u8  modelDrawn;
    /* 0x2FF */ u8  updatedOnce;
    /* 0x300 */ u8  moved;
    /* 0x301 */ u8  maxLights;
    /* 0x302 */ u8  lightCount;
    /* 0x303 */ u8  unk303;
    /* 0x304 */ struct PointLightGfx *gfxLights[4]; // one per view
    /* 0x314 */ Ambient *ambients; // one per frame buffer (light_allocAmbients)
    /* 0x318 */ Camera *CameraPtr;
    /* 0x31C */ ActorCtl *mv;
    /* 0x320 */ u32 unk320;
    /* 0x324 */ struct CamData *camData; // aim easing state, one entry per aim slot
    /* 0x328 */ s8  radarColor;
    /* 0x329 */ u8  pad329[0x3];
}; // size 0x32C => 812 bytes game_object

/*
 * A world object: one 0xA0-byte entry of the level's object array db_Object_array (gWorldObjectCount entries),
 * built by level_spawnObjects (game/Level/LevelObjects/levelobjects.c) from the level's placement lists. Owner type 1 for effects and trails.
 * original: db_Object_struct (rom_debug_struct.c)
 */
typedef struct Shadow Shadow; // blob shadow under an object, see game/Shadow/BlobShadow/blobshadow.c

/* WorldObject.task_flag (original state names from the debugger's db_Object viewer) */
enum TaskFlag {
    TASK_FLAG_OFF = 0,
    TASK_FLAG_GOING_OFF = 1,
    TASK_FLAG_GOING_ON = 2,
    TASK_FLAG_ON = 3,
    TASK_FLAG_STATE = 3,   // mask of the state bits
    TASK_FLAG_LOCKED = 4   // the viewer shows "locked" / "unlocked"
};

typedef struct WorldObject WorldObject;
struct WorldObject {
    /* 0x00 */ f32 t;                // x rotation, degrees
    /* 0x04 */ f32 u;                // y rotation
    /* 0x08 */ f32 v;                // z rotation
    /* 0x0C */ void *model;          // loaded model asset, if any
    /* 0x10 */ s16 x;
    /* 0x12 */ s16 y;
    /* 0x14 */ s16 z;
    /* 0x16 */ u16 numVertices;
    /* 0x18 */ f32 yOffset;
    /* 0x1C */ Gfx *displayList;
    /* 0x20 */ Vtx *vertices[2];     // per frame buffer (gDrawBufferIndex); both srcVertices unless state bit 0
    /* 0x28 */ Vtx *srcVertices;     // the model's own vertices
    /* 0x2C */ f32 xScale;
    /* 0x30 */ f32 yScale;
    /* 0x34 */ f32 zScale;
    /* 0x38 */ void (*moveProc)(WorldObject *obj); // per-frame behaviour
    /* 0x3C */ union {
        void *data;                  // per-kind data, e.g. a TurretConfig
        s32 word;
/* port: the word is a host-order value, so on a little-endian host its high half is the second one */
#ifndef NATIVE_PORT
        struct {
            s16 hi;
            s16 lo;
        } half;
        struct {
            u16 hi;
            u16 lo;
        } uhalf;
#else
        struct {
            s16 lo;
            s16 hi;
        } half;
        struct {
            u16 lo;
            u16 hi;
        } uhalf;
#endif
        u8 bytes[4];
    } moveData;                      // the placement's parameter word
    /* 0x40 */ s32 floorHitAttrib;   // collision material, used when materials is NULL
    /* 0x44 */ s32 *materials;       // per-triangle materials, from firstTri on
    /* 0x48 */ u8 pad48[4];
    /* 0x4C */ u8 hasShadow;          // 0: no blob shadow (gfx_updateObjectShadows)
    /* 0x4D */ u8 shadowSize;         // blob shadow radius in 4-unit steps, times xScale (game/Shadow/BlobShadow/blobshadow.c)
    /* 0x4E */ u8 attach;            // < 3: own transform, 3: none, 101..124: rides actor movement_obj[attach - 100]
    /* 0x4F */ u8 object_status;
    /* 0x50 */ u16 cullRadiusXZ;     // bounding radius: view culling width and placement scatter, see level_setObjectCullRadius
    /* 0x52 */ u16 cullRadiusY;      // view culling height
    /* 0x54 */ u16 modelId;          // | 0x8000 for objects without a loaded model
    /* 0x56 */ u16 numTris;          // collision triangles, see level_buildCollisionTris
    /* 0x58 */ u16 firstTri;
    /* 0x5A */ s16 moveX;            // translation this frame
    /* 0x5C */ s16 moveY;
    /* 0x5E */ s16 moveZ;
    /* 0x60 */ f32 spinX;            // rotation this frame (degrees)
    /* 0x64 */ f32 spinY;
    /* 0x68 */ f32 spinZ;
    /* 0x6C */ u16 effectFlags;      // gfx_drawObject: 1 = prop_emptyDrawEffectAngled at angle u, else 0x10 = the same at
                                     // touch.floor.unk7C, else 0x20 = prop_emptyDrawEffect; 0x100: zone culling applies
                                     // (zone_isPointHiddenFromView); 0x200: effect_setScrolledTileSizes
    /* 0x6E */ u8 inactive;          // 1: not updated (finished or removed), no floor probe
    /* 0x6F */ u8 viewFlags;         // bits 0-3: visible in view N, 0x40: update this frame, 0x80: hidden
    /* 0x70 */ u8 state;             // 1: vertices transformed into per-frame copies, 2: drawn by gfx_copyDlCulled,
                                     // 8: removed, high nibble: objects following in its group
    /* 0x71 */ u8 object_num;        // own index in db_Object_array
    /* 0x72 */ u8 unique_id;         // found by gfx_findObjectById
    /* 0x73 */ u8 task_flag;         // enum TaskFlag: bits 0-1 state, bit 2 locked
    /* 0x74 */ u16 sound_id;         // handle from gfx_playObjectSound
    /* 0x76 */ u8 pad76[2];
    /* 0x78 */ void (*onContact)(WorldObject *obj, Actor *actor);
    /* 0x7C */ union {
        struct {
            /* 0x7C */ s32 a;
            /* 0x80 */ s32 b;
            /* 0x84 */ s32 c;
        } i;                         // original: touch.i.a/b/c
        struct {
            /* 0x7C */ f32 a;
            /* 0x80 */ f32 b;
            /* 0x84 */ f32 c;
        } f;                         // float view (not named by the debugger)
        struct {
            /* 0x7C */ s32 unk7C;
#ifdef NATIVE_PORT /* port: phase 6, runtime-view slot (question 51): the floor triangle occupies the middle word of WorldObject.touch */
            /* Keep the pointer flag in the 32-bit type table. */
            /* 0x80 */ __typeof__(__builtin_choose_expr(sizeof(void *) == 4, (void *)0, (u32)0)) tri;
#else
            /* 0x80 */ void *tri;    // floor probe results, see level_prepareObjects
#endif
            /* 0x84 */ f32 y;
        } floor;
    } touch;                         // per-behaviour scratch state
    /* 0x88 */ u16 fadeDistance;     // fades out when the camera is closer than this
    /* 0x8A */ u8 alpha;
    /* 0x8B */ u8 dst_fade_alpha[4]; // per view (the debugger labels them [1]..[4])
    /* 0x8F */ u8 pad8F;
    /* 0x90 */ u16 drawDistance;     // 0: default (gDefaultFar), 1: 40000
    /* 0x92 */ u8 contactNonPlayers;  // nonzero: onContact also runs for actors that are not players (ObjectBehavior)
    /* 0x93 */ u8 pad93;
    /* 0x94 */ Shadow *shadow;       // created and freed by gfx_updateObjectShadows
    /* 0x98 */ s32 unk98;            // passed by address to zone_isPointHiddenFromView (which does not use it)
    /* 0x9C */ s32 normals;          // the model's vertex normals (ModelAsset.normals)
}; // size 0xA0

/* Camera command playback state (Camera.cmdState, at 0x6CC). */
typedef struct CamCmdState {
    /* 0x00 */ s16 cmdReceived;                      /* set when camera_processMessages applies a camera zone command (message 1) this frame */
    /* 0x02 */ s16 cmdId;                            /* id (cmd.id) of the command last started */
    /* 0x04 */ s16 lastType;                         /* cmd.type of the last command run */
    /* 0x06 */ s16 cancelled;                        /* set when the player dies during a command (not type 4, off a rail): CAMERA_MODE_FIXED is popped and the command skipped; cleared by a new command id or a frame with none */
    /* 0x08 */ s16 blending;                         /* still easing back (blend < 1) after a type 1 command */
    /* 0x0A */ u8 padA[0x6];
    /* 0x10 */ f32 blend;                            /* 0..1 easing factor */
    /* 0x14 */ f32 pushRate;                         /* 0..0.04, scales the minimum-distance push */
    /* 0x18 */ f32 focusX;                           /* the command's eased focus x, written back to Camera.focus.x */
    /* 0x1C */ f32 unk1C;
    /* 0x20 */ f32 focusZ;                           /* the same for z */
    /* 0x24 */ f32 minHeight;
    /* 0x28 */ f32 maxHeight;
    /* 0x2C */ f32 maxDistance;
} CamCmdState; // size 0x30

/* Current camera command (Camera.cmd, at 0x6FC), copied from a camera TriggerZone by camera_processMessages
 * (message 1). Type 15 is a rail (see CamRail). data1..data3 are the zone's per-type parameters:
 *   data1: types 0-3 Camera.IdealTripodMagnitude; type 5 FCameraIndex; type 7 RailMagXZ;
 *          types 10/14 the spawn id of the object (collision_findSpawnById); type 11 minHeight;
 *          type 15 rail.offsetMode
 *   data2: types 0-3 height; type 5 FTgetRadius; type 7 RailMagY; types 10/14 IdealTripodMagnitude;
 *          type 11 maxHeight; type 15 rail.offset
 *   data3: the action for camera_startCommandMode (all types but 10); type 5 FToFromStatus;
 *          type 7 RailFlags; types 10/14 height; type 11 maxDistance; type 15 rail.heightOffset */
typedef struct CamCmd {
    /* 0x00 */ u32 type;
    /* 0x04 */ s16 id;
    /* 0x06 */ u8 pad6[0x2];
    /* 0x08 */ u32 data3;                            /* TriggerZone.data3 */
    /* 0x0C */ u8 padC[0x4];
    /* 0x10 */ s16 x;                                /* type 15: rail midpoint */
    /* 0x12 */ s16 y;
    /* 0x14 */ s16 z;
    /* 0x16 */ s16 halfLength;                       /* TriggerZone.xSize; type 15: half the rail length */
    /* 0x18 */ s16 ySize;                            /* TriggerZone.ySize */
    /* 0x1A */ s16 zSize;                            /* TriggerZone.zSize */
    /* 0x1C */ u32 data1;                            /* TriggerZone.data1 */
    /* 0x20 */ u32 data2;                            /* TriggerZone.data2 */
    /* 0x24 */ f32 cosPitch;                         /* type 15: cosPitch/sinPitch split halfLength into horizontal/vertical parts, */
    /* 0x28 */ f32 sinPitch;                         /* cosYaw/sinYaw split the horizontal part into x/z */
    /* 0x2C */ f32 cosYaw;
    /* 0x30 */ f32 sinYaw;
    /* 0x34 */ s16 height;                           /* while the command runs, Camera.height is held at this when nonzero */
    /* 0x36 */ u8 pad36[0x2];
} CamCmd; // size 0x38

/* Four-byte entry of a game command stream (an opcode and its value), as written by the bone command
 * builders (game/Bone/BoneCommands/bonecommands.c, bone_buildTankCommands, bone_addLevelCommands) and their per-actor helpers (effect_emitFacingCommand,
 * effect_buildReaganCommands). An opcode of 0x1000 ends the stream. */
typedef struct GameCommand {
    /* 0x0 */ s16 opcode;
    /* 0x2 */ s16 value;
} GameCommand; /* size 0x4 */

/* Aim (first-person swing) state (Camera.aim, at 0x740). */
typedef struct CamAim {
    /* 0x00 */ Vec3f orbitPos;                      /* eye position on the orbit around the target */
    /* 0x0C */ Vec3f offset;                        /* sideways shift of the aim ray (x and z only) */
    /* 0x18 */ f32 yawVel;
    /* 0x1C */ f32 pitchVel;
    /* 0x20 */ f32 savedYaw;                         /* view to return to on exit */
    /* 0x24 */ f32 savedTargetDistance;
    /* 0x28 */ f32 savedHeight;
    /* 0x2C */ f32 savedTightness;
    /* 0x30 */ f32 savedBaseY;                       /* Camera.baseY on entering aim (probeY after a snap); restored on exit when SpecialFlags & 0x40 or waterY != 0 */
    /* 0x34 */ f32 targetYaw;
    /* 0x38 */ f32 targetPitch;
    /* 0x3C */ f32 pitch;
    /* 0x40 */ f32 signedPitch;                      /* pitch in -180..180 */
    /* 0x44 */ f32 distance;
#if VERSION >= VERSION_US
    /* 0x48 */ f32 turnDistance;                     /* swing round once Camera.TripodMagnitude passes this */
#endif
    /* 0x4C */ u8 useOverride;                       /* take pitch, yaw offset and distance from the fields below */
    /* 0x4D */ u8 swing;                             /* the camera swings round to targetYaw (from the player's facing) on entering aim, and back to savedYaw on leaving it; 0: no swing */
    /* 0x4E */ s8 approachDir;                       /* -1: distance grows towards turnDistance, 1: it shrinks */
    /* 0x4F */ u8 pad4F[0x1];
    /* 0x50 */ f32 overridePitch;
    /* 0x54 */ f32 overrideYawOffset;
    /* 0x58 */ f32 overrideDistance;
    /* 0x5C */ f32 offsetXVel;
    /* 0x60 */ f32 offsetZVel;
    /* 0x64 */ s32 stickLock;                        /* bit 0: stick_x held at <= 0, bit 1: at >= 0 */
} CamAim; // size 0x68 (debug 0x64: no turnDistance)

/* Smooth transition of the camera to a new target/yaw (camera_updateTransition; Camera.transition, at 0x7F4). */
typedef struct CamTransition {
    /* 0x00 */ u16 state;
    /* 0x02 */ u8 pad2[0x2];
    /* 0x04 */ Vec3f startTarget;
    /* 0x10 */ Vec3f endTarget;
    /* 0x1C */ f32 startDistance;
    /* 0x20 */ f32 startYaw;
    /* 0x24 */ f32 unk24;
    /* 0x28 */ f32 endDistance;
    /* 0x2C */ f32 endYaw;
    /* 0x30 */ f32 unk30;
    /* 0x34 */ f32 endYawAngle;
    /* 0x38 */ f32 endAPitchAngle;
    /* 0x3C */ f32 progress;
    /* 0x40 */ u16 duration;
    /* 0x42 */ u8 pad42[0x2];
    /* 0x44 */ f32 LerpHeightTarget;
    /* 0x48 */ f32 LerpHeightStarting;
    /* 0x4C */ s16 LerpCurrentFrames;
    /* 0x4E */ u8 pad4E[0x2];
} CamTransition; // size 0x50

/* Camera rail: a line segment the eye slides along (Camera.rail, at 0x870; set up by a type 15 command). */
typedef struct CamRail {
    /* 0x00 */ u8 offsetMode;                        /* which side of the rail the eye sits on (0..3) */
    /* 0x01 */ u8 pad1[0x3];
    /* 0x04 */ Vec3f start;
    /* 0x10 */ Vec3f dir;                           /* unit direction from start to end */
    /* 0x1C */ f32 invLength;
    /* 0x20 */ f32 offset;                           /* horizontal distance of the eye from the rail */
    /* 0x24 */ f32 heightOffset;
    /* 0x28 */ f32 eyeEaseA;                         /* easing parameters for the eye, eased toward 10.0 */
    /* 0x2C */ f32 eyeEaseB;
    /* 0x30 */ f32 eyeEaseAVel;
    /* 0x34 */ f32 eyeEaseBVel;
    /* 0x38 */ Vec3f eyeGoal;
} CamRail; // size 0x44

/* Camera mode cache slots: the index into Camera.MCache[] / FCache[] and the other per-mode caches (the
   `slot` argument of camera_pushMode / camera_popMode). Original names from the Oct 2000 debugger
   (MCache[NORMAL] ...); slot 18 is not shown there. */
typedef enum CameraMode {
    /*  0 */ CAMERA_MODE_NORMAL,
    /*  1 */ CAMERA_MODE_AIM,
    /*  2 */ CAMERA_MODE_ZONES,
    /*  3 */ CAMERA_MODE_TRANSPORT,
    /*  4 */ CAMERA_MODE_ANIM,
    /*  5 */ CAMERA_MODE_PAUSE,
    /*  6 */ CAMERA_MODE_RAIL,
    /*  7 */ CAMERA_MODE_ZONE_FLAGS,
    /*  8 */ CAMERA_MODE_PICKED_UP,
    /*  9 */ CAMERA_MODE_DOOR,
    /* 10 */ CAMERA_MODE_CUTSCENE,
    /* 11 */ CAMERA_MODE_DEBUG,
    /* 12 */ CAMERA_MODE_FIXED,
    /* 13 */ CAMERA_MODE_SFLY,
    /* 14 */ CAMERA_MODE_GUIDE_RAIL,
    /* 15 */ CAMERA_MODE_BEHIND_BACK,
    /* 16 */ CAMERA_MODE_BOMB,
    /* 17 */ CAMERA_MODE_TASK,
    /* 18 */ CAMERA_MODE_UNK18,
    /* 19 */ CAMERA_MODE_ROB_MODES,
    /* 20 */ CAMERA_MODE_ON_LADDER,
    /* 21 */ CAMERA_MODE_COUNT
} CameraMode;

/* One player camera (Actor.camera; array at camera_global_Cameras). original: Camera struct (rom_debug_struct.c).
   0x000..0x236: the current mode state, each value followed by its per-mode cache (indexed by CameraMode);
   camera_pushMode saves it to a slot and camera_popMode restores it. */
struct Camera {
    /* 0x000 */ u16 ModeIndex;                        /* bit index of mode */
    /* 0x002 */ u16 savedModeIndex[CAMERA_MODE_COUNT];
    /* 0x02C */ s32 Mode;                             /* one-hot mode bit; 0x100 is the R-trigger camera */
    /* 0x030 */ s32 MCache[CAMERA_MODE_COUNT];
    /* 0x084 */ s32 AvailableModes;
    /* 0x088 */ s32 savedAvailableModes[CAMERA_MODE_COUNT];
    /* 0x0DC */ s32 Motion;
    /* 0x0E0 */ s32 savedMotion[CAMERA_MODE_COUNT];
    /* 0x134 */ s32 Tightness;
    /* 0x138 */ s32 savedTightness[CAMERA_MODE_COUNT];
    /* 0x18C */ f32 YOffset;                          /* vertical offset of eye and target */
    /* 0x190 */ f32 YOffsetTget;
    /* 0x194 */ f32 XZOffset;                         /* sideways offset of eye and target */
    /* 0x198 */ f32 XZOffsetTget;
    /* 0x19C */ f32 FOVX;
    /* 0x1A0 */ f32 FOVY;
    /* 0x1A4 */ f32 TgetFOVX;
    /* 0x1A8 */ f32 TgetFOVY;
    /* 0x1AC */ f32 LastFOVX;                         /* not accessed by US code */
    /* 0x1B0 */ f32 LastFOVY;                         /* not accessed by US code */
    /* 0x1B4 */ s16 DistIndex;                        /* row of gCameraDistancePresets (distance, height) */
    /* 0x1B6 */ s16 savedDistIndex[CAMERA_MODE_COUNT];
    /* 0x1E0 */ s16 DistMask;                         /* presets reachable with the C buttons */
    /* 0x1E2 */ s16 savedDistMask[CAMERA_MODE_COUNT];
    /* 0x20C */ s16 FCache[CAMERA_MODE_COUNT];
    /* 0x236 */ u8 pad236[0x2];
    /* 0x238 */ s32 LastFrame;
    /* 0x23C */ u8 Snap;                              /* nonzero: jump to targets instead of easing (counts down) */
    /* 0x23D */ u8 CNumber;                           /* this camera's slot in the per-camera tables */
    /* 0x23E */ u8 CharContext;                       /* copy of mv->cameraZone */
    /* 0x23F */ u8 unk23F;
    /* 0x240 */ s32 SpecialMove;
    /* 0x244 */ s16 InterestCharIndex;                /* second object kept in frame (0 = none) */
    /* 0x246 */ u8 pad246[0x2];
    /* 0x248 */ Actor *InterestCharPtr;
    /* 0x24C */ f32 DistSpeedXZ;
    /* 0x250 */ f32 DistSpeedY;
    /* 0x254 */ f32 DistSpeedXZVel;                   /* not accessed by US code */
    /* 0x258 */ f32 XZVel;
    /* 0x25C */ f32 YVel;
    /* 0x260 */ f32 LOSVel;                           /* not accessed by US code */
    /* 0x264 */ f32 RollVel;
    /* 0x268 */ f32 ShortToMidt;                      /* not accessed by US code */
    /* 0x26C */ f32 SlackenK;
#if VERSION >= VERSION_US
    /* 0x270 */ u8 pad270[0x2];
#endif
    /* 0x272 */ s16 FCameraIndex;
    /* 0x274 */ s16 FToFromStatus;
    /* 0x278 */ f32 FTgetRadius;
    /* 0x27C */ Vec3f fixedEye;                      /* home eye of the fixed (F*) camera: the eye stays on the line from here to target, FTgetRadius short of it */
    /* 0x288 */ Vec3f posePos;                         /* gCameraPoses[FCameraIndex], the fixed pose point (game/Camera/CameraCommands/cameracommands.c) */
    /* 0x294 */ f32 FixedVel;                         /* not accessed by US code */
    /* 0x298 */ s16 CharMoved;
    /* 0x29A */ u8 pad29A[0x2];
    /* 0x29C */ f32 DrunkRoll;
    /* 0x2A0 */ f32 LOSYVel;
    /* 0x2A4 */ Vec3f focus;                          /* point followed on the player */
    /* 0x2B0 */ Vec3f lastPlayerPos;
    /* 0x2BC */ Vec3f target;                         /* look-at point */
    /* 0x2C8 */ Vec3f prevTarget;
    /* 0x2D4 */ u8 pad2D4[0xC];
    /* 0x2E0 */ Vec3f savedTarget;
    /* 0x2EC */ Vec3f savedEye;
    /* 0x2F8 */ Vec3f eye;                            /* camera position */
    /* 0x304 */ Vec3f prevEye;
    /* 0x310 */ u8 pad310[0x34];
    /* 0x344 */ f32 eyeHeight;                       /* height of the eye above baseY (eye.y - baseY), world units */
    /* 0x348 */ f32 height;
    /* 0x34C */ f32 idealHeight;                     /* resting value of height (cameraocclusion.c resets height to it when no command height applies) */
    /* 0x350 */ u8 pad350[0x4];
    /* 0x354 */ f32 baseY;                           /* world y the camera heights are measured from (floor, water or player height; camera_updateFloorHeights) */
    /* 0x358 */ f32 unk358;
    /* 0x35C */ f32 floorY;
    /* 0x360 */ f32 waterY;                           /* water surface below the eye, -10000.0f = none; eye below it = underwater */
    /* 0x364 */ f32 zoneWaterY;                       /* water surface set by a zone (top of its box), -10000.0f = none */
    /* 0x368 */ s16 PadNumber;
    /* 0x36A */ u16 CameraButtons;
    /* 0x36C */ OSContPad *PadPtr;
    /* 0x370 */ f32 TripodMagnitude;
    /* 0x374 */ f32 IdealTripodMagnitude;
    /* 0x378 */ f32 IdealTripodMagLatch;              /* not accessed by US code */
    /* 0x37C */ f32 CameraAngle;                      /* degrees */
    /* 0x380 */ f32 TrueCameraAngle;
    /* 0x384 */ f32 LockedCameraAngle;
    /* 0x388 */ f32 CameraPitch;                      /* degrees */
    /* 0x38C */ f32 AddOnPitch;
    /* 0x390 */ f32 CharRelAngle;
    /* 0x394 */ f32 FCameraAngle;
    /* 0x398 */ f32 CameraPitchRad;
    /* 0x39C */ f32 CameraAngleRad;
    /* 0x3A0 */ f32 TrueCameraAngleRad;               /* TrueCameraAngle in radians */
    /* 0x3A4 */ f32 CutbackAngle;
    /* 0x3A8 */ f32 APitchAngle;
    /* 0x3AC */ f32 APitchUpperBound;                 /* not accessed by US code */
    /* 0x3B0 */ f32 APitchLowerBound;                 /* not accessed by US code */
    /* 0x3B4 */ f32 AccelA;
    /* 0x3B8 */ f32 AccelB;
    /* 0x3BC */ s32 AccelLevel;                       /* not accessed by US code */
    /* 0x3C0 */ f32 CurrentVelX;                      /* easing velocity of eye */
    /* 0x3C4 */ f32 CurrentVelY;
    /* 0x3C8 */ f32 CurrentVelZ;
    /* 0x3CC */ s16 CharIndex;
    /* 0x3CE */ u8 pad3CE[0x2];
    /* 0x3D0 */ Actor *CharPtr;                       /* the object the camera follows */
    /* 0x3D4 */ ActorCtl *mv;                         /* CharPtr->mv */
    /* 0x3D8 */ f32 LOSAdjustFactor;                  /* not accessed by US code */
    /* 0x3DC */ f32 SwimLockedRy;                     /* orbit yaw of the eye, radians */
    /* 0x3E0 */ f32 FZoneAdjustAngleRad;
    /* 0x3E4 */ f32 FZoneEnteredLatch;                /* not accessed by US code */
    /* 0x3E8 */ u8 TonyHitsClear;
    /* 0x3E9 */ u8 pad3E9[0x3];
    /* 0x3EC */ f32 SideHitsRxz;
    /* 0x3F0 */ s16 SHitsPIPOutTimer;
    /* 0x3F2 */ u8 pad3F2[0x2];
    /* 0x3F4 */ f32 SHitsPIPOutXZ;
    /* 0x3F8 */ f32 SHitsPIPOutY;
    /* 0x3FC */ f32 HitVelX;
    /* 0x400 */ f32 HitVelY;
    /* 0x404 */ f32 HitVelZ;
    /* 0x408 */ u8 pad408[0x1C4];
    /* 0x5CC */ f32 LockedCamAngleK;
    /* 0x5D0 */ f32 ClampYAngle;
    /* 0x5D4 */ f32 ClampYTop;
    /* 0x5D8 */ f32 ClampYBottom;
    /* 0x5DC */ f32 PanButtonAddOn;
    /* 0x5E0 */ f32 IdealYaw;                         /* not accessed by US code */
    /* 0x5E4 */ f32 CurrentYaw;                       /* not accessed by US code */
    /* 0x5E8 */ f32 YawAngle;
    /* 0x5EC */ f32 Roll;                             /* roll, degrees */
    /* 0x5F0 */ s32 SpecialFlags;
    /* 0x5F4 */ f32 CliffEdgeDelta;                   /* not accessed by US code */
    /* 0x5F8 */ s16 SideHitsClear;
    /* 0x5FA */ s16 UDHitsCounter;
    /* 0x5FC */ s16 SHitsOffLastFrame;
#if VERSION >= VERSION_US
    /* 0x5FE */ s16 boxedInTimer;                    /* frames left while scan[0] and scan[1] are both blocked; 60 otherwise. At 0 camera_endUpdate (AvailableModes & 8) re-places the camera at the player */
#else
    u8 boxedInTimer;                                /* debug: a byte, at 0x5FA */
#endif
    /* 0x600 */ u8 blocked;                           /* wall between focus and eye this frame */
    /* 0x604 */ f32 blockedDistance;
#if VERSION >= VERSION_US
    /* 0x608 */ u8 pad608[0x4];
#endif
    /* 0x60C */ f32 CurrentHitsWidth;
    /* 0x610 */ f32 CurrentHitsHeight;
    /* 0x614 */ Vec3f *PivotPtr;
    /* 0x618 */ Vec3f pivotPos;                       /* point PivotPtr can be set to (camera commands) */
    /* 0x624 */ u8 pad624[0x4];
    /* 0x628 */ s32 unk628;
    /* 0x62C */ f32 unk62C;
    /* 0x630 */ f32 AutoRotateAngleVel;               /* yaw velocity while turning toward PivotPtr (camera_turnHeadingToPoint) */
    /* 0x634 */ s16 CurrentChainIndex;                /* not accessed by US code */
    /* 0x636 */ u8 pad636[0x2];
    /* 0x638 */ s32 ForceAttribute;                   /* not accessed by US code */
    /* 0x63C */ s32 AttributeSet;                     /* not accessed by US code */
    /* 0x640 */ u32 Attributes;
    /* 0x644 */ void *TrianglePtr;                    /* floor triangle under the eye (the floor probe's outTri) */
    /* 0x648 */ CollisionTri floorTri;                /* its vertices */
    /* 0x65A */ u8 pad65A[0x2];
    /* 0x65C */ f32 CentPitchAngleVel;
    /* 0x660 */ f32 CentYawAngleVel;
    /* 0x664 */ Vec3f forward;
    /* 0x670 */ f32 CharTrackingSpeed;
    /* 0x674 */ f32 CharTrackingSpeedTarget;
    /* 0x678 */ f32 CharTrackingSpeedVel;
    /* 0x67C */ f32 NearPlane;
    /* 0x680 */ f32 BigGTargetXZ;                     /* not accessed by US code */
    /* 0x684 */ f32 BigGTargetY;                      /* not accessed by US code */
    /* 0x688 */ f32 BigGMagXZ;                        /* not accessed by US code */
    /* 0x68C */ f32 BigGMagY;                         /* not accessed by US code */
    /* 0x690 */ s32 BigGOnce;                         /* not accessed by US code */
    /* 0x694 */ f32 BigGRecoil;                       /* not accessed by US code */
    /* 0x698 */ s32 unk698;
    /* 0x69C */ u8 pad69C[0x14];
    /* 0x6B0 */ s32 orbitDir;                          /* manual orbit direction, +1 or -1 (camera_updateManualOrbit) */
    /* 0x6B4 */ u8 pad6B4[0xC];
    /* 0x6C0 */ s32 orbitCounter;
    /* 0x6C4 */ f32 orbitSpeed;                       /* degrees per frame, clamped to +-10 */
    /* 0x6C8 */ s32 cmdRunning;
    /* 0x6CC */ CamCmdState cmdState;
    /* 0x6FC */ CamCmd cmd;
    /* 0x734 */ s32 LastMagsZone;
    /* 0x738 */ s32 LastMagsZoneConsider;
    /* 0x73C */ s16 DoingAim;
    /* 0x73E */ u8 pad73E[0x2];
    /* 0x740 */ CamAim aim;
    /* 0x7A8 */ f32 BackOffAngle;                     /* not accessed by US code */
    /* 0x7AC */ s8 DeBounceAimButton;                 /* not accessed by US code */
    /* 0x7AD */ u8 pad7AD[0x3];
    /* 0x7B0 */ f32 WaterDx;
    /* 0x7B4 */ f32 SpringTime;                       /* frame time scale */
    /* 0x7B8 */ s32 ZoomCounter;
    /* 0x7BC */ f32 CentreBias;
    /* 0x7C0 */ f32 CentreBiasTarget;
    /* 0x7C4 */ f32 CentreBiasVel;                    /* not accessed by US code */
    /* 0x7C8 */ f32 AutoBehindAngleVel;               /* velocity of CameraAngle while math_springAngleTo eases it (game/Camera/YawBehind/yawbehind.c, game/Camera/SegmentProgress/segmentprogress.c) */
    /* 0x7CC */ s32 DelayOneFrame;
    /* 0x7D0 */ f32 OffsetXZVel;
    /* 0x7D4 */ f32 OffsetYVel;
    /* 0x7D8 */ f32 WaterEffectVel;
    /* 0x7DC */ f32 WaterEffectTargetAmp;
    /* 0x7E0 */ f32 MatrixEffectDirection;
    /* 0x7E4 */ u8 DoingSpecialContextCase;
    /* 0x7E5 */ u8 pad7E5[0x1];
    /* 0x7E6 */ s16 AlignBehindCounter;
    /* 0x7E8 */ f32 CameraRadius;
    /* 0x7EC */ f32 CameraRadiusAngle;                /* not accessed by US code */
    /* 0x7F0 */ f32 CameraRadiusAngleVel;             /* not accessed by US code */
    /* 0x7F4 */ CamTransition transition;
    /* 0x844 */ f32 LadderAngleVel;
    /* 0x848 */ u8 ropeActive;                        /* the rope camera (SpecialFlags 0x40) ran; cleared once it has been undone */
    /* 0x849 */ u8 pad849[0x1];
    /* 0x84A */ s16 AimTimeOuts;                      /* frames left before the aim swing gives up */
    /* 0x84C */ u8 AimTargetOn;                       /* sight_startPlayerEffects ran; sight_resetPlayerEffects undoes it */
    /* 0x84D */ u8 DoingDeltas;                       /* 0 idle, 1 start requested, 2 playing */
    /* 0x84E */ u8 DeltaCurrentIndex;
    /* 0x84F */ u8 pad84F[0x1];
    /* 0x850 */ s32 DeltaPlaying;                     /* which gCameraShakeTables table */
    /* 0x854 */ f32 DeltaRoll;
    /* 0x858 */ f32 DeltaPitch;
    /* 0x85C */ f32 DeltaYaw;
    /* 0x860 */ f32 DeltaX;
    /* 0x864 */ f32 DeltaY;
    /* 0x868 */ f32 DeltaZ;
    /* 0x86C */ f32 ForceSwimAngle;                   /* degrees, 999.0f = none */
    /* 0x870 */ CamRail rail;
    /* 0x8B4 */ f32 LastGunRecoil;
    /* 0x8B8 */ u8 HitsZBufferReadFlag;
    /* 0x8B9 */ u8 pad8B9[0x1];
    /* 0x8BA */ u16 HitsZBufferRowIndex;
    /* 0x8BC */ u16 *HitsZBufferHoriDataPtr;
    /* 0x8C0 */ f32 AutoAlignTargetYawVel;            /* yaw velocity for camera_springYaw */
    /* 0x8C4 */ f32 TargetRopeDisp;
    /* 0x8C8 */ f32 RopeDispVel;
    /* 0x8CC */ f32 RopeDisp;
    /* 0x8D0 */ s32 RopeDirection;
    /* 0x8D4 */ f32 PredictSpeedTarget;
    /* 0x8D8 */ f32 PredictSpeedVel;
    /* 0x8DC */ f32 PredictSpeed;                     /* how fast CameraAngle turns toward the target */
    /* 0x8E0 */ f32 AlignBehindAngleVel;
    /* 0x8E4 */ u8 DoingAlignBehind;
    /* 0x8E5 */ u8 pad8E5[0x3];
    /* 0x8E8 */ s32 AlignBehindTimeOut;
    /* 0x8EC */ u8 LockedBehind;
    /* 0x8ED */ u8 DontMoveTilCharacterDoes;
    /* 0x8EE */ u8 pad8EE[0x2];
    /* 0x8F0 */ f32 RailWantedX;
    /* 0x8F4 */ f32 RailWantedXVel;
    /* 0x8F8 */ f32 RailWantedY;
    /* 0x8FC */ f32 RailWantedYVel;
    /* 0x900 */ f32 RailWantedZ;
    /* 0x904 */ f32 RailWantedZVel;
    /* 0x908 */ f32 RailAccelA;
    /* 0x90C */ f32 RailAccelB;
    /* 0x910 */ f32 RailAccelATarget;
    /* 0x914 */ f32 RailAccelBTarget;
    /* 0x918 */ f32 RailAccelAVel;
    /* 0x91C */ f32 RailAccelBVel;
    /* 0x920 */ u16 RailFlags;                        /* type 7 command options (cmd.data3) */
    /* 0x922 */ u8 pad922[0x2];
    /* 0x924 */ f32 RailMagXZ;
    /* 0x928 */ f32 RailMagY;
    /* 0x92C */ u8 DoingRail;
    /* 0x92D */ u8 pad92D[0x3];
    /* 0x930 */ f32 avoidYaw;
    /* 0x934 */ f32 unk934;
    /* 0x938 */ f32 avoidRadius;
    /* 0x93C */ Vec3f avoidCenter;
    /* 0x948 */ u8 avoidActive;
    /* 0x949 */ u8 unk949;
    /* 0x94A */ u8 pad94A[0x2];
#if VERSION >= VERSION_US
    /* 0x94C */ f32 wallProbeWidthTarget;             /* size of the camera's wall probe (type 0x2D, camera_collide) */
    /* 0x950 */ f32 wallProbeHeightTarget;
    /* 0x954 */ f32 wallProbeWidthVel;
    /* 0x958 */ f32 wallProbeHeightVel;
    /* 0x95C */ f32 wallProbeWidth;                   /* eased toward the target; objectsize.c reads it for type 0x2D */
    /* 0x960 */ f32 wallProbeHeight;
    /* 0x964 */ f32 accelA;
    /* 0x968 */ f32 accelB;
    /* 0x96C */ f32 speed;                            /* yaw easing speed and limit for math_springAngleTo (game/Camera/YawBehind/yawbehind.c) */
    /* 0x970 */ f32 limit;
    /* 0x974 */ f32 accelATarget;
    /* 0x978 */ f32 accelBTarget;
    /* 0x97C */ f32 targetSpeed;
    /* 0x980 */ f32 targetLimit;
    /* 0x984 */ f32 accelAVel;
    /* 0x988 */ f32 accelBVel;
    /* 0x98C */ f32 speedVel;
    /* 0x990 */ f32 limitVel;
    /* 0x994 */ f32 sideOffset;
    /* 0x998 */ f32 sideOffsetVel;
    /* 0x99C */ f32 sideOffsetTarget;
#endif
}; // size 0x9A0 (debug 0x93C)

/* An aim point (gAimPoints[gAimPointCount]): a sphere that objects can aim at, built by aim_loadPoints from an
 * AimPointDef asset. minX/maxX cache the x extent for a quick reject. */
typedef struct AimPoint {
    /* 0x00 */ s16 x;
    /* 0x02 */ s16 y;
    /* 0x04 */ s16 z;
    /* 0x06 */ u16 flags;    /* 2: removed (aim_removePoint) */
    /* 0x08 */ u32 radiusSq;
    /* 0x0C */ s16 unkC;
    /* 0x0E */ s16 maxX;     /* x + radius */
    /* 0x10 */ s16 minX;     /* x - radius */
    /* 0x12 */ s16 unk12;
} AimPoint; // size 0x14

/* One aim point as stored in its level asset (converted to AimPoint on load). */
typedef struct AimPointDef {
    /* 0x00 */ f32 x;
    /* 0x04 */ f32 y;
    /* 0x08 */ f32 z;
    /* 0x0C */ f32 radius;
    /* 0x10 */ f32 unk10;
    /* 0x14 */ f32 unk14;
} AimPointDef; // size 0x18

/* A cutscene subtitle slot, gSubtitles[3] (see cutscene_getSubtitleSlot). */
typedef struct {
    /* 0x00 */ s16 active; /* owning track + 1, 0 = free */
    /* 0x02 */ u8 pad2[2];
    /* 0x04 */ TextBoxConfig config; /* passed to text_createBox, which keeps it; config.numPages != 0 while the box is open */
    /* 0x34 */ TextBox *handle; /* text_createBox */
} SeqSubtitle; // size 0x38

/* Summary of one of the three save files the player can pick. */
typedef struct SaveSlotInfo {
    /* 0x00 */ s32 playTime;   /* gPlayTime, in seconds */
    /* 0x04 */ u32 score;      /* gSavedScore, the player's score as saved */
    /* 0x08 */ s32 sequence;   /* incremented on every save, -1 when the slot is empty */
    /* 0x0C */ u8 checkpointLevel; /* gCheckpointLevel */
    /* 0x0D */ u8 flagCount;   /* number of bits set in the 27 bytes at gTaskDoneBits */
    /* 0x0E */ s8 eepromSlot;  /* which of the four EEPROM save files holds it */
    /* 0x0F */ s8 padF;
} SaveSlotInfo; /* size = 0x10 */

/* A texture as the sprite and tile loaders take it (gSpriteSharedTexture in game/Sprite/SpriteDraw/spritedraw.c is the shared one). */
typedef struct Texture {
    /* 0x0 */ u32 addr;  // RAM address, or an asset id below 0x10000000
    /* 0x4 */ u16 width;
    /* 0x6 */ u16 height;
    /* 0x8 */ u8 fmt;    // G_IM_FMT_*; 5 = colour image plus a second 4-bit tile
    /* 0x9 */ u8 siz;    // G_IM_SIZ_*
    /* 0xA */ u8 frames; // animation frames (0 = still)
} Texture; /* size 0xC */

/* A sprite to draw (see sprite_drawPlacedEx, game/Sprite/SpriteDraw/spritedraw.c). sprite_setSharedTexture points tex at the shared texture;
 * sprite_place scales the texture's size by scaleX and scaleY. */
typedef struct SpriteParams {
    /* 0x00 */ s16 x;
    /* 0x02 */ s16 y;
    /* 0x04 */ s16 z;
    /* 0x06 */ s16 scaleX;
    /* 0x08 */ s16 scaleY;
    /* 0x0A */ u8 alpha;
    /* 0x0B */ u8 animSpeed;
    /* 0x0C */ u8 animTimer; // 8 ticks per frame; bit 7 = playing backwards (ping-pong textures)
    /* 0x0D */ u8 flip;      // bit 0: flip s, bit 1: flip t
    /* 0x0E */ u8 padE[2];
    /* 0x10 */ Texture *tex;
} SpriteParams; /* size 0x14 */

/* An entry of the texture tables: the effect texture table gEffectTextures, the entries that gEffectAnimTextures points
 * at, and single entries such as D_800903D4. sprite_setSharedTexture (game/Sprite/SpriteDraw/spritedraw.c) converts one into a Texture. */
typedef struct TextureDesc {
    /* 0x0 */ u32 addr;     // below 0x10000000: the asset id (sprite_drawImage steps it through the tiles of a big
                            // image); else the address of a table of frameCount per-frame asset ids
    /* 0x4 */ u8 frameCount;
    /* 0x5 */ u8 pad5;
    /* 0x6 */ u16 width;
    /* 0x8 */ u16 height;
    /* 0xA */ u8 fmt;      // G_IM_FMT_*; 5 = two-cycle colour image plus a 4-bit tile; CI: the palette follows the texels
    /* 0xB */ u8 siz;      // G_IM_SIZ_*
} TextureDesc; /* size 0xC */

/* The texture coordinates of one vertex (Vtx.v.tc); gModelSavedTexCoords[id] saves a model's originals. */
typedef struct TexCoord {
    /* 0x0 */ s16 s;
    /* 0x2 */ s16 t;
} TexCoord;

/* The texture of one particle resource (gParticleTexInfos[id]; game/Sprite/LevelSpriteSetup/levelspritesetup.c and game/Sprite/LevelSprites/levelsprites.c read it). */
typedef struct ParticleTexInfo {
    /* 0x0 */ u8  flags;      // 0x01, 0x08: the slot's bit in gSpritePingPongTypes, gSpriteRandomFlipTypes; 0x04: more y jitter
                              // 0x10: one frame fewer; 0x80: gSpriteTypePasses = 2 (sprite_setupParticleSlot)
    /* 0x1 */ u8  frameCount;
    /* 0x2 */ u16 frameSize;  // bytes of one frame
    /* 0x4 */ s16 scaleX;     // base x scale of the sprite
    /* 0x6 */ s16 scaleY;     // base y scale of the sprite
    /* 0x8 */ u8  width;      // texture width (sprite_loadParticleTextures: tile extent (width << 5) - 1)
    /* 0x9 */ u8  unk9;       // 5 for two resources, else 0; not read by the code
} ParticleTexInfo; /* size 0xA */

/* The resource picked for one of the 15 particle sprite types (gParticleSlotResources[15], game/Sprite/LevelSpriteSetup/levelspritesetup.c). */
typedef struct ParticleResource {
    /* 0x0 */ u16 id; // 0xFF: none
    /* 0x2 */ u16 flags;
} ParticleResource;

/* The texture file of one particle sprite type (gSpriteTypeTexFiles[15]; loaded by game/Sprite/LevelSprites/levelsprites.c). */
typedef struct ParticleTexFile {
    /* 0x0 */ s32 devAddr;
    /* 0x4 */ s32 size;
    /* 0x8 */ void *buf;
    /* 0xC */ u8  used; // set when a sprite of this type was built this frame
    /* 0xD */ u8  padD[3];
} ParticleTexFile; // size 0x10

/* Per-model blood settings, indexed by blood_getProfile's profile index (the table gBloodProfiles, game/Effects/Blood/blood.c). */
typedef struct BloodProfile {
    /* 0x0 */ Vec3f offset; // where blood comes from, relative to the actor's bone 12
    /* 0xC */ u16 chunkModel; // model of the gore chunk thrown off the actor (particle_newModelParticleWithFloor)
    /* 0xE */ u8 bloodKind; // 0 or 1: the spray kind (blood_spawnBurst copies 1 to spray.kind); 2: no blood (sprays and drips are skipped)
    /* 0xF */ u8 padF;
} BloodProfile; /* size 0x10 */

/* A camera message payload (camera_queueMessage types 7, 8 and 10, applied by camera_processMessages in game/Camera/CameraMessages/cameramessages.c);
 * gCamShot is the shared one that cutscenes and TriggerZones fill in. */
typedef struct CamShot {
    /* 0x00 */ s32 mode;      /* type 7: 0 or 2 = look at at.look.focus; otherwise aim by at.aim */
    /* 0x04 */ s32 scene;     /* index into gCutsceneStates (cutscene scene) */
    /* 0x08 */ f32 fovOffset; /* copied to gViewFovOffset, the FOV offset, when that scene is active */
    /* 0x0C */ f32 yaw;       /* types 8 and 10: the end yaw; 999.0f = behind the player */
    /* 0x10 */ s32 duration;  /* type 10: transition length */
    /* 0x14 */ Vec3f eye;
    /* 0x20 */ union {
        struct {
            /* 0x20 */ Vec3f focus;
            /* 0x2C */ f32 roll;
            /* 0x30 */ f32 fovX;
            /* 0x34 */ f32 fovY;
        } look;               /* modes 0 and 2 */
        struct {
            /* 0x20 */ f32 roll;
            /* 0x24 */ f32 pitch;
            /* 0x28 */ f32 yaw;
            /* 0x2C */ f32 fovX;
            /* 0x30 */ f32 fovY;
        } aim;                /* other modes; angles in degrees */
    } at;
} CamShot; // size 0x38 (gCutsceneActorLock follows)

/* Zone types: TriggerZone.kind >> 2. Original names (Oct 2000 debugger table); the US spawn table
 * gZoneSpawnHandlers has the same 26 entries, and the users agree (0 camera, 2 sound, 7 music channel, 8 warp,
 * 17 glow particles, 24 local directional light). */
enum ZoneType {
    ZONE_TYPE_CAMERA,                  /* 0x00 */
    ZONE_TYPE_CHAR_FLAGS,              /* 0x01 */
    ZONE_TYPE_SOUND,                   /* 0x02 */
    ZONE_TYPE_NEUTRAL,                 /* 0x03 */
    ZONE_TYPE_MINI_SHAPE,              /* 0x04 */
    ZONE_TYPE_BADDY_GROUP,             /* 0x05 */
    ZONE_TYPE_REFLECTION,              /* 0x06 */
    ZONE_TYPE_TUNE_CHANNEL,            /* 0x07 */
    ZONE_TYPE_WARP,                    /* 0x08 */
    ZONE_TYPE_LIGHT_SETUP,             /* 0x09 */
    ZONE_TYPE_LIGHT_CONTROL,           /* 0x0A */
    ZONE_TYPE_CONTEXT,                 /* 0x0B */
    ZONE_TYPE_EFFECT,                  /* 0x0C */
    ZONE_TYPE_CUTSCENE,                /* 0x0D */
    ZONE_TYPE_TUNE,                    /* 0x0E */
    ZONE_TYPE_LIGHT_AMBIENT_LOCAL,     /* 0x0F */
    ZONE_TYPE_LIGHT_DIRECTIONAL,       /* 0x10 */
    ZONE_TYPE_POINTGLOW,               /* 0x11 */
    ZONE_TYPE_FIRE,                    /* 0x12 */
    ZONE_TYPE_FLACK,                   /* 0x13 */
    ZONE_TYPE_BULLET,                  /* 0x14 */
    ZONE_TYPE_MISSILE,                 /* 0x15 */
    ZONE_TYPE_DISCO_BALL,              /* 0x16 */
    ZONE_TYPE_LASER_TUBE,              /* 0x17 */
    ZONE_TYPE_LIGHT_DIRECTIONAL_LOCAL, /* 0x18 */
    ZONE_TYPE_AUDIO_CONTROL,           /* 0x19 */
    ZONE_TYPE_COUNT
};

/* Zone area types (original "zone area type"): TriggerZone.kind & 3. Names are ours, from the
 * containment test zone_isOutside. */
enum ZoneAreaType {
    ZONE_AREA_CYLINDER, /* xSize radius, ySize height above the base; tilted by pitch/yaw */
    ZONE_AREA_SPHERE,   /* xSize radius */
    ZONE_AREA_BOX,      /* half extents xSize/zSize, ySize height above the base */
    ZONE_AREA_GATE      /* a rectangle the actor must cross from behind (xSize half width, ySize height) */
};

#define ZONE_TYPE(zone)      ((zone)->kind >> 2)
#define ZONE_AREA_TYPE(zone) ((zone)->kind & 3)

/* A level placement record (TriggerZones proper, gates, markers, light points): zones
 * points at the table. original: struct zone (rom_debug_struct.c) */
typedef struct TriggerZone {
    /* 0x00 */ s16 x;
    /* 0x02 */ s16 y;
    /* 0x04 */ s16 z;
    /* 0x06 */ s16 xSize;   // radius, or the x half extent
    /* 0x08 */ s16 ySize;   // height
    /* 0x0A */ s16 zSize;   // the z half extent
    /* 0x0C */ f32 pitch;   // degrees
    /* 0x10 */ f32 yaw;     // degrees
    /* 0x14 */ u8  inactive;
    /* 0x15 */ u8  kind;    // original "zone type" (bits 7-2, enum ZoneType) and "zone area type" (bits 1-0, enum ZoneAreaType)
    /* 0x16 */ u8  flags;   // bit 0: only triggers near the ground
    /* 0x17 */ u8  subTypeData;
    /* 0x18 */ u32 data1;   // per-type parameters (a colour for light points)
    /* 0x1C */ u32 data2;
    /* 0x20 */ u32 data3;
    /* 0x24 */ f32 sinPitch;
    /* 0x28 */ f32 cosPitch;
    /* 0x2C */ f32 sinYaw;
    /* 0x30 */ f32 cosYaw;
} TriggerZone; // size 0x34

/*
 * A stage-parts object (set up by level_spawnStageZone, run by effect_advanceStage): it steps through eight parts, one
 * shown at a time, while emitting effects on an arc of radius `radius` around (centerX, centerZ).
 */
typedef struct {
    /* 0x00 */ TriggerZone *zone; /* the zone that set it up; message 0x3F (StageMsg.zone) names it */
    /* 0x04 */ u8 set;            /* zone->data2: the column of gStagePartObjectIds, the id of message 0x42 */
    /* 0x05 */ u8 mirror;         /* set >= 4; bit 0 mirrors the effect angles */
    /* 0x06 */ s16 stageTimer;
    /* 0x08 */ u8 stage;
    /* 0x09 */ u8 pad9[3];
    /* 0x0C */ WorldObject *parts[8]; /* the inactive ones are hidden */
    /* 0x2C */ f32 kindSpriteAccum; /* fractional count of particle_spawnKindSprite sprites still to spawn */
    /* 0x30 */ f32 flareAccum;      /* the same for the flare sprites */
    /* 0x34 */ f32 debrisAccum;     /* for the debris pieces */
    /* 0x38 */ f32 burstAccum;      /* for the weapon_spawnImpactBurst bursts */
    /* 0x3C */ s16 eventTimer;
    /* 0x3E */ u8 pad3E[2];
    /* 0x40 */ f32 centerX; /* from the type-3 zone 0x15 of the same set */
    /* 0x44 */ f32 centerZ;
    /* 0x48 */ f32 radius;
} StageState; /* size 0x4C */

/*
 * A dynamic point light (0x34 bytes; 0x20 in debug). Every allocated light sits in the singly
 * linked list gPointLights. A LightEffect (below) drives one through LightEffect.light.
 */
typedef struct PointLight {
    /* 0x00 */ struct PointLight *next;
    /* 0x04 */ u8 unk4;              // only lights with 0 get a position / distance
    /* 0x05 */ u8 color[3];
    /* 0x08 */ u8 lightMask;         // matched against the caller's light mask; bit 0 = per-player
    /* 0x09 */ u8 disabled;
    /* 0x0A */ u8 hiddenPlayers;     // per-player bit: hidden from that player
    /* 0x0B */ u8 group;             // id used by light_setGroupDisabled
    /* 0x0C */ u8 pickedPlayers;     // per-player bit, cleared every frame by light_clearPlayerMasks
    /* 0x0D */ u8 padD;
    /* 0x0E */ s16 x;                // x == -0x8000: (y << 16 | z) is a pointer to an f32[3] position
    /* 0x10 */ s16 y;
    /* 0x12 */ s16 z;
#if VERSION >= VERSION_US
    /* 0x14 */ s16 viewPos[4][3];    // position transformed by player i's view matrix
#else
    /* 0x14 */ s16 viewPos[1][3];    // debug: one view's (the fields after it are 18 bytes lower)
#endif
    /* 0x2C */ u8 unk2C;
    /* 0x2D */ u8 unk2D;
    /* 0x2E */ u8 unk2E;
    /* 0x2F */ u8 radius;
    /* 0x30 */ u8 viewPosValid;      // per-player bit: viewPos[i] is up to date
} PointLight;

/* A point light as the microcode reads it (0x30 bytes, loaded with G_MV_LIGHT). */
typedef struct PointLightGfx {
    /* 0x00 */ u8 col[3];
    /* 0x03 */ u8 pad3;
    /* 0x04 */ u8 colc[3];
    /* 0x07 */ u8 pad7;
    /* 0x08 */ s8 dir[3];
    /* 0x0B */ u8 padB;
    /* 0x0C */ u8 radius;
    /* 0x0D */ u8 padD[0x13];       // the microcode writes the rotated light direction at 0x18 (docs/formats/gfx-ucode.md)
    /* 0x20 */ s16 pos[4];
    /* 0x28 */ s16 pos2[4];
} PointLightGfx;

/* A node of the zone lists gAmbientZones (ambient colour TriggerZones) and gDirectionalZones (tint TriggerZones), built by light_applyZone. */
typedef struct ZoneLink {
    /* 0x0 */ struct ZoneLink *next;
    /* 0x4 */ TriggerZone *zone;
} ZoneLink;

/* A timed node in the gTriggerNodes list, allocated by collision_addTriggerNode. */
typedef struct TriggerNode {
    /* 0x00 */ struct TriggerNode *next;
    /* 0x04 */ s16 lifetime; // frames left; -1 = never expires
    /* 0x06 */ s16 x;
    /* 0x08 */ s16 y;
    /* 0x0A */ s16 z;
    /* 0x0C */ u8 check;     // index into gTriggerChecks
    /* 0x0D */ u8 action;    // index into gTriggerActions, run when check passes
    /* 0x0E */ u8 delay;     // frames before check starts running
    /* 0x0F */ u8 padF;
} TriggerNode;

typedef struct {
    u8 r, g, b;
} Color24;

/* A group of vertices whose colors fade together towards their own target colors. */
typedef struct {
    /* 0x0 */ Color24 *colors; // target color of each vertex
    /* 0x4 */ u16 *vertexIndices;
    /* 0x8 */ s32 count;
} VtxColorGroup; // size 0xC

/* D_800CC298 (0x18 bytes): state of the per-type texture animations (actor_updateTypeAnims, game/Beam/AimedBeam/aimedbeam.c). */
typedef struct TexAnimState {
    /* 0x00 */ f32 fastAngle;     // degrees, -4 per tick: texcoord rotation of type 0x24's second vertex group
    /* 0x04 */ f32 slowAngle;     // degrees, -0.5 per tick: texcoord rotation of type 0x24's first vertex group
    /* 0x08 */ s8  scrollT;       // type 0x24: random T scroll step (-2..2) of tile 4
    /* 0x09 */ s8  sweepS;        // type 0x2C: S position of tile 0xAA, swept back and forth over 0..41
    /* 0x0A */ s8  sweepStep;     // +1 or -1: direction of sweepS
    /* 0x0B */ u8  colourPhases[4]; // type 0x3A: binary angles of the four vertex-colour ramps
    /* 0x0F */ u8  frameTimer;    // type 0x4B: ticks since its unk68 frame last stepped (steps at 4)
    /* 0x10 */ u8  fadeLevel;     // type 0x54: vertex-colour ramp 0..255, +-20 per frame with taskint[2]
    /* 0x11 */ u8  pad11;
    /* 0x12 */ s16 tilt;
    /* 0x14 */ s16 pulse;
    /* 0x16 */ u8  pad16[2];
} TexAnimState; // size 0x18

/* One rising bubble sprite (drawn by hud_drawBubbles); gHudBubbles[6]. */
typedef struct Bubble {
    /* 0x0 */ s16 x;
    /* 0x2 */ s16 y;
    /* 0x4 */ s16 originX;
    /* 0x6 */ s16 size;
    /* 0x8 */ s16 radius;
    /* 0xA */ s16 timer;
    /* 0xC */ u8  accel;
    /* 0xD */ u8  state;
    /* 0xE */ u8  angle;
    /* 0xF */ u8  phase;
} Bubble; // size 0x10

/* A water-surface vertex (Vtx layout) and its rest position/colour (game/Hud/PlayerOverlay/playeroverlay.c). */
typedef struct WaterVtx {
    /* 0x0 */ s16 ob[3];
    /* 0x6 */ u16 flag;
    /* 0x8 */ s16 tc[2];
    /* 0xC */ u8  cn[4];
} WaterVtx; // size 0x10

typedef struct WaterBase {
    /* 0x0 */ s16 ob[3];
    /* 0x6 */ u8  cn[4];
} WaterBase; // size 0xA

/* gHudWaterStage: the animated water surface (game/Hud/PlayerOverlay/playeroverlay.c). */
typedef struct WaterStage {
    /* 0x00 */ Mtx mtx[2];
    /* 0x80 */ Gfx *dl;
    /* 0x84 */ WaterVtx *vtx[2];
    /* 0x8C */ WaterBase *shapes[2]; /* [0] the rest shape, [1] the shape it blends to */
    /* 0x94 */ f32 blend;       /* 0..1 from shapes[0] to shapes[1] */
    /* 0x98 */ f32 blendSpeed;  /* per tick, reversed at blendCentre -/+ 0.2 */
    /* 0x9C */ f32 blendCentre;
    /* 0xA0 */ f32 rotXOffset;  /* degrees, subtracted from the surface's x rotation */
    /* 0xA4 */ f32 rotXSpeed;   /* added to rotXOffset each frame */
    /* 0xA8 */ f32 rotYOffset;  /* degrees, added to the surface's y rotation (rocks between -2 and 2) */
    /* 0xAC */ f32 rotYSpeed;   /* per tick */
    /* 0xB0 */ u16 tex[4];
    /* 0xB8 */ s16 timer;
    /* 0xBA */ u8  alpha;
    /* 0xBB */ u8  count;
} WaterStage; // size 0xC0

/* One loaded particle model, shared by every live particle that uses it (gParticleModelUseCounts counts them). */
typedef struct ParticleNode {
#ifdef NATIVE_PORT /* port: phase 6, four-byte slot: the resource is a table of 32-bit words that starts with a display list address */
    /* 0x0 */ u32 *resource;
#else
    /* 0x0 */ Gfx **resource; // the model resource; its first word points to the display list
#endif
    /* 0x4 */ struct ParticleNode *next;
    /* 0x8 */ struct ParticleNode *prev;
    /* 0xC */ u16 model;
    /* 0xE */ u8 keepLoaded;
} ParticleNode;

/* A cached keyframe: loaded vertex positions plus ticks left before it is freed. */
typedef struct {
    s16 (*positions)[3];
    u8 timer;
    u8 pad5[3];
} VtxMorphFrame;

/* The two end points of a rope (level data such as gCogLandRope1Ends), higher end first. */
typedef struct RopeEnds {
    /* 0x00 */ Vec3f top;
    /* 0x0C */ Vec3f bottom;
} RopeEnds; /* size 0x18 */

/* Spawn data of a rope; rope_create (game/Rope/SwingRope/swingrope.c) copies it into the new Rope from its id field on. */
typedef struct RopeSpawn {
    /* 0x00 */ s8 id;
    /* 0x01 */ u8 pad1[3];
    /* 0x04 */ RopeEnds ends;
    /* 0x1C */ f32 length;     /* |top.y - bottom.y| */
    /* 0x20 */ s8 unk20;
    /* 0x21 */ u8 pad21[3];
} RopeSpawn; /* size 0x24 */

/* The streaming music player's voice (gStreamVoice; set up by game/Audio/Mp3Voice/mp3voice, run by
 * game/Audio/Mp3Player/mp3player). It carries its own copy of the libaudio envmixer parameter block
 * at the offsets N_PVoice uses for em_state onwards (pan at 0x0C, volume at 0x0E, cvolL/cvolR,
 * the two rate pairs, the two targets), and from 0x30 a low-pass filter laid out as LowPass is up
 * to its first state pointer (fc, fgain, the coefficient vector, first, fstate[0]). The fields
 * outside those blocks are Rare's: the decoder, the stream's ROM window and read callback, the
 * decoded buffers and the player state. */
typedef struct StreamVoice {
    /* 0x00 */ s32  romAddr;        // ROM address of the stream (read at romAddr + streamPos)
    /* 0x04 */ struct Mp3Decoder *decoder;
    /* 0x08 */ void *em_state;      // ENVMIX_STATE: 0x50-byte heap block
    /* 0x0C */ s16  em_pan;
    /* 0x0E */ s16  em_volume;
    /* 0x10 */ s16  em_cvolL;
    /* 0x12 */ s16  em_cvolR;
    /* 0x14 */ s16  em_dryamt;
    /* 0x16 */ s16  em_wetamt;
    /* 0x18 */ u16  em_lratl;
    /* 0x1A */ s16  em_lratm;
    /* 0x1C */ s16  em_ltgt;
    /* 0x1E */ u16  em_rratl;
    /* 0x20 */ s16  em_rratm;
    /* 0x22 */ s16  em_rtgt;
#if VERSION == VERSION_EU
    /* 0x24 */ u8   em_first;       // nonzero: program the envmixer on the next frame
    /* 0x25 */ u8   unk25;          // EU only: mp3_pullFrame sets it when mp3_open succeeds, then skips the filter and envmixer for one frame and clears it
#else
    /* 0x24 */ s16  em_first;       // nonzero: program the envmixer on the next frame
#endif
    /* 0x26 */ u8   pad26[0x2];
    /* 0x28 */ s32  em_delta;
    /* 0x2C */ s32  em_segEnd;
#ifdef NATIVE_PORT /* port: phase 6, runtime layout (question 34): align the LowPass block so the pole filter gets an 8-byte aligned coefficient vector */
    /* 0x30 */ s16  fc __attribute__((aligned(8)));
#else
    /* 0x30 */ s16  fc;             // the low-pass filter (passed to audio_updateLowPassCoefs as a LowPass)
#endif
    /* 0x32 */ s16  fgain;          // the filter runs while it is > 0
    /* 0x34 */ u8   pad34[0x4];
    /* 0x38 */ s16  fccoef[16];     // the coefficient vector (its physical address goes in an acmd)
    /* 0x58 */ s32  first;          // 2 after fc/fgain change, cleared once loaded (not em_first)
    /* 0x5C */ void *fstate;        // 8-byte heap block
    /* 0x60 */ s32  streamSize;     // the stream's length in bytes
    /* 0x64 */ s32  streamPos;      // the next byte to read
    /* 0x68 */ u8  *pcm;            // the decoded buffers of the current block
    /* 0x6C */ s32  pcmCount;       // samples in the current block
    /* 0x70 */ s32  pcmPos;         // samples of the current block already queued
    /* 0x74 */ void *unk74[1];      // 0x440-byte heap block, cleared on restart; the DMA source of
                                    // channel i is unk74[i] (for a second channel: the word unk78)
    /* 0x78 */ s32  unk78;          // the DMEM state slot, stepped by 0x24 per block
    /* 0x7C */ s32 (*read)(s32 handle, void *dst, s32 size, s32 seekPos); // Mp3ReadFn
    /* 0x80 */ void (*tagCallback)(s32, void *, s32); // gets each MP3 frame's copyright tag
    /* 0x84 */ s32  playState;      // player state: 1 running, 2/6 paused, 3 stopping, 4/5 opening, 7 resuming
    /* 0x88 */ s32  targetVolume;
    /* 0x8C */ u8   pad8C[0x4];
    /* 0x90 */ u32  rampLength;     // the volume ramp's length in samples
    /* 0x94 */ s16  pan;            // the requested pan, slewed towards targetPan (em_pan is the mixed pan)
    /* 0x96 */ s16  targetPan;
    /* 0x98 */ u8   waitFrames;     // frames to wait before opening or resuming
    /* 0x99 */ u8   stereo;         // nonzero: the stream is stereo
    /* 0x9A */ u8   unk9A;
    /* 0x9B */ u8   pad9B[0x5];
} StreamVoice; // size 0xA0

/* A multiplayer spawn point (0x18 bytes) in the gSpawnPoints table, gSpawnPointCount entries long. */
typedef struct SpawnPoint {
    /* 0x00 */ s16 pos[3];
    /* 0x06 */ u8  tilt;   /* vertical tilt (Actor.vtilt), 256 units per turn */
    /* 0x07 */ u8  facing; /* angle, 256 units per turn */
    /* 0x08 */ Vec3f cameraEye; /* the camera eye (camera_placeAt) */
    /* 0x14 */ u8  unk14;
    /* 0x15 */ s8  doorWalkTime; /* copied into ActorCtl.door_walkf_time */
    /* 0x16 */ s8  link;   /* index of the spawn point to use instead; 0 = none, -1 = invalid */
    /* 0x17 */ u8  pad17;
} SpawnPoint; // size 0x18

/* Objects a bullet trace ignores (weapon_fireBullet / weapon_filterBulletTarget, game/Weapon/Bullet/bullet.c). */
typedef struct IgnoreList {
    /* 0x00 */ s32 count;
    /* 0x04 */ Actor *objs[3];
} IgnoreList; // size 0x10

/* Near/far planes view_setClipPlanes recorded for a view (gViewClips[view]); near -1.0f marks none. */
typedef struct ViewClip {
    /* 0x0 */ f32 near;
    /* 0x4 */ f32 far;
} ViewClip;

/* The two half-axes that span a particle quad (particle_computeQuadAxes, game/Particle/QuadParticle/quadparticle.c). */
typedef struct ParticleAxes {
    /* 0x00 */ Vec3f u;
    /* 0x0C */ Vec3f v;
} ParticleAxes; // size 0x18

/* Swarm script commands (game/Script/SwarmCmd/swarmcmd.c). The spawn command (script_spawnSwarm) for swarm_createSwarm. */
typedef struct SwarmSpawnCmd {
    /* 0x00 */ s32 id;
    /* 0x04 */ u32 memberCount; /* low byte */
    /* 0x08 */ u32 tag;         /* low byte */
    /* 0x0C */ s32 x;
    /* 0x10 */ s32 y;
    /* 0x14 */ s32 z;
    /* 0x18 */ s32 unk18;
    /* 0x1C */ s32 playSfx;
} SwarmSpawnCmd;

/* The target command (script_swarmCommand, script_swarmQuery): op 0 follows an object, op 1 heads for a point. */
typedef struct SwarmTargetCmd {
    /* 0x00 */ u8  pad0[0x8];
    /* 0x08 */ s32 target;          /* op 0: object id (bit 13 masked off); op 1: x */
    /* 0x0C */ s32 argC;            /* op 0: signed low-half y offset; op 1: y */
    /* 0x10 */ s32 z;               /* op 1 */
    /* 0x14 */ s32 yOffset;         /* op 1 */
} SwarmTargetCmd;

/* One 5-byte command of an object script (Actor.scriptCmd, run by script_runActor in game/Script/ObjScript/objscript.c): op indexes the
 * command table gObjScriptHandlers, args are copied to gScriptArg0..gScriptArg3; an op >= 247 is a 1-byte label. */
struct ObjScriptCmd {
    /* 0x0 */ u8 op;
    /* 0x1 */ u8 args[4];
}; // size 0x5

/*
 * Light effect payloads (game/Effects/Light/light.c, "../Effects/Light/light.c"). Each is stored inline at
 * LightEffect.data; the effect's update callback (LightEffect.update) selects which one.
 */

/* Pulse (light_applyPulse): radius = base + amplitude * sin(phase). */
typedef struct LightPulse {
    /* 0x0 */ f32 base;
    /* 0x4 */ f32 amplitude;
    /* 0x8 */ f32 phase;
    /* 0xC */ f32 speed; // phase advance per frame
} LightPulse; // size 0x10

/* Jitter (light_applyJitter): radius eases towards random targets, mostly between low and mid. */
typedef struct LightJitter {
    /* 0x00 */ f32 mid;
    /* 0x04 */ f32 low;
    /* 0x08 */ f32 high;
    /* 0x0C */ f32 target;
    /* 0x10 */ f32 timer;     // frames until the next target
    /* 0x14 */ f32 interval;  // longest time between targets
    /* 0x18 */ f32 smoothing; // fraction of the distance to the target covered per frame
    /* 0x1C */ f32 level;     // current radius
} LightJitter; // size 0x20

/* Flicker (light_updateFlicker): bursts of flickers that ramp the light up from dark. */
typedef struct LightFlicker {
    /* 0x00 */ f32 peak;  // radius a flicker ramps up to
    /* 0x04 */ f32 level; // current radius
    /* 0x08 */ f32 rate;  // radius gained per frame
    /* 0x0C */ f32 delay; // frames before the current flicker starts ramping
    /* 0x10 */ s16 count; // flickers left in this burst
    /* 0x12 */ u8  sound; // play a sound on each flicker
} LightFlicker; // size 0x14

/* An effect tied to an actor without following a bone. */
typedef struct LightActorRef {
    /* 0x0 */ Actor *actor;
    /* 0x4 */ u8 actorId; // actor->unique_id when attached
    /* 0x5 */ u8 eventHandler; // index into gLightActorEventHandlers: handler for other events
} LightActorRef; // size 0x8

/* The light follows an actor, or a point on one of its bones (light_followActor). */
typedef struct LightAttach {
    /* 0x00 */ Actor *actor;
    /* 0x04 */ u8 actorId;   // actor->unique_id when attached; a change means the actor slot was reused
    /* 0x05 */ u8 bone;      // index of the bone matrix in actor->ob_matrix_ptr
    /* 0x06 */ u8 pad6[0x2];
    /* 0x08 */ Vec3f offset; // position in the bone's frame
    /* 0x14 */ s8 callback;     // index into gLightAttachCallbacks, or -1
    /* 0x15 */ u8 eventHandler; // index into gLightAttachEventHandlers: handler for other events
} LightAttach; // size 0x18

/* A light cast along a beam from an actor's bone, stopping at the first hit (light_updateBeam). */
typedef struct LightBeam {
    /* 0x00 */ Actor *actor;
    /* 0x04 */ u8 actorId;  // actor->unique_id when attached
    /* 0x05 */ u8 bone;     // index of the bone matrix in actor->ob_matrix_ptr
    /* 0x06 */ u8 pad6[0x2];
    /* 0x08 */ Vec3f start; // beam start in the bone's frame
    /* 0x14 */ Vec3f end;   // beam end in the bone's frame
    /* 0x20 */ f32 scale;   // hit distance to radius
    /* 0x24 */ u8 flags;        // 1: cast from the bone, 2: flag the hit actor
    /* 0x25 */ u8 eventHandler; // index into gLightBeamEventHandlers: handler for other events
} LightBeam; // size 0x28

/* Colour pulse: colour = base + amplitude * sin(phase). */
typedef struct LightColourPulse {
    /* 0x00 */ Vec3f base;
    /* 0x0C */ Vec3f amplitude;
    /* 0x18 */ f32 phase;
    /* 0x1C */ f32 speed; // phase advance per frame
} LightColourPulse; // size 0x20

/* Cycle (light_updateCycle): low, rising, high, falling, with a callback on entering each state. */
typedef struct LightCycle {
    /* 0x00 */ f32 high;
    /* 0x04 */ f32 low;
    /* 0x08 */ f32 range;     // high - low
    /* 0x0C */ f32 time;      // position in the cycle
    /* 0x10 */ f32 riseStart;
    /* 0x14 */ f32 riseEnd;
    /* 0x18 */ f32 fallStart;
    /* 0x1C */ f32 period;    // also the end of the fall
    /* 0x20 */ f32 invRamp;   // 1 / rise (and fall) duration
    /* 0x24 */ u8  state;     // 0 low, 1 rising, 2 high, 3 falling
    /* 0x25 */ s8  onLow;     // gLightCycleCallbacks callback run on entering each state, or -1
    /* 0x26 */ s8  onRise;
    /* 0x27 */ s8  onHigh;
    /* 0x28 */ s8  onFall;
} LightCycle; // size 0x2C; the effect reserves 0x30 bytes for it

/* Lightning (light_updateLightning): idle for a random wait, then a burst of decaying flashes with thunder. */
typedef struct LightStorm {
    /* 0x00 */ f32 level;         // current radius
    /* 0x04 */ f32 decay;         // fraction of the level lost per frame
    /* 0x08 */ f32 waitTimer;     // frames until the next burst
    /* 0x0C */ f32 waitMin;
    /* 0x10 */ f32 waitRange;
    /* 0x14 */ s32 flashes;       // flashes left in the current burst
    /* 0x18 */ s32 flashesMin;
    /* 0x1C */ s32 flashesRange;
    /* 0x20 */ f32 flashTimer;    // frames until the next flash
    /* 0x24 */ f32 flashGapMin;
    /* 0x28 */ f32 flashGapRange;
    /* 0x2C */ f32 flashMin;      // radius of a flash
    /* 0x30 */ f32 flashRange;
} LightStorm; // size 0x34

/* The light tracks three f32s owned by someone else (light_createTracking). */
typedef struct LightTrack {
    /* 0x0 */ f32 *x;
    /* 0x4 */ f32 *y;
    /* 0x8 */ f32 *z;
    /* 0xC */ s8 callback; // gLightTrackCallbacks update callback, or -1
    /* 0xD */ u8 handler;  // gLightTrackEventHandlers event handler index
} LightTrack; // size 0x10

/* Radius follows the value read by effect_getColorAnimBlend (light_updateColourAnimFollow). */
typedef struct LightFollow {
    /* 0x0 */ s32 source;
    /* 0x4 */ f32 base;
    /* 0x8 */ f32 scale;
} LightFollow; // size 0xC

/* Flash (light_updateFlash): decays each frame; event 0x33 relights it. */
typedef struct LightFlash {
    /* 0x0 */ f32 level;
    /* 0x4 */ u8 id;
} LightFlash; // size 0x8

/* A fixed point transformed by a matrix each frame (light_updateTransformed). */
typedef struct LightTransformed {
    /* 0x00 */ Vec3f position;
    /* 0x0C */ struct WorldObject *placement; // its rotation and position transform the point (math_transformObjectPointRefs)
} LightTransformed; // size 0x10

/* A light swinging about a pivot with an object's rotation (light_updateSwing). */
typedef struct LightSwing {
    /* 0x00 */ f32 offset;          // passed as y to math_transformPoint
    /* 0x04 */ f32 scale;           // applied to the object's rotX / rotZ
    /* 0x08 */ WorldObject *object;
    /* 0x0C */ Vec3f pivot;
} LightSwing; // size 0x18

/* LightEffect.data of a flash that slides along the ground (game/Effects/GroundFlash/groundflash.c). */
struct GroundFlash {
    /* 0x00 */ Vec2fXZ position;
    /* 0x08 */ Vec2fXZ velocity;
    /* 0x10 */ f32 height;      /* used when the ground probe finds nothing */
    /* 0x14 */ f32 probeHeight; /* height the ground probe starts from */
    /* 0x18 */ f32 lifetime;
    /* 0x1C */ CollisionHit ground;
}; // size 0x40

/* LightEffect.data: one payload per kind of light effect. */
typedef union LightEffectData {
    s32 index;            // light_updateSeqTrack: entry of gSeqTrackStates[0]
    void *object;         // a plain pointer payload (e.g. the lamp DynModel of game/Effects/SwingingLamp/swinginglamp.c)
    WorldObject *mount;   // light_updateMounted: the light hangs below this object
    LightPulse pulse;
    LightJitter jitter;
    LightFlicker flicker;
    LightActorRef actorRef;
    LightAttach attach;
    LightBeam beam;
    LightColourPulse colourPulse;
    LightCycle cycle;
    LightStorm storm;
    LightTrack track;
    LightFollow follow;
    LightFlash flash;
    LightTransformed transformed;
    LightSwing swing;
    struct {
        /* 0x00 */ LightPulse pulse;
        /* 0x10 */ WorldObject *object; // the effect ends once this object is inactive
    } objectPulse;    // light_createObjectPulse
    struct {
        /* 0x00 */ LightAttach attach;
        /* 0x18 */ LightPulse pulse;
    } attachPulse;    // light_createActorPulse
    struct {
        /* 0x00 */ LightActorRef ref;
        /* 0x08 */ LightJitter jitter;
        /* 0x28 */ void *user; // e.g. the AnchorEmitter of particle_spawnAnchorEmitterSprite
    } actorJitter;    // light_updateActorFlicker
    struct {
        /* 0x00 */ LightTrack track;
        /* 0x10 */ LightActorRef ref;
    } trackActor;     // effect_spawnBloodTrailRibbonAndLight (game/Effects/FollowEffects/followeffects.c)
    struct {
        /* 0x00 */ LightCycle cycle;
        /* 0x2C */ u8 pad2C[4];
        /* 0x30 */ u8 objectId; // WorldObject id (gfx_findObjectById) flagged by the cycle callbacks
    } objectCycle;    // light_cbObjectCycle
    struct GroundFlash groundFlash; // effect_updateGroundFlash
} LightEffectData;

/* LightEffect.flags */
#define LIGHT_EFFECT_TIMED      1 // lifetime counts down; the effect ends below 0
#define LIGHT_EFFECT_OWNS_LIGHT 2 // the light is freed with the effect (light_createWithEffect)

/*
 * A light effect instance (object type 53, allocated by light_createEffect with effect_newObject): a 0x18-byte
 * header, then a payload of the requested size. The first 0xD bytes (type to owner) are the object-list
 * head of EffectHeader; 0xD-0xF differ from it. The allocation is 0x18 + payload size, so
 * sizeof(LightEffect) is not used.
 */
typedef struct LightEffect {
    /* 0x00 */ u8 type;
    /* 0x01 */ u8 kind;
    /* 0x02 */ u8 pad2[2];
    /* 0x04 */ struct EffectHeader *prev;
    /* 0x08 */ struct EffectHeader *next;
    /* 0x0C */ u8 owner;
    /* 0x0D */ u8 unkD;
    /* 0x0E */ u8 flags;       // LIGHT_EFFECT_*
    /* 0x0F */ s8 update;      // index into gLightEffectUpdates, or -1
    /* 0x10 */ s16 lifetime;   // frames left when LIGHT_EFFECT_TIMED
    /* 0x12 */ u8 lightType;   // index into the handler tables gLightEffectEventHandlers / gLightEffectDestroyHandlers / gLightEffectFreeHandlers;
                               // also the id events 0x17-0x22 are addressed to
    /* 0x13 */ u8 pad13;
    /* 0x14 */ PointLight *light;
    /* 0x18 */ LightEffectData data;
} LightEffect;

/* The first fields of a LightEffect (0xE-0x13), passed to light_createEffect and copied into the effect. */
typedef struct LightEffectHeader {
    /* 0x0 */ s8  flags;     // LIGHT_EFFECT_*
    /* 0x1 */ s8  update;    // index into gLightEffectUpdates, or -1
    /* 0x2 */ s16 lifetime;
    /* 0x4 */ s8  lightType;
    /* 0x5 */ u8  pad5;
} LightEffectHeader; // size 0x6

/* Per-track state of a running cutscene; gSeqTrackStates[scene] points at one per track. */
typedef struct SeqTrackState {
    /* 0x00 */ f32 x;
    /* 0x04 */ f32 y;
    /* 0x08 */ f32 z;
    /* 0x0C */ f32 pitch;
    /* 0x10 */ f32 yaw;
    /* 0x14 */ f32 roll;
    /* 0x18 */ f32 unk18; // light radius (light_updateSeqTrack)
    /* 0x1C */ f32 unk1C;
    /* 0x20 */ f32 unk20;
    /* 0x24 */ f32 unk24; // light colour r, g, b (light_updateSeqTrack)
    /* 0x28 */ f32 unk28;
    /* 0x2C */ f32 unk2C;
    /* 0x30 */ f32 unk30;
    /* 0x34 */ f32 unk34;
    /* 0x38 */ f32 yOffset;
    /* 0x3C */ f32 unk3C;
    /* 0x40 */ f32 unk40;
} SeqTrackState; // size 0x44

/* Payload of the light effect events sent by light_sendEvent (handled by light_handleEffectEvent). */
typedef struct LightEventMsg {
    /* 0x0 */ s8  lightType; /* events 0x17-0x22 only reach effects whose lightType matches */
    /* 0x1 */ u8  pad1[0x3];
    /* 0x4 */ void *arg; // event 0x29: an ActorRef; the effects that refer to its actor are dropped
} LightEventMsg; // size 0x8

/* IdRecord.TaskID: bits 9-0 are the task id, bits 15-10 flags. The four original flag names are from
 * the Oct 2000 debugger table; neither PURGE nor SUSPEND set means RUN_BETWEEN_SECTIONS. */
#define TASK_ID_MASK             0x03FF
#define TASK_FLAGS               0xFC00
#define RUN_INIT_ONCE_ONLY       0x0400 /* the init entry runs only when the task is created */
#define DO_NOT_CLEAR_BSS         0x0800 /* a PURGE task keeps its BSS when it is reloaded */
#define PURGE_BETWEEN_SECTIONS   0x1000 /* freed when LoadSection is not the current level */
#define SUSPEND_BETWEEN_SECTIONS 0x2000 /* not run while LoadSection is not the current level */
#define TASK_INIT_PENDING        0x4000 /* the init entry has not run yet */
#define TASK_FINISHED            0x8000 /* the done entry has run; the task no longer runs */

#define TASK_ID(task) ((task)->TaskID & ~TASK_FLAGS)

/* Entry points of a task's script (the `mode` of script_runTask, which interprets it). */
enum TaskEntry {
    TASK_ENTRY_START, /* the script right after the 0x20-byte header, run when the task is created */
    TASK_ENTRY_INIT,  /* InitOffset */
    TASK_ENTRY_RUN,   /* RunOffset, every frame */
    TASK_ENTRY_PURGE, /* PurgeOffset, before the task is freed */
    TASK_ENTRY_DONE   /* DoneOffset, once the task's done flag (gTaskDoneBits bit) is set */
};

/* A loaded task (script and its BSS in one allocation), kept in the doubly linked list gTaskWorkingSet
 * (the task working set) sorted by task id (game/Script/TaskSet/taskset). The offsets are from the record's start.
 * original: Task WorkingSet (rom_debug_struct.c) */
typedef struct IdRecord {
    /* 0x00 */ u16 TaskID;       // task id and flags (TASK_ID_MASK, TASK_FLAGS)
    /* 0x02 */ u16 LoadSection;  // the level (level) the task was loaded in
    /* 0x04 */ u16 TaskSize;     // size of the whole allocation
    /* 0x06 */ u16 BSSSize;
    /* 0x08 */ u16 DataOffset;
    /* 0x0A */ u16 BssOffset;
    /* 0x0C */ u16 unkC;
    /* 0x0E */ u16 InitOffset;
    /* 0x10 */ u16 RunOffset;
    /* 0x12 */ u16 PurgeOffset;
    /* 0x14 */ u16 DoneOffset;
    /* 0x16 */ u16 unk16;
#ifdef NATIVE_PORT /* port: phase 6, four-byte slot (question 7): the task links must fit before the script at 0x20 */
    /* Keep pointer fields in the 32-bit type table. */
    __typeof__(__builtin_choose_expr(sizeof(void *) == 4, (struct IdRecord *)0, (u32)0))
        NextTaskPtr, PrevTaskPtr; /* 0x18, 0x1C */
#else
    /* 0x18 */ struct IdRecord *NextTaskPtr;
    /* 0x1C */ struct IdRecord *PrevTaskPtr;
#endif
} IdRecord; // size 0x20

typedef struct IdRecordList {
    /* 0x00 */ u16 count;
    /* 0x04 */ IdRecord *head;
    /* 0x08 */ IdRecord *tail;
} IdRecordList; // size 0xC

/* The BSS of task 0x83 (script_getTaskBss(0x83)); only the field read by the money counters is known. */
typedef struct {
    /* 0x00 */ u8 pad0[0x64];
    /* 0x64 */ s32 unk64; /* money amount scale: game/Text/AmountText/amounttext.c and game/Hud/HudOverlay/hudoverlay.c apply it in thirds */
} Struct1509B570;

  // size 0x28

/* A debris particle of game/Hud/PlayerOverlay/playeroverlay.c's block stack (a block knocked off the top, hud_removeBlock), in the list
 * gHudBlockDebris; hud_updateBlockStack moves it and frees it when its timer runs out. */
struct BlockDebris {
    /* 0x00 */ Mtx mtx[2];                 /* double-buffered by gDrawBufferIndex */
    /* 0x80 */ struct BlockDebris *next;
    /* 0x84 */ Vec3f pos;
    /* 0x90 */ Vec3f vel;
    /* 0x9C */ Vec3f rot;
    /* 0xA8 */ Vec3f rotVel;
    /* 0xB4 */ u8 timer;
    /* 0xB5 */ u8 padB5[0x3];
}; /* size 0xB8 */

/*
 * Heap block header. Every block (free or allocated) starts with one; the
 * payload handed out by heap_alloc starts right after it. The top byte of
 * taggedSize is the block's tag (0 = free), the low 24 bits its payload size.
 * A free block also links into the free list through its first payload words.
 */
typedef struct AllocatorBlock {
    /* 0x0 */ struct AllocatorBlock *next;
    /* 0x4 */ struct AllocatorBlock *prev;
    /* 0x8 */ u32 taggedSize;
} AllocatorBlock;

#ifdef NATIVE_PORT /* port: phase 6, four-byte slot (question 51): keep both free links in the first eight payload bytes, before the US anim_advance store to frame[0] */
typedef __typeof__(__builtin_choose_expr(sizeof(void *) == 8, (u32)0, (struct AllocatorFreeBlock *)0)) AllocatorFreeLink;

typedef struct AllocatorFreeBlock {
    /* 0x00 */ AllocatorBlock header;
    AllocatorFreeLink nextFree;
    AllocatorFreeLink prevFree;
} AllocatorFreeBlock;
#else
typedef struct AllocatorFreeBlock {
    /* 0x00 */ AllocatorBlock header;
    /* 0x0C */ struct AllocatorFreeBlock *nextFree;
    /* 0x10 */ struct AllocatorFreeBlock *prevFree;
} AllocatorFreeBlock;
#endif

/* A group of linked level entries, gLinkGroups[0..gLinkGroupCount) (loaded by player_loadLinkGroups in game/Player/LinkGroups/linkgroups).
 * Each member is (kind << 12 | index); kind 2 is an object, indexing db_Object_array. */
typedef struct ObjGroup {
    /* 0x00 */ s16 unk0;
    /* 0x02 */ u16 count;
    /* 0x04 */ s32 unk4;
    /* 0x08 */ u16 members[8];
} ObjGroup; // size 0x18

/* One of the 10 bouncing cursors in gBounceRecords (created by level_initBounceRecords in game/Level/LevelSetupDinoArena/levelsetupdinoarena, stepped in
 * game/Effects/BounceRecords/bouncerecords). */
typedef struct BounceRecord {
    /* 0x0 */ u8  table;        // which gBounceRecordFrameTables table to draw from (0 or 1)
    /* 0x1 */ u8  pad1;
    /* 0x2 */ s8  dir;          // +1 / -1, flips when pos bounces off either end
    /* 0x3 */ u8  pad3;
    /* 0x4 */ s16 pos;          // bounces within [0, 0x500); pos >> 8 picks the table entry
    /* 0x6 */ s16 speed;        // eased towards targetSpeed each tick
    /* 0x8 */ s16 targetSpeed;  // re-randomised by effect_randomizeBounceRecordSpeeds
} BounceRecord; // size 0xA

/* One loaded effect model, gEffectModelSlots[slot] (game/Swarm/ModelSlots/modelslots loads and frees them). */
typedef struct EffectModelSlot {
    /* 0x00 */ void *resource;
    /* 0x04 */ Vtx *unk4;          // two vertex buffers (swarm flap frames, wave deformation)
    /* 0x08 */ Vtx *unk8;
    /* 0x0C */ Gfx *displayList;
    /* 0x10 */ s16 *usedTextures;         // texture ids used by the display list (texture_resolveDl's usedOut)
} EffectModelSlot; // size 0x14

/* A camera's message ring buffer, gCameraMsgQueues[camera index] (game/Camera/MessageQueue/messagequeue; allocated in game/Camera/CameraViews/cameraviews).
 * camera_queueMessage appends, camera_popMessage takes the next message. */
typedef struct CamMsg {
    /* 0x0 */ s32 type;
    /* 0x4 */ union {
        s32 index;               /* types 5, 6 */
        TriggerZone *zone;       /* type 1: a camera zone, applied as the current command (camera_processMessages) */
        CamShot *data;           /* types 7, 8, 10 */
        f32 *value;              /* type 9 */
    } arg;                       /* a pointer or a small integer, depending on the type */
} CamMsg;

typedef struct CamMsgQueue {
    /* 0x00 */ CamMsg msgs[20];
    /* 0xA0 */ u8  padA0[8];
    /* 0xA8 */ s32 head;   // next message to read
    /* 0xAC */ s32 tail;   // next free slot
} CamMsgQueue; // size 0xB0

/* A run of consecutive model vertices loaded under one matrix (bone); gModelVtxRuns[id] holds
 * gModelVtxRunCounts[id] of them, sorted by address (built by collision_buildVertexRuns in game/Collision/QuadTree/quadtree). */
typedef struct VtxRun {
    /* 0x0 */ Vtx *start;
    /* 0x4 */ s32 count;
    /* 0x8 */ u32 mtxIndex; // the bone the vertices are skinned to
} VtxRun;

/* A model triangle as the offsets of its three vertices in the model's vertex data
 * (gModelTris[id], built by collision_buildVertexRuns; the vertex base is gModelData[id]). */
typedef struct VtxTri {
    /* 0x0 */ s32 v[3];
} VtxTri;

/* The part of a WaveDeformer that the prop_waveVerticesWeighted family of vertex routines reads. */
typedef struct {
    /* 0x00 */ f32 falloff;   // 1 / (radius / 100)^2
    /* 0x04 */ f32 amplitude;
    /* 0x08 */ u16 radius;
    /* 0x0A */ s16 center[3]; // relative to the object's position
    /* 0x10 */ u16 phase;     // 12-bit; the routines advance it by speed every frame
    /* 0x12 */ s8 speed;
    /* 0x13 */ s8 phaseStep;  // phase offset per hundred model units of distance
    /* 0x14 */ u8 colorWave[6];   // only used by mode 1: r, rAmp, g, gAmp, b, bAmp (vertex colour base and amplitude)
    /* 0x1A */ u8 pad1A[2];
} WaveParams;

/* Moves an object's vertices in a sine wave (game/Prop/WaveDeformer/wavedeformer; gWaveDeformers holds pointers to them). */
typedef struct WaveDeformer {
    /* 0x00 */ u8 objectId;
    /* 0x01 */ u8 flags;
    /* 0x02 */ u8 sharesObject; // an earlier deformer already targets this object
    /* 0x03 */ u8 pad3;
    /* 0x04 */ WaveParams params;
    /* 0x20 */ f32 *vertexWeight; // WAVE_WEIGHTED only
    /* 0x24 */ s8 *vertexPhase;
    /* 0x28 */ u8 *vertexAngle;   // mode 2 only; byte angle (256 per turn)
} WaveDeformer; // size 0x2C

/* A lens flare (game/Flare/LensFlare/lensflare); gLensFlares heads the list. */
typedef struct LensFlare {
    /* 0x00 */ f32 pos[3];
    /* 0x0C */ f32 screenX;
    /* 0x10 */ f32 screenY;
    /* 0x14 */ f32 dir[3];
    /* 0x20 */ f32 minFacing;
    /* 0x24 */ struct LensFlare *next;
    /* 0x28 */ s16 brightness;
    /* 0x2A */ u16 zbufSample; /* z-buffer value under (screenX, screenY), read by flare_sampleDepths */
    /* 0x2C */ u16 depth;      /* the flare's own z-buffer depth, from flare_getDepth */
    /* 0x2E */ u8 flags;
    /* 0x2F */ u8 type;
    /* 0x30 */ u8 alpha;
} LensFlare; // size 0x34

/* A trigger zone in a weighted list (built by light_newRegionNode in game/Lighting/PointLight/pointlight). gDustRegions is a list of
 * spawn regions whose areas add up to gDustRegionsArea; game/Particle/EmissionSource/emissionsource picks one at random by area. */
typedef struct RegionNode {
    /* 0x00 */ TriggerZone *region;
    /* 0x04 */ f32 volume;
    /* 0x08 */ f32 area;          // the pick weight in gDustRegions
    /* 0x0C */ struct RegionNode *next;
} RegionNode;

/* A camera pose of the level's pose table gCameraPoses (gNumCameraPoses entries, loaded by camera_initViews in
 * game/Camera/CameraViews/cameraviews); game/Camera/CameraCommands/cameracommands reads the position, game/Script/CameraCmd/cameracmd's scripted moves also the angles. */
typedef struct CamPose {
    /* 0x00 */ s16 x;
    /* 0x02 */ s16 y;
    /* 0x04 */ s16 z;
    /* 0x06 */ u8  pad6[6];
    /* 0x0C */ f32 pitch; // degrees
    /* 0x10 */ f32 yaw;   // degrees
    /* 0x14 */ f32 roll;  // degrees
} CamPose; // size 0x18

/* Mtx viewed as its s16 integer and fraction halves. */
typedef struct MtxS16 {
    s16 intPart[4][4];
    s16 fracPart[4][4];
} MtxS16;

/* A bone-matrix trail ("afterimage") drawn behind an object (game/Effects/Trail/Afterimage/afterimage); gBoneTrailLists[type] lists them. */
typedef struct BoneTrail {
    /* 0x00 */ u8 type;      /* index into the update/free/draw tables */
    /* 0x01 */ u8 numFrames; /* history length */
    /* 0x02 */ u8 numFilled; /* history frames captured so far */
    /* 0x03 */ u8 alpha;
    /* 0x04 */ u8 maxDist;   /* max spacing between frames, see trail_limitHistorySpacing */
    /* 0x06 */ s16 timer;
    /* 0x08 */ MtxS16 *frames;
    /* 0x0C */ struct BoneTrail *next;
    /* 0x10 */ union {
        Actor *object;
        WorldObject *worldObj;
    } owner;
    /* 0x14 */ s32 hiddenParts; /* type 0 only: swapped into owner.object->hiddenParts while drawing */
} BoneTrail; // size 0x18 (type 1 trails are allocated without hiddenParts)

/* One 12-byte entry of the world-mesh triangle table gCurMapTris (built by func_15000F04 in game/Collision/MapBackground/mapbackground):
 * the triangle's three vertices. Collision code reads the same words as offsets from a vertex base,
 * which is 0 for the static world mesh. */
typedef struct MeshTri {
#ifdef NATIVE_PORT /* port: phase 6, four-byte slot: the mesh stores vertex addresses and offsets in a table of 32-bit words */
    /* Keep pointer fields in the 32-bit type table. */
    /* 0x0 */ __typeof__(__builtin_choose_expr(sizeof(void *) == 4, (Vtx *)0, (u32)0)) verts[3];
#else
    /* 0x0 */ Vtx *verts[3];
#endif
} MeshTri;

/* A ground-probe candidate hit (collision_gatherGroundTris / collision_gatherPropGroundTris fill the gGroundCandidates array with these). */
typedef struct GroundCandidate {
    /* 0x0 */ s32 height;  // 24.8 fixed point
    /* 0x4 */ s32 *tri;    // collision triangle (a gCurMapTris entry): three vertex offsets from vtxBase
    /* 0x8 */ s32 vtxBase; // 0 for the static world mesh
    /* 0xC */ s32 owner;   // 0 for the world mesh, else the db_Object_array index (props) or movement_obj slot (actors)
} GroundCandidate;

/* One on-screen view (a player's region of the framebuffer). gViews points at an array of these,
 * one per player view (allocated in game/View/Views/views.c). */
typedef struct RenderView {
    /* 0x000 */ u8  unk0;
    /* 0x001 */ u8  onScreen;
    /* 0x002 */ u8  pad2[2];
    /* 0x004 */ f32 width;
    /* 0x008 */ f32 height;
    /* 0x00C */ f32 halfWidth;  // also the screen centre x
    /* 0x010 */ f32 halfHeight; // also the screen centre y
    /* 0x014 */ f32 scaleX;     // sprite x scale (unscaled sprites)
    /* 0x018 */ f32 scaleY;
    /* 0x01C */ f32 projScaleX;      // sprite x scale (perspective sprites)
    /* 0x020 */ f32 projScaleY;
    /* 0x024 */ f32 top;
    /* 0x028 */ f32 bottom;
    /* 0x02C */ f32 left;
    /* 0x030 */ f32 right;
    /* 0x034 */ f32 centerX;
    /* 0x038 */ f32 centerY;
    /* 0x03C */ u8  pad3C[4];
    /* 0x040 */ Vp  viewports[2]; // indexed by the framebuffer index gDrawBufferIndex
    /* 0x060 */ f32 aspect;
    /* 0x064 */ f32 frustumSlopeX; // added to (1 - frustumFovX / fovX) to give gFrustumSlopeX (view_setFrustumSlopes)
    /* 0x068 */ f32 frustumSlopeY; // the same for gFrustumSlopeY
    /* 0x06C */ f32 fovX; // degrees
    /* 0x070 */ f32 fovY; // degrees
    /* 0x074 */ f32 frustumFovX;
    /* 0x078 */ f32 frustumFovY;
    /* 0x07C */ f32 pixelTanX; // tan(fovX / 2) / halfWidth
    /* 0x080 */ f32 pixelTanY; // tan(fovY / 2) / halfHeight
    /* 0x084 */ f32 perspScale; // guPerspectiveF scale (also scales camera shake)
    /* 0x088 */ f32 frustumPlanes[4][3]; // side-plane normals: [0..1] from frustumFovX, [2..3] from frustumFovY
    /* 0x0B8 */ u16 perspNorm;
    /* 0x0BA */ u8  padBA[2];
    /* 0x0BC */ MtxF projection;
    /* 0x0FC */ u8  padFC[4];
    /* 0x100 */ Mtx projectionMtx[2]; // indexed by the framebuffer index gDrawBufferIndex
} RenderView; // size 0x180

/* A vertical cylinder that confines actors (actor_clampToZoneSet): x/z centre, base y, height h; r is the radius,
   bit 15 set = keep-out cylinder, clear = the actor must stay inside one of the set's cylinders. */
typedef struct {
    /* 0x0 */ s16 x;
    /* 0x2 */ s16 z;
    /* 0x4 */ s16 y;
    /* 0x6 */ s16 h;
    /* 0x8 */ u16 r;
} BoundCylinder; /* size 0xA */

/* One entry of the per-level cylinder-set table gCylinderSets (terminated by cylinders == NULL). */
typedef struct {
    /* 0x0 */ BoundCylinder *cylinders; /* file offset until collision_loadCylinderSets relocates it */
    /* 0x4 */ u16 count;
    /* 0x6 */ u16 id;
} BoundCylinderSet; /* size 0x8 */

/* An aim-impact slot (gAimImpacts): where a shot from an owner at a given angle lands; tracers snap to it. */
typedef struct {
    /* 0x00 */ s16 aimYaw;         // the shot direction: owner->angle - owner->mv->pssd_waist_tilt
    /* 0x02 */ s8 aimPitch;        // compared with owner->aimPitch
    /* 0x03 */ u8 ricochetChance;  // percent
    /* 0x04 */ f32 x, y, z;
    /* 0x10 */ f32 normal[3];      // surface normal at the hit
} AimImpact; /* size 0x1C */

/* A four-oscillator wobble driven by an attack/decay/sustain/release envelope, one per view (indexed by Camera.unk23D). */
typedef struct {
    /* 0x00 */ f32 frequency0;     /* oscillator frequencies in Hz (elapsed is in 30 fps frames) */
    /* 0x04 */ f32 frequency1;     // matching: an f32[4] array here changes FP regalloc in camera_updateEnvelope
    /* 0x08 */ f32 frequency2;
    /* 0x0C */ f32 frequency3;
    /* 0x10 */ f32 attackTime;
    /* 0x14 */ f32 decayTime;
    /* 0x18 */ f32 sustainTime;
    /* 0x1C */ f32 releaseTime;
    /* 0x20 */ f32 peak;
    /* 0x24 */ f32 sustainLevel;
    /* 0x28 */ f32 elapsed;       /* -1.0f when idle */
    /* 0x2C */ f32 amplitude;
    /* 0x30 */ f32 attackEnd;
    /* 0x34 */ f32 decayEnd;
    /* 0x38 */ f32 sustainEnd;
    /* 0x3C */ f32 releaseEnd;
    /* 0x40 */ f32 attackRate;
    /* 0x44 */ f32 decayRate;
    /* 0x48 */ f32 sustainRate;
    /* 0x4C */ f32 releaseRate;
    /* 0x50 */ s32 stage;         /* 0 = loaded, 1..4 = attack..release, 5 = finished */
    /* 0x54 */ f32 output[4];    /* [0..2] camera translation, [3] roll */
    /* 0x64 */ s32 mode;          /* nonzero: stage advances as the envelope runs */
} ViewEnvelope;

/* A translation plus a rotation (degrees) applied on top of a camera's view matrix. */
typedef struct {
    /* 0x00 */ Vec3f pos;
    /* 0x0C */ Vec3f rot;
} CamOffset;

/* One of the three exploding pipes (gPipeSpots): where it is and which way it faces. */
typedef struct PipeSpot {
    /* 0x0 */ Vec3f pos;
    /* 0xC */ u8 yaw;
} PipeSpot; /* size 0x10 */

/* A random burst point (gPipeBurstPoints): a wall hit traced out from a pipe; all zero when the trace missed. */
typedef struct BurstPoint {
    /* 0x0 */ Vec3f pos;
    /* 0xC */ s32 unkC;
} BurstPoint; /* size 0x10 */

/* z-buffer decompression table entry (gZDecodeTable, indexed by the 3-bit exponent): depth = (mantissa << shift) + base. */
typedef struct {
    /* 0x0 */ s32 shift;
    /* 0x4 */ u32 base;
} ZDecode;

/* A row of the prop sound table gPropSounds (row picked by bits of WorldObject.moveData). Doors play open/close
   when they start moving and opened/closed when they stop; movers play `open` on start and `opened` on stop. */
typedef struct PropSounds {
    /* 0x0 */ s16 open;       /* starts moving forward (opening) */
    /* 0x2 */ s16 close;      /* starts moving back (closing) */
    /* 0x4 */ s16 opened;     /* stops at the far end */
    /* 0x6 */ s16 closed;     /* stops back at the start */
    /* 0x8 */ s16 arrive;     /* movers: played just before reaching the target; selects prop_stepToTargetWithSounds */
    /* 0xA */ s16 arriveLead; /* movers: how early (in units of the move rate) to play `arrive` */
} PropSounds; /* size 0xC */

/* Per-behaviour handlers of level objects (gObjectBehaviors, indexed by the placement's behaviour index).
 * The handlers are declared without a prototype: (WorldObject *obj) and (WorldObject *obj, Actor *actor),
 * but some handlers take their own view of the object or other parameters. */
typedef struct ObjectBehavior {
    /* 0x0 */ void (*moveProc)();
    /* 0x4 */ void (*onContact)();
    /* 0x8 */ s32 contactNonPlayers; /* copied to WorldObject.contactNonPlayers */
} ObjectBehavior; /* size 0xC */

/* Saved settings of one multiplayer mode (gModeSettings[mode]); save_applyModeSettings copies them into gSettings[]. */
typedef struct ModeSettings {
    /* 0x0 */ s8 unk0;
    /* 0x1 */ s8 lives; /* -> gSettings[2], at least 1 */
    /* 0x2 */ s8 timeLimit; /* -> gSettings[3], in minutes; below 3: no limit */
    /* 0x3 */ u8 botDifficulty; /* -> gSettings[16], 0..4 */
    /* 0x4 */ u8 unk4; /* -> gSettings[17] */
    /* 0x5 */ u8 unk5; /* mode-specific setting (gSettings[4] / [13] / [18] / [7]) */
    /* 0x6 */ u8 unk6; /* mode-specific setting (gSettings[14] / [19]) */
    /* 0x7 */ u8 unk7;
    /* 0x8 */ u8 unk8; /* -> gSettings[22] */
    /* 0x9 */ u8 scoreLimit; /* -> gSettings[6] */
} ModeSettings; /* size 0xA */

/* A HUD image drawn by hud_drawSprite: a texture id (split into 4KB chunks of consecutive ids) and its format.
 * The record of a TextureDesc (pad4 is frameCount 1 and pad5), declared for the HUD code: that code stores the
 * addresses of link-time symbols here (AssetSym_0891 compiles to a lui/addiu pair with relocations, not to a constant),
 * while the texture code reads TextureDesc.addr as an integer (s32 id tables, compares with 0x10000000). One
 * type would need casts on one side, so both declarations stay. */
#ifdef NATIVE_PORT /* port: phase 6, runtime-view slot (question 51): HudSprite.texId shares the four-byte slot of TextureDesc.addr */
/* Keep the pointer flag in the 32-bit type table. */
typedef __typeof__(__builtin_choose_expr(sizeof(void *) == 4, (void *)0, (u32)0)) HudTextureId;
typedef struct {
    /* 0x00 */ HudTextureId texId;
#else
typedef struct {
    /* 0x00 */ void *texId;
#endif
    /* 0x04 */ u16 pad4;
    /* 0x06 */ u16 width;
    /* 0x08 */ u16 height;
    /* 0x0A */ u8 fmt;
    /* 0x0B */ u8 siz;
} HudSprite; /* size 0xC */

/* Axis-aligned bounds of trigger zone i (gZoneBounds[i], built by zone_computeBounds) plus the set of TriggerZones it overlaps. */
typedef struct {
    /* 0x00 */ u64 overlaps[3]; // bit j: overlaps zone j
    /* 0x18 */ u8 numOverlaps;
    /* 0x1A */ s16 minX;
    /* 0x1C */ s16 maxX;
    /* 0x1E */ s16 minY;
    /* 0x20 */ s16 maxY;
    /* 0x22 */ s16 minZ;
    /* 0x24 */ s16 maxZ;
} ZoneBounds; /* size 0x28 */

/* Per-player match statistics (MenuState.stats). */
typedef struct {
    /* 0x0 */ s16 hits; /* hits on opponents */
    /* 0x2 */ s16 unk2;
    /* 0x4 */ s16 unk4; /* hits on opponents with cause 0x2E */
    /* 0x6 */ s16 shotsFired; /* the player's mv->shotsfired at the end of the match */
    /* 0x8 */ s16 hitsTaken; /* hits taken */
    /* 0xA */ s16 teamKills; /* kills of teammates */
} PlayerMatchStats; /* size 0xC */

/* Multiplayer menu / match state (gMenuState, which points at the static instance gMenuStateData). */
typedef struct {
    /* 0x00 */ f32 stepProgress;  /* progress of a step between path stops (save_updateMenuCamera) */
    /* 0x04 */ f32 stepSpeed;     /* its speed */
    /* 0x08 */ f32 pathProgress;  /* progress along the current stop's path */
    /* 0x0C */ f32 pathSpeed;     /* its speed */
    /* 0x10 */ f32 focusShiftWeight; /* 1 when a menu-1 jump starts, then x0.85 per frame (a ramp while lookBack == 3) */
    /* 0x14 */ f32 focusShiftX;   /* added to the focus, times focusShiftWeight: the old stop's direction minus */
    /* 0x18 */ f32 focusShiftY;   /* the new stop's, from the home node */
    /* 0x1C */ f32 focusShiftZ;
    /* 0x20 */ u16 input;        /* MENU_* bits pressed this frame on controller 1 */
    /* 0x22 */ u16 padInput[4];  /* MENU_* bits pressed this frame, per controller */
    /* 0x2A */ s8 lookBack;       /* nonzero: the focus is mirrored through the eye; 1: entered menu 1 from the end of
                                     path 0, 2: a B jump from stops 2..6, 3: the last quarter of that entry (set from 1
                                     once pathProgress < 0.25; focusShiftWeight ramps; cleared at progress 0 with
                                     currentStop 4) */
    /* 0x2B */ s8 currentStop;    /* current path stop */
    /* 0x2C */ s8 displayedStop;  /* displayed stop */
    /* 0x2D */ s8 unmappedStop;   /* displayedStop before menu 1 remaps it through D_800AB570 */
    /* 0x2E */ s8 stickX[4];     /* last stick position, per controller */
    /* 0x32 */ s8 stickY[4];
    /* 0x36 */ s8 repeatX[4];    /* stick auto-repeat timers */
    /* 0x3A */ s8 repeatY[4];
    /* 0x3E */ s8 menu;          /* which of the two menu paths is in use */
    /* 0x3F */ s8 page;
    /* 0x40 */ s8 prevPage;
    /* 0x41 */ s8 cursor;
    /* 0x42 */ s8 selection;     /* e.g. row of the mode table gModeEntries */
    /* 0x43 */ s8 stepRequest;    /* nonzero: step to the next stop on the next idle frame (set only while unk44 != 0,
                                     and nothing sets unk44 nonzero) */
    /* 0x44 */ s8 unk44;
    /* 0x45 */ char pad45;
    /* 0x46 */ s16 score[16];    /* per-player score (checked against the limit gSettings[6], capped at 9999) */
    /* 0x66 */ PlayerMatchStats stats[4];
} MenuState; /* size 0x98 */

/* One entry of the multiplayer game-mode table gModeEntries[] (indexed by MenuState.selection). */
typedef struct {
    /* 0x0 */ s16 nameText;
    /* 0x2 */ s16 map;  /* map the match is played on (game_requestLevelChange) */
    /* 0x4 */ s8 mode;   /* index into gModeOptionFlags / gModeHudFlags / gModeMatchFlags */
    /* 0x5 */ s8 teamSetup; /* gTeamSetups index; negative: -(preset + 1), every player on a team of their own */
    /* 0x6 */ s8 introCue;   /* cue of gModeIntroCues played before the match; -1: none */
    /* 0x7 */ s8 resultCue;  /* cue of gModeResultCues played with the results; -1, -2: special endings (save_endMatch) */
    /* 0x8 */ s8 defaultCharacter;
    /* 0x9 */ s8 unk9;
} ModeEntry; /* size 0xA */

/* Per-racer state of the race mode (gRacers[]), 0x84 bytes. */
typedef struct Racer {
    /* 0x00 */ f32 lateral;       /* 0..1 across the track, see mp_getSplinePoints */
    /* 0x04 */ f32 lateralTarget;
    /* 0x08 */ f32 segmentT;      /* spline parameter between nodes[1] and nodes[2] */
    /* 0x0C */ f32 dirX;
    /* 0x10 */ f32 dirZ;
    /* 0x14 */ f32 speed;
    /* 0x18 */ s32 lapStartTime;
    /* 0x1C */ s32 raceTime;
#if VERSION >= VERSION_US
    /* 0x20 */ s32 lastLapTime; // US added it (debug's mp_resetRacer and mp_advanceRacer never write it): in debug, the fields after it are 4 lower
#endif
    /* 0x24 */ s16 nodesPassed;
    /* 0x26 */ s8 lapLength;      /* nodes per lap */
    /* 0x27 */ s8 lap;
    /* 0x28 */ s8 maxLap;
    /* 0x29 */ s8 rank;
    /* 0x2A */ s8 finishOrder;    /* 0x7F while still racing */
    /* 0x2B */ u8 nodes[4];       /* spline control nodes */
    /* 0x2F */ s8 route;
    /* 0x30 */ s8 state;
    /* 0x31 */ s8 actorIndex;     /* index into movement_obj */
    /* 0x32 */ s8 prevTicks;
    /* 0x33 */ s8 ticks;
    /* 0x34 */ f32 camT;
    /* 0x38 */ f32 camX;
    /* 0x3C */ f32 camY;
    /* 0x40 */ f32 camZ;
    /* 0x44 */ u8 camNodes[4];
    /* 0x48 */ u8 started; /* 0 during the pre-race fly-through, then nonzero */
    /* 0x49 */ s8 camState;
    /* 0x4A */ u8 camNode;
    /* 0x4B */ u8 camNextNode;
    /* 0x4C */ CamShot cam;
} Racer; /* size 0x84 (debug 0x80) */

/* A node of the level's path graph (loaded by path_load), 0x10 bytes. */
typedef struct PathNode {
    /* 0x0 */ s16 x;
    /* 0x2 */ s16 y;
    /* 0x4 */ s16 z;
    /* 0x6 */ u8 layer; /* height band, see path_getLayerAt */
    /* 0x7 */ u8 id;    /* the node's level/script id, looked up by mp_findNodeById */
    /* 0x8 */ u8 unk8;
    /* 0x9 */ u8 links[5]; /* neighbouring nodes, 0xFF = none */
    /* 0xE */ u8 type;
    /* 0xF */ u8 param;
} PathNode; /* size 0x10 */

/* Entries of the per-model texture tables gModelTextures[id] (gModelTextureCounts[id] entries each). */
typedef struct ObjTexture {
    /* 0x0 */ u32 addr;   // loaded address (>= 0x10000000 once loaded), or 0x80000000 if the load failed
#if VERSION >= VERSION_US
    /* 0x4 */ s32 id;     // texture id passed to texture_getAddress
#else
    /* 0x4 */ u32 id;     // texture id; unsigned in debug (model_freeTextures)
#endif
    /* 0x8 */ u16 width;
    /* 0xA */ u16 height;
} ObjTexture; /* size 0xC */

/* One morph group (gVtxMorphGroups): which model kind it applies to and how its vertices are split into parts. */
typedef struct {
    /* 0x0 */ u8 kind;
    /* 0x1 */ u8 frameCount;
    /* 0x2 */ u16 partVtxCounts[3];
} VtxMorphGroup; /* size 0x8 */

/* One point of a 40-point spring chain; neighbours pull each other level. */
typedef struct {
    /* 0x0 */ f32 accel;
    /* 0x4 */ f32 vel;
    /* 0x8 */ f32 pos; /* height, in 1/16 world units */
} WaveSample; /* size 0xC */

/* Static per-chain parameters (gWaveChainPresets); gWaveChainSamples[chain] holds the chain's 40 WaveSamples. */
typedef struct {
    /* 0x00 */ f32 force;    /* constant added to every sample's acceleration */
    /* 0x04 */ f32 damping;  /* velocity multiplier per step */
    /* 0x08 */ f32 scale;    /* sample index = scale * 40 * chain-local distance */
    /* 0x0C */ s16 minZ;     /* chain-local z extent (negative) */
    /* 0x0E */ s16 width;    /* chain-local x extent */
    /* 0x10 */ s16 angle;    /* yaw of the chain */
    /* 0x12 */ s16 objIndex; /* index into db_Object_array for the chain's origin */
    /* 0x14 */ s16 initialPos;
    /* 0x16 */ s8  push;     /* displacement an actor applies to the sample under it */
    /* 0x17 */ u8  soundTimer;
} WavePreset; /* size 0x18 */

/* Metrics of one font glyph, in texels (the FontGlyph of game/Text/FontDraw/fontdraw.c). */
typedef struct {
    /* 0x0 */ u8 w;
    /* 0x1 */ u8 h;
    /* 0x2 */ u8 x; /* advance before the glyph */
    /* 0x3 */ u8 y; /* drop below the line top */
} FontGlyph;

/* A list of spawn variants: an id and a scale for each. */
typedef struct {
    /* 0x00 */ u8 count;
    /* 0x04 */ const s16 *ids;
    /* 0x08 */ const f32 *scales;
} VariantList;

/* One 8-byte cutscene script event (gSeqEventTracks[scene][track][i]). Each track starts with a 4-event
   header: [0].value is the track's start time, [1].value its end time, [2].value (track 0) the scene
   length or -9999; [3] is never read (callers pass &events[3], as in cutscene_findEvent, and the walk starts at [4]).
   An event with type 0 and delta 0 is a time marker: value is the absolute time.
   game/Cutscene/SeqEvents/seqevents.c dispatches the other types (cutscene_dispatchEvent). */
typedef struct {
    /* 0x0 */ s8 type;
    /* 0x1 */ u8 delta; /* time step to the next event; 0 chains events at the same time */
    /* 0x2 */ s16 value; /* per type: time (0), LOD (1), animation (2), camera track (3), morph target (4),
                            command (5), sound (6, 10), text index (7, 0xE-0x10, 0x12), tune (8), eye code - 10 (9),
                            mp3 track (0xB), expression (0xC), part set - 1 (0xD), track mode slot (0x11) */
    /* 0x4 */ union {
        struct {
            /* 0x4 */ s8 unk4;
            /* 0x5 */ s8 unk5;
            /* 0x6 */ s16 unk6;
        } args;      /* any type: cutscene_findEvent compares unk4 and unk5, cutscene_findEventsAround only unk4 */
        struct {
            /* 0x4 */ s8 endMarker; /* 0: play `value`; else only ends the previous animation's span */
            /* 0x5 */ s8 unk5;      /* play event: != 0 holds the animation (speed 0); end marker with unk5 == 1: keeps the previous animation looping */
            /* 0x6 */ s16 blend;    /* blend frames + 1 for actor_playAnim; 0 = 5 */
        } anim;      /* type 2 */
        struct {
            /* 0x4 */ s8 endMarker; /* 0: start morphing to `value`; else only ends the previous morph */
            /* 0x5 */ s8 unk5;
            /* 0x6 */ s16 unk6;
        } morph;     /* type 4 */
        struct {
            /* 0x4 */ s8 unk4;
            /* 0x5 */ s8 unk5;
            /* 0x6 */ s16 unk6;
        } cmd;       /* type 5: `value` is the command; the parameters' meaning depends on it */
        struct {
            /* 0x4 */ s8 unk4;   /* type 10: 0 start, 1 end, 2 fade-in end, 3 fade-out start; type 6: 2 = bus 1, else bus 0 */
            /* 0x5 */ s8 pitch;  /* in steps of 50 cents (sound_addDynamicSound's cents) */
            /* 0x6 */ s16 volume; /* low byte: 1-255; 0 = full */
        } sound;     /* types 6 (plays to its end) and 10 (stops at its end event or the scene's end) */
        struct {
            /* 0x4 */ s8 action;  /* 0 open, 1 release, else close */
            /* 0x5 */ s8 unk5;    /* open: colour index; release: remove now; close: != 0: text_advancePageNow (adds
                                  TEXTBOX_SKIP_ANIM), 0: text_advancePage */
            /* 0x6 */ s16 closeColor; /* close: colour index + 1 to switch to; 0 = keep */
        } subtitle;  /* types 7, 0xE, 0xF, 0x10, 0x12 (one per gTextLanguage); `value` indexes gSeqTextLists */
        struct {
            /* 0x4 */ s8 action;  /* 0 play, 1 set channel volume, 2 set fade, 4 fade channel volume (to action 5),
                                     6 fade (to action 7), 8 jump to marker, 9 stop */
            /* 0x5 */ s8 channel; /* 1-based channel (mask bit channel - 1) */
            /* 0x6 */ s16 unk6;   /* actions 2, 4, 6: a percentage; action 1: 0 mutes the channels, > 0 sets them to full (scaled by 100, then
                                     clamped); action 8: marker - 1 */
        } music;     /* type 8 */
        struct {
            /* 0x4 */ s8 index;   /* Actor.eyeCode index */
            /* 0x5 */ s8 unk5;
            /* 0x6 */ s16 unk6;
        } eye;       /* type 9 */
        struct {
            /* 0x4 */ s8 action;  /* 0 start, 1 fade to `volume` (until action 2), 3 stop, 4 pause, 5 resume */
            /* 0x5 */ s8 unk5;
            /* 0x6 */ s16 volume; /* 1-255; 0 = full */
        } mp3;       /* type 0xB */
        struct {
            /* 0x4 */ s8 morphDuration; /* face_requestExpression's morphDuration */
            /* 0x5 */ s8 hold;          /* != 0: no time limit (timer 0xFFFF) */
            /* 0x6 */ s16 setDefault;   /* != 0: face_setDefaultExpression instead */
        } face;      /* type 0xC */
        struct {
            /* 0x4 */ s8 action;  /* 0 create, 1 remove, 2 set seg6Id, 3 set seg7Id */
            /* 0x5 */ s8 texture; /* actions 2 and 3: index into gCutsceneAttachTexIds (texture ids) */
            /* 0x6 */ s16 unk6;
        } partSet;   /* type 0xD */
        struct {
            /* 0x4 */ s8 on;      /* != 0 stores this event's index in gSeqActiveEvents[scene][track][value], 0 clears it */
            /* 0x5 */ s8 unk5;    /* slot 2: the track to look at; slot 1: 0 = the track's own angles, else the camera's eye position */
            /* 0x6 */ s16 yOffset; /* slots 1 and 2: added to the look target's y */
        } trackMode; /* type 0x11 (dispatched only in mode 1); `value` is the slot: 0 heading, 1 and 2 look target */
    } u;
} SeqEvent; // size 0x8

/* Message table entry (D_800DD254 / D_800DD258). */
typedef struct {
    /* 0x0 */ void *data; /* a TextBoxConfig (indexed by message) or the text of a page (indexed by config->text) */
    /* 0x4 */ s32 unk4;
} MessageEntry;

/* Per-view list of the objects to draw this frame (gViewDrawListPtrs, built in game/Gfx/Turret/turret.c). */
typedef struct DrawEntry {
    /* 0x0 */ u16 index;    // into db_Object_array
    /* 0x2 */ u16 distance; // from view_testCylinderInView
} DrawEntry;

/*
 * Node of the zone tree at gCurMapQuadTree: square regions linked by byte offsets. collision_findZoneLeaf returns the
 * leaf that contains a point; effects keep it to skip work in zones that no view can see.
 */
typedef struct ZoneNode {
    /* 0x0 */ s16 hiddenViews; // also QuadNode.minY (quadtree.c): minY, a multiple of 2 << gScreenLayout, in the high
                               // bits; the per-view bits in the low bits that it leaves clear. Bit i set: hidden from
                               // view i (gfx_copyLevelDlCulled skips the subtree, cullleveldl.s)
    /* 0x2 */ s16 views;    // bit i set: the zone is visible from view i
    /* 0x4 */ s16 next;     // byte offset to the next sibling, 0 = last
    /* 0x6 */ u16 halfSize; // half the region's side length
    /* 0x8 */ s16 x;        // region centre
    /* 0xA */ s16 z;
    /* 0xC */ s16 child;    // byte offset to the first child, 0 = leaf
} ZoneNode;

/* One hit-reaction entry (tables gDefaultHitReactions, gKnockbackReactions and AnimHeader.hits): what happens to an actor hit by an attack. */
typedef struct HitReaction {
    /* 0x00 */ u8 kind;  /* bit 0x80: this entry's reaction wins; & 0x7F: reaction anim kind */
    /* 0x01 */ u8 pad1[3];
    /* 0x04 */ s32 sound; /* sound to play */
    /* 0x08 */ u8 handler; /* index into gHitReactionProcs */
    /* 0x09 */ u8 unk9;  /* hit-volume angle offset (high byte) / half width */
    /* 0x0A */ u8 unkA;  /* hit-volume distance / half depth */
    /* 0x0B */ u8 padB;
    /* 0x0C */ s16 offsetY; /* height of the attack point above the attacker, scaled by scale_y / 0.25 */
    /* 0x0E */ u8 unkE;  /* hit-volume radius / side offset */
    /* 0x0F */ u8 unkF;  /* 0x40: keep heading, 0x20: ORs the value 2 (bit 1, keep facing) into reactionFlags; masked: damage */
    /* 0x10 */ u8 headingOffset; /* added to the attacker's heading (high byte) for the victim's */
    /* 0x11 */ u8 pad11[3];
    /* 0x14 */ f32 xzVelocity;
    /* 0x18 */ f32 yVelocity;
    /* 0x1C */ f32 gravity;
    /* 0x20 */ u8 unk20;
    /* 0x21 */ u8 pad21;
    /* 0x22 */ u8 immunity; /* 0x80: sets the victim's imune to & 0x3F */
    /* 0x23 */ u8 pad23;
    /* 0x24 */ u16 flags;
    /* 0x26 */ u8 pad26[2];
} HitReaction; /* size 0x28 */

/* One rule of a hit route (gHitRoutes, game_22B560.c), checked by actor_resolveHit (game/Actor/ActorMotion/actormotion.c). */
typedef struct HitRule {
    /* 0x0 */ u8 condition; /* 1, 2 by the attack angle (actor_getAttackAngle); 3 only a stunned victim, 4 only one not stunned */
    /* 0x1 */ u8 kind; /* the reaction kind it matches */
    /* 0x2 */ u8 action; /* bit 0x80: matches every other kind; & 0x7F: the action */
    /* 0x3 */ u8 unk3; /* the table entry to use */
} HitRule;

/* File header of an attachment model (rom_loadPathTable table 9), cached per model in gAttachModelHeaders with the load
 * reference counts in gAttachModelRefCounts. game/Attach/Attachment/attachment relocates the display-list table; game/Attach/AttachModel/attachmodel passes the
 * dlists pointer itself on as one display list. */
typedef struct AttachModelHeader {
    /* 0x00 */ Gfx **dlists;    // display list table (entries are relocated on first load)
    /* 0x04 */ u32 dlistsSize;  // size of the table in bytes
    /* 0x08 */ void *bones;      // bone table (16-byte entries), kept in AnimInstance.bones
    /* 0x0C */ u32 bonesSize;    // size of the bone table in bytes (>> 4: the number of parts)
    /* 0x10 */ s32 normals;      // the vertex normals (G_MOVEMEM 14), handed out by attach_loadModel
    /* 0x14 */ s32 normalsSize;  // size of the normals in bytes
    /* 0x18 */ u8 data[1];      // vertex data, up to the display list table
} AttachModelHeader;

/* A model asset as returned by rom_loadPathTable (level models: table 4, gLevelModels; object models: table 3; dynamic
 * models in game/Effects/DynModel/dynmodel): a header, the vertices, then the display list. A level model's pointer fields hold
 * offsets from the asset's start until level_loadModels rebases them. */
typedef struct ModelAsset {
    /* 0x00 */ Gfx *displayList; // also marks the end of the vertices
    /* 0x04 */ s32 unk4;
    /* 0x08 */ s32 normals;      // the vertex normals (rebased)
    /* 0x0C */ s32 normalsSize;
    /* 0x10 */ s32 *materials;   // per-triangle collision materials (rebased)
    /* 0x14 */ s32 unk14;
    /* 0x18 */ s32 unk18;
    /* 0x1C */ s32 unk1C;
    /* 0x20 */ s32 rangeList;    // offset of its VtxColorGroup list, rebased by level_rebaseVtxColorSet
    /* 0x24 */ s32 unk24;
    /* 0x28 */ Vtx vertices[1];
} ModelAsset;

/* One loaded level model (gLevelModels[id]). */
typedef struct LevelModelEntry {
    /* 0x0 */ ModelAsset *model;
    /* 0x4 */ s32 loaded;
} LevelModelEntry;

/* Small s32 id tables in rodata (effect-object kinds for effect_sendEventToTypes, texture ids, ...) that functions copy
 * whole onto their stack: the original code used initialized local arrays, whose data the rodata provides. */
typedef struct IdList1 {
    /* 0x0 */ s32 ids[1];
} IdList1;

typedef struct IdList2 {
    /* 0x0 */ s32 ids[2];
} IdList2;

typedef struct IdList3 {
    /* 0x0 */ s32 ids[3];
} IdList3;

typedef struct IdList4 {
    /* 0x0 */ s32 ids[4];
} IdList4;

typedef struct IdList6 {
    /* 0x0 */ s32 ids[6];
} IdList6;

/* A file's range in the ROM (gRomFiles, the compressed game code). */
typedef struct RomFile {
    /* 0x0 */ s32 start;
    /* 0x4 */ s32 end;
} RomFile;

#endif
