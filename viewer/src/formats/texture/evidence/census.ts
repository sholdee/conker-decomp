// Texture evidence module 'census': which pool textures the game can load, and which it never loads.
//
// texture_getAddress (src/game/Texture/TextureLoad/textureload.c) is the only reader of the texture pool: it reads
// gTextureRomSizes, finds the file with texture_getRomAddress and decompresses it into gTextureAddrs[index]. The other
// users of those tables (level_readTextureSizes reads only the 4-byte size headers; texture_updateAging,
// texture_releaseId, level_findTextureByAddr, uvwobble.c and characterflamethrower.c compare or free addresses) load
// nothing. No .s file of the game calls it (no asm source names it), and no function pointer to it exists. Its callers
// are 27 C files, directly or through texture_resolveDl; CALL_SITES lists every call with where its id comes from, and
// reachableIds() computes, from the ROM, every id those sources can give. A texture outside that set is never loaded.
//
// The set is a superset where that is cheap (every 4-aligned G_SETTIMG of banks 3 and 9, every word of
// texturetables.c) and exact where a superset would hide unused textures behind used ones:
//  - one call is dead: the sky preload of collision_initMapBackground runs only with gExpansionPak, which is only
//    ever cleared (DEAD_CALLS);
//  - the bank 1 models are walked as model_load walks them (each display-list part up to its G_ENDDL);
//  - the hud_drawSprite draws of gHudSprite are enumerated call by call (hudSpriteCalls): every call sets texId on
//    its own path just before it draws.
//
// The dyntrace sweep (tools/dyntrace/texload.tsv: a probe on texture_getAddress and one inside texture_resolveDl)
// checks the enumeration: every id the game was seen loading must be in the set. LOADED_US is the list of those ids
// (numbers only); docs/formats/textures.md gives the commands.
//
// The statuses feed the counting rule of the texture index (types.ts): a texture that only a twin, a prototype or
// its own structure reads counts as covered only when this module (or another) proves that the game never loads it.
//
// US and EU. The code constants below are US link-time ids, and the trace ran on the US ROM. The EU code is the US
// code relinked, with the differences of EU_CODE_CHANGES (none adds an id): test/texture-evidence-census-eu.test.ts
// pairs every function of the two builds and checks each call site, each id source and each constant. EU numbers
// the pool as US with two textures inserted at 0x8B2 (EU_POOL_INSERT), so the EU ids of the constants are the US
// ids moved past the insert. The EU statuses rest on that static enumeration alone: no trace ran on EU.
//
// The two prototypes (debug and ECTS) have their own tables, read from their own code: protocensus.ts.

import { u16, u32 } from '../../../core/bytes.ts';
import { fileTable } from '../../../core/romtable.ts';
import { readSections } from '../../model/common.ts';
import { parseSeqFile, looksLikeSeqFile } from '../../cutscene/seqfile.ts';
import { TEXTURE_TABLES_SIZE } from '../../../runtime/tables.ts';
import { findHudIcons, findPlaceValues } from '../hudtex.ts';
import { sprite2dTiles } from '../sprite2dtex.ts';
import type { VersionId } from '../../../core/versions.ts';
import { drawsImagePanel, protoCensusOf, protoNeverLoadedProof, protoReachableIdsOnce } from './protocensus.ts';
import type { EvidenceCtx, EvidenceModule, LoadStatus, Reading } from './types.ts';

/** NUM_TEXTURES (include/conker/level.h): texture_getAddress returns 0x80000000 for an index at or above 0x1E52. */
export const NUM_TEXTURES = 0x1e52;

/** The versions whose code the census enumerates: US (the decomp) and EU (the US code relinked, see the header). */
export type CensusVersion = 'us' | 'eu';
export const isCensusVersion = (v: VersionId): v is CensusVersion => v === 'us' || v === 'eu';

/**
 * The EU pool is the US pool with two files inserted at 0x8B2 (EU tex 0x8B2 and 0x8B3, the images of the EU-only
 * HUD icons gHudIcons[93] and [92]): US file N is byte-identical to EU file N below 0x8B2 and to EU file N + 2 from
 * 0x8B2 on (test/texture-evidence-census-eu.test.ts compares all 7760). EU NUM_TEXTURES is 0x1E54
 * (texture_getAddress: `slti $at, $s0, 0x1E54`).
 */
export const EU_POOL_INSERT = { at: 0x8b2, count: 2 } as const;

/** The id of US texture `id` in version `v` (the same bytes). */
export const censusId = (v: CensusVersion, id: number): number => (v === 'eu' && id >= EU_POOL_INSERT.at ? id + EU_POOL_INSERT.count : id);

/** NUM_TEXTURES of the version. */
export const numTextures = (v: CensusVersion): number => (v === 'eu' ? NUM_TEXTURES + EU_POOL_INSERT.count : NUM_TEXTURES);

/**
 * The EU code differences in the functions of the load paths (every function that calls a loader or the draw
 * functions that load, or reads one of the census's id tables): what changed and what it does to the path. The
 * test finds every difference of those functions that is not a relocation (a call to the EU copy of the callee, an
 * address the EU code builds for the same data, a texture id moved past EU_POOL_INSERT) and checks that it is in a
 * function of this list, with this many instructions. Numbers and code-derived names only.
 */
export const EU_CODE_CHANGES: { fn: string; differ: number; what: string; path: string }[] = [
  { fn: 'texture_getAddress', differ: 4, what: 'NUM_TEXTURES 0x1E52 -> 0x1E54 in the two bound checks (`slti $at, $s0, ...`)', path: 'the bound moves with the two inserted textures; nothing else changes' },
  { fn: 'hud_drawClock', differ: 2, what: 'the clock divides gHudClockTime by 25 frames a second instead of 30 (PAL)', path: 'still &D_11AD + value % 10 (EU &D_11AF): the same ten ids (gHudClockTime is never negative on EU either: CLOCK_NOT_NEGATIVE)' },
  { fn: 'hud_drawRadar', differ: 1, what: 'one alignment nop less at the end', path: 'none' },
  { fn: 'hud_drawStartupScene', differ: 16, what: 'PAL frame counts (thresholds 240, 300, 540, 600 become 200, 250, 450, 500) and one reordered branch', path: 'the same four hud_drawSprite calls with &D_89C and &D_85D' },
  {
    fn: 'hud_drawMenuOverlay',
    differ: 160,
    what: 'recompiled with one more test: menu 0, stop 1 and a new EU byte (0x800902A8) skip the stop image',
    path: 'one fewer case draws gMenuStopImages[stop] (3 x 1); the same calls (hud_drawModeMenuOverlay, hud_updateCodeEntry, hud_drawSprite, hud_drawImagePanel), no new id',
  },
  {
    fn: 'cutscene_handleEvent1',
    differ: 83,
    what: 'two time conversions use the PAL frame rate (a shift-and-add sequence instead of a multu), and the compiler orders the compare chain of the event switch differently',
    path: 'the two gCutsceneAttachTexIds[u.partSet.texture] loads of event 0xD and the instructions around them are unchanged (the test checks them)',
  },
];

/** How a call site gets its id: the domain that reachableIds() computes for it. */
export type Provenance =
  | 'dl' // a segment-0 G_SETTIMG of a display list passed to texture_resolveDl
  | 'unit' // an s32 word of texturetables.c (gLevelAssetList4..0x80091970), read by name, through a TextureDesc or a pointer
  | 'const' // a link-time id constant (AssetSym_xxxx, with the arithmetic shown)
  | 'hud-sprite' // hud_drawSprite: sprite->texId + frame, then at most one more id per tile (hudTileIds)
  | 'sprite2d' // sprite_drawImage: desc->addr + frame * cols * rows + column * rows + row
  | 'sky' // gSkyTextureSets[set][face] + tile
  | 'model-textures' // gModelTextures: the ObjTexture table of a bank 1 model
  | 'bank1d' // the u16 id list of bank 1D (hud_drawImagePanel)
  | 'cutscene'; // gCutsceneAttachTexIds[event->u.partSet.texture] (seqevents.c), the index from the cutscene files

/**
 * One call of texture_getAddress or texture_resolveDl. `at` is the C source; `via` the provenance of the id.
 * `dead` is set for a call that can never run, with the reason: it gives no id.
 */
export interface CallSite {
  at: string;
  arg: string;
  via: Provenance[];
  dead?: string;
}

