// Textures whose id the game code names directly and loads with its own tile setup: link-time constants
// (`texture_getAddress((s32)AssetSym_07FB, ...)`, `gHudSprite.texId = AssetSym_0891`; conker/assetsyms.us.txt
// gives AssetSym_07FB = 0x7FB) and s32 id words in .data whose readers set the tile. Each entry is read off the
// gDPSetTextureImage / gDPSetTile / gDPLoadBlock / gDPSetTileSize calls at the cited site. Every load here is a
// dxt = 0 G_LOADBLOCK, so the data is stored interleaved.
//
// The ids are US ids. The other versions number their pools differently; CODE_TEXTURE_IDS maps the US id to
// the id of the byte-identical texture in that version (found by comparing the ROMs, checked by
// test/textures.test.ts). A US id with no identical texture in a version is left out there: the prototypes
// changed some of these textures, and a nearby id is not proof.

import type { VersionId } from '../../core/versions.ts';
import { FMT, SIZ } from '../../n64/texels.ts';

export interface CodeTexture {
  /** US texture id. */
  id: number;
  fmt: number;
  siz: number;
  w: number;
  /** Height of the render tile. When the file holds fewer rows, the index takes the height from the size. */
  h: number;
  /**
   * hud_drawSprite: a columns x rows grid of w x h tiles streamed from id, id + 1, ...; a file over 0x1000
   * bytes holds several tiles stacked.
   */
  tiles?: number;
  src: string;
}

const RGBA32_32: Pick<CodeTexture, 'fmt' | 'siz' | 'w' | 'h'> = { fmt: FMT.RGBA, siz: SIZ.b32, w: 32, h: 32 };
// src: game/Hud/HudOverlay/hudoverlay.c:gHudSprite - { 0x7BC, 0x100, 32, 32, G_IM_FMT_RGBA, G_IM_SIZ_32b }; the
// sites below change only texId (and say so when they change the size or format too).
const HUD_SPRITE = RGBA32_32;

