// The texture-info index: the format, size and palette of every texture-pool item, recovered from the
// game's own uses of it. A pool file is bare texels with the palette appended (CI8: last 0x200 bytes, CI4:
// last 0x20 bytes); nothing in it says how to read it.
//
// Evidence, strongest first:
//  1. .data tables that describe textures by asset id: TextureDesc, Texture and HudSprite structs
//     (include/structs.h; game/Texture/TextureTables/texturetables.c and friends); and, ranked with them,
//     the ids the code names itself and loads with its own tile setup (codetex.ts).
//  2. The skybox tile sets gSkyTextureSets (game/Env/Sky/sky.c): 72 tiles of 64x32 per face, CI8 or CI4.
//  3. Display lists in model files: every segment-0 G_SETTIMG names a texture (texture_resolveDl,
//     game/Texture/TextureLoad/textureload.c), and the G_SETTILE / G_LOADBLOCK / G_SETTILESIZE /
//     G_LOADTLUT around it give its format, row length, height and palette.
//  4. The evidence modules (evidence/*.ts, seam in evidence/types.ts): more code paths ported, and below every use
//     by the game the weak kinds (a byte-identical twin, a prototype version, the file's own structure), which
//     count as covered only for a texture the game is proven never to draw.
// Each candidate must account for the file's exact unpacked size, or it is rejected. When the fitting
// candidates of the deciding rank disagree, the reading with the most uses wins (ties: the smoother image),
// and the entry is marked as conflicting. When no candidate survives, the index guesses from the size alone
// and says so; guessed readings are shown but not counted as covered.

import type { Explorer } from '../../core/explorer.ts';
import { s16, u16, u32, u8 } from '../../core/bytes.ts';
import { rzipSize } from '../../core/rzip.ts';
import { walkTextureState, type TileUse } from '../../n64/texwalk.ts';
import { FMT, SIZ, SIZ_BITS, formatName, paletteBytes, validFormat, type TlutType } from '../../n64/texels.ts';
import type { DlImage, DlTile } from '../../n64/dl.ts';
import { CODE_TEXTURE_TABLES, CODE_TEXTURES, codeReadingId, codeTextureId, PROTO_CODE_TEXTURES } from './codetex.ts';
import { readGameTables, TEXTURE_TABLES_SIZE, textureWord } from '../../runtime/tables.ts';
import { hudSpriteDraws } from './hudtex.ts';
import { sprite2dTiles } from './sprite2dtex.ts';
import { CODE_BINDS, codeBindIds, codeBindModel, runtimeTextureUses } from './runtimetex.ts';
import { decodeTexture, roughness } from './decode.ts';
import { loadVerdict, provenNotDrawn, WEAK_KINDS, type Doubt, type EvidenceCtx, type EvidenceModule, type LoadStatus, type UnreadTail } from './evidence/types.ts';
import { sky4 } from './evidence/sky4.ts';
import { hudfront } from './evidence/hudfront.ts';
import { named } from './evidence/named.ts';
import { twins } from './evidence/twins.ts';
import { mipchain } from './evidence/mipchain.ts';
import { ciplain } from './evidence/ciplain.ts';
import { census } from './evidence/census.ts';
import { drawsImagePanel } from './evidence/protocensus.ts';

/**
 * The evidence modules (evidence/*.ts), run after the sources below and before the readings are resolved. One line
 * each. The census comes last: its load statuses apply to the readings of every module before it.
 */
const EVIDENCE_MODULES: EvidenceModule[] = [sky4, hudfront, named, twins, mipchain, ciplain, census];

export { loadVerdict, provenNotDrawn, WEAK_KINDS };

/** 'colour+i4': fmt 5 of TextureDesc/Texture, an RGBA16 image followed by an I4 image of the same size. */
export type Layout = 'plain' | 'colour+i4';

export interface TexInfo {
  fmt: number;
  siz: number;
  w: number;
  h: number;
  /** Frames stored back to back in this one file (sprite_loadTexture steps by the frame size). */
  frames: number;
  /** Mipmap levels stored, the full-size one included (each level halves w and h, down to 1). */
  mips: number;
  layout: Layout;
  /** Bytes from one texel row to the next. */
  stride: number;
  /** Odd rows stored word-swapped, ready for a dxt = 0 G_LOADBLOCK (see n64/texels.ts). */
  interleaved: boolean;
  /** CI only: the palette entry format. */
  tlut?: TlutType;
}

/** A guessed reading; `prior` marks one that other textures of the same size are known to use. */
export interface Candidate {
  info: TexInfo;
  why: string;
  prior?: boolean;
}

export type EvidenceKind =
  | 'table'
  | 'code'
  | 'sky'
  | 'dl'
  | 'dl-runtime'
  | 'trace'
  | 'dl-table'
  | 'same-bytes'
  | 'prototype'
  | 'structure'
  | 'size';

/**
 * Evidence ranks, strongest first; the kinds within one rank are weighed together. 'dl-runtime' is the
 * tile state of a display list that samples a segment the game code binds to the texture (runtimetex.ts):
 * the same kind of evidence as a segment-0 load, so it ranks with 'dl'. 'dl-table' is weaker: a character's
 * texture-table entry that no ported code picks, read with the tile of one of the four segments the table
 * can be bound to, at the size the table records. 'trace' is the tile state of the game's own display list in a
 * tools/dyntrace RAM dump: a display list like the others, so it ranks with 'dl'.
 *
 * Below every use by the game come the weak kinds (WEAK_KINDS, evidence/types.ts): 'same-bytes' (a byte-identical
 * twin of a texture this ROM decides) and 'prototype' (the same bytes decided in another version), then 'structure'
 * (a test on the bytes alone: a mip chain whose levels agree, the odd-row word swap, tile overlaps). They say how a
 * file reads, not that the game reads it. A texture that only they decide is counted as covered only when a load
 * status proves the game never draws it and the reading is unambiguous (TexIndexEntry.uncounted).
 */
export const EVIDENCE_RANKS: EvidenceKind[][] = [
  ['table', 'code'],
  ['sky'],
  ['dl', 'dl-runtime', 'trace'],
  ['dl-table'],
  ['same-bytes', 'prototype'],
  ['structure'],
];

/** Plain names of the evidence kinds, for the view. */
export const EVIDENCE_LABELS: Record<EvidenceKind, string> = {
  table: 'a .data texture table',
  code: 'game code that loads it',
  sky: 'the skybox tables',
  dl: 'a display list',
  'dl-runtime': 'a display list, through a segment the game code binds',
  'dl-table': "a display list, through a segment the model's texture table is bound to",
  trace: "the game's own display list, captured by a dyntrace run",
  'same-bytes': 'a byte-identical texture whose reading is decided',
  prototype: 'the same bytes, decided in another version of the game',
  structure: "the file's own structure (a test on the bytes)",
  size: 'the file size',
};

export interface Evidence {
  kind: EvidenceKind;
  /** Where it was found (the first use): 'TextureDesc @.data+0x1234', 't/4/12 @0x1A8', ... */
  src: string;
  info: TexInfo;
  /** The candidate accounts for every byte of the file. */
  fits: boolean;
  /** How many uses of this kind gave this same reading. */
  uses: number;
  /** Extra detail, e.g. a tile that samples fewer columns than the stored rows hold. */
  note?: string;
  /**
   * A texturetables.c TextureDesc whose reading the file's size contradicts: shown with the texture, never used
   * to decide it (not even by taking the height from the size).
   */
  misfit?: boolean;
  /** The reading covers the first `tail.at` bytes; no load of the game reads the rest (evidence/types.ts Reading.tail). */
  tail?: UnreadTail;
}