/**
 * Why the sky preload never runs. src: init/Heap/ExpansionPak/expansionpak.c - `u8 gExpansionPak` is written by
 * heap_clearExpansionPak only (`gExpansionPak = 0`, called from bootmain.c); the nine other uses in the C read it
 * (objectupdate.c, mapbackground.c, spawn.c, sky.c, frameimage.c, levelspritesetup.c, memorylayout.c), no .s file
 * names it and its address is never taken. So `if (gExpansionPak != 0)` in collision_initMapBackground is never
 * true. The sweep agrees: no texture_getAddress call from collision_initMapBackground in any run, and the sky4
 * probes (viewer/scripts/sky4-trace/probes.tsv) read gExpansionPak as 0 at every sky setup.
 */
export const EXPANSION_PAK_DEAD =
  'guarded by `if (gExpansionPak != 0)`; gExpansionPak is written only by heap_clearExpansionPak (= 0, expansionpak.c), read by 9 other C sites, named by no .s file, its address never taken';

// Every call in the C (grep texture_getAddress / texture_resolveDl over conker/src: 28 files with textureload.c).
// src: each `at` below.
export const CALL_SITES: CallSite[] = [
  { at: 'Attach/AttachModel/attachmodel.c:attach_loadModelDl', arg: 'texture_resolveDl((Gfx *)ret->dlists, ...): the bank 9 model, scanned from its display-list table', via: ['dl'] },
  { at: 'Attach/Attachment/attachment.c:attach_loadModel', arg: 'texture_resolveDl((*dlists)[i], ...): each display list of a bank 9 model', via: ['dl'] },
  { at: 'Attach/Attachment/attachment.c:attach_draw', arg: 'att->seg6Id, att->seg7Id: gAttachCashLowTexId, gAttachCashHighTexId, gAttachCycleTexIds[step], D_800902D0, D_800902D4, gAttachToggleTexIds[k], D_80090298[6, 7, 27, 28], gBeamFrameTexIds[frame] (texturescroll.c, modelbeam.c), gCutsceneAttachTexIds[texture] (seqevents.c)', via: ['unit', 'cutscene'] },
  { at: 'Actor/KillRespawn/killrespawn.c:actor_drawEliminatedSquare', arg: '&D_D0F', via: ['const'] },
  { at: 'Collision/MapBackground/mapbackground.c:collision_initMapBackground', arg: 'gSkyTextureSets[skyTextureSet][0] + i, i < 360', via: [], dead: EXPANSION_PAK_DEAD },
  { at: 'Effects/BounceRecords/bouncerecords.c:effect_bindBounceRecordFrames', arg: 'gBounceRecordFrameTables (gTexFrameTable0, gTexFrameTable1)', via: ['unit'] },
  { at: 'Effects/DynModel/dynmodel.c:effect_newDynModel', arg: 'texture_resolveDl(obj->displayList): desc->assetTable is 9 at every caller', via: ['dl'] },
  { at: 'Effects/FlagLights/flaglights.c', arg: 'D_80090324[frame % 3], [frame + 1 % 3], [state + 3]', via: ['unit'] },
  { at: 'Effects/MaterialScroll/materialscroll.c:effect_bindMaterialTextures', arg: 'D_80090324[8], D_80090324[9 + gLevelTexFrame] (past the 5 words: D_80090338.. of the unit)', via: ['unit'] },
  { at: 'Effects/RingEffect/ringeffect.c', arg: '*(s32 *)gEffectTextures[67].addr', via: ['unit'] },
  { at: 'Effects/TintedObject/tintedobject.c:effect_bindAnimatedTextures', arg: 'gTexAnimFrameTables (gTexFrameTable0, gTexFrameTable1)', via: ['unit'] },
  { at: 'Effects/ZonePairEmitter/zonepairemitter.c', arg: 'gTumblingPropTexIds[a][0..1]', via: ['unit'] },
  { at: 'Env/Sky/sky.c:env_drawSkyFace', arg: 'colIdx * nRows + firstTex + rowIdx (a face of gSkyTextureSets), or &D_1673[colIdx * 3 + rowIdx - 10]', via: ['sky', 'const'] },
  { at: 'Hud/HudOverlay/hudoverlay.c', arg: '&D_D14, &D_D16 (+1), &D_D10 (+1, +2), &D_843, &D_887, &D_888, &D_7FB, &D_507, &D_508, gHudDigitTextures[digit]; the preloads &D_7D3, &D_7D4, &D_7FC (+1), &D_7F1, &D_7F2, &D_82F, &D_830, &D_80E (+1)', via: ['const'] },
  { at: 'Hud/HudOverlay/hudoverlay.c:hud_drawSprite', arg: 'sprite->texId + frame, then texId++ after each tile of a file of at most 0x1000 bytes: every caller with its sprite, grid and frame is in hudSpriteCalls (gHudSprite), UNIT_HUD_SPRITES and bank 1D', via: ['hud-sprite', 'bank1d'] },
  { at: 'Hud/HudOverlay/hudoverlay.c:hud_initCodeEntry', arg: 'texture_resolveDl(gCodeEntryKeys[j].dl): bank 9 models 0x1C5..0x1E2', via: ['dl'] },
  { at: 'Hud/PlayerOverlay/playeroverlay.c', arg: 'gHudBubbleTexture.addr, gHudWaterStage.tex[0..3] (gHudWaterTexIdLow, gHudWaterTexIdHigh, gHudWaterTexIdMid, gHudWaterSecondTexIdLow, gHudWaterSecondTexIdHigh)', via: ['unit'] },
  { at: 'Hud/PlayerOverlay/playeroverlay.c', arg: '&D_D16 + sheet (sheet 0, 1), &D_D14, &D_D13, &D_CF1, &D_CF2 (+1), &D_11AD + value % 10', via: ['const'] },
  { at: 'Level/LevelObjects/levelobjects.c:level_spawnObjects', arg: 'texture_resolveDl(obj->displayList): a bank 3 model, or a model of the bank 4 level file (gLevelModels)', via: ['dl'] },
  { at: 'Level/LevelModels/levelmodels.c:level_loadModels', arg: 'texture_resolveDl(gLevelDisplayLists[i]): models 0-3 of the bank 4 level file; gLevelAssetLists[n] (gLevelAssetList1, gLevelAssetList2, gLevelAssetList3, gLevelAssetList4)', via: ['dl', 'unit'] },
  { at: 'Model/ModelLoad/modelload.c:model_load, model_loadForActor', arg: 'texture_resolveDl(gModelDlParts[id][i]): each display-list part of a bank 1 model (ModelHeader.dlists), walked exactly', via: ['dl'] },
  { at: 'Model/ModelLoad/modelload.c:model_loadTextures', arg: 'gModelTextures[id][i].id: the ObjTexture table of the bank 1 model', via: ['model-textures'] },
  { at: 'Particle/ModelParticle/modelparticle.c:particle_loadModel', arg: 'texture_resolveDl(*node->resource): bank 9 models (gParticleModelIds)', via: ['dl'] },
  { at: 'Particle/ModelParticle/modelparticle.c:particle_bindSegmentTexture', arg: '*(s32 *)gEffectTextures[index].addr', via: ['unit'] },
  { at: 'Prop/Pendulum/pendulum.c:prop_rampTextureScroll', arg: '&D_2C1, &D_1C0', via: ['const'] },
  { at: 'Prop/TextureAnim/textureanim.c', arg: 'anim->frames[tick / ticksPerFrame]: gTexAnims frame lists (D_8009177C, ...)', via: ['unit'] },
  { at: 'Screen/Overlay/overlay.c:screen_drawOverlay', arg: 'D_A48', via: ['const'] },
  { at: 'Screen/ViewEffects/vieweffects.c', arg: 'D_80090298[1, 2, 3 + frame], gBarTopEdgeTexId, gBarBottomEdgeTexId', via: ['unit'] },
  { at: 'Shadow/BlobShadow/blobshadow.c:shadow_drawBlob', arg: 'gBlobShadowTextures[shadow->texture]', via: ['unit'] },
  { at: 'Sprite/SpriteDraw/spritedraw.c:sprite_loadTexture', arg: 'tex->addr: a Texture or TextureDesc of texturetables.c (gSpriteSharedTexture from desc->addr or ((u32 *)desc->addr)[frame >> 8]; gTrailTexture.addr = gTrailTexIds[k]; characterflamethrower.c copies gFlameJetTexture.addr)', via: ['unit'] },
  { at: 'Sprite/SpriteDraw/spritedraw.c:sprite_drawImage', arg: 'tile.addr = desc->addr + frame * cols * rows, then ++ per tile', via: ['sprite2d'] },
  { at: 'Swarm/ModelSlots/modelslots.c:swarm_loadModel', arg: 'texture_resolveDl(res->secondDisplayList): bank 9 models 0xAD + slot', via: ['dl'] },
  { at: 'Texture/UvWobble/uvwobble.c:texture_findTexVerts', arg: 'tex: gUvWobbleTexId (levelsetupdinoarena.c)', via: ['unit'] },
  { at: 'Texture/TextureLoad/textureload.c:texture_resolveDl', arg: 'every G_SETTIMG whose address has segment 0 (top byte 0): index = address & 0x3FFFFF', via: ['dl'] },
];