export const CODE_TEXTURES: CodeTexture[] = [
  // src: game/Hud/HudOverlay/hudoverlay.c:hud_drawImagePanel - RGBA16, LoadBlock 0x600 texels, line 12, tile 0xBC x 0x7C
  { id: 0x7fb, fmt: FMT.RGBA, siz: SIZ.b16, w: 48, h: 32, src: 'hudoverlay.c:hud_drawImagePanel (D_7FB)' },
  // src: game/Hud/HudOverlay/hudoverlay.c:hud_drawImagePanel, hud_drawResultsTable - RGBA32, LoadBlock 0x400, line 8, tile 0x7C x 0x7C
  { id: 0x887, ...RGBA32_32, src: 'hudoverlay.c:hud_drawImagePanel, hud_drawResultsTable (D_887)' },
  { id: 0x888, ...RGBA32_32, src: 'hudoverlay.c:hud_drawResultsTable (D_888)' },
  { id: 0x843, ...RGBA32_32, src: 'hudoverlay.c:hud_drawResultsTable (D_843)' },
  // src: game/Hud/HudOverlay/hudoverlay.c:hud_drawTeamScores, hud_drawScorePips; game/Hud/PlayerOverlay/playeroverlay.c:hud_drawMultiplayerHud
  { id: 0xd14, ...RGBA32_32, src: 'hudoverlay.c:hud_drawTeamScores, hud_drawScorePips; playeroverlay.c:hud_drawMultiplayerHud (D_D14)' },
  // src: game/Hud/HudOverlay/hudoverlay.c:hud_drawTeamScores, hud_drawScorePips; game/Hud/PlayerOverlay/playeroverlay.c:hud_loadIconSheet -
  // loaded as CI 16b (0x400 words), render tile CI4 line 4, tile 0xFC x 0xFC, 16-entry RGBA16 TLUT at image + 0x800
  { id: 0xd16, fmt: FMT.CI, siz: SIZ.b4, w: 64, h: 64, src: 'hudoverlay.c:hud_drawTeamScores; playeroverlay.c:hud_loadIconSheet (D_D16)' },
  { id: 0xd17, fmt: FMT.CI, siz: SIZ.b4, w: 64, h: 64, src: 'hudoverlay.c:hud_drawTeamScores, hud_drawScorePips; playeroverlay.c:hud_loadIconSheet (&D_D16 + 1)' },
  // src: game/Hud/HudOverlay/hudoverlay.c:hud_drawTeamScores, hud_drawTeamTotals - RGBA32 width 0x20 or 0x10, LoadBlock width*32, tile (width-1)<<2 x 0x7C
  { id: 0xd10, ...RGBA32_32, src: 'hudoverlay.c:hud_drawTeamScores, hud_drawTeamTotals (D_D10)' },
  { id: 0xd11, fmt: FMT.RGBA, siz: SIZ.b32, w: 16, h: 32, src: 'hudoverlay.c:hud_drawTeamScores, hud_drawTeamTotals (&D_D10 + 1)' },
  { id: 0xd12, fmt: FMT.RGBA, siz: SIZ.b32, w: 16, h: 32, src: 'hudoverlay.c:hud_drawTeamTotals (&D_D10 + 2)' },
  // src: game/Hud/PlayerOverlay/playeroverlay.c:hud_drawMultiplayerHud - RGBA16, LoadBlock 1024, line 8, tile 31 x 31
  { id: 0xd13, fmt: FMT.RGBA, siz: SIZ.b16, w: 32, h: 32, src: 'playeroverlay.c:hud_drawMultiplayerHud (D_D13)' },
  // src: game/Hud/PlayerOverlay/playeroverlay.c:hud_drawMultiplayerHud - IA 16b load of 2048, render IA8 line 8, tile 63 x 63
  { id: 0xcf1, fmt: FMT.IA, siz: SIZ.b8, w: 64, h: 64, src: 'playeroverlay.c:hud_drawMultiplayerHud (D_CF1)' },
  { id: 0xcf2, fmt: FMT.IA, siz: SIZ.b8, w: 64, h: 64, src: 'playeroverlay.c:hud_drawMultiplayerHud (D_CF2)' },
  // src: game/Hud/PlayerOverlay/playeroverlay.c:hud_drawRadar - IA 16b load of 512, render IA8 line 4, tile 31 x 31
  { id: 0xcf3, fmt: FMT.IA, siz: SIZ.b8, w: 32, h: 32, src: 'playeroverlay.c:hud_drawRadar (&D_CF2 + 1)' },
  // src: game/Actor/KillRespawn/killrespawn.c:actor_drawEliminatedSquare - RGBA32, LoadBlock 32*32, line 8, tile 31 x 31
  { id: 0xd0f, ...RGBA32_32, src: 'killrespawn.c:actor_drawEliminatedSquare (D_D0F)' },
  // src: game/Hud/HudOverlay/hudoverlay.c:hud_drawSinglePlayerHud - gHudSprite drawn 3 x 1 and 1 x 1
  { id: 0x891, ...HUD_SPRITE, tiles: 3, src: 'hudoverlay.c:hud_drawSinglePlayerHud (gHudSprite.texId = &D_891, 3x1 tiles)' },
  { id: 0x7f6, ...HUD_SPRITE, src: 'hudoverlay.c:hud_drawSinglePlayerHud (gHudSprite.texId = &D_7F6)' },
  // src: game/Hud/HudOverlay/hudoverlay.c:hud_drawStartupScene - width and height set to 0x10; fmt 4 siz 1 at 0x40 x 0x40 for AssetSym_085D
  { id: 0x89c, fmt: FMT.RGBA, siz: SIZ.b32, w: 16, h: 16, src: 'hudoverlay.c:hud_drawStartupScene (gHudSprite.texId = &D_89C, 16x16)' },
  { id: 0x85d, fmt: FMT.I, siz: SIZ.b8, w: 64, h: 64, tiles: 3, src: 'hudoverlay.c:hud_drawStartupScene (gHudSprite.texId = &D_85D, I8 64x64, 3x1 tiles)' },
  // src: game/Hud/HudOverlay/hudoverlay.c:hud_drawModeMenuOverlay - frame 0 and frame 1 of AssetSym_089C + 2
  { id: 0x88c, ...HUD_SPRITE, tiles: 3, src: 'hudoverlay.c:hud_drawModeMenuOverlay (gHudSprite.texId = &D_88C, 3x1 tiles)' },
  { id: 0x89e, ...HUD_SPRITE, src: 'hudoverlay.c:hud_drawModeMenuOverlay (gHudSprite.texId = &D_89C + 2)' },
  { id: 0x89f, ...HUD_SPRITE, src: 'hudoverlay.c:hud_drawModeMenuOverlay (&D_89C + 2, frame 1)' },
  { id: 0x87b, ...HUD_SPRITE, src: 'hudoverlay.c:hud_drawModeMenuOverlay (gHudSprite.texId = &D_87B)' },
  // src: game/Hud/HudOverlay/hudoverlay.c:hud_drawNumber - gHudDigitTextures[10], RGBA32, LoadBlock 0x400, line 8, tile 0x7C x 0x7C
  ...[0x8b2, 0x890, 0x8ab, 0x8a8, 0x882, 0x881, 0x8a2, 0x8a1, 0x880, 0x88f].map((id, k) => ({ id, ...RGBA32_32, src: `hudoverlay.c:hud_drawNumber (gHudDigitTextures[${k}])` })),
  // src: game/Screen/ViewEffects/vieweffects.c:screen_drawLetterbox - gBarTopEdgeTexId / gBarBottomEdgeTexId
  // (texturetables.c): I 16b load of 0x800, render I4 line 8 (128 texels), tile 2..0x1FE x 2..0xFE. The bar is
  // 30 pixels high at dtdy 0x222, so only the first 16 rows are sampled; the file holds those.
  { id: 0x7a4, fmt: FMT.I, siz: SIZ.b4, w: 128, h: 64, src: 'vieweffects.c:screen_drawLetterbox (gBarTopEdgeTexId)' },
  { id: 0x7a5, fmt: FMT.I, siz: SIZ.b4, w: 128, h: 64, src: 'vieweffects.c:screen_drawLetterbox (gBarBottomEdgeTexId)' },
  // src: game/Screen/ViewEffects/vieweffects.c:screen_drawIris - D_80090298[1]: I 16b load of 0x800, render I8 line 8,
  // tile 2..0xFE; [2]: IA8 with the same tile; [3..5] (gIrisOverlayFrames + 3): RGBA16, LoadBlock 0x400, line 8
  { id: 0x7b0, fmt: FMT.I, siz: SIZ.b8, w: 64, h: 64, src: 'vieweffects.c:screen_drawIris (D_80090298[1])' },
  { id: 0x1141, fmt: FMT.IA, siz: SIZ.b8, w: 64, h: 64, src: 'vieweffects.c:screen_drawIris (D_80090298[2])' },
  ...[0x113e, 0x113f, 0x1140].map((id, k) => ({ id, fmt: FMT.RGBA, siz: SIZ.b16, w: 32, h: 32, src: `vieweffects.c:screen_drawIris (D_80090298[${k + 3}])` })),
  // src: game/Screen/Overlay/overlay.c:screen_drawOverlay - gDPLoadTextureBlockS(AssetSym_0A48, G_IM_FMT_IA, G_IM_SIZ_8b, 64, 64)
  { id: 0xa48, fmt: FMT.IA, siz: SIZ.b8, w: 64, h: 64, src: 'overlay.c:screen_drawOverlay (D_A48)' },
];