export interface TexIndexEntry {
  index: number;
  size: number;
  info: TexInfo;
  /** No evidence fits: info is a guess from the size. */
  guess: boolean;
  /** Fitting uses of the deciding rank disagree; info is the majority (or smoothest) reading. */
  conflict?: string;
  /** The kind of the evidence that decided the reading (not set for guesses). */
  decidedBy?: EvidenceKind;
  /** For guesses: readings that fit the size, most likely first (decode() scores them on the pixels). */
  candidates?: Candidate[];
  evidence: Evidence[];
  notes: string[];
  /** What the evidence modules say about whether the game loads this texture, each with its proof. */
  load?: LoadStatus[];
  /** Reasons the evidence modules give why a weak reading of this texture is ambiguous. */
  doubts?: Doubt[];
  /**
   * Decided only by a weak kind (WEAK_KINDS), and not counted as covered: the text says why (no proof that the game
   * never draws it, or an ambiguous reading). The reading is shown with a badge.
   */
  uncounted?: string;
  /**
   * Decided only by a weak kind and counted as covered: the proof that the game never draws the texture
   * (loadVerdict), so that no draw can read it another way.
   */
  unused?: string;
  /** The deciding reading covers the first `at` bytes; the rest is never read by the game (identified dead data). */
  unreadTail?: UnreadTail;
  /**
   * Bytes of the reading that no use found reads (the height came from the file size, and the uses of the deciding
   * rank load fewer rows): not counted as covered, and not dead data (nothing proves that no load reads them).
   */
  unreadRows?: { start: number; end: number; why: string };
}

/** One entry of gParticleTexInfos (include/structs.h ParticleTexInfo). */
export interface ParticleTexInfo {
  flags: number;
  frameCount: number;
  frameSize: number;
  scaleX: number;
  scaleY: number;
  width: number;
  unk9: number;
}

export interface TextureIndex {
  entries: Map<number, TexIndexEntry>;
  /** VRAM of the game .data, when known or recovered from gSkyTextureSets. */
  dataVram?: number;
  /** .data offset of gSkyTextureSets, when found. */
  skySetsAt?: number;
  skySets?: number[][];
  /** .data offset of gParticleTexInfos and its entries, when found. */
  particleAt?: number;
  particles?: ParticleTexInfo[];
  /** Count of entries per deciding evidence kind (or 'guess'). */
  stats: Record<string, number>;
  /** Problems met while building (shown as decode warnings). */
  issues: string[];
}

export const TEXTURE_INDEX_KEY = 'texture-index';

/** Retail banks whose files hold display lists (models, levels, attachments, ...); matched by asset.bank. */
export const DL_BANKS = [0x01, 0x03, 0x04, 0x06, 0x09, 0x10, 0x11];

const TEX_INDEX_MASK = 0x3fffff; // texture_resolveDl: the low 22 bits of a segment-0 address are the index

/** Bytes per row once the TMEM rows are padded to whole 64-bit words (dxt = 0 loads copy TMEM rows as stored). */
export const paddedRow = (siz: number, w: number): number => Math.ceil((w * SIZ_BITS[siz]) / 64) * 8;

/** Bytes one frame of `i` takes. */
export function frameBytes(i: TexInfo): number {
  if (i.layout === 'colour+i4') return i.w * i.h * 2 + Math.ceil((i.w * i.h) / 2);
  let n = i.stride * i.h;
  for (let k = 1; k < i.mips; k++) n += paddedRow(i.siz, Math.max(1, i.w >> k)) * Math.max(1, i.h >> k);
  return n;
}

/** Byte offset and size of mip level k within a frame. */
export function mipLevel(i: TexInfo, k: number): { at: number; w: number; h: number; stride: number } {
  let at = 0;
  for (let j = 0; j < k; j++) at += j === 0 ? i.stride * i.h : paddedRow(i.siz, Math.max(1, i.w >> j)) * Math.max(1, i.h >> j);
  const w = Math.max(1, i.w >> k), h = Math.max(1, i.h >> k);
  return { at, w, h, stride: k === 0 ? i.stride : paddedRow(i.siz, w) };
}

/** The same reading with the number of mip levels that makes it fill `size` bytes, if any. */
export function withMips(i: TexInfo, size: number): TexInfo | undefined {
  if (i.layout !== 'plain' || i.frames !== 1) return infoBytes(i) === size ? i : undefined;
  for (let m = 1; m <= 11; m++) {
    const c = { ...i, mips: m };
    const n = infoBytes(c);
    if (n === size) return c;
    if (n > size) break;
  }
  return undefined;
}

/** Bytes the whole file takes under `i`: the frames, then the palette for CI. */
export const infoBytes = (i: TexInfo): number => i.frames * frameBytes(i) + (i.layout === 'plain' ? paletteBytes(i.fmt, i.siz) : 0);

export function describeInfo(i: TexInfo): string {
  const f = i.layout === 'colour+i4' ? 'RGBA16+I4' : formatName(i.fmt, i.siz);
  return `${f} ${i.w}x${i.h}${i.mips > 1 ? ` +${i.mips - 1} mips` : ''}${i.frames > 1 ? ` x${i.frames} frames` : ''}${i.fmt === FMT.CI && i.tlut === 'ia16' ? ' (IA16 palette)' : ''}`;
}

export const sameInfo = (a: TexInfo, b: TexInfo): boolean =>
  a.fmt === b.fmt && a.siz === b.siz && a.w === b.w && a.h === b.h && a.frames === b.frames && a.mips === b.mips && a.layout === b.layout &&
  a.stride === b.stride && a.interleaved === b.interleaved && (a.tlut ?? '') === (b.tlut ?? '');

function plainInfo(fmt: number, siz: number, w: number, h: number, frames = 1, tlut?: TlutType): TexInfo {
  return { fmt, siz, w, h, frames, mips: 1, layout: 'plain', stride: paddedRow(siz, w), interleaved: true, tlut: fmt === FMT.CI ? tlut ?? 'rgba16' : undefined };
}

/** TextureDesc/Texture/HudSprite fmt (0-5) and siz as an info; fmt 5 is the colour image plus a 4-bit tile. */
export function tableInfo(fmt: number, siz: number, w: number, h: number, frames: number): TexInfo | undefined {
  if (fmt === 5) return siz === SIZ.b16 ? { ...plainInfo(FMT.RGBA, SIZ.b16, w, h, frames), layout: 'colour+i4' } : undefined;
  if (!validFormat(fmt, siz) || fmt === FMT.YUV) return undefined;
  return plainInfo(fmt, siz, w, h, frames);
}

// ---- the build ------------------------------------------------------------------------------------