/** The link-time id constants of the C, US values. src: the CALL_SITES with 'const'. */
const CONST_IDS: [number, string][] = [
  [0xd0f, 'killrespawn.c:actor_drawEliminatedSquare (&D_D0F)'],
  ...[0xd14, 0xd16, 0xd17, 0xd10, 0xd11, 0xd12, 0x843, 0x887, 0x888, 0x7fb, 0x507, 0x508].map((id): [number, string] => [id, 'hudoverlay.c (code constant)']),
  ...[0x7d3, 0x7d4, 0x7fc, 0x7fd, 0x7f1, 0x7f2, 0x82f, 0x830, 0x80e, 0x80f].map((id): [number, string] => [id, 'hudoverlay.c (preload of the menu textures)']),
  ...[0xd13, 0xcf1, 0xcf2, 0xcf3].map((id): [number, string] => [id, 'playeroverlay.c (code constant)']),
  // value is (gHudClockTime / 30) % 60 or / 60. C's % keeps the sign, but gHudClockTime is never negative
  // (CLOCK_NOT_NEGATIVE), so value % 10 is 0..9: the nine ids below AssetSym_11AD are not reached.
  ...Array.from({ length: 10 }, (_, k): [number, string] => [0x11ad + k, 'playeroverlay.c:hud_drawClock (&D_11AD + value % 10)']),
  [0x2c1, 'pendulum.c (&D_2C1)'],
  [0x1c0, 'pendulum.c (&D_1C0)'],
  ...Array.from({ length: 6 }, (_, k): [number, string] => [0x1673 + k, 'sky.c:env_drawSkyFace (&D_1673[colIdx * 3 + rowIdx - 10], rows 4-6, columns 2-3)']),
  [0xa48, 'overlay.c:screen_drawOverlay (D_A48)'],
];

/**
 * Why hud_drawClock never loads the nine ids below AssetSym_11AD. src: hud_drawClock (playeroverlay.c) loads AssetSym_11AD +
 * value % 10 with value = (gHudClockTime / 30) % 60, then / 60; a negative gHudClockTime would give -9..-1. Only two
 * places write gHudClockTime (no .s file names it): misccmd.c:script_miscCommand opcode 2 (gHudClockTime = a[0]) and
 * seqevents.c event 0x81 of type 5 (gHudClockTime = u.cmd.unk6 * 30, unk6 an s16). The cutscene events give 0-16
 * and 270 (cutsceneClockValues). The script calls (clockScriptCalls; the interpreter sends a command to handler class
 * (word >> 12) & 0xF, so script_miscCommand needs a word of class 15): the three calls with a constant class-15 word
 * and opcode 2 are in task 163 (War Boss Countdown) and send bss[0], which holds only 3600, 8100, 30 (all constant
 * stores) and the countDown builtin's result for a non-zero bss[0] (scriptinterp.s:script_builtinCountDown: 1 when the count
 * falls below 2 from 2 or more, 0 from 1, so never below 0 from a value of 1 or more); the BSS starts zeroed
 * (taskset.c:script_allocTaskBss). The 22 calls with a variable command word and opcode 2 (or a variable opcode)
 * send either a non-negative constant a[0] or a word whose class is not 15 (cutscene ids 0x1005, 0x100B, 0x100F,
 * 0x101A, or 0x30FC-0x30FF in task 190), listed in CLOCK_VARIABLE_CALLS. The C callers of script_command pass
 * classes 2, 3, 4 and 9 (0x2000 and 0x2000 | listpos with a u8 listpos, killrespawn.c and taskset.c; 0x30E4-0x30E7
 * and 0x30F3-0x30FA, fogflash.c, levelhookoutsidemolehole.c and levelhookubend.c; 0x40xx; 0x9000), never 15.
 * EU: the same calls at the same offsets of the same tasks (the census test runs the scan on both ROMs); its task 163
 * stores the PAL counts 3000, 6750 and 25 in bss[0] instead, and its cutscenes give the same 0-16 and 270 seconds.
 * The writers and the C callers of script_command are the US functions relinked (test/texture-evidence-census-eu.test.ts).
 */
export const CLOCK_NOT_NEGATIVE =
  'gHudClockTime is never negative: its only writers are script_miscCommand opcode 2 (task 163 sends 3600, 8100, 30 and a countDown of a ' +
  'positive count, which stops at 0; EU: 3000, 6750, 25; no other script call can reach that handler with a negative value) and cutscene ' +
  'event 0x81 (0-16 and 270 seconds)';

/**
 * The script calls that can reach script_miscCommand with opcode 2 although their command word is a variable (asset,
 * offset of the call, and why the clock cannot go negative). Reviewed by hand from the listings (formats/script); the
 * census test checks that the ROM has exactly these calls.
 */
export const CLOCK_VARIABLE_CALLS: [string, number, string][] = [
  ...[0x94, 0x368, 0x68c, 0x7d6, 0xb14, 0xb24, 0xb34].map((o): [string, number, string] => ['t/20/10', o, 'a[0] = 0x2000']),
  ['t/20/27', 0x22c, 'the word is 0x100B or 0x101A (class 1); no a[0]'],
  ...[0x452, 0x816, 0x9de, 0xb6e, 0xc84, 0xc94, 0xca4].map((o): [string, number, string] => ['t/20/44', o, 'a[0] = 0x2000']),
  ['t/20/163', 0x8a, 'the word is bss[0x30][0..2] = 0, 0x1005, 0x100F (class 0 or 1)'],
  ['t/20/163', 0x4b2, 'the word is bss[0x24][0..2] = 0x1005, 0, 0x1005 (class 0 or 1)'],
  ['t/20/163', 0x4fc, 'the word is bss[0x30][0..2] (class 0 or 1); no a[0]'],
  ['t/20/183', 0x3a7a, 'a[0] = 0x2000'],
  ['t/20/187', 0x426e, 'a[0] = 0x2000'],
  ['t/20/190', 0x457e, 'a[0] = 0x2000'],
  ['t/20/190', 0x488e, 'the word is (0xFF - bss[0x24F8]) | 0x3000 with bss[0x24F8] = 0..3 (class 3)'],
];

/** The calls with a constant class-15 command word and opcode 2 (gHudClockTime = a[0]): task 163 only. */
export const CLOCK_CONSTANT_CALLS: [string, number][] = [
  ['t/20/163', 0x124],
  ['t/20/163', 0x15e],
  ['t/20/163', 0x33e],
];

/** One hud_drawSprite call with gHudSprite: the texId its path sets, the tiles it draws and its frame arguments. */
export interface HudSpriteCall {
  texId: number;
  /** columns * rows. */
  tiles: number;
  /** The frame arguments the call can pass (a negative one draws frame 0). */
  frames: number[];
  why: string;
}

/**
 * The hud_drawSprite calls with gHudSprite whose texId is a US code constant. src: hudoverlay.c - each call is
 * preceded on its own path by `gHudSprite.texId = ...` (hud_drawSinglePlayerHud sets AssetSym_0891 before both of its
 * 3 x 1 draws and AssetSym_07F6 before the 1 x 1 one), so no draw uses a texId that another site left behind. The
 * initializer `gHudSprite = { 0x7BC, ... }` is never drawn as such; it is listed with the largest grid of
 * hudoverlay.c (2 x 2), the same ids as gModeMenuPageImages[4].
 */
const HUD_SPRITE_CONST_CALLS: HudSpriteCall[] = [
  { texId: 0x7bc, tiles: 4, frames: [0], why: 'gHudSprite initializer (0x7BC), 2x2' },
  { texId: 0x891, tiles: 3, frames: [0], why: 'hud_drawSinglePlayerHud (&D_891, 3x1)' },
  { texId: 0x7f6, tiles: 1, frames: [0], why: 'hud_drawSinglePlayerHud (&D_7F6, 1x1)' },
  { texId: 0x89c, tiles: 1, frames: [0], why: 'hud_drawStartupScene (&D_89C, 1x1, 16x16)' },
  { texId: 0x85d, tiles: 3, frames: [0], why: 'hud_drawStartupScene (&D_85D, 3x1, I8 64x64)' },
  { texId: 0x88c, tiles: 3, frames: [0], why: 'hud_drawModeMenuOverlay (&D_88C, 3x1)' },
  { texId: 0x89e, tiles: 1, frames: [0, 1], why: 'hud_drawModeMenuOverlay (&D_89C + 2, 1x1, frames 0 and 1)' },
  { texId: 0x87b, tiles: 1, frames: [0], why: 'hud_drawModeMenuOverlay (&D_87B, 1x1)' },
];