/**
 * Other US ids the code names (link-time constants) whose tile setup comes from elsewhere: the clock digits
 * (playeroverlay.c:hud_drawClock, AssetSym_11AD + n), the cash model textures (hudoverlay.c, AssetSym_0507 / AssetSym_0508), the
 * pendulum textures (pendulum.c:prop_rampTextureScroll, AssetSym_02C1 / AssetSym_01C0) and the sky override tiles
 * (sky.c:env_drawSkyFace, &AssetSym_1673[k]). They are listed so that CODE_TEXTURE_IDS maps them too.
 */
export const OTHER_CODE_IDS: number[] = [
  ...Array.from({ length: 10 }, (_, k) => 0x11ad + k), 0x507, 0x508, 0x2c1, 0x1c0, ...Array.from({ length: 6 }, (_, k) => 0x1673 + k),
];

/**
 * s32 texture id words of texturetables.c that code loads with its own tile setup. The words are read from
 * the ROM (relative to the unit's first word, src/runtime/tables.ts), so the ids are this version's.
 */
export interface CodeTextureTable {
  /** US address of the first word. */
  vram: number;
  name: string;
  count: number;
  fmt: number;
  siz: number;
  w: number;
  h: number;
  src: string;
}

export const CODE_TEXTURE_TABLES: CodeTextureTable[] = [
  // src: game/Shadow/BlobShadow/blobshadow.c:shadow_drawBlob - gBlobShadowTextures[shadow->texture], LoadBlock 0x800 of
  // I 16b; gBlobShadowSetupDl's render tile is I 8b, line 8, tile 63 x 63
  { vram: 0x80091770, name: 'gBlobShadowTextures', count: 3, fmt: FMT.I, siz: SIZ.b8, w: 64, h: 64, src: 'blobshadow.c:shadow_drawBlob' },
  // src: game/Effects/Trail/MotionTrail/motiontrail.c - gTrailTexture.addr = gTrailTexIds[params->motion.texture], loaded by
  // sprite_loadTexture: gTrailTexture is { 0, 16, 64, G_IM_FMT_RGBA, G_IM_SIZ_32b, 1 } (texturetables.c)
  { vram: 0x80091564, name: 'gTrailTexIds', count: 16, fmt: FMT.RGBA, siz: SIZ.b32, w: 16, h: 64, src: 'motiontrail.c (gTrailTexture)' },
  // src: game/Text/FontDraw/fontdraw.c:text_drawString, cases 0xB2-0xB5 - tex = &gTextIconB2Texture (0xB2), &gTextIconB4Texture (0xB4),
  // &gTextIconB3Texture (0xB3), &gTextIconB5Texture (0xB5), frame = (gTextAnimClock >> 8) & 3, then sprite_loadDescFrame(tex, frame << 8):
  // frames 0-3 of each 4-word list, although each desc says frameCount 3. The descs are RGBA16 16x16 (texturetables.c).
  ...(
    [
      [0x8009169c, 'gTextIconB2TextureIds', 'case 0xB2, gTextIconB2Texture'],
      [0x800916b8, 'gTextIconB4TextureIds', 'case 0xB4, gTextIconB4Texture'],
      [0x800916d4, 'gTextIconB3TextureIds', 'case 0xB3, gTextIconB3Texture'],
      [0x800916f0, 'gTextIconB5TextureIds', 'case 0xB5, gTextIconB5Texture'],
    ] as const
  ).map(([vram, name, at]) => ({ vram, name, count: 4, fmt: FMT.RGBA, siz: SIZ.b16, w: 16, h: 16, src: `fontdraw.c:text_drawString (${at}, frame = (gTextAnimClock >> 8) & 3)` })),
];