export function buildTextureIndex(ex: Explorer): TextureIndex {
  const issues: string[] = [];
  const sizes = new Map<number, number>();
  for (const t of ex.pool?.items ?? []) if (!t.empty) sizes.set(t.index, rzipSize(ex.rom, t.rom.start));
  const ev = new Map<number, Evidence[]>();
  const add = (id: number, kind: EvidenceKind, src: string, info: TexInfo, note?: string, misfit?: boolean, tail?: UnreadTail) => {
    const size = sizes.get(id);
    if (size === undefined || info.w <= 0 || info.h <= 0 || info.w > 1024 || info.h > 1024) return;
    const list = ev.get(id) ?? ev.set(id, []).get(id)!;
    // A reading with an unread tail fits when it takes exactly the bytes before the tail (no mip chain is added).
    if (tail) {
      const fits = tail.at > 0 && tail.at < size && infoBytes(info) === tail.at;
      if (list.length < 24) list.push({ kind, src, info, fits, uses: 1, note, tail: fits ? tail : undefined });
      return;
    }
    // A width that does not fill whole 64-bit TMEM words (a 1-texel-wide RGBA16 Texture, say) still has its
    // rows stored a TMEM row apart: read the whole stored row, so no stored texel goes unread.
    if (info.layout === 'plain' && info.stride * 8 > info.w * SIZ_BITS[info.siz] && info.interleaved) {
      const w = (info.stride * 8) / SIZ_BITS[info.siz];
      note = [note, `the stored rows hold ${w} texels; ${src.split(' @')[0]} says ${info.w} wide`].filter(Boolean).join('; ');
      info = { ...info, w };
    }
    // src: the mip chain follows the full-size image (the display lists load it with the base level in
    // one G_LOADBLOCK and point render tiles 1.. at the smaller levels).
    const fit = withMips(info, size);
    const same = list.find((e) => e.kind === kind && sameInfo(e.info, fit ?? info));
    if (same) {
      same.uses++;
      return;
    }
    if (list.length >= 24) return;
    list.push({ kind, src, info: fit ?? info, fits: !!fit, uses: 1, note, misfit: misfit && !fit ? true : undefined });
  };

  const data = ex.game.data;
  let dataVram = ex.game.dataVram;
  let skySetsAt: number | undefined;
  let skySets: number[][] | undefined;
  let particleAt: number | undefined;
  let particles: ParticleTexInfo[] | undefined;
  if (data) {
    const sky = findSkySets(data, sizes);
    if (sky) {
      skySetsAt = sky.at;
      skySets = sky.sets;
      if (dataVram === undefined) dataVram = sky.vram;
    }
    try {
      const unitAt = readGameTables(ex.game, ex.version).textureTablesAt;
      scanDataTables(data, dataVram, sizes, add, unitAt >= 0 ? { at: unitAt, size: TEXTURE_TABLES_SIZE } : undefined);
    } catch (e) {
      issues.push(`.data texture tables: ${(e as Error).message}`);
    }
    const p = findParticleTexInfos(ex, data);
    if (p) {
      particleAt = p.at;
      particles = p.list;
    }
  }
  // src: game/Hud/HudOverlay/hudoverlay.c:hud_drawImagePanel - the ids of bank 1D are drawn through
  // gHudImagePanelSprite (RGBA16, 64x22) by hud_drawSprite, which streams a bigger texture as stacked 64x22 tiles.
  // ECTS has no hud_drawImagePanel draw (evidence/protocensus.ts imagePanel), so there bank 1D names no use.
  const panel = ex.retailNode([0x1d]);
  const panelAsset = ex.retailAsset([0x1d]);
  if (panel && !panel.isTable && !panel.empty && panelAsset && drawsImagePanel(ex.version.id)) {
    try {
      const b = ex.unpacked(panelAsset);
      for (let i = 0; i + 1 < b.length; i += 2) {
        const id = u16(b, i);
        const size = sizes.get(id);
        if (id && size && size % (64 * 22 * 2) === 0) add(id, 'table', `bank 1D entry ${i / 2} (gHudImagePanelSprite)`, plainInfo(FMT.RGBA, SIZ.b16, 64, size / 128));
      }
    } catch (e) {
      issues.push(`bank 1D: ${(e as Error).message}`);
    }
  }

  // src: hudoverlay.c:hud_drawSprite - a grid of `tiles` w x h tiles streamed from `first`: a file over 0x1000
  // bytes holds several tiles stacked; then the next id.
  const addTiles = (first: number, one: TexInfo, tiles: number, src: string) => {
    const tile = infoBytes(one);
    for (let n = 0, id = first; n < tiles; id++) {
      const size = sizes.get(id);
      const k = size && size % tile === 0 ? size / tile : 0;
      if (!k) break;
      add(id, 'code', tiles > 1 ? `${src}, tile ${n}${k > 1 ? `-${n + k - 1}` : ''}` : src, { ...one, h: one.h * k });
      n += k;
    }
  };
  // The ids the code names itself (codetex.ts), each with the tile setup of its call site.
  // A prototype gets the reading only where its own code draws the texture (codetex.ts CODE_TEXTURES_NOT_DRAWN).
  for (const c of CODE_TEXTURES) {
    const first = codeReadingId(ex.version.id, c.id);
    if (first === undefined) continue;
    const one = plainInfo(c.fmt, c.siz, c.w, c.h);
    if (!c.tiles) add(first, 'code', c.src, one);
    else addTiles(first, one, c.tiles, c.src);
  }
  // The textures that only a prototype's own code draws, with its tile setup (codetex.ts PROTO_CODE_TEXTURES).
  for (const c of PROTO_CODE_TEXTURES[ex.version.id] ?? [])
    for (let k = 0; k < c.count; k++) add(c.id + k, 'code', `${c.src} (frame ${k})`, plainInfo(c.fmt, c.siz, c.w, c.h));
  // Id words of texturetables.c that code loads with its own tile setup.
  {
    const tables = readGameTables(ex.game, ex.version);
    for (const t of CODE_TEXTURE_TABLES)
      for (let k = 0; k < t.count; k++) {
        const id = textureWord(tables, t.vram + k * 4);
        if (id !== undefined) add(id, 'code', `${t.src} (${t.name}[${k}])`, plainInfo(t.fmt, t.siz, t.w, t.h));
      }
  }
  // HUD sprites whose ids are in .data tables (hudtex.ts).
  try {
    for (const h of hudSpriteDraws(ex, (id) => sizes.has(id))) {
      const one = tableInfo(h.fmt, h.siz, h.w, h.h, 1);
      if (one) addTiles(h.first, one, h.tiles, h.src);
    }
  } catch (e) {
    issues.push(`HUD sprite tables: ${(e as Error).message}`);
  }
  // 2D screen sprites cut into one texture per tile (sprite2dtex.ts).
  for (const t of sprite2dTiles(ex)) {
    const one = tableInfo(t.fmt, t.siz, t.w, t.h, 1);
    if (one) add(t.id, 'code', t.src, one);
  }

  // src: game/Env/Sky/sky.c:env_drawSkybox - per face a 6 x 12 grid of 60x30 tiles (gSkyFaces 360x360), each
  // drawn from a 64x32 texture: CI8 (palette at +0x800) or CI4 (palette at +0x400), RGBA16 TLUT (other
  // mode 0x08AC0F), loaded with a dxt = 0 G_LOADBLOCK.
  if (skySets) {
    skySets.forEach((set, s) =>
      set.forEach((first, face) => {
        for (let k = 0; k < 72; k++) {
          const id = first + k;
          const size = sizes.get(id);
          const src = `gSkyTextureSets[${s}][${face}] tile ${k}`;
          if (size === 0xa00) add(id, 'sky', src, plainInfo(FMT.CI, SIZ.b8, 64, 32));
          else if (size === 0x420) add(id, 'sky', src, plainInfo(FMT.CI, SIZ.b4, 64, 32));
        }
      }),
    );
    // src: sky.c:env_drawSkyFace - with gSkyReplaceTiles set, set 1 face 2 draws &AssetSym_1673[col * 3 + row - 10] for rows
    // 4-6 of columns 2-3: six more tiles, loaded the same way.
    for (let k = 0; k < 6; k++) {
      const id = codeTextureId(ex.version.id, 0x1673 + k);
      const size = id === undefined ? undefined : sizes.get(id);
      const src = `sky.c:env_drawSkyFace (&D_1673[${k}])`;
      if (size === 0xa00) add(id!, 'sky', src, plainInfo(FMT.CI, SIZ.b8, 64, 32));
      else if (size === 0x420) add(id!, 'sky', src, plainInfo(FMT.CI, SIZ.b4, 64, 32));
    }
  }

  // src: game/Texture/TextureLoad/textureload.c:texture_resolveDl, applied to the display lists that
  // modelload.c, levelmodels.c, attachment.c, ... resolve; also the static Gfx lists in the game's .data.
  if (data) walkTextureState(data, (u, at) => {
    const r = dlEvidence(u, sizes);
    if (r) add(r.id, 'dl', `game .data+0x${at.toString(16).toUpperCase()}`, r.info, r.note);
  });
  for (const a of ex.assets.values()) {
    if (!a.path || typeof a.bank !== 'number' || !DL_BANKS.includes(a.bank)) continue;
    let buf: Uint8Array;
    try {
      buf = ex.unpacked(a);
    } catch {
      continue;
    }
    walkTextureState(buf, (u, at) => {
      const r = dlEvidence(u, sizes);
      if (r) add(r.id, 'dl', `${a.id} @0x${at.toString(16).toUpperCase()}`, r.info, r.note);
    });
  }

  // Models whose segments the HUD and text code bind themselves (runtimetex.ts CODE_BINDS): the tile state of each
  // load from such a segment, for each texture bound there.
  {
    const tables = readGameTables(ex.game, ex.version);
    for (const b of CODE_BINDS) {
      const index = codeBindModel(ex.version.id, b.index);
      const a = index === undefined ? undefined : ex.retailAsset([b.bank, index]);
      if (!a) continue;
      let buf: Uint8Array;
      try {
        buf = ex.unpacked(a);
      } catch {
        continue;
      }
      const ids = codeBindIds(b, ex.version.id, tables, dataVram);
      walkTextureState(buf, (u, at) => {
        for (const seg of b.segs)
          for (const id of ids) {
            const r = dlEvidence(u, sizes, { id, seg });
            if (r) add(r.id, 'dl-runtime', `${a.id} @0x${at.toString(16).toUpperCase()} segment ${seg} (${b.src})`, r.info, r.note);
          }
      });
    }
  }

  // Segment-bound loads: the textures game code binds to a segment, read with the tile state of the display
  // lists that sample that segment (runtimetex.ts).
  let runtimeSkipped = 0;
  // Every version: the retail formats run on all four ROMs through the version bank maps (asset.bank).
  {
    try {
      for (const u of runtimeTextureUses(ex, sizes, issues)) {
        const r = imageReading(u.image, u.tile, u.ownPalette);
        if (!r) continue;
        // The segment holds this texture only when the tile reads it at the width the texture table records;
        // the table's height is the texture's own (a block load of a mip chain reads as a taller image).
        if (u.tableSize) {
          // A table width that does not fill whole 64-bit TMEM words is stored padded (a 44-texel CI8 row takes 48
          // bytes): the tile's row is then the padded table width.
          const wide = r.info.w === u.tableSize.w || (r.info.w > u.tableSize.w && r.info.stride === paddedRow(r.info.siz, u.tableSize.w));
          const fit = wide && withMips({ ...r.info, h: u.tableSize.h }, sizes.get(u.id) ?? -1);
          if (!fit) {
            runtimeSkipped++;
            continue;
          }
          r.info = { ...r.info, h: u.tableSize.h };
        }
        add(u.id, u.weak ? 'dl-table' : 'dl-runtime', u.src, r.info, r.note);
      }
    } catch (e) {
      issues.push(`dl-runtime: ${(e as Error).message}`);
    }
  }

  // The evidence modules (evidence/*.ts): their readings, then what they know about loads and about ambiguity.
  const loads = new Map<number, LoadStatus[]>();
  const doubts = new Map<number, Doubt[]>();
  {
    const ctx: EvidenceCtx = { ex, sizes, tables: readGameTables(ex.game, ex.version), dataVram, plain: plainInfo };
    for (const m of EVIDENCE_MODULES) {
      try {
        for (const r of m.readings(ctx)) add(r.id, r.kind, r.src, r.info, r.note, undefined, r.tail);
        for (const s of m.status?.(ctx) ?? []) if (sizes.has(s.id)) (loads.get(s.id) ?? loads.set(s.id, []).get(s.id)!).push({ ...s, by: m.key });
        for (const d of m.doubts?.(ctx) ?? []) if (sizes.has(d.id)) (doubts.get(d.id) ?? doubts.set(d.id, []).get(d.id)!).push({ ...d, by: m.key });
      } catch (e) {
        issues.push(`evidence module ${m.key}: ${(e as Error).message}`);
      }
    }
    for (const [id, st] of loads) {
      const v = loadVerdict(st);
      if (v.contradiction) issues.push(`texture ${id}: ${v.contradiction}`);
    }
  }

  // Resolve.
  const entries = new Map<number, TexIndexEntry>();
  const stats: Record<string, number> = {};
  const unresolved: number[] = [];
  for (const [id, size] of sizes) {
    const list = ev.get(id) ?? [];
    const notes: string[] = [];
    let pick: Evidence | undefined;
    let conflict: string | undefined;
    let unreadRows: TexIndexEntry['unreadRows'];
    for (const rank of EVIDENCE_RANKS) {
      const fitting = list.filter((e) => rank.includes(e.kind) && e.fits);
      if (fitting.length) {
        const r = decide(fitting, () => {
          try {
            return ex.unpacked(`tex/${id}`);
          } catch {
            return undefined;
          }
        });
        pick = r.pick;
        conflict = r.conflict;
        break;
      }
      // Format and width known but the height disagrees (a partial tile of a big image, a tile size that
      // wraps, a tile taller than the rows the game samples): take the height from the size.
      for (const e of list.filter((x) => rank.includes(x.kind) && x.info.frames === 1 && !x.misfit)) {
        const pal = e.info.layout === 'plain' ? paletteBytes(e.info.fmt, e.info.siz) : 0;
        const per = frameBytes({ ...e.info, h: 1 });
        if (per > 0 && size > pal && (size - pal) % per === 0) {
          const info = { ...e.info, h: (size - pal) / per };
          notes.push(`height ${info.h} taken from the file size (${e.src} says ${e.info.h})`);
          // The unread-tail rule: a use reads only its rows. When every use of this shape reads fewer rows than the
          // file holds, the rows after them are read by no use found. They are not counted (no proof says that no
          // load reads them, so they are not dead data either).
          const same = list.filter((x) => !WEAK_KINDS.includes(x.kind) && x.info.frames === 1 && x.info.fmt === e.info.fmt && x.info.siz === e.info.siz && x.info.w === e.info.w && x.info.stride === e.info.stride && x.info.layout === e.info.layout);
          const drawn = same.length ? Math.max(...same.map((x) => x.info.h)) : info.h;
          if (drawn < info.h) {
            const why = `the uses read rows 0-${drawn - 1} (${drawn * per} bytes${pal ? ' and the palette' : ''}); no use found reads rows ${drawn}-${info.h - 1} (bytes ${drawn * per}-${info.h * per - 1}): not counted`;
            unreadRows = { start: drawn * per, end: info.h * per, why };
            notes.push(why);
          }
          pick = { ...e, info, fits: true };
          break;
        }
      }
      if (pick) break;
    }
    if (pick) {
      if (pick.note) notes.push(pick.note);
      const others = list.filter((e) => e.fits && !sameInfo(e.info, pick!.info));
      if (others.length && !conflict)
        notes.push(`weaker evidence also fits other readings: ${[...new Set(others.map((e) => `${describeInfo(e.info)} (${e.kind})`))].join(', ')}`);
      const bad = list.filter((e) => !e.fits && e.kind === 'dl');
      if (bad.length && !list.some((e) => e.fits && e.kind === 'dl'))
        notes.push(`${bad.length} display-list use(s) do not fit the size (e.g. ${describeInfo(bad[0].info)} at ${bad[0].src})`);
      const load = loads.get(id);
      const doubt = doubts.get(id);
      let uncounted: string | undefined;
      let unused: string | undefined;
      if (WEAK_KINDS.includes(pick.kind)) {
        // The counting rule (evidence/types.ts): proven never drawn, and an unambiguous reading.
        const v = loadVerdict(load);
        const others = list.filter((e) => e.fits && WEAK_KINDS.includes(e.kind) && !sameInfo(e.info, pick!.info));
        const label = `decided only by ${EVIDENCE_LABELS[pick.kind]}`;
        if (!v.notDrawn) uncounted = `${label}, and nothing proves that the game never draws it (${v.why}): not counted as covered`;
        else if (conflict || others.length)
          uncounted = `${label}, and the readings disagree (${[...new Set([pick, ...others].map((e) => `${describeInfo(e.info)} by ${e.kind}`))].join(' against ')}): not counted as covered`;
        else if (doubt?.length) uncounted = `${label}, and the reading is in doubt (${doubt.map((d) => d.why).join('; ')}): not counted as covered`;
        else unused = v.why;
      }
      if (pick.tail) notes.push(`bytes ${pick.tail.at}-${size - 1} are never read by the game: ${pick.tail.proof}`);
      entries.set(id, { index: id, size, info: pick.info, guess: false, conflict, decidedBy: pick.kind, evidence: list, notes, load, doubts: doubt, uncounted, unused, unreadTail: pick.tail, unreadRows });
      stats[pick.kind] = (stats[pick.kind] ?? 0) + 1;
      if (uncounted) stats.uncounted = (stats.uncounted ?? 0) + 1;
      if (conflict) stats.conflict = (stats.conflict ?? 0) + 1;
    } else unresolved.push(id);
  }
  // Guesses: the most common resolved readings of the same file size, then generic shapes.
  const priors = sizePriors(entries.values());
  for (const id of unresolved) {
    const size = sizes.get(id)!;
    const list = ev.get(id) ?? [];
    const candidates = guessCandidates(size, priors.get(size));
    const notes = [`no use of this texture was found that fits its ${size} bytes; the reading is a guess`];
    if (list.length) notes.push(`uses that do not fit: ${[...new Set(list.map((e) => `${describeInfo(e.info)} (${e.src})`))].slice(0, 3).join('; ')}`);
    entries.set(id, { index: id, size, info: candidates[0].info, guess: true, candidates, evidence: list, notes, load: loads.get(id), doubts: doubts.get(id) });
    stats.guess = (stats.guess ?? 0) + 1;
  }
  return { entries, dataVram, skySetsAt, skySets, particleAt, particles, stats, issues };
}