/** US .data addresses. src: conker/build/conker.us.map */
const US = { gHudDigitTextures: 0x80090074, gPlaceValues: 0x8009009c, gCutsceneAttachTexIds: 0x80090214, unit: 0x80090150 };

/** gHudDigitTextures ends where gPlaceValues starts (hudoverlay.c .data). */
export const US_DIGITS_BEFORE_PLACE_VALUES = US.gPlaceValues - US.gHudDigitTextures;

/** The HudSprite structs of texturetables.c (US addresses) and the grids their callers draw (hudoverlay.c, see hudtex.ts). */
export const UNIT_HUD_SPRITES: [number, number][] = [
  [0x800917ec, 2 * 1],
  [0x800917f8, 5 * 6],
  [0x80091804, 5 * 2],
  [0x80091810, 5 * 2],
  [0x8009181c, 8 * 3],
  [0x80091828, 8 * 3],
];

const hex = (n: number) => `0x${n.toString(16).toUpperCase().padStart(4, '0')}`;

/** The reachableIds source of the texturetables.c word at US address `vram`. */
export const unitWordWhy = (vram: number): string => `unit: texturetables.c word @${hex(vram)}`;

/** Segment-0 G_SETTIMG ids met by texture_resolveDl's walk from `start`: 8-byte steps up to the first G_ENDDL. */
export function resolveScan(b: Uint8Array, start: number, end = b.length): number[] {
  const out: number[] = [];
  // src: textureload.c:texture_resolveDl - `for (i = 0; GFX_OPCODE(&dl[i]) != (s8)G_ENDDL; i++)`; a G_SETTIMG
  // (0xFD) whose w1 has top byte 0 (segment 0, no flag bits above bit 23) names texture w1 & 0x3FFFFF (bits 22-23
  // are the palette-offset flags).
  for (let o = start; o + 8 <= end && b[o] !== 0xdf; o += 8) {
    if (b[o] !== 0xfd) continue;
    const w1 = u32(b, o + 4);
    if (w1 >>> 24 === 0) out.push(w1 & 0x3fffff);
  }
  return out;
}

/**
 * The ids one hud_drawSprite call can load: texId .. texId + tiles - 1. src: hudoverlay.c:hud_drawSprite - the first
 * tile loads texId (sprite->texId + frame) and keeps `remaining` = the file's size (texture_getAddress's sizeOut);
 * after each tile, while more than 0x1000 bytes remain the next tile comes from the same file, else texId++ and the
 * next tile loads that id. So texId grows by at most one per tile. The file sizes alone do not bound it more
 * tightly: a load that fails (heap_alloc returns NULL) leaves `remaining` as the last tile left it (or unset), so the
 * id can step on where the sizes say the file goes on.
 */
export function hudTileIds(first: number, tiles: number): number[] {
  return Array.from({ length: Math.max(tiles, 0) }, (_, k) => first + k);
}

/** Every 4-aligned word pair that would be a segment-0 G_SETTIMG, wherever a scan starts: a superset of resolveScan. */
export function settimgSuperset(b: Uint8Array): number[] {
  const out: number[] = [];
  for (let o = 0; o + 8 <= b.length; o += 4) if (b[o] === 0xfd && b[o + 4] === 0) out.push(u32(b, o + 4) & 0x3fffff);
  return out;
}

/**
 * File offsets of the display-list parts of a bank 1 model, or undefined when the bytes are no such model.
 * src: modelload.c:model_load - gModelDlParts[id] = hdr->dlists, dlistsSize / sizeof(Gfx *) offsets from the header.
 */
export function modelDlParts(b: Uint8Array): number[] | undefined {
  try {
    // src: modelload.c ModelHeader - seven (offset, size) sections: vtxIndices, dlists, bones, textures, ...
    const dlists = readSections(b, 0, 7)[1];
    if (!dlists.size || dlists.size % 4 || dlists.offset + dlists.size > b.length) return undefined;
    const out: number[] = [];
    for (let i = 0; i < dlists.size; i += 4) {
      const at = u32(b, dlists.offset + i);
      if (at % 8 || at >= b.length) return undefined;
      out.push(at);
    }
    return out;
  } catch {
    return undefined;
  }
}

/**
 * Every hud_drawSprite call that draws with gHudSprite, with the texId its path sets (US).
 * src: hudoverlay.c - hud_drawMenuOverlay: gMenuStopImages[displayedStop], 3 x 1. hud_drawModeMenuOverlay:
 * gModeMenuPageImages[gModeMenuShownPage] as 2 x 2 (entry 4), 2 x 1 (entry 0) or 3 x 1; gModeMenuListImages[j] and gModeMenuListImages[j] + 2, 2 x 1
 * each, frame -1 (frame 0). textqueue.c:text_drawQueue: gHudIcons[icon].image as width x height tiles (flags & 1
 * draws gHudIcons[icon - 1] first, with that icon's own grid; icon 25 adds a pulse of 0..5 to the id).
 * The table ids are read from the ROM.
 *
 * The icon index stays inside gHudIcons (92 entries, EU 94): textqueue.c:text_parseFormat takes it from the argument
 * after a '#' of the format. Game text holds no '#' (gameTextHasIconMarks below; the test checks it), so the
 * formats are the C literals "#" of frontend.c and hudoverlay.c, and their arguments are constants or bounded
 * state: gModeEntries[].nameText (+1) <= 48, -gOptionDescriptors[] <= 65, gOptionDescriptors kind and a setting
 * value <= 21, gMenuListCategory (0..8) + 0x42, gRoster[i] (>= 0, a controller) + 1, gTeamColorIds + 0x4C or 0x59
 * (<= 92), gPauseConfirm (0, 1). The stop index stays inside gMenuStopImages (menu 0 has 6 stops) and
 * gModeMenuPageImages (menu 1 has 8): frontend.c wraps displayedStop to the menu's node count. EU: the same calls, and six more
 * '#' calls in save_updateSettingsAndCodesPage with the constants 0x1A, 0x3B, 0x3C, 0x3E, 0x5D and 0x5E (icons 92 and
 * 93 are the two EU-only images). Some of the EU functions are recompiled, so test/texture-evidence-census-eu-icons.test.ts
 * reads every '#' icon from the EU code (test/iconargs.ts; the same reading of the US code is its control), the option
 * menu's descriptor walk from the EU instructions and tables, and the stop map of the EU save_initMenu.
 */
export function hudSpriteCalls(ctx: EvidenceCtx): HudSpriteCall[] {
  const d = ctx.ex.game.data;
  const v = versionOf(ctx);
  const out: HudSpriteCall[] = HUD_SPRITE_CONST_CALLS.map((c) => ({ ...c, texId: censusId(v, c.texId) }));
  if (!d) return out;
  const pv = findPlaceValues(d);
  if (pv !== undefined) {
    for (let k = 0; k < 6; k++) out.push({ texId: u32(d, pv + 0x20 + k * 4), tiles: 3, frames: [0], why: `hud_drawMenuOverlay (gMenuStopImages[${k}], 3x1)` });
    for (let k = 0; k < 8; k++) {
      const tiles = k === 4 ? 4 : k === 0 ? 2 : 3;
      out.push({ texId: u32(d, pv + 0x3c + k * 4), tiles, frames: [0], why: `hud_drawModeMenuOverlay (gModeMenuPageImages[${k}], ${tiles} tiles)` });
    }
    for (let k = 0; k < 5; k++) {
      out.push({ texId: u32(d, pv + 0x60 + k * 4), tiles: 2, frames: [-1], why: `hud_drawModeMenuOverlay (gModeMenuListImages[${k}], 2x1)` });
      out.push({ texId: u32(d, pv + 0x60 + k * 4) + 2, tiles: 2, frames: [-1], why: `hud_drawModeMenuOverlay (gModeMenuListImages[${k}] + 2, 2x1)` });
    }
  }
  const icons = findHudIcons(d, (id) => ctx.sizes.has(id));
  if (icons)
    for (let i = 0; i < icons.count; i++) {
      const o = icons.at + i * 8;
      // src: textqueue.c:text_drawQueue - icon 25 (0-based) adds a pulse of 0..5 to its image id
      for (let p = 0; p <= (i === 25 ? 5 : 0); p++)
        out.push({ texId: u32(d, o + 4) + p, tiles: d[o] * d[o + 1], frames: [0], why: `text_drawQueue (gHudIcons[${i}]${p ? ` + ${p}` : ''}, ${d[o]}x${d[o + 1]})` });
    }
  return out;
}

