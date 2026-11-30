// Texture evidence module 'sky4': the two 72-file blocks that follow faces 0 and 1 of sky texture set 4.
//
// src: conker/src/game/Env/Sky/sky.c - gSkyTextureSet4 = gSkyTextureSets[4] = { [0], [1], [2], [3], [4] } with
// [1] - [0] = 144, where the six other sets have 72: a 72-file block follows face 0 and another follows face 1
// (US 0x14C3-0x150A and 0x1553-0x159A, 1536 bytes each). Every version has the same layout.
//
// Never loaded (US and EU; the proof is in `status`):
//  - texture_getAddress (game/Texture/TextureLoad/textureload.c) is the only loader of pool files: texture_resolveDl
//    calls it, and texture_getRomAddress has no other caller. (levelmodels.c:level_readTextureSizes reads the 4-byte
//    size header of every pool file, not its texels.)
//  - sky.c:env_drawSkybox passes texList[texSet] (texSet = i == 5 ? 0 : i, faces 0-4) to env_drawSkyFace, which
//    loads texIndex = colIdx * nRows + firstTex + rowIdx with nCols = 360 / 60 = 6 and nRows = 360 / 30 = 12: only
//    [face] + 0..71. Its one override (&AssetSym_1673[...]) is for set 1.
//  - The only paths that reach [0] + 72..143 and [1] + 72..143 are the preload loop of
//    game/Collision/MapBackground/mapbackground.c:collision_initMapBackground (texture_getAddress([0] + i), i < 360)
//    and the release loop of sky.c:env_setSky. Both run only when gExpansionPak != 0, and the only store to
//    gExpansionPak is init/Heap/ExpansionPak/expansionpak.c:heap_clearExpansionPak (gExpansionPak = 0, from
//    bootmain.c). hudoverlay.c releases [2] + 0..359 (set 4: below [0]).
//  - No .data word, code immediate or G_SETTIMG in any bank names them (the tex100 scout's scans).
//  - tools/dyntrace (viewer/scripts/sky4-trace/probes.tsv) on the six set-4 levels: gExpansionPak was 0 at every
//    collision_initMapBackground, every texIndex drawn lay in [face] + 0..71, and texture_getAddress never got
//    a block id.
//
// The reading comes from the files' own structure (sky4Structure), checked on every ROM:
//  - Palette: read as CI8 (texels 0x000-0x3FF, a 256-entry palette at 0x400), the highest index the texels use
//    is n - 1 where n is the number of non-zero palette entries, and entries n..255 are zero, in all 144 files.
//    Read as CI4 (the sky's other format: 16 colours at +0x400) the 0x200 tail would hold up to 252 colours that
//    no texel uses.
//  - Tile overlap: read as CI8 32x32 (TMEM-interleaved, as every sky tile), columns 30-31 of tile (col, row)
//    repeat columns 0-1 of tile (col + 1, row) and rows 30-31 repeat rows 0-1 of tile (col, row + 1): 30x30 tiles
//    with a 2-texel overlap, laid out as the faces (index = col * 12 + row). The test
//    (test/texture-evidence-sky4.test.ts) checks that no other reading of the bytes matches the horizontal
//    overlaps, with the decided faces of all seven sets as controls.
//  - Palette entry type: RGBA16, the type the sky draw sets (G_TT_RGBA16 in env_drawSkybox's other mode 0x08AC0F).
//    The files agree: every non-zero palette entry has bit 0 set (rgba16Opaque), the RGBA16 alpha bit, as in every
//    CI8 sky face of US, EU and debug (5 ECTS faces have a few transparent entries). Read as IA16 that bit is the low
//    bit of the alpha byte: about a hundred different alphas, all odd and most of them translucent, in a sky picture.

import type { Explorer } from '../../../core/explorer.ts';
import { FMT, SIZ } from '../../../n64/texels.ts';
import { levelDataTables } from '../../leveldata/datatables.ts';
import type { EvidenceModule, LoadStatus, Reading } from './types.ts';

export const SKY4_TILES = 72;
export const SKY4_FILE_SIZE = 0x600;
const COLS = 6;
const ROWS = 12;
const W = 32;
const PAL = 0x400;

export interface Sky4Block {
  /** Index of the set in gSkyTextureSets as the viewer reads it (4; ECTS, whose table differs: 6). */
  set: number;
  /** The face whose 72 tiles this block follows (0 or 1). */
  face: number;
  /** First id of the block: gSkyTextureSets[4][face] + 72. */
  first: number;
}