/** US id -> id of the byte-identical texture, per version (US maps to itself). */
export const CODE_TEXTURE_IDS: Partial<Record<VersionId, Record<number, number>>> = {
  eu: {
    0xd0f: 0xd11, 0xd10: 0xd12, 0xd11: 0xd13, 0xd12: 0xd14, 0xd13: 0xd15, 0xd14: 0xd16, 0xd16: 0xd18, 0xd17: 0xd19,
    0x843: 0x843, 0x887: 0x887, 0x888: 0x888, 0x7fb: 0x7fb, 0xcf1: 0xcf3, 0xcf2: 0xcf4, 0xcf3: 0xcf5, 0x891: 0x891,
    0x7f6: 0x7f6, 0x89c: 0x89c, 0x85d: 0x85d, 0x88c: 0x88c, 0x89e: 0x89e, 0x89f: 0x89f, 0x87b: 0x87b, 0x7a4: 0x7a4,
    0x7a5: 0x7a5, 0x8b2: 0x8b4, 0x890: 0x890, 0x8ab: 0x8ab, 0x8a8: 0x8a8, 0x882: 0x882, 0x881: 0x881, 0x8a2: 0x8a2,
    0x8a1: 0x8a1, 0x880: 0x880, 0x88f: 0x88f, 0x7b0: 0x7b0, 0x1141: 0x1143, 0x113e: 0x1140, 0x113f: 0x1141, 0x1140: 0x1142,
    0xa48: 0xa4a, 0x11ad: 0x11af, 0x11ae: 0x11b0, 0x11af: 0x11b1, 0x11b0: 0x11b2, 0x11b1: 0x11b3, 0x11b2: 0x11b4, 0x11b3: 0x11b5,
    0x11b4: 0x11b6, 0x11b5: 0x11b7, 0x11b6: 0x11b8, 0x507: 0x507, 0x508: 0x508, 0x2c1: 0x2c1, 0x1c0: 0x1c0, 0x1673: 0x1675,
    0x1674: 0x1676, 0x1675: 0x1677, 0x1676: 0x1678, 0x1677: 0x1679, 0x1678: 0x167a,
  },
  debug: {
    0xd0f: 0xd32, 0xd10: 0xd33, 0xd11: 0xd34, 0xd12: 0xd35, 0xd13: 0xd36, 0xd14: 0xd37, 0xd16: 0xd39, 0xd17: 0xd3a,
    0x843: 0x860, 0x887: 0x8a1, 0x888: 0x8a2, 0x7fb: 0x818, 0xcf1: 0xd14, 0xcf2: 0xd15, 0xcf3: 0xd16, 0x891: 0x8ab,
    0x7f6: 0x813, 0x89c: 0x8b6, 0x88c: 0x8a6, 0x89e: 0x8b8, 0x89f: 0x8b9, 0x87b: 0x895, 0x7a4: 0x7bf, 0x7a5: 0x7c0,
    0x8b2: 0x8cc, 0x890: 0x8aa, 0x8ab: 0x8c5, 0x8a8: 0x8c2, 0x882: 0x89c, 0x881: 0x89b, 0x8a2: 0x8bc, 0x8a1: 0x8bb,
    0x880: 0x89a, 0x88f: 0x8a9, 0x7b0: 0x7cb, 0x1141: 0x1169, 0x113e: 0x1166, 0x113f: 0x1167, 0x1140: 0x1168,
    0xa48: 0xa6a, 0x11ad: 0x11d5, 0x11ae: 0x11d6, 0x11af: 0x11d7, 0x11b0: 0x11d8, 0x11b1: 0x11d9, 0x11b2: 0x11da, 0x11b3: 0x11db,
    0x11b4: 0x11dc, 0x11b5: 0x11dd, 0x11b6: 0x11de, 0x507: 0x51d, 0x508: 0x51e, 0x2c1: 0x2c4, 0x1c0: 0x1bf, 0x1673: 0x169e,
    0x1674: 0x169f, 0x1675: 0x16a0, 0x1676: 0x16a1, 0x1677: 0x16a2, 0x1678: 0x16a3,
  },
  ects: {
    0xd0f: 0xcb8, 0xd11: 0xcba, 0xd14: 0xcbb, 0x7fb: 0x7f5, 0xcf1: 0xc99, 0xcf2: 0xc9a, 0xcf3: 0xc9b, 0x7f6: 0x7f0,
    0x89c: 0x848, 0x88c: 0x838, 0x87b: 0x82d, 0x7a4: 0x79c, 0x7a5: 0x79d, 0x8b2: 0x85f, 0x890: 0x83c, 0x8ab: 0x85b,
    0x8a8: 0x859, 0x882: 0x833, 0x881: 0x832, 0x8a2: 0x853, 0x8a1: 0x852, 0x880: 0x831, 0x88f: 0x83b, 0x7b0: 0x7a8,
    0x1141: 0x10fe, 0x113e: 0x10fb, 0x113f: 0x10fc, 0x1140: 0x10fd,
    0xa48: 0xa07, 0x11ad: 0x116a, 0x11ae: 0x116b, 0x11af: 0x116c, 0x11b0: 0x116d, 0x11b1: 0x116e, 0x11b2: 0x116f, 0x11b3: 0x1170,
    0x11b4: 0x1171, 0x11b5: 0x1172, 0x11b6: 0x1173, 0x507: 0x4dd, 0x508: 0x4de, 0x2c1: 0x282, 0x1c0: 0x18b,
  },
};

