// The load census of the two prototypes: debug (October 2000) and ECTS (August 2000).
//
// There is no decomp of the prototypes and dyntrace runs only the US build, so every fact here is read from the
// prototype's own code. core/codesig.ts finds the US functions in it and lines the two up; where a prototype
// function is not the US function, its instructions were read. test/texture-evidence-census-proto.test.ts derives
// each table of this file again from the local ROMs.
//
// The proof that the game never loads a texture has two parts.
//
// 1. The calls. texture_getAddress is the only reader of the pool (it is the only caller of
//    texture_getRomAddress). Every jal to it and to texture_resolveDl is listed in getAddressSites and
//    resolveDlSites. No other code region (init code, the debugger segment) calls either function, no %hi/%lo
//    pair builds the address of either, and no data word holds it, so there is no call through a pointer.
//
// 2. The ids. An id that reaches one of those calls is a number the game got from somewhere. The sites show four
//    kinds of source, and each one is in the reachable set as a whole or call by call:
//    K  a link-time constant (`&D_D0F`). The compiler builds such a symbol with `lui rX, 0` and a low half, and
//       loads a plain number with one addiu. linkConstants() lists every such pair of the whole game code,
//       whatever the code does with it. `constants` records each one with the offsets its code adds.
//    D  a word of .data, read directly or through a struct that other code fills from .data (an attachment's
//       seg6Id, the HUD water stage, a Texture). The set holds every 4-aligned word of the game .data, of the
//       init data and of the debugger segment. That is more than the id tables: it makes the proof independent
//       of which table a site reads and of indices that leave their table.
//    F  bytes of a ROM file: the segment-0 G_SETTIMG words texture_resolveDl resolves (the set holds every
//       4-aligned word pair that would be one, in every file of every bank and in .data), the ObjTexture tables
//       of the bank 1 models and the ids of bank 1D.
//    C  a number the code computes from one of the above: the 72 tiles of a sky face, the sky preload, the tiles
//       of a hud_drawSprite call, the tiles of a sprite_drawImage image, the clock digits, the icon sheet.
//    A site whose id comes from a register or a struct field was followed to its writers: the globals by the
//    %hi/%lo pairs that name them (gHudSprite), the others through the US function they line up with.
//
// What is the same standard as the US census, and what is weaker: the call list and the constants are complete
// by construction. The D and F sets are supersets, so they cost proofs (on US the same supersets would drop 116
// of the 968 never-loaded textures) but cannot miss a table. The C ranges come from reading each site, as on US.
// Not checked on the prototypes: that a table index stays inside its table (the D set covers the whole .data,
// so only an index that leaves .data could escape), and the dyntrace sweep, which has no prototype build.
// The icon index of text_drawQueue is not bounded from the prototype code either, so the set holds every
// gHudIcons record a u8 index reaches (ICON_INDEX_MAX), not only the records of the table. Nor are the indices of
// the three HUD menu image tables (signed bytes and a loop counter): the set holds the word + 0..5 of every word
// an index of MENU_INDEX_RANGE reaches from each table base in .data.

import { u16, u32 } from '../../../core/bytes.ts';
import { readSections } from '../../model/common.ts';
import { findHudIcons, findPlaceValues } from '../hudtex.ts';
import { SPRITE2D_SITES } from '../sprite2dtex.ts';
import type { EvidenceCtx } from './types.ts';

export type ProtoId = 'debug' | 'ects';

/** How a call site gets its id (the header comment). */
export type ProtoVia = 'K' | 'D' | 'F' | 'C';

/** One jal to texture_getAddress or texture_resolveDl: its VRAM, the kind of its id and what the code shows. */
export type ProtoSite = [at: number, via: ProtoVia, arg: string];

/** One link-time constant: the VRAM of its low half, the id, and the offsets its code adds (default 0..0). */
export interface ProtoConstant {
  at: number;
  id: number;
  /** Lowest and highest offset the code adds to the id before the load. */
  span?: [number, number];
  /** Set for an id that goes to gHudSprite.texId: the tiles of the hud_drawSprite call and its frame arguments. */
  hud?: { tiles: number; frames: number[] };
  why: string;
}

export interface ProtoCensus {
  /** The bound in texture_getAddress (`slti $at, index, N`): an index at or above it loads nothing. */
  numTextures: number;
  getAddress: number;
  resolveDl: number;
  /** texture_getRomAddress: its one caller is texture_getAddress. */
  getRomAddress: number;
  getAddressSites: ProtoSite[];
  resolveDlSites: ProtoSite[];
  constants: ProtoConstant[];
  hudDrawSprite: number;
  /** Every jal to hud_drawSprite: VRAM, the HudSprite it draws, columns x rows. */
  hudSites: [at: number, sprite: string, grid: string][];
  gHudSprite: number;
  /** The %hi/%lo pairs that name gHudSprite, by function: the only writers of gHudSprite.texId. */
  gHudSpriteRefs: number;
  /**
   * The .data words hud_drawMenuOverlay and hud_drawModeMenuOverlay copy to gHudSprite.texId. 'us': the US
   * layout after gPlaceValues (census.ts hudSpriteCalls). Otherwise the VRAM range of the tables: each word, and
   * the word + 2, is drawn 2x2, 3x1 or 2x1.
   */
  menuImages: 'us' | [number, number];
  /**
   * The three menu image tables as VRAM bases (stop images, page images, pair images; 'us': after gPlaceValues), and
   * the code that indexes each: [the instruction that names the base, how the index is computed]. The reachable set
   * takes every word that an index of MENU_INDEX_RANGE reaches from each base.
   */
  menuTableRefs: [base: number | 'pv+0x20' | 'pv+0x3c' | 'pv+0x60', at: number, index: string][];
  /** gHudIcons and the record whose image text_drawQueue pulses (`image + 0..5`). */
  gHudIcons: number;
  pulseIcon: number;
  /** The HudSprite structs of texturetables.c that hud_drawSprite draws, with the tiles of the call. */
  unitHudSprites: [vram: number, tiles: number][];
  /** hud_drawImagePanel draws a bank 1D id as 1 x 2 tiles. Absent in ECTS; the ids are in the set either way. */
  imagePanel: boolean;
  /** US address of a texturetables.c TextureDesc of a 2D sprite site (sprite2dtex.ts) to its address here. */
  spriteDescs: [us: number, at: number][];
  gSkyTextureSets: number;
  skySets: number;
  /** The sky preload of collision_initMapBackground: ids gSkyTextureSets[set][0] + 0..count-1 when it can run. */
  skyPreload: { at: number; count: number; live: boolean; why: string };
  gExpansionPak: number;
  /** The init function that holds every store to gExpansionPak. */
  gExpansionPakWriter: number;
}