export interface Prior {
  info: TexInfo;
  /** Resolved textures of this size read this way. */
  n: number;
}

/**
 * Per file size, the readings of resolved single-frame textures and how many use each. Priors are readings the
 * game describes: not guesses, and not readings that only a weak kind decides (WEAK_KINDS: a twin, a prototype,
 * the file's structure), counted or not. So an evidence module's reading never reorders the guesses of other files.
 */
export function sizePriors(entries: Iterable<TexIndexEntry>): Map<number, Prior[]> {
  const m = new Map<number, Map<string, Prior>>();
  for (const e of entries) {
    if (e.guess || e.uncounted || (e.decidedBy && WEAK_KINDS.includes(e.decidedBy)) || e.info.frames !== 1) continue;
    const bySize = m.get(e.size) ?? m.set(e.size, new Map()).get(e.size)!;
    const k = readingKey(e.info);
    const c = bySize.get(k) ?? bySize.set(k, { info: e.info, n: 0 }).get(k)!;
    c.n++;
  }
  return new Map([...m].map(([size, p]) => [size, [...p.values()].sort((a, b) => b.n - a.n)]));
}

const shapeCache = new Map<number, TexInfo[]>();

/** Readings for a texture with no fitting evidence: up to 6 priors of its size, then the shapes that fit. */
export function guessCandidates(size: number, priors: Prior[] = []): Candidate[] {
  const candidates: Candidate[] = [];
  for (const c of priors.slice(0, 6)) candidates.push({ info: c.info, why: `the reading of ${c.n} other texture(s) of ${size} bytes`, prior: true });
  const shapes = shapeCache.get(size) ?? shapeCache.set(size, shapesFor(size)).get(size)!;
  for (const info of shapes) if (!candidates.some((c) => sameInfo(c.info, info))) candidates.push({ info, why: 'a shape that uses every byte' });
  if (!candidates.length) candidates.push({ info: genericGuess(size), why: 'no shape fits; bytes shown as I8' });
  return candidates;
}