/**
 * The two blocks of this ROM: the one sky set whose face 1 starts 144 ids after face 0 (US, EU and debug: set 4;
 * the ECTS table has nine sets, and it is set 6 there), when all 144 files are 1536 bytes.
 */
export function sky4Blocks(ex: Explorer, sizes: ReadonlyMap<number, number>): Sky4Block[] | undefined {
  const sets = levelDataTables(ex).skyTextureSets ?? [];
  const hits = sets.map((s, i) => (s[1] - s[0] === 2 * SKY4_TILES ? i : -1)).filter((i) => i >= 0);
  if (hits.length !== 1) return undefined;
  const set = sets[hits[0]];
  const blocks = [0, 1].map((face) => ({ set: hits[0], face, first: set[face] + SKY4_TILES }));
  for (const b of blocks) for (let k = 0; k < SKY4_TILES; k++) if (sizes.get(b.first + k) !== SKY4_FILE_SIZE) return undefined;
  return blocks;
}

/** CI8 palette check: the texels use exactly the non-zero entries 0..n-1 and entries n..255 are zero. */
export function ci8PaletteFits(b: Uint8Array): boolean {
  let max = 0;
  for (let i = 0; i < PAL; i++) if (b[i] > max) max = b[i];
  for (let e = 0; e < 256; e++) {
    const zero = b[PAL + e * 2] === 0 && b[PAL + e * 2 + 1] === 0;
    if (zero !== e > max) return false;
  }
  return true;
}

/** Every non-zero entry of the 256-entry palette at `at` has bit 0 (the RGBA16 alpha bit) set. */
export function rgba16Opaque(b: Uint8Array, at = PAL): boolean {
  for (let e = 0; e < 256; e++) {
    const v = (b[at + e * 2] << 8) | b[at + e * 2 + 1];
    if (v !== 0 && !(v & 1)) return false;
  }
  return true;
}

/** RGBA16 colour of texel (x, y) of a CI8 32x32 tile stored TMEM-interleaved (odd rows word-swapped). */
const colour = (b: Uint8Array, x: number, y: number): number => {
  const i = b[y * W + (y & 1 ? x ^ 4 : x)];
  return (b[PAL + i * 2] << 8) | b[PAL + i * 2 + 1];
};

/** Two RGBA16 colours whose 5-bit red, green and blue each differ by at most 1 (two palettes' roundings). */
const near = (a: number, b: number): boolean =>
  Math.abs((a >> 11) - (b >> 11)) <= 1 && Math.abs(((a >> 6) & 31) - ((b >> 6) & 31)) <= 1 && Math.abs(((a >> 1) & 31) - ((b >> 1) & 31)) <= 1;

export interface Sky4Overlap {
  /** Adjacent tile pairs (left-right, top-bottom) of one block. */
  pairs: { h: number; v: number };
  /** Fraction of overlap texels whose colours match (`near`), over all pairs: left-right and top-bottom. */
  hEqual: number;
  vEqual: number;
  /** The lowest per-pair fraction. */
  hMin: number;
  vMin: number;
}

/**
 * The 2-texel overlap of a block read as CI8 32x32: columns 30-31 of tile k against columns 0-1 of tile k + 12,
 * rows 30-31 of tile k against rows 0-1 of tile k + 1 (k = col * 12 + row).
 */
export function sky4Overlap(tiles: Uint8Array[]): Sky4Overlap {
  let he = 0, hn = 0, ve = 0, vn = 0, hMin = 1, vMin = 1, hp = 0, vp = 0;
  for (let c = 0; c < COLS; c++)
    for (let r = 0; r < ROWS; r++) {
      const a = tiles[c * ROWS + r];
      if (c + 1 < COLS) {
        const b = tiles[(c + 1) * ROWS + r];
        let e = 0;
        for (let y = 0; y < W; y++) for (let j = 0; j < 2; j++) e += +near(colour(a, W - 2 + j, y), colour(b, j, y));
        he += e;
        hn += 2 * W;
        hMin = Math.min(hMin, e / (2 * W));
        hp++;
      }
      if (r + 1 < ROWS) {
        const b = tiles[c * ROWS + r + 1];
        let e = 0;
        for (let x = 0; x < W; x++) for (let j = 0; j < 2; j++) e += +near(colour(a, x, W - 2 + j), colour(b, x, j));
        ve += e;
        vn += 2 * W;
        vMin = Math.min(vMin, e / (2 * W));
        vp++;
      }
    }
  return { pairs: { h: hp, v: vp }, hEqual: he / hn, vEqual: ve / vn, hMin, vMin };
}