/** The census version of the ROM; other versions get the US reading of everything (their statuses are never used). */
const versionOf = (ctx: EvidenceCtx): CensusVersion => (isCensusVersion(ctx.ex.version.id) ? ctx.ex.version.id : 'us');

/** reachableIds, computed once per ROM (the census and named.ts both read it). */
export const reachableIdsOnce = (ctx: EvidenceCtx): Map<number, Set<string>> => ctx.ex.memo('texture-census:reach', () => reachableIds(ctx));

/** Every id a call site can pass to texture_getAddress, with the sources that give it (US and EU). */
export function reachableIds(ctx: EvidenceCtx): Map<number, Set<string>> {
  const { ex } = ctx;
  const v = versionOf(ctx);
  const out = new Map<number, Set<string>>();
  const add = (id: number, why: string) => {
    if (id < 0 || id >= numTextures(v)) return;
    (out.get(id) ?? out.set(id, new Set()).get(id)!).add(why);
  };
  const d = ex.game.data;
  const dataVram = ctx.dataVram ?? ex.game.dataVram;
  const at = (vram: number) => (dataVram === undefined ? -1 : vram - dataVram);
  const unitAt = ctx.tables.textureTablesAt;

  // 'dl': the display lists texture_resolveDl walks. Its callers load them from banks 1, 3, 4 and 9 only
  // (modelload.c bank 1; levelobjects.c bank 3; levelmodels.c bank 4; attachmodel.c, attachment.c, dynmodel.c,
  // modelparticle.c, modelslots.c, hudoverlay.c:hud_initCodeEntry bank 9). Banks 3 and 9: every 4-aligned
  // G_SETTIMG (attach_loadModelDl scans from the display-list table, which can sit 4 bytes off the lists).
  // Bank 1: the exact walk of every display-list part of the model (model_load and model_loadForActor call
  // texture_resolveDl(gModelDlParts[id][i]) for i < dlistsSize / 4; ModelHeader.dlists holds offsets from the
  // header). The 4-aligned scan would also read vertex data as commands (one hit: 0x1D7 in t/1/129's vertices).
  // Bank 4: the exact walk of every model of the level file: models 0-3 by level_loadModels, the others by
  // levelobjects.c:level_spawnObjects (obj->displayList = gLevelModels[modelId].model->displayList for a spawn whose
  // displayList is 1 or 2). ModelAsset.displayList is an offset from the model's start; the vertices come before it.
  for (const a of ex.assets.values()) {
    if (!a.path || (a.bank !== 0x01 && a.bank !== 0x03 && a.bank !== 0x04 && a.bank !== 0x09)) continue;
    let b: Uint8Array;
    try {
      b = ex.unpacked(a);
    } catch {
      continue;
    }
    if (a.bank === 0x01) {
      const parts = modelDlParts(b);
      if (parts) {
        parts.forEach((at, i) => {
          for (const id of resolveScan(b, at)) add(id, `dl: ${a.id} display-list part ${i}, walked by texture_resolveDl (model_load)`);
        });
        continue;
      }
    }
    if (a.bank !== 0x04) {
      for (const id of settimgSuperset(b)) add(id, `dl: a G_SETTIMG in ${a.id} (bank ${a.bank})`);
      continue;
    }
    let table: ReturnType<typeof fileTable>;
    try {
      table = fileTable(b);
    } catch {
      table = [];
    }
    table.forEach((t, i) => {
      if (!t || t.offset + 0x28 > b.length) return;
      try {
        const dl = readSections(b, t.offset, 5)[0];
        if (!dl.size) return;
        for (const id of resolveScan(b, t.offset + dl.offset, t.offset + t.size)) add(id, `dl: ${a.id} model ${i}, walked by texture_resolveDl (${i < 4 ? 'level_loadModels' : 'level_spawnObjects'})`);
      } catch {
        // not a model asset: nothing to walk
      }
    });
  }

  if (d && unitAt >= 0) {
    // 'unit': every s32 word of texturetables.c. The code reads ids from it by name, through TextureDesc.addr (an id
    // or a pointer to an id list in the unit) and through tables of pointers to its TextureDescs.
    for (let o = unitAt; o + 4 <= unitAt + TEXTURE_TABLES_SIZE && o + 4 <= d.length; o += 4) add(u32(d, o), unitWordWhy(US.unit + o - unitAt));
    // 'cutscene': seqevents.c reads gCutsceneAttachTexIds[event->u.partSet.texture] (an s8) for part-set events 2 and 3; the
    // index can leave the 5 words, so read the word each event of bank 6 selects.
    for (const a of ex.assets.values()) {
      if (a.bank !== 0x06 || !a.path) continue;
      let b: Uint8Array;
      try {
        b = ex.unpacked(a);
        if (!looksLikeSeqFile(b)) continue;
      } catch {
        continue;
      }
      let events;
      try {
        events = parseSeqFile(b).file.events;
      } catch {
        continue;
      }
      for (const list of events)
        for (const e of list ?? []) {
          // src: include/structs.h SeqEvent u.partSet {s8 action @4; s8 texture @5}, type 0xD
          if (e.type !== 0xd || (e.a4 !== 2 && e.a4 !== 3)) continue;
          const o = unitAt + (US.gCutsceneAttachTexIds - US.unit) + e.a5 * 4;
          if (o >= 0 && o + 4 <= d.length) add(u32(d, o), `cutscene: ${a.id} part-set event, gCutsceneAttachTexIds[${e.a5}]`);
        }
    }
  }

  // 'const'
  for (const [id, why] of CONST_IDS) add(censusId(v, id), `const: ${why}${v === 'us' ? '' : ` (US id ${hex(id)})`}`);
  if (d) {
    // gHudDigitTextures[10] is the hudoverlay.c word array right before gPlaceValues (US 0x80090074 and 0x8009009C;
    // EU 0x80090424, the address EU hud_drawNumber builds), which findPlaceValues finds by its values.
    const pv = findPlaceValues(d);
    const o = pv === undefined ? -1 : pv - US_DIGITS_BEFORE_PLACE_VALUES;
    for (let k = 0; k < 10 && o >= 0; k++) add(u32(d, o + k * 4), `const: hudoverlay.c:hud_drawNumber (gHudDigitTextures[${k}])`);
  }

  // 'hud-sprite': src: hudoverlay.c:hud_drawSprite - see hudTileIds. The gHudSprite draws, call by call
  // (hudSpriteCalls), then the HudSprite structs of texturetables.c with their callers' grids (frame 0).
  if (d) {
    for (const c of hudSpriteCalls(ctx))
      for (const frame of c.frames)
        for (const id of hudTileIds(c.texId + Math.max(frame, 0), c.tiles)) add(id, `hud-sprite: ${c.why}${frame > 0 ? `, frame ${frame}` : ''} (gHudSprite)`);
    if (unitAt >= 0)
      for (const [vram, tiles] of UNIT_HUD_SPRITES)
        for (const id of hudTileIds(u32(d, unitAt + vram - US.unit), tiles)) add(id, `hud-sprite: HudSprite @${hex(vram)}, ${tiles} tiles`);
  }
  // 'bank1d': hudoverlay.c:hud_drawImagePanel - gHudImagePanelSprite.texId = table[index] of bank 1D (id 0: not
  // drawn), RGBA16 64x22, drawn 1 x 2
  {
    const a = ex.retailAsset([0x1d]);
    if (a) {
      try {
        const b = ex.unpacked(a);
        for (let i = 0; i + 1 < b.length; i += 2) {
          const id = u16(b, i);
          if (id) for (const x of hudTileIds(id, 2)) add(x, `bank1d: bank 1D entry ${i / 2} (${hex(id)}), hud_drawImagePanel`);
        }
      } catch {
        // no bank 1D
      }
    }
  }
  // 'sprite2d'
  for (const t of sprite2dTiles(ex)) add(t.id, `sprite2d: ${t.src}`);
  // 'sky': src: sky.c:env_drawSkybox, env_drawSkyFace - a face's 72 tiles from its first id (texIndex = colIdx * nRows
  // + firstTex + rowIdx, 6 columns of 12 rows). The preload of mapbackground.c (gSkyTextureSets[set][0] + 0..359) is
  // dead (EXPANSION_PAK_DEAD) and gives no id.
  if (d) {
    const o = ex.dataSymbol('gSkyTextureSets') ?? -1;
    for (let s = 0; s < 7 && o >= 0; s++) {
      const p = at(u32(d, o + s * 4));
      if (p < 0 || p + 20 > d.length) continue;
      for (let f = 0; f < 5; f++) for (let k = 0; k < 72; k++) add(u32(d, p + f * 4) + k, `sky: gSkyTextureSets[${s}][${f}] + ${k} (sky.c)`);
    }
  }
  // 'model-textures': src: modelload.c:model_loadTextures - gModelTextures[id] = hdr->textures, ObjTexture
  // {addr, id, width, height} (12 bytes), ModelHeader section 3
  for (const a of ex.assets.values()) {
    if (a.bank !== 0x01 || !a.path) continue;
    try {
      const b = ex.unpacked(a);
      const t = readSections(b, 0, 7)[3];
      for (let i = 0; i + 12 <= t.size; i += 12) add(u32(b, t.offset + i + 4), `model-textures: ${a.id} ObjTexture ${i / 12}`);
    } catch {
      // not a model
    }
  }
  return out;
}