const k = (at: number, id: number, why: string, span?: [number, number]): ProtoConstant => ({ at, id, why, span });
const h = (at: number, id: number, tiles: number, why: string, frames = [0]): ProtoConstant => ({ at, id, why, hud: { tiles, frames } });

// ---- debug (October 2000) -------------------------------------------------------------------------------
// Every caller is the counterpart of a US caller (the test lines each one up). The debug build has no call
// that US lacks, and lacks the ten menu preloads of hud_drawSinglePlayerHud and the &D_85D draw.
const DEBUG: ProtoCensus = {
  numTextures: 0x1e82,
  getAddress: 0x151138e4,
  resolveDl: 0x15113660,
  getRomAddress: 0x15113b6c,
  getAddressSites: [
    [0x15000be0, 'C', 'collision_initMapBackground: gSkyTextureSets[sky][0] + i, i < 360, inside `if (gExpansionPak)` (never runs: skyPreload)'],
    [0x15003478, 'D', 'level_loadModels: a word of a gLevelAssetLists list'],
    [0x15031264, 'D', 'attach_draw: att->seg6Id (lhu 0x18)'],
    [0x15031298, 'D', 'attach_draw: att->seg7Id (lhu 0x1A)'],
    [0x1503d2ac, 'F', 'model_loadTextures: gModelTextures[id][i].id'],
    [0x1507d58c, 'K', '0xD32'],
    [0x15090380, 'D', 'hud_drawBubbles: D_80091840.addr'],
    [0x15091084, 'D', 'hud_drawWaterSurface: gHudWaterStage.tex[0]'],
    [0x150910b8, 'D', 'hud_drawWaterSurface: gHudWaterStage.tex[1]'],
    [0x150910ec, 'D', 'hud_drawWaterSurface: gHudWaterStage.tex[2]'],
    [0x15091120, 'D', 'hud_drawWaterSurface: gHudWaterStage.tex[3]'],
    [0x150911b4, 'K', 'hud_loadIconSheet: 0xD39 + sheet (its three callers pass 0, 0 and 1)'],
    [0x1509182c, 'K', 'hud_drawMultiplayerHud: 0xD37 (kept in $s1)'],
    [0x15092644, 'K', 'hud_drawMultiplayerHud: 0xD36'],
    [0x15092c68, 'K', 'hud_drawMultiplayerHud: 0xD15 or 0xD14 (gMatchFlags & 0x40)'],
    [0x15093480, 'K', 'hud_drawClock: 0x11D5 + value % 10'],
    [0x15093718, 'K', 'hud_drawRadar: 0xD16'],
    [0x15094c0c, 'D', 'sprite_loadTexture: tex->addr'],
    [0x150c3eec, 'K', 'prop_rampTextureScroll: 0x2C4 or 0x1BF'],
    [0x150c7344, 'D', 'effect_bindBounceRecordFrames: gBounceRecordFrameTables[a][b]'],
    [0x150c7b3c, 'D', 'effect_drawRingEffect: *gEffectTextures[67].addr'],
    [0x150d5b10, 'D', 'effect_bindAnimatedTextures: gTexAnimFrameTables[a][b]'],
    [0x150dca6c, 'D', 'effect_updateTumblingProp: gTumblingPropTexIds[a][0..1]'],
    [0x150de03c, 'D', 'effect_bindMaterialTextures: D_80090324[8], D_80090324[9 + gLevelTexFrame]'],
    [0x150fcf4c, 'D', 'effect_bindFlagLightTextures: D_80090324[frame % 3]'],
    [0x150fcfb0, 'D', 'effect_bindFlagLightTextures: D_80090324[(frame + 1) % 3]'],
    [0x150fcffc, 'D', 'effect_bindFlagLightTextures: D_80090324[state + 3]'],
    [0x15112794, 'D', 'texture_findTexVerts: its tex argument (D_800917B8)'],
    [0x15113744, 'F', 'texture_resolveDl: a segment-0 G_SETTIMG of its display list'],
    [0x151149e8, 'D', 'shadow_drawBlob: gBlobShadowTextures[shadow->texture]'],
    [0x15117a38, 'C', 'env_drawSkyFace: colIdx * nRows + firstTex + rowIdx, or 0x169E + colIdx * 3 + rowIdx - 10'],
    [0x15120c2c, 'D', 'prop_animateTexture: anim->frames[tick / ticksPerFrame]'],
    [0x15138acc, 'D', 'particle_bindSegmentTexture: *gEffectTextures[index].addr'],
    [0x15184aac, 'D', 'screen_drawIris: D_80090298[1]'],
    [0x15184ba8, 'D', 'screen_drawIris: D_80090298[2]'],
    [0x15184c84, 'D', 'screen_drawIris: D_80090298[3 + frame]'],
    [0x15185cb0, 'D', 'screen_drawLetterbox: gBarTopEdgeTexId'],
    [0x15185f48, 'D', 'screen_drawLetterbox: gBarBottomEdgeTexId'],
    [0x151d5428, 'K', 'screen_drawOverlay: 0xA6A'],
    [0x151eaae0, 'K', 'hud_drawTeamScores: 0xD37'],
    [0x151eaeec, 'K', 'hud_drawTeamScores: 0xD3A or 0xD39'],
    [0x151eb1bc, 'K', 'hud_drawTeamScores: 0xD34 or 0xD33'],
    [0x151eb4c8, 'K', 'hud_drawScorePips: 0xD37'],
    [0x151eb86c, 'K', 'hud_drawScorePips: 0xD39 + 1'],
    [0x151ebb74, 'K', 'hud_drawTeamTotals: 0xD33, 0xD34 or 0xD35'],
    [0x151ebf84, 'K', 'hud_drawResultsTable: 0x860'],
    [0x151ec26c, 'K', 'hud_drawResultsTable: 0x8A1'],
    [0x151ec470, 'K', 'hud_drawResultsTable: 0x8A2 (spilled to 0x68($sp))'],
    [0x151ec628, 'K', 'hud_drawResultsTable: 0x860 (spilled to 0x7C($sp))'],
    [0x151ecc58, 'D', 'hud_drawNumber: gHudDigitTextures[digit]'],
    [0x151eeed0, 'C', 'hud_drawSprite: sprite->texId + frame, then one more id per tile'],
    [0x151ef764, 'K', 'hud_drawModel: 0x51D or 0x51E'],
    [0x151f04f0, 'K', 'hud_drawImagePanel: 0x818'],
    [0x151f065c, 'K', 'hud_drawImagePanel: 0x8A1'],
  ],
  resolveDlSites: [
    [0x15003404, 'F', 'level_loadModels: gLevelDisplayLists[i]'],
    [0x150041d8, 'F', 'level_spawnObjects: obj->displayList'],
    [0x1502fac8, 'F', 'attach_loadModel: each display list of the model'],
    [0x1503c870, 'F', 'model_load: gModelDlParts[id][i]'],
    [0x1503d1e4, 'F', 'model_loadForActor: gModelDlParts[id][i]'],
    [0x151382bc, 'F', 'particle_loadModel: *node->resource'],
    [0x15140278, 'F', 'effect_newDynModel: obj->displayList'],
    [0x151875b0, 'F', 'swarm_loadModel: res->secondDisplayList'],
    [0x1519019c, 'F', 'attach_loadModelDl: ret->dlists'],
    [0x151ef924, 'F', 'hud_initCodeEntry: gCodeEntryKeys[j].dl'],
  ],
  constants: [
    k(0x1507d580, 0xd32, 'actor_drawEliminatedSquare (US &D_D0F)'),
    k(0x150911a4, 0xd39, 'hud_loadIconSheet (US &D_D16 + sheet)', [0, 1]),
    k(0x1509178c, 0xd37, 'hud_drawMultiplayerHud (US &D_D14)'),
    k(0x15092630, 0xd36, 'hud_drawMultiplayerHud (US &D_D13)'),
    k(0x15092c5c, 0xd15, 'hud_drawMultiplayerHud (US &D_CF2)'),
    k(0x15092c64, 0xd14, 'hud_drawMultiplayerHud (US &D_CF1)'),
    // value % 10 keeps the sign of value. The US proof that gHudClockTime is never negative (census.ts CLOCK_NOT_NEGATIVE)
    // reads the US and EU scripts and code; it is not made for the prototypes, so -9 to 9 stays here.
    k(0x15093428, 0x11d5, 'hud_drawClock (US &D_11AD + value % 10)', [-9, 9]),
    k(0x150936a0, 0xd16, 'hud_drawRadar (US &D_CF3)'),
    k(0x150c3c40, 0x2c4, 'prop_rampTextureScroll (US &D_2C1)'),
    k(0x150c3c4c, 0x1bf, 'prop_rampTextureScroll (US &D_1C0)'),
    k(0x15117a28, 0x169e, 'env_drawSkyFace (US &D_1673[colIdx * 3 + rowIdx - 10], rows 4-6 of columns 2-3)', [0, 5]),
    k(0x151d541c, 0xa6a, 'screen_drawOverlay (US D_A48)'),
    k(0x151eaacc, 0xd37, 'hud_drawTeamScores'),
    k(0x151eaed4, 0xd3a, 'hud_drawTeamScores'),
    k(0x151eaee4, 0xd39, 'hud_drawTeamScores'),
    k(0x151eb198, 0xd34, 'hud_drawTeamScores'),
    k(0x151eb1ac, 0xd33, 'hud_drawTeamScores'),
    k(0x151eb4bc, 0xd37, 'hud_drawScorePips'),
    k(0x151eb85c, 0xd39, 'hud_drawScorePips (the code adds 1)', [1, 1]),
    k(0x151ebb1c, 0xd33, 'hud_drawTeamTotals'),
    k(0x151ebb40, 0xd34, 'hud_drawTeamTotals'),
    k(0x151ebb58, 0xd35, 'hud_drawTeamTotals'),
    k(0x151ebf78, 0x860, 'hud_drawResultsTable (US &D_843)'),
    k(0x151ec260, 0x8a1, 'hud_drawResultsTable (US &D_887)'),
    k(0x151ec2f4, 0x8a2, 'hud_drawResultsTable (US &D_888)'),
    k(0x151ec4f0, 0x860, 'hud_drawResultsTable (US &D_843)'),
    h(0x151ecf8c, 0x8ab, 3, 'hud_drawSinglePlayerHud: gHudSprite.texId, drawn 3x1 twice (US &D_891)'),
    h(0x151ed380, 0x813, 1, 'hud_drawSinglePlayerHud: gHudSprite.texId, 1x1 (US &D_7F6)'),
    h(0x151eda08, 0x8b6, 1, 'func_151EBB50: gHudSprite.texId, 1x1 (US &D_89C)'),
    h(0x151ee1b4, 0x8a6, 3, 'hud_drawModeMenuOverlay: gHudSprite.texId, 3x1 (US &D_88C)'),
    h(0x151ee710, 0x8b8, 1, 'hud_drawModeMenuOverlay: gHudSprite.texId, 1x1 with frames 0 and 1 (US &D_89C + 2)', [0, 1]),
    h(0x151ee80c, 0x895, 1, 'hud_drawModeMenuOverlay: gHudSprite.texId, 1x1 (US &D_87B)'),
    k(0x151ef754, 0x51d, 'hud_drawModel (US &D_507)'),
    k(0x151ef75c, 0x51e, 'hud_drawModel (US &D_508)'),
    k(0x151f04e4, 0x818, 'hud_drawImagePanel (US &D_7FB)'),
    k(0x151f0650, 0x8a1, 'hud_drawImagePanel (US &D_887)'),
  ],
  hudDrawSprite: 0x151eed20,
  hudSites: [
    [0x15043ec8, 'gHudSprite', 'gHudIcons[icon - 1]: width x height'],
    [0x15043fdc, 'gHudSprite', 'gHudIcons[icon]: width x height'],
    [0x151ed0c0, 'gHudSprite', '3x1'],
    [0x151ed3c0, 'gHudSprite', '1x1'],
    [0x151ed41c, 'gHudSprite', '3x1'],
    [0x151ed7ac, 'D_800917F8', '5x6'],
    [0x151ed800, 'D_800917EC', '2x1'],
    [0x151eda38, 'gHudSprite', '1x1'],
    [0x151edbb0, 'D_800917F8', '5x6'],
    [0x151edc00, 'D_80091804', '5x2'],
    [0x151edc70, 'D_80091810', '5x2'],
    [0x151edeb4, 'gHudSprite', '3x1'],
    [0x151ee168, 'gHudSprite', '2x2, 2x1 or 3x1'],
    [0x151ee20c, 'gHudSprite', '3x1'],
    [0x151ee3f4, 'gHudSprite', '2x1'],
    [0x151ee4d0, 'gHudSprite', '2x1'],
    [0x151ee760, 'gHudSprite', '1x1'],
    [0x151ee7d0, 'gHudSprite', '1x1'],
    [0x151ee864, 'gHudSprite', '1x1'],
    [0x151eea1c, 'D_8009181C', '8x3'],
    [0x151eeab0, 'D_80091828', '8x3'],
    [0x151f0860, 'gHudImagePanelSprite', '1x2'],
  ],
  gHudSprite: 0x80069050,
  gHudSpriteRefs: 12,
  menuImages: 'us',
  menuTableRefs: [
    ['pv+0x20', 0x151ede94, 'hud_drawMenuOverlay: lb 0x2C (displayedStop) * 4'],
    ['pv+0x3c', 0x151ee0d4, 'hud_drawModeMenuOverlay: lb of the page byte (D_800900F8) * 4'],
    ['pv+0x60', 0x151ee344, 'hud_drawModeMenuOverlay: the loop counter j ($s1) * 4'],
  ],
  gHudIcons: 0x8005e070,
  pulseIcon: 0x8005e138,
  unitHudSprites: [
    [0x8006a7dc, 2 * 1],
    [0x8006a7e8, 5 * 6],
    [0x8006a7f4, 5 * 2],
    [0x8006a800, 5 * 2],
    [0x8006a80c, 8 * 3],
    [0x8006a818, 8 * 3],
  ],
  imagePanel: true,
  // The unit has the US layout 0x27010 lower.
  spriteDescs: SPRITE2D_SITES.map((s): [number, number] => [s.desc, s.desc - 0x27010]),
  gSkyTextureSets: 0x800623bc,
  skySets: 7,
  skyPreload: {
    at: 0x15000be0,
    count: 360,
    live: false,
    why:
      'guarded by gExpansionPak (0x80017EE0). Its three writes are in one init function (0x100038F0): it stores 1 when osMemSize is 8 MB, else 0, ' +
      'then stores 0 again when the value is not 0, and returns. The seven other references (five in the game code, one in init, one in the debugger) are loads',
  },
  gExpansionPak: 0x80017ee0,
  gExpansionPakWriter: 0x100038f0,
};