const readingKey = (i: TexInfo): string => `${describeInfo(i)}${i.interleaved ? '' : ' linear'} /${i.stride}`;

/**
 * Picks among fitting evidence of one rank: the reading with the most uses; on a tie, the one whose image is
 * smoothest (roughness, decode.ts). Returns a description of the disagreement when there is one.
 */
export function decide(fitting: Evidence[], bytes: () => Uint8Array | undefined): { pick: Evidence; conflict?: string } {
  const groups = new Map<string, { first: Evidence; uses: number; kinds: Set<string> }>();
  for (const e of fitting) {
    const k = readingKey(e.info);
    const g = groups.get(k) ?? groups.set(k, { first: e, uses: 0, kinds: new Set() }).get(k)!;
    g.uses += e.uses;
    g.kinds.add(e.kind);
  }
  if (groups.size === 1) return { pick: fitting[0] };
  // A block load that carries a whole mip chain makes a use without a tile height read as one tall image
  // (32x43 for 32x32 + 16x16 + 8x8 + 4x4); a use that bounds the height and finds the chain explains the
  // same bytes better. Count such uses for the mip reading.
  for (const [k, g] of groups) {
    if (g.first.info.mips !== 1) continue;
    const m = [...groups.values()].find((x) => x.first.info.mips > 1 && sameInfo({ ...x.first.info, h: g.first.info.h, mips: 1 }, g.first.info));
    if (m) {
      m.uses += g.uses;
      for (const kind of g.kinds) m.kinds.add(kind);
      groups.delete(k);
    }
  }
  if (groups.size === 1) return { pick: [...groups.values()][0].first };
  const list = [...groups.values()].sort((a, b) => b.uses - a.uses);
  const top = list.filter((g) => g.uses === list[0].uses);
  let chosen = top[0];
  let how = 'most uses';
  if (top.length > 1) {
    const b = bytes();
    if (b) {
      const score = (g: (typeof top)[0]) => roughness(decodeTexture(b, g.first.info).frames[0]);
      const scored = top.map((g) => ({ g, s: score(g) })).sort((x, y) => x.s - y.s);
      chosen = scored[0].g;
      how = 'tied on uses; least noisy image';
    } else how = 'tied on uses; first found';
  }
  const conflict = `conflicting evidence: ${list.map((g) => `${readingKey(g.first.info)} (${g.uses} use${g.uses > 1 ? 's' : ''}, ${[...g.kinds].join('+')})`).join(' vs ')}; picked ${readingKey(chosen.first.info)} (${how})`;
  return { pick: chosen.first, conflict };
}

