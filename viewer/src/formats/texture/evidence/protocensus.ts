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
//    K  a link-time constant (`AssetSym_0D0F`). The compiler builds such a symbol with `lui rX, 0` and a low half, and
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
// The icon index of text_drawQueue: every call of text_print and text_printAt is listed with its format (hashCalls,
// variableFormats), and most '#' arguments are constants inside the table. Some read state whose writers are not
// read yet (iconOpen), so the set still holds every gHudIcons record a u8 index reaches (protoIconIndexMax), not
// only the records of the table. Nor are the indices of the three HUD menu image tables bounded (signed bytes and
// a loop counter): the set holds the word + 0..5 of every word an index of MENU_INDEX_RANGE reaches from each table
// base in .data.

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
  /**
   * text_parseFormat, and its only two callers text_printAt and text_print. The icon of a queued node (`node->icon`,
   * the gHudIcons index + 1) is the argument word that a '#' of the format takes.
   */
  textParseFormat: number;
  textPrintAt: number;
  textPrint: number;
  /** Every call of the two in the game code: how many have a constant format without a '#'. */
  plainFormatCalls: number;
  /** Every '#' of a constant format (hashCalls) and every call whose format is not a constant (variableFormats). */
  hashCalls: ProtoHashCall[];
  variableFormats: ProtoVariableFormat[];
  /**
   * What is not shown yet about the icon index, from this ROM's code. While it is not empty the reachable set
   * counts every gHudIcons record a u8 index reaches (protoIconIndexMax).
   */
  iconOpen: string[];
}

/**
 * One '#' of a constant format: the call, the callee (`a`: text_printAt, the icon in 0x10($sp); `p`: text_print, the
 * icon in $a1), and the lowest and highest icon over every path (test/iconargs.ts printCalls). Both are undefined
 * while the argument is not bounded from this ROM's code; `what` then says what it reads.
 */
export type ProtoHashCall = [at: number, callee: 'a' | 'p', lo: number | undefined, hi: number | undefined, what: string];

/** One call whose format is not a constant: the call, the callee, the instruction that gives the format, and where. */
export type ProtoVariableFormat = [at: number, callee: 'a' | 'p', from: string, what: string];

const k = (at: number, id: number, why: string, span?: [number, number]): ProtoConstant => ({ at, id, why, span });
const h = (at: number, id: number, tiles: number, why: string, frames = [0]): ProtoConstant => ({ at, id, why, hud: { tiles, frames } });