// ---- ECTS (August 2000) ---------------------------------------------------------------------------------
// The ECTS build supports the Expansion Pak, so its sky preload runs. It has no gLevelAssetLists, no
// hud_drawImagePanel draw and no sky replacement tiles; it has one animated HUD image that US lacks (0x848 + 0..7).
const ECTS: ProtoCensus = {
  numTextures: 0x20ed,
  getAddress: 0x150ff4d4,
  resolveDl: 0x150ff250,
  getRomAddress: 0x150ff750,
  getAddressSites: [
    [0x150004b0, 'C', 'collision_initMapBackground: gSkyTextureSets[sky][0] + i, i < 300, inside `if (gExpansionPak)` (runs with an Expansion Pak)'],
    [0x1502de70, 'D', 'attach_draw: att->seg6Id (lhu 0x18)'],
    [0x1502dea4, 'D', 'attach_draw: att->seg7Id (lhu 0x1A)'],
    [0x150397a0, 'F', 'model_loadTextures: gModelTextures[id][i].id'],
    [0x1503ecfc, 'D', 'the .data word at 0x80077674'],
    [0x1503ed14, 'D', 'the .data word at 0x80077678'],
    [0x15078db4, 'K', '0xCB8'],
    [0x1508d724, 'D', 'hud_drawWaterSurface: gHudWaterStage.tex[0]'],
    [0x1508d758, 'D', 'hud_drawWaterSurface: gHudWaterStage.tex[1]'],
    [0x1508d78c, 'D', 'hud_drawWaterSurface: gHudWaterStage.tex[2]'],
    [0x1508d7c0, 'D', 'hud_drawWaterSurface: gHudWaterStage.tex[3]'],
    [0x1508d854, 'K', 'hud_loadIconSheet: 0xCBD + sheet (its three callers pass 0, 0 and 1)'],
    [0x1508de68, 'K', 'hud_drawMultiplayerHud: 0xCBB (kept in $s0)'],
    [0x1508ec38, 'K', 'hud_drawMultiplayerHud: 0xCBF'],
    [0x1508f230, 'K', 'hud_drawMultiplayerHud: 0xC9A or 0xC99 (gMatchFlags & 0x40)'],
    [0x1508f950, 'K', 'the radar draw inside hud_drawMultiplayerHud: 0xC9B'],
    [0x150905b4, 'K', 'hud_drawClock: 0x116A + value % 10'],
    [0x15090ffc, 'D', 'sprite_loadTexture: tex->addr'],
    [0x150bbbc8, 'K', 'prop_rampTextureScroll: 0x282 or 0x18B'],
    [0x150bdcc4, 'D', 'the .data table at 0x8007762C, indexed by gLevelTexFrame'],
    [0x150bed3c, 'D', 'effect_bindBounceRecordFrames: gBounceRecordFrameTables[a][b]'],
    [0x150bf53c, 'D', 'effect_drawRingEffect: *gEffectTextures[67].addr'],
    [0x150d2064, 'D', 'effect_updateTumblingProp: gTumblingPropTexIds[a][0..1]'],
    [0x150d30a0, 'D', 'effect_bindMaterialTextures: D_80090324[8], D_80090324[9 + gLevelTexFrame]'],
    [0x150e9f5c, 'D', 'effect_bindFlagLightTextures: D_80090324[frame % 3]'],
    [0x150e9fc0, 'D', 'effect_bindFlagLightTextures: D_80090324[(frame + 1) % 3]'],
    [0x150ea00c, 'D', 'effect_bindFlagLightTextures: D_80090324[state + 3]'],
    [0x150fe384, 'D', 'texture_findTexVerts: its tex argument'],
    [0x150ff338, 'F', 'texture_resolveDl: a segment-0 G_SETTIMG of its display list'],
    [0x151003e8, 'D', 'shadow_drawBlob: gBlobShadowTextures[shadow->texture]'],
    [0x1510351c, 'C', 'env_drawSkyFace: colIdx * nRows + firstTex + rowIdx'],
    [0x1510c4d4, 'D', 'prop_animateTexture: anim->frames[tick / ticksPerFrame]'],
    [0x1516f94c, 'D', 'screen_drawIris: D_80090298[1]'],
    [0x1516fa48, 'D', 'screen_drawIris: D_80090298[2]'],
    [0x1516fb24, 'D', 'screen_drawIris: D_80090298[3 + frame]'],
    [0x15170b10, 'D', 'screen_drawLetterbox: gBarTopEdgeTexId'],
    [0x15170da8, 'D', 'screen_drawLetterbox: gBarBottomEdgeTexId'],
    [0x151bbea8, 'K', 'screen_drawOverlay: 0xA07'],
    [0x151cd598, 'K', '0x848 + ((gTotalTicks >> 2) & 7): an ECTS HUD image of 8 frames'],
    [0x151cded0, 'K', 'hud_drawTeamScores: 0xCBB'],
    [0x151ce2a0, 'K', 'hud_drawTeamScores: 0xCBD'],
    [0x151ce4e0, 'K', 'hud_drawTeamScores: 0xCB9'],
    [0x151ce780, 'K', 'hud_drawScorePips: 0xCBB'],
    [0x151ceb08, 'K', 'hud_drawScorePips: 0xCBD + 1'],
    [0x151cedd8, 'K', 'hud_drawTeamTotals: 0xCB9 or 0xCBA'],
    [0x151cf234, 'K', 'the results table: 0xCC0'],
    [0x151cf598, 'K', 'the results table: 0xCBC (kept in $s7)'],
    [0x151cfaf4, 'D', 'hud_drawNumber: gHudDigitTextures[digit]'],
    [0x151d155c, 'C', 'hud_drawSprite: sprite->texId + frame, then one more id per tile'],
    [0x151d1d60, 'K', 'hud_drawModel: 0x4DD or 0x4DE'],
  ],
  resolveDlSites: [
    [0x15002c1c, 'F', 'level_loadModels: gLevelDisplayLists[i]'],
    [0x15003904, 'F', 'level_spawnObjects: obj->displayList'],
    [0x1502c6f0, 'F', 'attach_loadModel: each display list of the model'],
    [0x15038ea8, 'F', 'model_load: a display-list part of the model'],
    [0x150396fc, 'F', 'model_loadForActor: a display-list part of the model'],
    [0x15122850, 'F', 'particle_loadModel: *node->resource'],
    [0x1512acd8, 'F', 'effect_newDynModel: obj->displayList'],
    [0x15172410, 'F', 'swarm_loadModel: res->secondDisplayList'],
    [0x1517ad8c, 'F', 'attach_loadModelDl: ret->dlists'],
    [0x151d1f14, 'F', 'hud_initCodeEntry: gCodeEntryKeys[j].dl'],
  ],
  constants: [
    k(0x15078da8, 0xcb8, 'actor_drawEliminatedSquare (US &D_D0F)'),
    k(0x1508d844, 0xcbd, 'hud_loadIconSheet (US &D_D16 + sheet)', [0, 1]),
    k(0x1508ddcc, 0xcbb, 'hud_drawMultiplayerHud (US &D_D14)'),
    k(0x1508ec24, 0xcbf, 'hud_drawMultiplayerHud (US &D_D13)'),
    k(0x1508f224, 0xc9a, 'hud_drawMultiplayerHud (US &D_CF2)'),
    k(0x1508f22c, 0xc99, 'hud_drawMultiplayerHud (US &D_CF1)'),
    k(0x1508f92c, 0xc9b, 'the radar draw (US &D_CF3)'),
    k(0x1509055c, 0x116a, 'hud_drawClock (US &D_11AD + value % 10)', [-9, 9]),
    k(0x150bb91c, 0x282, 'prop_rampTextureScroll (US &D_2C1)'),
    k(0x150bb928, 0x18b, 'prop_rampTextureScroll (US &D_1C0)'),
    k(0x151bbe9c, 0xa07, 'screen_drawOverlay (US D_A48)'),
    k(0x151cd57c, 0x848, 'an ECTS HUD image: + ((gTotalTicks >> 2) & 7)', [0, 7]),
    k(0x151cdebc, 0xcbb, 'hud_drawTeamScores'),
    k(0x151ce27c, 0xcbd, 'hud_drawTeamScores'),
    k(0x151ce4d0, 0xcb9, 'hud_drawTeamScores'),
    k(0x151ce774, 0xcbb, 'hud_drawScorePips'),
    k(0x151ceaec, 0xcbd, 'hud_drawScorePips (the code adds 1)', [1, 1]),
    k(0x151ceda8, 0xcb9, 'hud_drawTeamTotals'),
    k(0x151cedc4, 0xcba, 'hud_drawTeamTotals'),
    k(0x151cf20c, 0xcc0, 'the results table'),
    k(0x151cf438, 0xcbc, 'the results table'),
    h(0x151cfd88, 0x83d, 3, 'hud_drawSinglePlayerHud: gHudSprite.texId, drawn 3x1 twice'),
    h(0x151d0074, 0x7f0, 1, 'hud_drawSinglePlayerHud: gHudSprite.texId, 1x1'),
    // drawn with the column count of the page ($s4); 4 tiles bound every grid of this function
    h(0x151d08a0, 0x838, 4, 'hud_drawModeMenuOverlay: gHudSprite.texId, one row of at most 4 columns'),
    h(0x151d0de0, 0x850, 1, 'hud_drawModeMenuOverlay: gHudSprite.texId, 1x1 with frames 0 and 1', [0, 1]),
    h(0x151d0ed8, 0x82d, 1, 'hud_drawModeMenuOverlay: gHudSprite.texId, 1x1'),
    k(0x151d1d50, 0x4dd, 'hud_drawModel (US &D_507)'),
    k(0x151d1d58, 0x4de, 'hud_drawModel (US &D_508)'),
  ],
  hudDrawSprite: 0x151d1370,
  hudSites: [
    [0x1503f818, 'gHudSprite', 'gHudIcons[icon - 1]: width x height'],
    [0x1503f94c, 'gHudSprite', 'gHudIcons[icon]: width x height'],
    [0x151cfe2c, 'gHudSprite', '3x1'],
    [0x151d00b0, 'gHudSprite', '1x1'],
    [0x151d0108, 'gHudSprite', '3x1'],
    [0x151d02c4, 'D_800917F8', '5x6'],
    [0x151d0314, 'D_80091804', '5x2'],
    [0x151d0384, 'D_80091810', '5x2'],
    [0x151d0600, 'gHudSprite', '3x1'],
    [0x151d0854, 'gHudSprite', '2x2 or one row'],
    [0x151d08f8, 'gHudSprite', 'one row'],
    [0x151d0ae4, 'gHudSprite', '2x1'],
    [0x151d0bc0, 'gHudSprite', '2x1'],
    [0x151d0e30, 'gHudSprite', '1x1'],
    [0x151d0ea0, 'gHudSprite', '1x1'],
    [0x151d0f30, 'gHudSprite', '1x1'],
    [0x151d106c, 'D_8009181C', '8x3'],
    [0x151d1100, 'D_80091828', '8x3'],
  ],
  gHudSprite: 0x800773f8,
  gHudSpriteRefs: 12,
  // gMenuStopImages (0x80077448, indexed by the stop and a second byte), the page images (0x80077470) and the
  // pair images (0x80077498), up to the display list that follows them.
  menuImages: [0x80077448, 0x800774b0],
  menuTableRefs: [
    [0x80077448, 0x151d05bc, 'hud_drawMenuOverlay: (lb 0x2C (displayedStop) + lb 0x8007728C) * 4, when displayedStop >= 3'],
    [0x80077448, 0x151d05d8, 'hud_drawMenuOverlay: lb 0x2C (displayedStop) * 4, when displayedStop < 3'],
    [0x80077470, 0x151d07cc, 'hud_drawModeMenuOverlay: lb 0x80077490 (the page byte) * 4'],
    [0x80077498, 0x151d0a34, 'hud_drawModeMenuOverlay: the loop counter j ($s1) * 4'],
  ],
  gHudIcons: 0x8006bbb0,
  pulseIcon: 0x8006bc78,
  unitHudSprites: [
    [0x80078d28, 5 * 6],
    [0x80078d34, 5 * 2],
    [0x80078d40, 5 * 2],
    [0x80078d4c, 8 * 3],
    [0x80078d58, 8 * 3],
  ],
  imagePanel: false,
  // The addresses the ECTS copies of the site functions build (the unit is laid out differently here).
  spriteDescs: [
    [0x800917ec, 0x80078d1c],
    [0x800917f8, 0x80078d28],
    [0x80091930, 0x80078e6c],
    [0x8009193c, 0x80078e78],
    [0x80091948, 0x80078e84],
    [0x800918dc, 0x80078e18],
    [0x800918e8, 0x80078e24],
    [0x800918f4, 0x80078e30],
    [0x8009190c, 0x80078e48],
    [0x80091918, 0x80078e54],
    [0x80091924, 0x80078e60],
  ],
  gSkyTextureSets: 0x8006fd54,
  skySets: 9,
  skyPreload: {
    at: 0x150004b0,
    count: 300,
    live: true,
    why: 'guarded by gExpansionPak (0x80013ED0), which the init function at 0x100036B0 sets to 1 when osMemSize is 8 MB',
  },
  gExpansionPak: 0x80013ed0,
  gExpansionPakWriter: 0x100036b0,
};