/** Widths tried for guesses: powers of two first, then other multiples of 8 that the game's tiles use. */
export const GUESS_WIDTHS = [8, 16, 32, 64, 128, 256, 24, 40, 44, 48, 56, 80, 96, 112, 160, 192];

/**
 * Common texture shapes (the widths above, aspect up to 4:1, optional mip chain on power-of-two shapes) that
 * use every byte of `size`, power-of-two shapes first.
 */
export function shapesFor(size: number): TexInfo[] {
  const out: TexInfo[] = [];
  const fmts: [number, number][] = [
    [FMT.RGBA, SIZ.b16],
    [FMT.CI, SIZ.b8],
    [FMT.CI, SIZ.b4],
    [FMT.RGBA, SIZ.b32],
    [FMT.IA, SIZ.b8],
    [FMT.IA, SIZ.b16],
    [FMT.I, SIZ.b8],
    [FMT.I, SIZ.b4],
    [FMT.IA, SIZ.b4],
  ];
  const pow2: TexInfo[] = [];
  for (const [fmt, siz] of fmts) {
    for (const w of GUESS_WIDTHS) {
      const p2w = (w & (w - 1)) === 0;
      for (let mips = 1; mips <= (p2w ? 7 : 1); mips++) {
        const one = { ...plainInfo(fmt, siz, w, 1), mips };
        // Solve for h: bytes grow with h, so step until the size is reached.
        for (let h = Math.max(1, w >> 2); h <= w * 4; h++) {
          const n = infoBytes({ ...one, h });
          if (n === size && (mips === 1 || (h & (h - 1)) === 0)) (p2w && (h & (h - 1)) === 0 ? pow2 : out).push({ ...one, h });
          if (n >= size) break;
        }
      }
    }
  }
  return [...pow2, ...out].slice(0, 32);
}

/** A reading for a file no shape fits: the bytes as I8 rows of 32. */
export function genericGuess(size: number): TexInfo {
  const w = size >= 32 ? 32 : Math.max(1, size);
  return plainInfo(FMT.I, SIZ.b8, w, Math.max(1, Math.floor(size / w)));
}

/** A texture that game code binds to a segment: `seg` holds it, `palSeg` (when set) holds its last 0x200 or 0x20 bytes. */
export interface SegmentBind {
  id: number;
  seg: number;
  palSeg?: number;
}

/**
 * What one draw says about the texture it loaded: a segment-0 texture index, or (with `bound`) the texture
 * game code bound to the segment the load reads from offset 0.
 */
export function dlEvidence(u: TileUse, sizes: Map<number, number>, bound?: SegmentBind): { id: number; info: TexInfo; note?: string } | undefined {
  const addr = u.load.image.addr;
  const pal = u.tlut?.image.addr;
  let id: number;
  let ownPalette: number | false;
  if (bound) {
    if (((addr >>> 24) & 0xf) !== bound.seg || (addr & 0xffffff) !== 0) return undefined;
    id = bound.id;
    const size = sizes.get(id);
    if (size === undefined) return undefined;
    const pseg = pal === undefined ? -1 : (pal >>> 24) & 0xf;
    const poff = pal === undefined ? -1 : pal & 0xffffff;
    // The palette at the texture's end: in the same segment, or on the palette segment from offset 0 (flag 1:
    // 256 entries, flag 2: 16, as texture_resolveDl's palette flags).
    if (pseg === bound.seg) ownPalette = poff === size - 0x200 ? 1 : poff === size - 0x20 ? 2 : false;
    else if (bound.palSeg !== undefined && pseg === bound.palSeg && poff === 0) ownPalette = u.tile.siz === SIZ.b4 ? 2 : 1;
    else ownPalette = false;
  } else {
    // src: textureload.c:texture_resolveDl - only addresses below segment 6 are resolved; segment 0 means a
    // texture index, flag bits 22+ pick a palette offset (1: size - 0x200, 2: size - 0x20).
    if ((addr & 0x0f000000) !== 0 || addr >>> 22 !== 0 || (addr & 0xff000000) >= 0x06000000) return undefined;
    id = addr & TEX_INDEX_MASK;
    if (!sizes.has(id)) return undefined;
    ownPalette = pal !== undefined && (pal & 0x0f000000) === 0 && (pal & TEX_INDEX_MASK) === id && (pal >>> 22) & 3;
  }
  const t = { ...u.tile };
  // With a TLUT loaded, the RDP looks every 4/8-bit texel up in it whatever the tile's format says; Conker's
  // models often set G_IM_FMT_RGBA 8b tiles that way. Count them as CI when this texture's own palette was
  // loaded (a G_SETTIMG with palette flags on the same index).
  if (t.siz <= SIZ.b8 && t.fmt !== FMT.CI && ownPalette) t.fmt = FMT.CI;
  if (!validFormat(t.fmt, t.siz) || t.fmt === FMT.YUV) return undefined;
  // Texels per TMEM row: line words of 8 bytes; 32-bit texels keep red/green and blue/alpha in the two
  // TMEM halves, so a row of them takes 2 bytes per texel of line. A dxt = 0 G_LOADBLOCK copies DRAM rows
  // into TMEM as they are, so the stored rows are this long whatever part of them the tile samples.
  const fullW = t.siz === SIZ.b32 ? t.line * 4 : (t.line * 64) / SIZ_BITS[t.siz];
  let w = fullW;
  let stride = paddedRow(t.siz, w);
  let h: number;
  if (u.load.kind === 'block') {
    const bytes = (u.load.texels * SIZ_BITS[u.load.image.siz]) / 8;
    h = Math.floor(bytes / stride);
  } else if (u.load.kind === 'tile' && u.load.rect) {
    // src: G_LOADTILE reads DRAM rows of the G_SETTIMG width (general GBI knowledge), unpadded and linear.
    stride = (u.load.image.w * SIZ_BITS[u.load.image.siz]) / 8;
    w = (stride * 8) / SIZ_BITS[t.siz];
    if (!Number.isInteger(stride) || !Number.isInteger(w) || w <= 0) return undefined;
    h = u.load.rect.h;
  } else return undefined;
  if (t.h > 0 && t.h < h) h = t.h;
  const note = t.w > 0 && t.w < w ? `the tile samples ${t.w} of the ${w} stored columns (G_SETTILESIZE)` : undefined;
  let tlut: TlutType | undefined;
  if (t.fmt === FMT.CI) {
    tlut = u.tt === 3 ? 'ia16' : 'rgba16';
    if (ownPalette) {
      const flags = ownPalette;
      if ((flags & 1 && t.siz !== SIZ.b8) || (flags & 2 && t.siz !== SIZ.b4)) return undefined;
    }
  }
  const info = { ...plainInfo(t.fmt, t.siz, w, h, 1, tlut), stride };
  info.interleaved = u.load.kind === 'block' && u.load.dxt === 0;
  return { id, info, note };
}