// ---- debug (October 2000) -------------------------------------------------------------------------------
// Every caller is the counterpart of a US caller (the test lines each one up). The debug build has no call
// that US lacks, and lacks the ten menu preloads of hud_drawSinglePlayerHud and the AssetSym_085D draw.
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
    [0x15090380, 'D', 'hud_drawBubbles: gHudBubbleTexture.addr'],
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
    [0x15112794, 'D', 'texture_findTexVerts: its tex argument (gUvWobbleTexId)'],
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
    h(0x151eda08, 0x8b6, 1, 'hud_drawStartupScene: gHudSprite.texId, 1x1 (US &D_89C)'),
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
    [0x151edc00, 'gDemoScreenSprite', '5x2'],
    [0x151edc70, 'gDemoScreenPulseSprite', '5x2'],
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
    ['pv+0x3c', 0x151ee0d4, 'hud_drawModeMenuOverlay: lb of the page byte (gModeMenuShownPage) * 4'],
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
  textParseFormat: 0x1504365c,
  textPrintAt: 0x15043524,
  textPrint: 0x150435cc,
  plainFormatCalls: 60,
  // 52 '#' calls, all with the format "#" (one '#', the first argument word). 41 pass a constant or a comparison
  // plus a constant, at most 88 (the table has 92 records). Five read state that is bounded from its stores
  // (gPauseConfirm, the roster, the slot counter). Six read state whose writers are not read yet (iconOpen).
  hashCalls: [
    [0x151e05f4, 'a', 26, 26, 'save_updatePauseMenu'],
    [0x151e0630, 'a', 12, 13, 'save_updatePauseMenu'],
    [0x151e0674, 'p', 50, 50, 'save_updatePauseMenu'],
    [0x151e0690, 'p', 51, 51, 'save_updatePauseMenu'],
    [0x151e0708, 'p', 33, 34, 'save_updatePauseMenu'],
    [0x151e0750, 'p', 14, 15, 'save_updatePauseMenu'],
    [0x151e0800, 'a', 31, 32, 'save_updatePauseMenu: gPauseConfirm (0x80068D94) + 0x1F; its two stores are 0 and 1 - itself'],
    [0x151e082c, 'a', 29, 30, 'save_updatePauseMenu: 0x1E - gPauseConfirm'],
    [0x151e1678, 'a', 16, 16, 'save_updateSettingsAndCodesPage'],
    [0x151e1b98, 'a', undefined, undefined, 'save_updateListPage: gMenuListCategory (lb 0($s3)) + 0x42'],
    [0x151e21e4, 'a', 26, 26, 'save_updateSaveSlotPage'],
    [0x151e2220, 'p', 22, 23, 'save_updateSaveSlotPage'],
    [0x151e223c, 'a', 25, 25, 'save_updateSaveSlotPage'],
    [0x151e2250, 'a', 49, 49, 'save_updateSaveSlotPage'],
    [0x151e229c, 'p', 24, 25, 'save_updateSaveSlotPage'],
    [0x151e2360, 'a', 31, 32, 'save_updateSaveSlotPage'],
    [0x151e2390, 'a', 29, 30, 'save_updateSaveSlotPage'],
    [0x151e2654, 'a', 26, 26, 'save_updateModeSelectPage'],
    [0x151e2698, 'a', 27, 28, 'save_updateModeSelectPage'],
    [0x151e2878, 'p', undefined, undefined, 'save_updateModeSelectPage: the mode name (lh of the mode table 0x8008483C + 10 x (first + i)), or the name + 1'],
    [0x151e2a68, 'a', 26, 26, 'save_updateOptionsPage'],
    [0x151e2e70, 'a', 26, 26, 'save_updateJoinPage'],
    [0x151e3668, 'a', 26, 26, 'save_updateCpuPlayersPage'],
    [0x151e36e4, 'p', 1, 4, 'save_updateCpuPlayersPage: gRoster[i] (0x80068E40) + 1, behind a bltz on it; a roster byte is -2 to 3'],
    [0x151e36f4, 'p', 5, 5, 'save_updateCpuPlayersPage'],
    [0x151e3f30, 'p', 26, 26, 'save_updateTeamPage'],
    [0x151e3fbc, 'p', 9, 9, 'save_updateTeamPage'],
    [0x151e3fdc, 'p', 8, 8, 'save_updateTeamPage'],
    [0x151e3ffc, 'p', 10, 10, 'save_updateTeamPage'],
    [0x151e401c, 'p', 11, 11, 'save_updateTeamPage'],
    [0x151e4040, 'p', 52, 52, 'save_updateTeamPage'],
    [0x151e4068, 'p', undefined, undefined, 'save_updateTeamPage: gTeamColorIds[i] (0x800C15D8) + 0x59 when it is below 4, else + 0x4C'],
    [0x151e4180, 'p', 1, 4, 'save_updateTeamPage: gRoster[i] + 1, behind a bltzl on it'],
    [0x151e41c8, 'p', 5, 5, 'save_updateTeamPage'],
    [0x151e4244, 'a', 58, 58, 'save_updateTeamPage'],
    [0x151e4264, 'a', 59, 59, 'save_updateTeamPage'],
    [0x151e4284, 'a', 60, 60, 'save_updateTeamPage'],
    [0x151e598c, 'p', undefined, undefined, 'save_drawOptionMenu: minus the label byte of the option descriptor'],
    [0x151e5a5c, 'p', undefined, undefined, 'save_drawOptionMenu: the setting value (lb 0($s5)) minus the kind byte of the descriptor'],
    [0x151e618c, 'a', 26, 26, 'save_drawOptionMenu'],
    [0x151e61b0, 'a', 26, 26, 'save_drawOptionMenu'],
    [0x151e6544, 'a', 75, 75, 'save_updateResultsScreen'],
    [0x151e677c, 'a', 88, 88, 'save_updateResultsScreen'],
    [0x151e67ac, 'a', 82, 82, 'save_updateResultsScreen'],
    [0x151e67ec, 'a', 86, 87, 'save_updateResultsScreen'],
    [0x151e684c, 'a', undefined, undefined, 'save_updateResultsScreen: gTeamColorIds[i] + 0x4C'],
    [0x151e6884, 'a', 86, 86, 'save_updateResultsScreen'],
    [0x151e6914, 'a', 33, 34, 'save_updateResultsScreen'],
    [0x151e6940, 'a', 14, 15, 'save_updateResultsScreen'],
    [0x151e6960, 'a', 26, 26, 'save_updateResultsScreen'],
    [0x151ee8a0, 'a', 1, 4, 'hud_drawModeMenuOverlay: the slot counter of its loop ($s1) + 1; the loop ends at the slot count, 2 or 4'],
    [0x151ee8ec, 'a', 56, 56, 'hud_drawModeMenuOverlay'],
  ],
  variableFormats: [
    [0x1503fc04, 'a', 'addiu $s0, $sp, 0x4C', 'fn_1503FA64 (a debug display): a buffer on the stack'],
    [0x1503fc30, 'a', 'addiu $s0, $sp, 0x4C', 'fn_1503FA64: the same buffer'],
    [0x1503fc90, 'a', 'addiu $s0, $sp, 0x4C', 'fn_1503FA64: the same buffer'],
    [0x1503fcf8, 'a', 'addiu $s0, $sp, 0x4C', 'fn_1503FA64: the same buffer'],
    [0x150cedb8, 'a', 'lw $a3, 0x18($t7)', 'effect_updateFadeTextBox (the US instructions): text->lines[page]'],
    [0x150cee04, 'a', 'lw $a3, 0x18($t1)', 'effect_updateFadeTextBox: text->lines[page ^ 1]'],
    [0x150cf018, 'a', 'addiu $a3, $sp, 0x28', 'effect_updatePromptTextBox (the US instructions): a buffer on the stack, the prompt and the typed part of a line'],
    [0x150cf150, 'a', 'lw $a3, 0x18($t7)', 'effect_updateSlowFadeTextBox (the US instructions): text->lines[page]'],
    [0x150cf19c, 'a', 'lw $a3, 0x18($t1)', 'effect_updateSlowFadeTextBox: text->lines[page ^ 1]'],
    [0x151e1ea0, 'a', 'lw $a3, 0x0($t4)', 'save_updateListPage: a word of a pointer table'],
    [0x151e5950, 'p', 'lw $a0, 0x0($t5)', 'save_drawOptionMenu: a word of a pointer table'],
    [0x151e5aa0, 'p', 'lw $a0, 0x0($t8)', 'save_drawOptionMenu: a word of a pointer table'],
    [0x151e5b9c, 'p', 'lw $a0, 0x1CC($t6)', 'save_drawOptionMenu: word 0x73 of a pointer table'],
    [0x151e5bc0, 'p', 'lw $a0, 0x0($t2)', 'save_drawOptionMenu: a word of a pointer table'],
    [0x151ea42c, 'a', 'lw $a3, 0x0($t8)', 'fn_151EA2F0: a word of a pointer table'],
    [0x151ed5fc, 'a', 'lw $a3, 0x0($t9)', 'hud_drawFadingMessage: a word of a pointer table'],
    [0x151ed894, 'a', 'lw $a3, 0x204($t6)', 'fn_151ED678: word 0x81 of a pointer table'],
    [0x151ed8b0, 'a', 'lw $a3, 0x208($t7)', 'fn_151ED678: word 0x82'],
    [0x151ed8cc, 'a', 'lw $a3, 0x20C($t9)', 'fn_151ED678: word 0x83'],
    [0x151edac4, 'a', 'lw $a3, 0x1D0($t7)', 'func_151EC178 (the US instructions): gTextStrings[0x74]'],
    [0x151f040c, 'a', 'lw $a3, 0x163C($a3)', 'hud_updateCodeEntry: the pointer variable at 0x800C163C (the text entry buffer)'],
  ],
  iconOpen: [
    'gMenuListCategory + 0x42 (0x151E1B98): its stores step and wrap it; they are not read',
    'the mode name (0x151E2878): the index into the mode table comes from displayedStop (a signed byte of the menu state), whose stores in the menu camera function wrap it by the node count; they are not read',
    'gTeamColorIds[i] + 0x4C or 0x59 (0x151E4068, 0x151E684C): copied from a team setup record that the menu selection picks; not read',
    'the option menu (0x151E598C, 0x151E5A5C): the descriptor walk and the stores to the settings are not read',
    'the 21 variable formats: that each is a string of a menu text file (none of them holds a 0x23 byte in this ROM), a text box line, or a buffer that gets no 0x23 byte, is not shown from the code (a format with a # takes an argument word that the caller did not pass)',
  ],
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
    [0x151d0314, 'gDemoScreenSprite', '5x2'],
    [0x151d0384, 'gDemoScreenPulseSprite', '5x2'],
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
  textParseFormat: 0x1503efcc,
  textPrintAt: 0x1503ee94,
  textPrint: 0x1503ef3c,
  plainFormatCalls: 33,
  // 33 '#' calls, all with the format "#". 26 pass a constant or a comparison plus a constant, at most 51 (the table
  // has 51 records). Six read state that is bounded from its stores (gPauseConfirm, the roster, the slot counter,
  // the three settings with a value icon). One reads state that is not bounded yet (iconOpen).
  hashCalls: [
    [0x151c3fdc, 'a', 26, 26, 'save_updatePauseMenu'],
    [0x151c4018, 'a', 12, 13, 'save_updatePauseMenu'],
    [0x151c405c, 'p', 50, 50, 'save_updatePauseMenu'],
    [0x151c4078, 'p', 51, 51, 'save_updatePauseMenu'],
    [0x151c40f0, 'p', 33, 34, 'save_updatePauseMenu'],
    [0x151c4138, 'p', 14, 15, 'save_updatePauseMenu'],
    [0x151c41e4, 'a', 31, 32, 'save_updatePauseMenu: gPauseConfirm (0x800770F0) + 0x1F; its two stores are 1 and 1 - itself'],
    [0x151c4210, 'a', 29, 30, 'save_updatePauseMenu: 0x1E - gPauseConfirm'],
    [0x151c5050, 'a', 16, 16, 'fn_151C4DF8'],
    [0x151c5c30, 'a', 26, 26, 'fn_151C5910'],
    [0x151c5c54, 'a', 26, 26, 'fn_151C5910'],
    [0x151c5e74, 'a', 26, 26, 'save_updateModeSelectPage'],
    [0x151c5eb8, 'a', 27, 28, 'save_updateModeSelectPage'],
    [0x151c6088, 'p', undefined, undefined, 'save_updateModeSelectPage: the mode name (lh 0($s1), a record of the mode table at 0x80091324), or the name + 1'],
    [0x151c62b8, 'a', 26, 26, 'save_updateOptionsPage'],
    [0x151c66bc, 'a', 26, 26, 'save_updateJoinPage'],
    [0x151c6eb4, 'a', 26, 26, 'save_updateCpuPlayersPage'],
    [0x151c6f30, 'p', 1, 4, 'save_updateCpuPlayersPage: gRoster[i] (0x800771DC) + 1, behind a bltz on it; a roster byte is -2 to 3'],
    [0x151c6f40, 'p', 5, 5, 'save_updateCpuPlayersPage'],
    [0x151c777c, 'p', 26, 26, 'save_updateTeamPage'],
    [0x151c77f4, 'p', 9, 9, 'save_updateTeamPage'],
    [0x151c7814, 'p', 8, 8, 'save_updateTeamPage'],
    [0x151c7834, 'p', 10, 10, 'save_updateTeamPage'],
    [0x151c7858, 'p', 11, 11, 'save_updateTeamPage'],
    [0x151c7988, 'p', 1, 4, 'save_updateTeamPage: gRoster[i] + 1, behind a bltzl on it'],
    [0x151c79d0, 'p', 5, 5, 'save_updateTeamPage'],
    [0x151c8e50, 'p', 15, 22, 'fn_151C88F0 (the option menu): gSettings[9, 20 or 21] minus the kind byte of its descriptor (-19, -17, -16); each setting is within one step of its range (cold boot)'],
    [0x151c9518, 'a', 26, 26, 'fn_151C88F0'],
    [0x151c953c, 'a', 26, 26, 'fn_151C88F0'],
    [0x151c9af0, 'a', 33, 34, 'save_updateResultsScreen'],
    [0x151c9b1c, 'a', 14, 15, 'save_updateResultsScreen'],
    [0x151c9b3c, 'a', 26, 26, 'save_updateResultsScreen'],
    [0x151d0f68, 'a', 1, 4, 'hud_drawModeMenuOverlay: the slot counter of its loop ($s1) + 1; the loop ends at the slot count, 2 or 4'],
  ],
  variableFormats: [
    [0x151c5514, 'a', 'lw $a3, -0x4($t8)', 'save_updateListPage: a word of a pointer table'],
    [0x151c581c, 'p', 'lw $a0, 0x0($t3)', 'save_updateListPage: a word of a pointer table'],
    [0x151c5a1c, 'p', 'lw $a0, 0x0($s1)', 'fn_151C5910: a word of a pointer table'],
    [0x151c7a44, 'a', 'lw $a3, 0xF28($a3)', 'save_updateTeamPage: the pointer variable at 0x800D0F28'],
    [0x151c8e2c, 'p', 'lw $a0, 0x0($t6)', 'fn_151C88F0 (the option menu): a word of a pointer table'],
    [0x151c8e90, 'p', 'lw $a0, 0x0($t5)', 'fn_151C88F0: a word of a pointer table'],
    [0x151c8fa4, 'p', 'lw $a0, 0x1C0($s4)', 'fn_151C88F0: word 0x70 of a pointer table'],
    [0x151c8fd0, 'p', 'lw $a0, 0x0($t5)', 'fn_151C88F0: a word of a pointer table'],
    [0x151c98c0, 'a', 'lw $a3, 0x19C($s1)', 'save_updateResultsScreen: word 0x67 of a pointer table'],
    [0x151d01d8, 'a', 'lw $a3, 0xF04($a3)', 'fn_151D0180 (US func_151EC178): the pointer variable at 0x800D0F04'],
    [0x151d26a4, 'a', 'lw $a3, 0x1044($a3)', 'hud_updateCodeEntry: the pointer variable at 0x800D1044 (the text entry buffer)'],
  ],
  iconOpen: [
    'the mode name (0x151C6088): the icons are those of the mode records of the stop, so the bound needs displayedStop (offset 0x2C of the menu state) from 1 to 7 on that page. The stores to currentStop, displayedStop, stepSpeed and `menu` are listed and the camera function is read; the invariant over frames is not proven, because the menu state has stores with an index that are not bounded (the scores of a match, fn_151CB09C) and nine places where its pointer leaves a function',
    'the 11 variable formats: most are entries of the text pointer tables, which the loader (0x151CB938) fills from the menu text file of language gSettings[10]. The files of languages 1 to 4 are packed twice in this ROM, so the game reads packed bytes as strings, with 0x23 bytes among them; language 0 holds none. The saved record does not set the language, and the option menu steps a setting only under its cursor, which rests on an option of the mask. No mask has bit 10 while the mode index (offset 0x42 of the menu state) is -6 to 14. That needs the same invariant of the menu state as the mode name. Also open: the loader stores a pointer for each string with no test against the table size, an entry past the strings of the loaded file keeps an old pointer, and the text entry buffer (0x800D1044) is not read',
  ],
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
 * The largest gHudIcons index this ROM's code can pass. The icon is the argument word after a '#' of a format
 * (text_parseFormat keeps its low byte), so the bound needs every '#' argument bounded (hashCalls, lowest value not
 * below 0) and nothing left open about the formats (iconOpen). Until then it is ICON_INDEX_MAX: one call that can
 * pass any byte reaches every record a u8 does. test/texture-evidence-census-proto-icons.test.ts derives hashCalls
 * and variableFormats again from the ROM's code.
 */