/** Lowest per-pair share of equal overlap texels that the module accepts (both directions). */
export const SKY4_MIN_PAIR_EQUAL = 0.9;

export interface Sky4Structure {
  blocks: (Sky4Block & { paletteFits: number; opaque: number; overlap: Sky4Overlap })[];
  /** Every file fits the CI8 palette and RGBA16 alpha-bit checks and every tile pair overlaps. */
  ok: boolean;
}

export function sky4Structure(ex: Explorer, sizes: ReadonlyMap<number, number>): Sky4Structure | undefined {
  const blocks = sky4Blocks(ex, sizes);
  if (!blocks) return undefined;
  const out = blocks.map((b) => {
    const tiles = Array.from({ length: SKY4_TILES }, (_, k) => ex.unpacked(`tex/${b.first + k}`));
    return { ...b, paletteFits: tiles.filter(ci8PaletteFits).length, opaque: tiles.filter((t) => rgba16Opaque(t)).length, overlap: sky4Overlap(tiles) };
  });
  const ok = out.every((b) => b.paletteFits === SKY4_TILES && b.opaque === SKY4_TILES && b.overlap.hMin >= SKY4_MIN_PAIR_EQUAL && b.overlap.vMin >= SKY4_MIN_PAIR_EQUAL);
  return { blocks: out, ok };
}

const hex = (n: number) => `0x${n.toString(16).toUpperCase()}`;

export const sky4: EvidenceModule = {
  key: 'sky4',
  readings(ctx): Reading[] {
    const s = sky4Structure(ctx.ex, ctx.sizes);
    if (!s?.ok) return [];
    // src: sky.c (gSkyTextureSets[4]); the reading from the files' palettes, alpha bits and tile overlaps (see the header).
    const info = ctx.plain(FMT.CI, SIZ.b8, W, W);
    const out: Reading[] = [];
    for (const b of s.blocks)
      for (let k = 0; k < SKY4_TILES; k++)
        out.push({
          id: b.first + k,
          kind: 'structure',
          src: `gSkyTextureSets[${b.set}][${b.face}] + ${SKY4_TILES + k} (block tile col ${Math.floor(k / ROWS)} row ${k % ROWS}): palette, RGBA16 alpha bits and 2-texel tile overlaps (evidence/sky4.ts)`,
          info,
          note: `one of 72 CI8 32x32 tiles (30x30 with a 2-texel overlap) after face ${b.face} of sky set ${b.set}; the sky code never draws them`,
        });
    return out;
  },
  status(ctx): LoadStatus[] {
    // The proof is for the US code (the decomp) and a US dyntrace run. EU has the same sky code and the same
    // gExpansionPak writer (the US functions relinked: test/texture-evidence-census-eu.test.ts); no trace ran on EU.
    const v = ctx.ex.version.id;
    if (v !== 'us' && v !== 'eu') return [];
    const blocks = sky4Blocks(ctx.ex, ctx.sizes);
    if (!blocks) return [];
    const out: LoadStatus[] = [];
    for (const b of blocks) {
      const proof =
        `gSkyTextureSets[4][${b.face}] + 72..143 (${hex(b.first)}-${hex(b.first + SKY4_TILES - 1)}): env_drawSkyFace loads only [face] + 0..71; ` +
        'the only paths to these ids are the gExpansionPak loops of collision_initMapBackground and env_setSky, and gExpansionPak is only ever set to 0 ' +
        '(heap_clearExpansionPak); no .data word, code immediate or G_SETTIMG names them; ' +
        (v === 'us'
          ? 'dyntrace (viewer/scripts/sky4-trace/probes.tsv) on the six set-4 levels: gExpansionPak 0 at every sky setup, no texture_getAddress of these ids'
          : 'EU: the same code, relinked (test/texture-evidence-census-eu.test.ts); no trace ran on EU');
      for (let k = 0; k < SKY4_TILES; k++) out.push({ id: b.first + k, status: 'never-loaded', proof });
    }
    return out;
  },
};