/** This version's id for US texture `id`, if known. */
export const codeTextureId = (v: VersionId, id: number): number | undefined => (v === 'us' ? id : CODE_TEXTURE_IDS[v]?.[id]);

/**
 * US code textures whose byte-identical copy a prototype has, but whose draw that prototype's own code does not
 * make: the copy is no use there, so it gets no `code` reading (only the weak readings of the normal rule).
 * test/texture-evidence-census-proto.test.ts checks that every other CODE_TEXTURE_IDS entry of a prototype is named
 * by its own code (a link-time constant, or a .data word that the drawing function reads), and that these are not.
 */
export const CODE_TEXTURES_NOT_DRAWN: Partial<Record<VersionId, Record<number, string>>> = {
  ects: {
    0x7fb: 'ECTS has no hud_drawImagePanel draw and no link-time constant 0x7F5',
    0x89c: 'ECTS has no hud_drawStartupScene draw of gHudSprite with this id; ECTS 0x848 is drawn by its own code (PROTO_CODE_TEXTURES)',
  },
};

/** This version's id for the code reading of US texture `id`: the byte-identical copy, if this version's code draws it. */
export const codeReadingId = (v: VersionId, id: number): number | undefined => (CODE_TEXTURES_NOT_DRAWN[v]?.[id] ? undefined : codeTextureId(v, id));