/**
 * What one segment image of the display-list interpreter (n64/dl.ts) says about the texture bound there: the
 * same reading dlEvidence makes from a segment-0 load. `ownPalette` is set when the TLUT is the texture's own
 * palette (256 or 16 entries at its end).
 */
export function imageReading(img: DlImage, tile: DlTile | undefined, ownPalette: false | 256 | 16): { info: TexInfo; note?: string } | undefined {
  // G_LOADTILE images read a rectangle of a wider DRAM image whose texel size the interpreter does not keep.
  if (img.load !== 'block') return undefined;
  let fmt = img.fmt;
  const siz = img.siz;
  // With the texture's own palette as TLUT, a 4/8-bit tile reads colour indices whatever its format says.
  if (siz <= SIZ.b8 && fmt !== FMT.CI && ownPalette) fmt = FMT.CI;
  if (!validFormat(fmt, siz) || fmt === FMT.YUV) return undefined;
  if (fmt === FMT.CI && ownPalette && (ownPalette === 256) !== (siz === SIZ.b8)) return undefined;
  const w = img.width;
  let h = img.height;
  // G_SETTILESIZE (or the size game code set before the call); all zero means never set.
  const sized = tile && (tile.lrs || tile.lrt || tile.uls || tile.ult);
  const tw = sized ? ((tile.lrs - tile.uls) >> 2) + 1 : 0;
  const th = sized ? ((tile.lrt - tile.ult) >> 2) + 1 : 0;
  if (th > 0 && th < h) h = th;
  if (w <= 0 || h <= 0) return undefined;
  const tlut: TlutType | undefined = fmt === FMT.CI ? (img.tlut?.mode === 3 ? 'ia16' : 'rgba16') : undefined;
  const info = { ...plainInfo(fmt, siz, w, h, 1, tlut), interleaved: img.oddRowSwap };
  const note = tw > 0 && tw < w ? `the tile samples ${tw} of the ${w} stored columns (G_SETTILESIZE)` : undefined;
  return { info, note };
}

/**
 * gSkyTextureSets (game/Env/Sky/sky.c): pointers to 5-entry s32 arrays of first tile ids, the arrays laid out
 * just before the pointer table. Found by that shape, which also gives the .data VRAM base. US, EU and debug have
 * 7 sets. ECTS has 9: its collision_initMapBackground and env_drawSkybox index the table at 0x8006FD54 with
 * LevelHeader.skyTextureSet, and nine pointers to nine arrays lie there (evidence/protocensus.ts). The largest
 * count that has the shape wins: a search for seven takes only part of the ECTS table.
 */
function findSkySets(d: Uint8Array, sizes: Map<number, number>): { at: number; vram: number; sets: number[][] } | undefined {
  for (let SETS = 12; SETS >= 7; SETS--) {
    const arrBytes = SETS * 20;
    for (let at = arrBytes; at + SETS * 4 <= d.length; at += 4) {
      const ptrs: number[] = [];
      for (let i = 0; i < SETS; i++) ptrs.push(u32(d, at + i * 4));
      if (ptrs.some((p) => p < 0x80000000 || p >= 0x80800000)) continue;
      const min = Math.min(...ptrs);
      const vram = min - (at - arrBytes);
      const offs = ptrs.map((p) => p - vram);
      if (new Set(offs).size !== SETS) continue;
      if (!offs.every((o) => o >= at - arrBytes && o < at && (o - (at - arrBytes)) % 20 === 0)) continue;
      const sets = offs.map((o) => [0, 1, 2, 3, 4].map((k) => u32(d, o + k * 4)));
      if (!sets.every((s) => s.every((id) => sizes.has(id) && sizes.has(id + 71)))) continue;
      return { at, vram, sets };
    }
  }
  return undefined;
}

/**
 * Texture-describing structs anywhere in .data, at 4-byte alignment:
 *   TextureDesc {u32 addr; u8 frameCount; u8 pad5; u16 width; u16 height; u8 fmt; u8 siz}
 *   Texture     {u32 addr; u16 width; u16 height; u8 fmt; u8 siz; u8 frames; pad}
 *   HudSprite   {void *texId; u16 pad4; u16 width; u16 height; u8 fmt; u8 siz}
 * (include/structs.h). addr below 0x10000000 is an asset id; a TextureDesc addr may instead point to a list
 * of frameCount ids. A match counts only when the texture's size agrees, which rules out chance hits.
 */