/**
 * Whether any game text the game can pass to text_parseFormat as a format holds a '#' (an icon mark): the strings of
 * the text banks (bank 1C, frontend.c:save_loadTextBank), the context texts (bank 1A, contexttext.c, shown through
 * textlines.c:text_printAt) and the texts of the cutscene files (bank 6, sequence.c gSeqTextLists). src: textqueue.c:text_parseFormat - `ch == '#'` takes the next argument as the icon.
 */
export function gameTextHasIconMarks(ex: EvidenceCtx['ex']): boolean {
  for (const a of ex.assets.values()) {
    if (!a.path || (a.bank !== 0x1c && a.bank !== 0x1a && a.bank !== 0x06)) continue;
    let b: Uint8Array;
    try {
      b = ex.unpacked(a);
    } catch {
      continue;
    }
    if (a.bank !== 0x06) {
      if (b.includes(0x23)) return true;
      continue;
    }
    if (!looksLikeSeqFile(b)) continue;
    try {
      for (const t of parseSeqFile(b).file.texts) if (t && t.bytes.includes(0x23)) return true;
    } catch {
      // not a cutscene file
    }
  }
  return false;
}

// ---- the dyntrace sweep ---------------------------------------------------------------------------

/**
 * The US texture ids the game was seen loading (texture_getAddress, any caller) in the dyntrace sweep of
 * docs/formats/textures.md ("Load census"): numbers only, as ranges "first-last" of hex ids.
 */
export const LOADED_US = [
  '7-2B 2D-33 35-39 3C-43 45-53 5A-60 62-6C 6E 70-73 75-82 8F-B6 B9-BB BD-101 105-110 112-113 115-118 11A-11C',
  '11E-12E 132-13B 13D-14C 154-163 165 168-174 176 178-17A 17D-182 184-18A 18C-18E 191-192 195 197-199',
  '19C-19E 1A3-1B5 1B7-1BF 1C1-1D5 1D8-1EA 1EC-1F2 1F7-1FA 1FC-202 204 206-20A 20C 20E-212 214-217 21A-21B',
  '21D-21E 220-222 225-22E 230 232-237 239-23C 23E 240-243 245-247 249-24A 24C-24F 251-258 25B 25D-262',
  '26D-275 277-278 27A-27C 27E-27F 281 283-28B 290-294 296-2A3 2A5 2A7-2AB 2AD-2AF 2B1-2B7 2B9-2C1 2C6-2DB',
  '2E0-2E1 2E4-2EF 2F1-2F3 2F5-2F8 2FA-2FB 300-302 30F-313 322-328 32A 32D 33A 33C-340 343-35C 35E-360 362',
  '365 367-36B 36E 372-379 37B-382 385 3A5-3AA 3B9-3BF 3C1-3CF 3DC-3E4 3E6-3E8 3ED-3F3 3F6-400 403 406-408',
  '40A 40D-412 414-418 41A-42A 42C 42E-42F 431-43F 442 445 447-448 44A-44D 457 45C-45F 464-469 46B-46D',
  '470-476 478-47A 47F-48D 490-493 495-499 49B-49C 4A7-4A8 4AB 4AD-4B1 4B3-4B4 4B6-4B7 4BD-4BF 4C2 4CE',
  '4D0-4E7 4EC-4EF 4F2-4F6 4F8 4FF-50C 520-528 52B-52C 530-535 538-539 53B-53D 53F 549 54B-550 553 555-57F',
  '588-58A 58C-599 59B-5A5 5A8-5AC 5AF-5C9 5CB 5D8-5DB 5DD-5DE 5E0-5E9 5EB 5ED-5FB 5FF-606 60B-60F 612-615',
  '617-618 61A-61F 625-630 634-63F 643-648 651-653 655 657-65C 65F-662 664-670 672-676 678-679 67D-683 691',
  '696-697 69D-69F 6A1-6A2 6A5-6A8 6AB-6AC 6AE-6B5 6B7-6B9 6BB-6BE 6C0-6C6 6C8 6CF 6D1-6D2 6D4-6D8 6DB-6DC',
  '6E2-6E6 6E9-6F5 6FA-713 715-71A 71C-71D 71F-721 725-736 738-73A 73C 742 745-74C 74F-751 754 756-757',
  '75E-761 767-76A 76E-777 781 783-784 78A 78D-78F 791 793-79A 7A8 7B0-7B2 7B5 7BC-7C3 7C6-7D6 7DB-7E3',
  '7E7-7EC 7EE-7F5 7FC-7FF 80E-813 816-819 81C-81F 825-828 82F-830 83C-83E 843 85B-85F 872-873 87B 887-888',
  '88C-88E 890-897 89C 89E-89F 8AB 8B2-8B4 8B9 8BC 8BF-8C3 8C6-8C9 8CC-8D6 8D8-8DA 8DC 8DE-8DF 8E1 8E3-8E5',
  '8E7-8EB 8ED 8EF-90E 916 91A-91D 920 922-930 934-936 938-939 93B-93E 940-944 948-953 956-957 95A 95C',
  '95E-95F 968-969 96C-989 9E2-9F3 A08-A37 A3E-A3F A48-A56 A58-A5E A63-A6A A6C-A75 A7A-A7E A81-A9A A9C-A9D',
  'A9F-AA1 AA6-AAB AAD-AB2 AB5-ABD ABF-AC3 AC7 ACA-ACF AD2-ADB ADD AE0 AE4-AE5 AEB-AED AF1-AF3 AF7-AF9',
  'AFE-B03 B05-B0A B11-B13 B15-B19 B1F-B2F B32-B36 B38-B39 B3B B43 B5C-B5D B7B-B7C B7E B80-B82 B84 B86',
  'B88-B97 B9A-B9C BA1-BA7 BAC-BB3 BE3-BF5 BF8 BFA C01-C05 C09-C1D C21-C40 C45-C4D C52-C5A C64 C67 C6B',
  'C6E-C70 C73-C74 C79-C7D C7F C88-C8F C93 C96-C98 C9A CA0-CA7 CA9-CAC CAE-CBA CBD CC5-CD5 CD7-CDA CDC',
  'CDF-CE2 CE5 CEC CEE-CEF CF1-CF6 D03 D05-D0D D0F-D12 D14 D16 D1C-D1F D21-D22 D2C-D2E D32 D37 D39-D3B',
  'D3D-D40 D42 D44-D53 D57-D5B D5D D5F-D60 D62-D6E D70 D73-D76 D79-D82 D84-D92 D98-D9C D9E-DA9 DAE-DB7 DBA',
  'DBD-DC2 DC5 DC7-DC9 DD3 DD5-DD9 DDF-DEF DF1-DF2 DF6-DF7 E04-E0F E12-E16 E18-E1A E1E-E26 E2E E30-E32',
  'E37-E3A E41-E4B E51-E53 E55-E5D E5F-E83 E86-E91 E98-E99 E9C EA2 EA5-EA6 EA8-EAB EAE-EB3 EB5-EBE EC7-ECC',
  'ECE ED1-ED4 ED6-EE2 EE4-EE5 EE7-EEC EF9-EFA EFC EFF F02-F03 F05 F07-F10 F12-F1A F34-F39 F3B-F3E F40 F46',
  'F4A-F4E F51 F53-F55 F58-F5F F62-F68 F6C-F74 F76-F7A F7E-F80 F84 F86-F88 F8B-F8D F8F-F94 F96-FA3 FA5-FA9',
  'FAE-FB1 FB5-FC0 FC3-FC8 FCA FCC-FCD FCF-FD2 FD8-FDB FDD-FE8 FEB-FEC FEF FF1 FF5-FFB 1004-1005 1011-1013',
  '1015-1018 101C-101D 1024 1026 1029-102E 1039-103B 103F-1042 1044-1047 1049 104B-1052 105D-105E 1067-1076',
  '1078 107B-1081 1084-108A 108F 1096-1099 109C-109F 10A2-10A5 10A9-10B0 10B2 10B4-10BE 10C8-10DA 10E4-10E8',
  '10ED-10F1 10F3-10F4 10F6-1100 1102-1103 1105 1109-1113 1115-1122 1128-112B 112D-1130 1132 1134-1136',
  '1138-113D 1142-1151 119A 119E 11A2-11A9 11B7 11B9-11CA 11CD 11D9-11E8 11EA-11EB 11F0-11F2 11F9-11FA',
  '11FE-11FF 1201-1214 121C-1221 1224-1236 123B-1242 1244 1251-1252 1254-1255 1258-1266 1273-1284 128F',
  '1296-12A7 12AC-12B7 12BC-12BF 12C2-12C5 12C7-12D1 12D7-12DD 12E3-12E9 12EF-12F5 12FB-1301 1307-130D',
  '1313-1318 131F-1324 132B-1330 1337-133C 1343-1348 134F-1354 135B-1361 1367-136D 1373-1379 137F-1385',
  '138B-1390 1397-139C 13A3-13A9 13AF-13B5 13BB-13C0 13C7-13CC 13D3-13D8 13DF-13E4 13EB-13F0 13F7-13FC',
  '1403-1408 140F-1414 141B-1420 1427-142C 1433-1481 1487-148D 1493-1499 149F-14A5 14AB-14B1 14B7-14BD',
  '150B-1511 1517-151D 1523-1529 152F-1535 153B-1541 1547-154D 159B-15A2 15A7-15AE 15B3-15BA 15BF-15C6',
  '15CB-15D2 15D7-15DE 15E3-162A 162F-1635 163B-1641 1647-164D 1653-1659 165F-1665 166B-1671 167B-1683',
  '1687-168F 1693-169B 169F-16A7 16AB-16B3 16B7-16BF 16C3-16CB 16D1-16D7 16DD-16E3 16E9-16EF 16F5-16FB',
  '1701-1707 171B-171F 1727-172B 1733-1737 173F-1743 174B-174F 179B-17A4 17A7-17B0 17B3-17BC 17BF-17C8',
  '17CB-17D4 17D7-17E0 17E2-17EC 17EE-17F8 17FB-1804 1806-1810 1812-1828 182A-1834 1836-1840 1843-184C',
  '184F-1858 185B-1864 1867-1870 1872-187C 187E-1888 188B-1894 1897-18A0 18A3-18AC 18AF-18B8 1903-190C',
  '1910-1918 191C-1924 1929-1930 1935-193C 1941-1948 194C-1954 1959-1960 1965-196C 1971-1978 197D-1984',
  '1989-1990 1994-199C 19A0-19A8 19AC-19B4 19B8-19C0 19C3-19CC 19CF-19D8 19DC-19E4 19E8-19F0 19F4-19FC',
  '1A00-1A08 1A0C-1A14 1A18-1A20 1A69-1AD4 1AD6-1B88 1B91-1B96 1B9F-1BA3 1BAD-1BB0 1BB9-1BBC 1BC5-1BE5',
  '1BE7-1BEC 1BEF-1BF2 1C01-1C02 1C04-1C06 1C09-1C0A 1C0D 1C0F-1C10 1C12-1C22 1C24 1C26-1C28 1C2A-1C2D',
  '1C32-1C33 1C37-1C40 1C47-1C48 1C4A 1C4C-1C4E 1C52-1C55 1C5C-1C61 1C63 1C65-1C68 1C6A-1C6E 1C73-1C77 1C7B',
  '1C7D-1C7F 1C81-1C82 1C86-1C89 1C92-1C95 1C9E-1CA1 1CAA-1CAD 1CB7-1CB9 1CC3-1CC5 1CCC-1CD1 1CD9-1CDD',
  '1CE5-1CE9 1CF2-1CF5 1CFE-1D01 1D0A-1D0D 1D14-1D19 1D21-1D25 1D2D-1D31 1D3A-1D3D 1D46-1D49 1D52-1D55',
  '1D5E-1D61 1D6A-1D6D 1D77-1D79 1D83-1D85 1D8F-1D91 1D9B-1D9D 1DEC-1DED 1DF2-1DF6 1DF8 1DFC-1E08 1E2E-1E2F',
  '1E32 1E34 1E36-1E37 1E39',
].join(' ');