/** A texture that only a prototype's code draws, with that code's tile setup: ids `id` .. `id + count - 1`. */
export interface ProtoCodeTexture {
  id: number;
  count: number;
  fmt: number;
  siz: number;
  w: number;
  h: number;
  /** The jal to texture_getAddress. */
  at: number;
  src: string;
}

export const PROTO_CODE_TEXTURES: Partial<Record<VersionId, ProtoCodeTexture[]>> = {
  ects: [
    // ECTS 0x151CD4F8 (no US counterpart; its HUD frame function): texture_getAddress(0x848 + ((gTotalTicks >> 2) & 7))
    // at 0x151CD598, then gDPSetTextureImage(G_IM_FMT_RGBA, G_IM_SIZ_32b) (0xFD180000), a load tile and
    // G_LOADBLOCK of 256 texels (0xF3000000 0x070FF000), render tile line 4 (0xF5180800) and G_SETTILESIZE 0x3C x 0x3C
    // (0xF2000000 0x0003C03C): RGBA32 16x16, one id per frame. The test checks these words.
    { id: 0x848, count: 8, fmt: FMT.RGBA, siz: SIZ.b32, w: 16, h: 16, at: 0x151cd598, src: 'ECTS 0x151CD598: 0x848 + ((gTotalTicks >> 2) & 7), RGBA32 16x16' },
  ],
};