export function protoIconIndexMax(p: ProtoCensus): number {
  if (p.iconOpen.length || !p.hashCalls.length) return ICON_INDEX_MAX;
  let max = 0;
  for (const [, , lo, hi] of p.hashCalls) {
    if (lo === undefined || hi === undefined || lo < 0 || hi > ICON_INDEX_MAX + 1) return ICON_INDEX_MAX;
    max = Math.max(max, hi);
  }
  return Math.max(0, max - 1);
}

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
 * index counted. The default is the bound this ROM's '#' calls give (protoIconIndexMax: every index a u8 reaches
 * while a call is not bounded). The test passes the table's last index to check the enumeration against the index
 * without the records past the table.
 */
export function protoReachableIds(ctx: EvidenceCtx, iconIndexMax?: number): Map<number, Set<string>> | undefined {
  const { ex } = ctx;
  const p = protoCensusOf(ex.version.id);
  const d = ex.game.data;
  const dataVram = ex.game.dataVram;
  if (!p || !d || dataVram === undefined) return undefined;
  iconIndexMax ??= protoIconIndexMax(p);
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
  // arguments from the C (census.ts hudSpriteCalls). In the prototypes every '#' call is listed (hashCalls), but some
  // arguments come from state that other code writes (the roster, the mode and option tables) and are not bounded
  // yet (iconOpen). So every record a u8 can index counts, records 0 to protoIconIndexMax (254), and record -1 when
  // record 0 has flag 1. That costs most of the proofs: docs/formats/open-questions.md (T6) says what is left.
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
    `hud_drawSprite call (with every gHudIcons record the icon index can reach, 0 to ${protoIconIndexMax(p)}, and every word a menu table index of ` +
    `${MENU_INDEX_RANGE[0]} to ${MENU_INDEX_RANGE[1]} reaches in .data), a 2D sprite image or a sky face${p.skyPreload.live ? ' or of the sky preload, which runs in this version' : ' (the sky preload never runs: gExpansionPak always ends as 0)'}`
  );
}