/** The scenarios of the sweep, for the proof text. */
export const SWEEP =
  'L0-L68 with --input walk and with --input combat, and from spawn points 1 and 2 with --input walk (4600 frames), ' +
  'M0-M12 with mpfight (6000 and 26000 frames), attract (30000 frames), the front end with scripted presses (8 runs) and the pause menu (2 runs)';

export function parseIdRanges(s: string): Set<number> {
  const out = new Set<number>();
  for (const part of s.split(/[\s,]+/).filter(Boolean)) {
    const [a, b] = part.split('-').map((x) => parseInt(x, 16));
    for (let id = a; id <= (b ?? a); id++) out.add(id);
  }
  return out;
}

/**
 * The never-loaded statuses of a prototype: the textures that no call of that version's code can load
 * (protocensus.ts). No trace ran on a prototype, so there is no 'loaded' status.
 */
function proto_status(ctx: EvidenceCtx): LoadStatus[] {
  const p = protoCensusOf(ctx.ex.version.id);
  const reach = p && protoReachableIdsOnce(ctx);
  if (!p || !reach) return [];
  const out: LoadStatus[] = [];
  for (const id of ctx.sizes.keys()) if (!reach.has(id)) out.push({ id, status: 'never-loaded', proof: protoNeverLoadedProof(p, id) });
  return out;
}

/** The load status of every pool texture that the US trace saw loaded or that no call site can load (US and EU). */
function census_status(ctx: EvidenceCtx): LoadStatus[] {
  const v = ctx.ex.version.id;
  if (!isCensusVersion(v)) return proto_status(ctx);
  const reach = reachableIdsOnce(ctx);
  const loaded = v === 'us' ? parseIdRanges(LOADED_US) : new Set<number>();
  const out: LoadStatus[] = [];
  const sites = CALL_SITES.length;
  const sources =
    'take their ids from display lists of banks 1, 3, 4 and 9, the words of texturetables.c, ' +
    'code constants, the hud_drawSprite calls, 2D sprite tiles, the 72 tiles of each sky face, the bank 1 model texture tables and ' +
    'bank 1D, and none gives it (the sky preload of collision_initMapBackground never runs: gExpansionPak is only ever cleared)';
  // The nine ids below AssetSym_11AD (0x11AF on EU): hud_drawClock would reach them only with a negative gHudClockTime.
  const digits = censusId(v, 0x11ad);
  const clock = (id: number) => (id >= digits - 9 && id < digits ? `hud_drawClock loads &D_11AD + value % 10 only for value 0..9 (${CLOCK_NOT_NEGATIVE}); ` : '');
  for (const id of ctx.sizes.keys()) {
    if (loaded.has(id)) out.push({ id, status: 'loaded', proof: `seen loaded by texture_getAddress in the dyntrace sweep (${SWEEP})` });
    else if (!reach.has(id))
      out.push({
        id,
        status: 'never-loaded',
        proof:
          v === 'us'
            ? `no call of texture_getAddress can pass ${hex(id)}: the ${sites} call sites of texture_getAddress and texture_resolveDl ` +
              `(evidence/census.ts CALL_SITES) ${sources}; ${clock(id)}not seen in the dyntrace sweep either (${SWEEP})`
            : `no call of the EU texture_getAddress can pass ${hex(id)}: the EU code has the ${sites} call sites of the US code ` +
              '(evidence/census.ts CALL_SITES; the same functions relinked, and the EU code changes of EU_CODE_CHANGES add no id: ' +
              `test/texture-evidence-census-eu.test.ts), which read this ROM's banks and .data: they ${sources}${clock(id) ? `; ${clock(id).slice(0, -2)}` : ''}`,
      });
  }
  return out;
}

/**
 * Single-id TextureDescs of texturetables.c whose file holds more than the desc's image. Every load of a TextureDesc
 * goes through spritedraw.c:sprite_setSharedTexture (called only by sprite_loadDescFrame and sprite_loadDescFrameAt;
 * math_gfxLoadTextureFrame and quadfxdraw.s call those), which takes `addr` itself as the id when it is below
 * 0x10000000 whatever the frame, and then sprite_loadTexture(.., frame 0, ..): one G_LOADBLOCK of the desc's
 * width x height texels from the start of the file. So the bytes after that image are never read, when the desc is
 * the only load path of the id (reachableIds gives just its addr word). US addresses (conker.us.map).
 */