export const PROTO_CENSUS: Record<ProtoId, ProtoCensus> = { debug: DEBUG, ects: ECTS };

export const protoCensusOf = (version: string): ProtoCensus | undefined => (version === 'debug' || version === 'ects' ? PROTO_CENSUS[version] : undefined);

/**
 * Whether this version's code draws the bank 1D images (hud_drawImagePanel): US, EU and debug do, ECTS has no such
 * draw. Where it does not, bank 1D names no use: no reading comes from it.
 */
export const drawsImagePanel = (version: string): boolean => protoCensusOf(version)?.imagePanel ?? true;

const hex = (n: number) => `0x${n.toString(16).toUpperCase().padStart(4, '0')}`;

/** The largest gHudIcons index text_drawQueue can use: node->icon is a u8, and the index is icon - 1. */
export const ICON_INDEX_MAX = 254;

/**
 * The menu table indices the reachable set counts, in words from each table base: a sum of up to two signed bytes
 * (-256..254), an unsigned byte (0..255) or a small loop counter. The prototype code does not bound them further.
 */
export const MENU_INDEX_RANGE: [number, number] = [-256, 255];

/** The VRAM bases of the three menu image tables (ProtoCensus.menuTableRefs). */
export function menuTableBases(p: ProtoCensus, d: Uint8Array, dataVram: number): number[] {
  const pv = findPlaceValues(d);
  const out: number[] = [];
  for (const [b] of p.menuTableRefs) {
    const at = typeof b === 'number' ? b : pv === undefined ? undefined : dataVram + pv + parseInt(b.slice(3), 16);
    if (at !== undefined && !out.includes(at)) out.push(at);
  }
  return out;
}