function scanDataTables(
  d: Uint8Array,
  vram: number | undefined,
  sizes: Map<number, number>,
  add: (id: number, kind: EvidenceKind, src: string, info: TexInfo, note?: string, misfit?: boolean) => void,
  unit?: { at: number; size: number },
) {
  const fits = (id: number, i: TexInfo | undefined) => !!i && sizes.get(id) === infoBytes(i);
  const inUnit = (o: number) => !!unit && o >= unit.at && o + 12 <= unit.at + unit.size;
  // texturetables.c is a data-only unit of texture tables, so a desc-shaped record there is a TextureDesc even
  // when its reading does not fit the file (gEffectTextures[32], 0x4B8: IA8 64x64 for a 1-byte file). Record
  // the reading as a misfit: the view shows it, and it decides nothing (a misfit desc of a texture a display list
  // reads at another size, say, must not take its height from the file size and outrank that load).
  const misfit = (id: number, one: TexInfo, src: string) => {
    add(id, 'table', src, one, undefined, true);
    // A one-row texture (gEffectTextures[120], 0xB39: I8 256x1 for a 128-byte file, loaded with
    // math_gfxLoadTextureFrame by charactertrail.c and ribbontrail.c) is a run of texels, so the file is the
    // start of that row, read as the desc says; the load reads the rest of the row from past the file.
    // The same holds for a file shorter than the first row of a taller image (gEffectTextures[32], 0x4B8: IA8
    // 64x64 for a 1-byte file): every texel of the file is in row 0, whatever the row length, so the reading
    // does not depend on the width. The load reads the rest of the image from past the file.
    const size = sizes.get(id)!;
    const bits = SIZ_BITS[one.siz];
    const rowBytes = (one.w * bits) / 8;
    if (one.h === 1 && one.layout === 'plain' && one.fmt !== FMT.CI && size < infoBytes(one) && size % 8 === 0) {
      const n = (size * 8) / bits;
      add(id, 'table', `${src} (one row of ${one.w} texels; the file holds the first ${n})`, plainInfo(one.fmt, one.siz, n, 1));
    } else if (one.h > 1 && one.layout === 'plain' && one.fmt !== FMT.CI && size < rowBytes && (size * 8) % bits === 0) {
      const n = (size * 8) / bits;
      // One stored row of exactly the file's bytes (stride = size: no TMEM padding to read, the file ends first).
      add(id, 'table', `${src} (row 0 of ${one.w} texels; the file holds the first ${n})`, { ...plainInfo(one.fmt, one.siz, n, 1), stride: size });
    }
  };
  const ptrList = (p: number, n: number): number[] | undefined => {
    if (vram === undefined || p < vram || p + n * 4 > vram + d.length || (p - vram) % 4) return undefined;
    const ids: number[] = [];
    for (let k = 0; k < n; k++) ids.push(u32(d, p - vram + k * 4));
    return ids.every((id) => sizes.has(id)) ? ids : undefined;
  };
  for (let o = 0; o + 12 <= d.length; o += 4) {
    const addr = u32(d, o);
    const where = (s: string) => `${s} @.data+0x${o.toString(16).toUpperCase()}${vram !== undefined ? ` (0x${(vram + o).toString(16).toUpperCase()})` : ''}`;
    // TextureDesc
    {
      const fc = u8(d, o + 4), pad = u8(d, o + 5), w = u16(d, o + 6), h = u16(d, o + 8), fmt = u8(d, o + 10), siz = u8(d, o + 11);
      // A frameCount of 0 is one frame (src: spritedraw.c:sprite_loadTexture, frames == 0 -> frame 0).
      if (pad === 0 && fc <= 64 && w > 0 && h > 0 && w <= 512 && h <= 512) {
        if (addr < 0x10000000 && sizes.has(addr)) {
          // src: spritedraw.c:sprite_loadTexture - frames of one image step by the frame size in one file;
          // sprite_drawImage instead steps the asset id per tile.
          const one = tableInfo(fmt, siz, w, h, 1);
          const many = fc > 1 ? tableInfo(fmt, siz, w, h, fc) : undefined;
          if (fits(addr, one)) add(addr, 'table', where('TextureDesc'), one!);
          else if (many && many.fmt !== FMT.CI && fits(addr, many)) add(addr, 'table', where('TextureDesc'), many);
          // An addr of 0 names no texture (gEffectTextures[94] = { 0x0, 22, ... }: an empty entry).
          else if (one && addr !== 0 && inUnit(o)) misfit(addr, one, where('TextureDesc'));
        } else {
          const ids = ptrList(addr, Math.max(1, fc));
          const one = tableInfo(fmt, siz, w, h, 1);
          if (ids && one && ids.some((id) => fits(id, one))) for (const id of ids) add(id, 'table', where('TextureDesc frame list'), one);
          else if (ids && one && inUnit(o)) for (const id of ids) misfit(id, one, where('TextureDesc frame list'));
        }
      }
    }
    // Texture
    if (addr < 0x10000000 && sizes.has(addr)) {
      const w = u16(d, o + 4), h = u16(d, o + 6), fmt = u8(d, o + 8), siz = u8(d, o + 9), frames = u8(d, o + 10);
      if (w > 0 && h > 0 && w <= 512 && h <= 512 && frames <= 64) {
        const one = tableInfo(fmt, siz, w, h, 1);
        const many = frames > 1 ? tableInfo(fmt, siz, w, h, frames) : undefined;
        if (fits(addr, one)) add(addr, 'table', where('Texture'), one!);
        else if (many && many.fmt !== FMT.CI && fits(addr, many)) add(addr, 'table', where('Texture'), many);
      }
      // HudSprite
      const w2 = u16(d, o + 6), h2 = u16(d, o + 8), fmt2 = u8(d, o + 10), siz2 = u8(d, o + 11);
      if (w2 > 0 && h2 > 0 && w2 <= 512 && h2 <= 512) {
        const one = tableInfo(fmt2, siz2, w2, h2, 1);
        if (fits(addr, one)) add(addr, 'table', where('HudSprite'), one!);
        else if (one && one.layout === 'plain' && one.fmt !== FMT.CI) {
          // src: hudoverlay.c:hud_drawSprite - a texture over 0x1000 bytes holds several w x h tiles stacked,
          // drawn one row of the sprite grid after another.
          const tile = infoBytes(one);
          const size = sizes.get(addr)!;
          if (size > 0x1000 && size % tile === 0) add(addr, 'table', where('HudSprite (stacked tiles)'), { ...one, h: (h2 * size) / tile });
        }
      }
    }
  }
}

/**
 * gParticleTexInfos (game/Swarm/SwarmReset/swarmreset.c, 69 ParticleTexInfo of 10 bytes): found where every
 * non-empty bank-00 file holds whole frames of frameSize bytes, at least frameCount of them, and all but a few
 * exactly frameCount (sprite_loadParticleTextures, levelsprites.c: the file is decompressed whole and its
 * first frameCount frames of frameSize are drawn). In US, EU and debug every file is exact. ECTS files 17 and 18
 * hold 6 and 8 frames where its table says 5 (no ECTS level loads either file; see decodeParticle).
 */
function findParticleTexInfos(ex: Explorer, d: Uint8Array): { at: number; list: ParticleTexInfo[] } | undefined {
  const COUNT = 69;
  const files: { i: number; size: number }[] = [];
  for (const a of ex.assets.values()) {
    if (a.path?.length === 2 && a.bank === 0) files.push({ i: a.path[1], size: a.compressed ? rzipSize(ex.rom, a.rom.start) : a.rom.end - a.rom.start });
  }
  if (!files.length) return undefined;
  const n = Math.max(COUNT, ...files.map((f) => f.i + 1));
  const read = (at: number, i: number): ParticleTexInfo => {
    const o = at + i * 10;
    return { flags: u8(d, o), frameCount: u8(d, o + 1), frameSize: u16(d, o + 2), scaleX: s16(d, o + 4), scaleY: s16(d, o + 6), width: u8(d, o + 8), unk9: u8(d, o + 9) };
  };
  const known = ex.version.symbols.gParticleTexInfos;
  const tryAt = (at: number) => {
    if (at < 0 || at + n * 10 > d.length) return false;
    let longer = 0;
    for (const f of files) {
      const p = read(at, f.i);
      if (!(p.width > 0 && p.frameSize > 0 && p.frameCount > 0)) return false;
      if (p.frameSize * p.frameCount === f.size) continue;
      if (f.size % p.frameSize || f.size < p.frameSize * p.frameCount || ++longer > 4) return false;
    }
    return true;
  };
  if (known !== undefined && ex.game.dataVram !== undefined && tryAt(known - ex.game.dataVram)) {
    const at = known - ex.game.dataVram;
    return { at, list: Array.from({ length: n }, (_, i) => read(at, i)) };
  }
  for (let at = 0; at + n * 10 <= d.length; at += 2) if (tryAt(at)) return { at, list: Array.from({ length: n }, (_, i) => read(at, i)) };
  return undefined;
}

/** The index for this ROM (built on first use, then cached on the Explorer). */
export const textureIndex = (ex: Explorer): TextureIndex => ex.memo(TEXTURE_INDEX_KEY, buildTextureIndex);