export const SINGLE_ID_DESC_TAILS: { vram: number; name: string; via: string }[] = [
  // src: texturetables.c:D_80091858 = { 0xEBF, 1, 0, 64, 64, 4, 0 } (I4 64x64); its only pointer is
  // objectlist.c:gEffectAnimTextures[66] (one .word in the .rodata of objectlist.c)
  { vram: 0x80091858, name: 'D_80091858', via: 'gEffectAnimTextures[66]' },
];

/**
 * The readings of the census: the bank 1D images whose size is not whole tiles, the id after a bank 1D entry
 * that only the image panel's second tile reaches, and the single-id TextureDescs whose files are longer than their
 * image (SINGLE_ID_DESC_TAILS).
 *
 * hud_drawImagePanel draws its bank 1D image as two 64x22 RGBA16 tiles (gHudImagePanelSprite). texinfo.ts reads the
 * entries whose size is whole tiles; this adds the others: a file of more than 0x1000 bytes gives both tiles, so the
 * game reads it as RGBA16 64 wide (the index takes the height from the size and notes it).
 */
function census_readings(ctx: EvidenceCtx): Reading[] {
  const out: Reading[] = [];
  if (isCensusVersion(ctx.ex.version.id)) out.push(...solePathReadings(ctx));
  // ECTS has no hud_drawImagePanel draw (protocensus.ts imagePanel): there bank 1D names no use.
  const a = drawsImagePanel(ctx.ex.version.id) ? ctx.ex.retailAsset([0x1d]) : undefined;
  if (!a) return out;
  let b: Uint8Array;
  try {
    b = ctx.ex.unpacked(a);
  } catch {
    return out;
  }
  const tile = 64 * 22 * 2;
  const reach = isCensusVersion(ctx.ex.version.id) ? reachableIdsOnce(ctx) : protoReachableIdsOnce(ctx);
  for (let i = 0; i + 1 < b.length; i += 2) {
    const id = u16(b, i);
    const size = ctx.sizes.get(id);
    if (!id || !size || size % tile === 0) continue;
    // hud_drawSprite: the second tile comes from the same file when more than 0x1000 bytes remain after the first
    const tiles = size > 0x1000 ? 2 : 1;
    const rows = 22 * tiles, at = rows * 128;
    // src: hudoverlay.c:hud_drawImagePanel - gHudImagePanelSprite = { texId, 0x100, 64, 22, G_IM_FMT_RGBA, G_IM_SIZ_16b },
    // hud_drawSprite(.., 1, 2, ..): one dxt = 0 G_LOADBLOCK of 64 * 22 texels per tile, line 16 words
    const src = `hudoverlay.c:hud_drawImagePanel (bank 1D entry ${i / 2}, gHudImagePanelSprite RGBA16 64x22, ${tiles} tile${tiles > 1 ? 's' : ''} from this file)`;
    // The unread-tail rule (as for SINGLE_ID_DESC_TAILS): when the image panel is the only load path of the id (every
    // source the census finds is a bank 1D entry), no load reads past these rows: as the entry's first tile it gives
    // rows 0-21 and then, from a file over 0x1000 bytes, rows 22-43; as the second tile of the entry before it, rows
    // 0-21. Otherwise the reading covers these rows, and the texture index leaves the rest out (an unread end).
    const sole = !!reach && at < size && [...(reach.get(id) ?? [])].every((w) => w.startsWith('bank1d: ')) && (reach.get(id)?.size ?? 0) > 0;
    out.push({
      id,
      kind: 'code',
      src,
      info: ctx.plain(0, 2, 64, rows),
      note: `hud_drawImagePanel draws the first ${rows} rows`,
      tail: sole
        ? {
            at,
            proof:
              `the bank 1D image panel is the only load path of ${hex(id)} (every source the census finds is a bank 1D entry), and hud_drawSprite reads ` +
              `at most ${rows} rows of 64 RGBA16 texels (${at} bytes) from it: two tiles from the file as an entry, one tile as the second tile of the entry before`,
          }
        : undefined,
    });
  }
  return out;
}

/**
 * Readings of textures whose every load path the census enumerates and whose every draw uses one tile (US and EU:
 * the paths are those of the US code, and EU has the same load paths, see the header).
 *  - The id after a bank 1D entry, reached only by hud_drawSprite's second tile of gHudImagePanelSprite: the first
 *    file is over 0x1000 bytes (so the second tile normally comes from it), but a failed load of the first tile
 *    (texture_getAddress returns 0x80000000 and leaves `remaining` unset) can step texId on to the next id, which the
 *    second tile then loads and draws as RGBA16 64x22 (rows 0-21). The reading is those rows, RGBA16 64x22; the rest of
 *    a longer file is an unread tail (Reading.tail: no load reads it).
 *  - SINGLE_ID_DESC_TAILS: the desc's image from the start of the file; the rest is never read.
 */
export function solePathReadings(ctx: EvidenceCtx): Reading[] {
  const out: Reading[] = [];
  const reach = reachableIdsOnce(ctx);
  const only = (id: number, test: (why: string) => boolean) => {
    const w = reach.get(id);
    return !!w && w.size > 0 && [...w].every(test);
  };
  const a = ctx.ex.retailAsset([0x1d]);
  if (a) {
    let b: Uint8Array | undefined;
    try {
      b = ctx.ex.unpacked(a);
    } catch {
      b = undefined;
    }
    const entries = new Set<number>();
    for (let i = 0; b && i + 1 < b.length; i += 2) if (u16(b, i)) entries.add(u16(b, i));
    for (const first of entries) {
      const id = first + 1;
      const size = ctx.sizes.get(id);
      if (entries.has(id) || !size || size % 128 || !only(id, (w) => w.startsWith('bank1d: '))) continue;
      // The one tile reads 64 x 22 texels (2816 bytes) from the start of the file; a longer file has an unread tail.
      const tile = 64 * 22 * 2;
      out.push({
        id,
        kind: 'code',
        src: `hudoverlay.c:hud_drawImagePanel (the second tile of gHudImagePanelSprite RGBA16 64x22 after bank 1D image ${hex(first)}, hud_drawSprite)`,
        info: ctx.plain(0, 2, 64, size > tile ? 22 : size / 128),
        note: `the only load path of this id: hud_drawSprite's second tile steps to it when the load of ${hex(first)} fails; it draws rows 0-21`,
        tail:
          size > tile
            ? {
                at: tile,
                proof:
                  `the second tile of the image panel after bank 1D image ${hex(first)} is the only load path of ${hex(id)} (every source the census finds is that ` +
                  `bank 1D entry), and it is one G_LOADBLOCK of 64 x 22 RGBA16 texels (${tile} bytes) from the start of the file`,
              }
            : undefined,
      });
    }
  }
  const d = ctx.ex.game.data;
  const unitAt = ctx.tables.textureTablesAt;
  if (d && unitAt >= 0)
    for (const t of SINGLE_ID_DESC_TAILS) {
      const o = unitAt + t.vram - US.unit;
      if (o < 0 || o + 12 > d.length) continue;
      // src: include/structs.h TextureDesc {u32 addr; u8 frameCount; u8 pad5; u16 width; u16 height; u8 fmt; u8 siz}
      const id = u32(d, o), fc = d[o + 4], w = u16(d, o + 6), h = u16(d, o + 8), fmt = d[o + 10], siz = d[o + 11];
      const size = ctx.sizes.get(id);
      if (!size || fc > 1 || fmt > 4 || siz > 3 || !only(id, (why) => why === unitWordWhy(t.vram))) continue;
      const info = ctx.plain(fmt, siz, w, h);
      const at = (w * h * [4, 8, 16, 32][siz]) / 8;
      if (fmt === 2 || at >= size) continue;
      out.push({
        id,
        kind: 'table',
        src: `texturetables.c:${t.name} (TextureDesc, ${t.via}), frame 0`,
        info,
        tail: {
          at,
          proof:
            `${t.name} is the only load path of ${hex(id)} (its addr word is the only source the census finds), and every TextureDesc load ` +
            `(sprite_setSharedTexture, then sprite_loadTexture with frame 0) reads ${at} bytes from the start of the file`,
        },
      });
    }
  return out;
}

export const census: EvidenceModule = {
  key: 'census',
  readings: census_readings,
  status: census_status,
};