/** The number of entries of a menu table: up to the next table base, at most 8 (US: 6, 8 and 5). */
function menuTableLength(p: ProtoCensus, d: Uint8Array, dataVram: number, base: number): number {
  const next = menuTableBases(p, d, dataVram).filter((b) => b > base).sort((a, b) => a - b)[0];
  return Math.min(8, next === undefined ? 8 : (next - base) / 4);
}

/** Every 4-aligned word pair that would be a segment-0 G_SETTIMG (census.ts settimgSuperset, kept local: census.ts imports this file). */
function settimgWords(b: Uint8Array, out: (id: number) => void): void {
  for (let o = 0; o + 8 <= b.length; o += 4) if (b[o] === 0xfd && b[o + 4] === 0) out(u32(b, o + 4) & 0x3fffff);
}

/** The data regions whose words can be ids: the game .data, the init data and the debugger segment. */
export function protoDataRegions(ctx: EvidenceCtx): { name: string; bytes: Uint8Array }[] {
  const out: { name: string; bytes: Uint8Array }[] = [];
  if (ctx.ex.game.data) out.push({ name: 'game .data', bytes: ctx.ex.game.data });
  for (const id of ['fixed/init_data', 'fixed/debugger']) {
    const a = ctx.ex.asset(id);
    if (!a) continue;
    try {
      out.push({ name: id, bytes: ctx.ex.unpacked(a) });
    } catch {
      // not unpackable: the test checks that both regions are read
    }
  }
  return out;
}

/** protoReachableIds, computed once per ROM. */
export const protoReachableIdsOnce = (ctx: EvidenceCtx): Map<number, Set<string>> | undefined =>
  ctx.ex.memo('texture-census:proto-reach', () => protoReachableIds(ctx));

/**
 * Every id a call of texture_getAddress can get in a prototype, with the sources that give it. Undefined for a
 * version with no table here, or when the .data it must read is missing. `iconIndexMax` is the largest gHudIcons
 * index counted (default: every index a u8 reaches); the test passes the table's last index to check the
 * enumeration against the index without the records past the table.
 */
export function protoReachableIds(ctx: EvidenceCtx, iconIndexMax = ICON_INDEX_MAX): Map<number, Set<string>> | undefined {
  const { ex } = ctx;
  const p = protoCensusOf(ex.version.id);
  const d = ex.game.data;
  const dataVram = ex.game.dataVram;
  if (!p || !d || dataVram === undefined) return undefined;
  const out = new Map<number, Set<string>>();
  const add = (id: number, why: string) => {
    // texture_getAddress loads nothing for an index at or above numTextures
    if (id < 0 || id >= p.numTextures) return;
    (out.get(id) ?? out.set(id, new Set()).get(id)!).add(why);
  };
  const word = (vram: number): number | undefined => {
    const o = vram - dataVram;
    return o >= 0 && o + 4 <= d.length ? u32(d, o) : undefined;
  };

  // D: every 4-aligned word of the data regions. F: the G_SETTIMG words of the same regions (a static Gfx list).
  for (const r of protoDataRegions(ctx)) {
    for (let o = 0; o + 4 <= r.bytes.length; o += 4) add(u32(r.bytes, o), `data: a word of ${r.name}`);
    settimgWords(r.bytes, (id) => add(id, `dl: a G_SETTIMG in ${r.name}`));
  }

  // F: every file of every bank, read as texture_resolveDl would read a display list that starts anywhere in it.
  for (const a of ex.assets.values()) {
    if (!a.path) continue;
    let b: Uint8Array;
    try {
      b = ex.unpacked(a);
    } catch {
      continue;
    }
    settimgWords(b, (id) => add(id, `dl: a G_SETTIMG in ${a.id}`));
    // src: modelload.c:model_loadTextures - gModelTextures[id] = hdr->textures, ObjTexture {addr, id, width, height}
    if (a.bank === 0x01) {
      try {
        const t = readSections(b, 0, 7)[3];
        for (let i = 0; i + 12 <= t.size; i += 12) add(u32(b, t.offset + i + 4), `model-textures: ${a.id} ObjTexture ${i / 12}`);
      } catch {
        // not a model
      }
    }
    // src: hudoverlay.c:hud_drawImagePanel - a u16 id of bank 1D, drawn 1 x 2 (census.ts). ECTS has no such draw.
    if (a.bank === 0x1d) for (let i = 0; i + 1 < b.length; i += 2) for (let t = 0; t < 2; t++) if (u16(b, i)) add(u16(b, i) + t, `bank1d: bank 1D entry ${i / 2}`);
  }

  // K: the link-time constants, with the offsets their code adds. A gHudSprite id: + frame, then one id per tile.
  for (const c of p.constants) {
    if (c.hud) {
      for (const f of c.hud.frames) for (let t = 0; t < c.hud.tiles; t++) add(c.id + f + t, `hud-sprite: ${c.why} @${hex(c.at)}`);
      continue;
    }
    const [lo, hi] = c.span ?? [0, 0];
    for (let n = lo; n <= hi; n++) add(c.id + n, `const: ${c.why} @${hex(c.at)}`);
  }

  // C: hud_drawSprite. src: hudoverlay.c:hud_drawSprite - texId + frame, then at most one more id per tile.
  // The gHudSprite initializer is listed with the largest grid of a gHudSprite draw (2 x 2), as on US.
  const init = word(p.gHudSprite);
  if (init !== undefined) for (let t = 0; t < 4; t++) add(init + t, 'hud-sprite: the gHudSprite initializer, 2x2');
  for (const [vram, tiles] of p.unitHudSprites) {
    const id = word(vram);
    if (id !== undefined) for (let t = 0; t < tiles; t++) add(id + t, `hud-sprite: HudSprite @${hex(vram)}, ${tiles} tiles`);
  }
  // src: hudoverlay.c:hud_drawMenuOverlay, hud_drawModeMenuOverlay - gHudSprite.texId = table[index] (or + 2), drawn
  // 2x2, 3x1 or 2x1: at most the word + 5. The prototypes' copies of the two functions are not the US code (debug
  // 148/152 and 658/661 instructions match, ECTS 78/152 and 328/661), and the index is not bounded from their code:
  // it is a signed byte (`lb` of displayedStop, of the page byte; ECTS adds a second signed byte to the stop) or a
  // loop counter (menuTableRefs, checked by the test). So every word an index of -256..255 reaches from each table
  // base counts, as long as it lies in .data (MENU_INDEX_RANGE; an index that leaves .data is not covered).
  for (const base of menuTableBases(p, d, dataVram))
    for (let k = MENU_INDEX_RANGE[0]; k <= MENU_INDEX_RANGE[1]; k++) {
      const id = word(base + k * 4);
      if (id === undefined) continue;
      const what = k >= 0 && k < menuTableLength(p, d, dataVram, base) ? `${hex(base)}[${k}]` : `${hex(base)}[${k}] (outside the table: an index the code does not bound)`;
      for (let t = 0; t < 6; t++) add(id + t, `hud-sprite: menu image table ${what}, the word or the word + 2, at most 4 tiles`);
    }
  if (p.menuImages !== 'us')
    for (let vram = p.menuImages[0]; vram < p.menuImages[1]; vram += 4) {
      const id = word(vram);
      // the word, or the word + 2, drawn 2x2, 3x1 or 2x1: at most the word + 5
      if (id) for (let t = 0; t < 6; t++) add(id + t, `hud-sprite: menu image table @${hex(vram)}, the word or the word + 2, at most 4 tiles`);
    }
  // src: textqueue.c:text_drawQueue - gHudIcons[icon - 1].image as width x height tiles (flags & 1: the record
  // before it too, with its own grid); one record adds a pulse of 0..5. node->icon is a u8 (`lbu 0x9` in both
  // prototypes), set by text_parseFormat from the argument after a '#' of the format. On US the census bounds those
  // arguments from the C (census.ts hudSpriteCalls). In the prototypes they are not bounded yet: several come from
  // state that other code writes (the roster, the mode and option tables), and ECTS has 51 records where US has 92.
  // So every record a u8 can index counts, records 0 to 254, and record -1 when record 0 has flag 1. That costs
  // most of the proofs (debug 820, ECTS 547 ids): docs/formats/open-questions.md (T6) says what would bound the index.
  const icons = findHudIcons(d, (id) => ctx.sizes.has(id));
  if (icons) {
    const first = d[icons.at + 3] & 1 ? -1 : 0;
    for (let i = first; i <= iconIndexMax; i++) {
      const o = icons.at + i * 8;
      if (o < 0 || o + 8 > d.length) continue;
      const pulse = dataVram + o === p.pulseIcon ? 5 : 0;
      const what = i < icons.count ? `gHudIcons[${i}]` : `gHudIcons[${i}] (past the ${icons.count} records: an icon index the code does not bound yet)`;
      // the id is an s32 (hud_drawSprite: texId = (s32)sprite->texId + frame): a negative word can reach ids >= 0
      for (let n = 0; n <= pulse; n++) for (let t = 0; t < d[o] * d[o + 1]; t++) add((u32(d, o + 4) | 0) + n + t, `hud-sprite: ${what}, ${d[o]}x${d[o + 1]}`);
    }
  }

  // C: sprite_drawImage. src: spritedraw.c:sprite_drawImage - desc->addr + frame * cols * rows + column * rows + row
  // (sprite2dtex.ts). The sites that create the sprites are the same code as US, so the image sizes are the US ones.
  for (const s of SPRITE2D_SITES) {
    const at = p.spriteDescs.find(([us]) => us === s.desc)?.[1];
    const addr = at === undefined ? undefined : word(at);
    const w1 = at === undefined ? undefined : word(at + 4);
    const w2 = at === undefined ? undefined : word(at + 8);
    if (addr === undefined || w1 === undefined || w2 === undefined) continue;
    const b = s.border ? 2 : 0;
    const tileW = (w1 & 0xffff) - b, tileH = (w2 >>> 16) - b;
    if (tileW <= 0 || tileH <= 0) continue;
    const tiles = Math.ceil(s.width / tileW) * Math.ceil(s.height / tileH);
    for (const f of s.frames) for (let t = 0; t < tiles; t++) add(addr + f * tiles + t, `sprite2d: ${s.src} (${s.name})`);
  }

  // C: the sky. src: sky.c:env_drawSkyFace - texIndex = colIdx * nRows + firstTex + rowIdx; the faces are 360 x 360
  // in 60 x 30 tiles in every version (6 columns of 12 rows). The preload loads `count` ids from face 0 on.
  const sets = p.gSkyTextureSets - dataVram;
  for (let s = 0; s < p.skySets; s++) {
    const list = u32(d, sets + s * 4) - dataVram;
    if (list < 0 || list + 20 > d.length) continue;
    for (let f = 0; f < 5; f++) for (let t = 0; t < 72; t++) add(u32(d, list + f * 4) + t, `sky: gSkyTextureSets[${s}][${f}] + ${t}`);
    if (p.skyPreload.live) for (let t = 0; t < p.skyPreload.count; t++) add(u32(d, list) + t, `sky: the preload of collision_initMapBackground, gSkyTextureSets[${s}][0] + ${t}`);
  }
  return out;
}

/** The proof text of a never-loaded status of a prototype. */
export function protoNeverLoadedProof(p: ProtoCensus, id: number): string {
  const consts = new Set(p.constants.map((c) => c.id)).size;
  return (
    `no call of texture_getAddress can pass ${hex(id)} in this version: its ${p.getAddressSites.length} call sites and the ${p.resolveDlSites.length} of ` +
    'texture_resolveDl are every call (no other code region calls them and nothing holds their address; evidence/protocensus.ts), and the id is ' +
    `none of the ${consts} link-time constants of the code (with the offsets their code adds), no 4-aligned word of the game .data, the init data or ` +
    'the debugger segment, no segment-0 G_SETTIMG of any file of any bank, no ObjTexture of a bank 1 model, no bank 1D id, and not a tile of a ' +
    `hud_drawSprite call (with every gHudIcons record a u8 icon index reaches, 0 to ${ICON_INDEX_MAX}, and every word a menu table index of ` +
    `${MENU_INDEX_RANGE[0]} to ${MENU_INDEX_RANGE[1]} reaches in .data), a 2D sprite image or a sky face${p.skyPreload.live ? ' or of the sky preload, which runs in this version' : ' (the sky preload never runs: gExpansionPak always ends as 0)'}`
  );
}
