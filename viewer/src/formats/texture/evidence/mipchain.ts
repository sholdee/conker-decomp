// Evidence module 'mipchain': a texture whose file holds a mip chain says its own format, size and palette.
//
// A pool file with mip levels holds the full-size image, then each level at half the width and height (down to 1),
// every row padded to 8 bytes and odd rows word-swapped, then the palette for CI (texinfo.ts mipLevel, withMips;
// docs/formats/textures.md "Texture pool files"). Measured on every decided mip texture of US, EU, debug and ECTS:
// each level is the 2x2 box average of the level above, taken in colour (through the palette for CI), then
// quantized to the format. RGBA32 and I8 chains match the box average to within rounding (mean error 0.3 of 255);
// CI8 3.7, CI4 6.1, RGBA16 3.9 (quantization). A point sample matches worse (CI8 7.6, I8 12.8, RGBA32 10.0).
//
// So a reading can be tested on the file alone: read every level, box-reduce each level, and compare it with the
// stored next level. A wrong reading turns the smaller levels into unrelated bytes. The score is
//   ratio = sum |box(level k-1) - level k|  /  the same sum expected for unrelated texels of the same two levels
// (the mean absolute difference over all pairs, from the value histograms), over every channel of every level.
// A true chain scores far below 1; unrelated bytes score about 1.
//
// decideChain scores every chain reading that fills the file exactly (mipCandidates) and decides in two steps:
//  1. the texel layout (texel size, width, height, chain length, row layout): the best reading's ratio is at most
//     ACCEPT_RATIO and every reading of another layout scores at least MARGIN times worse;
//  2. what a texel of that layout means: for CI the palette type (the other type TLUT_MARGIN times worse), for 16-bit
//     RGBA16 against IA16 (MEANING_MARGIN_16). 4- and 8-bit I/IA chains are never decided: the same bytes read as I4
//     and as IA4 can both be consistent (ECTS tex 1649, a proven IA4 chain, scores 5.8 times better as I4).
// It abstains on flat images and on files with too few texels in the smaller levels (MIN_TEXELS).
//
// Controls (test/texture-evidence-mipchain.test.ts; the table in docs/formats/textures.md, "Mip chains as evidence"): every decided texture of the four
// ROMs, and each decided CI chain stored again as RGBA16, as I8, as IA16 and with an IA16 palette. No control is
// read wrong. The largest margin by which a wrong layout ever led is 1.35 (CI4 read as I4 with more levels), so
// MARGIN = 2 leaves a factor 1.48; the largest for a wrong meaning is 1.08 (CI palette type, RGBA16/IA16), so 1.5
// leaves 1.39.
//
// Searching every candidate takes seconds per ROM, so the test derives the accepted readings and the module reads
// them from MIP_CHAIN_READINGS (numbers only), checking each one's score again.
// 'structure' evidence says how a file reads, not that the game reads it: texinfo.ts counts it as covered only with
// a never-loaded proof (WEAK_KINDS).

import { FMT, SIZ, SIZ_BITS, decodePalette, decodeTexels, paletteBytes, type TlutType } from '../../../n64/texels.ts';
import type { TexInfo } from '../texinfo.ts';
import type { EvidenceCtx, EvidenceModule, Reading } from './types.ts';
import { censusId } from './census.ts';

/** Accept a reading only when its ratio is at most this. */
export const ACCEPT_RATIO = 0.45;
/** ... and the best reading of another texel layout scores at least MARGIN times worse. */
export const MARGIN = 2;
/** For CI: the other palette entry type must score at least this many times worse. */
export const TLUT_MARGIN = 1.5;
/** For RGBA16: IA16 of the same texels must score at least this many times worse (and the other way round). */
export const MEANING_MARGIN_16 = 1.5;
/** Mean pair difference (0-255 units, per channel) below which an image is flat: abstain. */
export const FLAT = 4;
/** Fewest texels of the reduced levels (level 1 and smaller) a decision needs. */
export const MIN_TEXELS = 64;

/** The formats tried: every texel format the game's tiles use. */
const FORMATS: [number, number][] = [
  [FMT.RGBA, SIZ.b16],
  [FMT.RGBA, SIZ.b32],
  [FMT.CI, SIZ.b8],
  [FMT.CI, SIZ.b4],
  [FMT.IA, SIZ.b4],
  [FMT.IA, SIZ.b8],
  [FMT.IA, SIZ.b16],
  [FMT.I, SIZ.b4],
  [FMT.I, SIZ.b8],
];

/** Widths tried: powers of two, and the other multiples of 8 that the game's tiles use (texinfo.ts GUESS_WIDTHS). */
const WIDTHS = [8, 16, 32, 64, 128, 256, 24, 40, 44, 48, 56, 80, 96, 112, 160, 192];

// src: texinfo.ts paddedRow / mipLevel (repeated here: evidence modules may not import values from texinfo.ts).
const paddedRow = (siz: number, w: number): number => Math.ceil((w * SIZ_BITS[siz]) / 64) * 8;

/** Offset, size and row stride of each level of a chain reading (as texinfo.ts mipLevel). */
export function chainLevels(i: TexInfo): { at: number; w: number; h: number; stride: number }[] {
  const out = [];
  let at = 0;
  for (let k = 0; k < i.mips; k++) {
    const w = Math.max(1, i.w >> k), h = Math.max(1, i.h >> k);
    const stride = k === 0 ? i.stride : paddedRow(i.siz, w);
    out.push({ at, w, h, stride });
    at += stride * h;
  }
  return out;
}

/** Bytes the whole file takes under a chain reading (as texinfo.ts infoBytes). */
export function chainBytes(i: TexInfo): number {
  const l = chainLevels(i).at(-1)!;
  return l.at + l.stride * l.h + paletteBytes(i.fmt, i.siz);
}

const chainInfo = (fmt: number, siz: number, w: number, h: number, mips: number, interleaved: boolean, tlut?: TlutType): TexInfo => ({
  fmt,
  siz,
  w,
  h,
  frames: 1,
  mips,
  layout: 'plain',
  stride: paddedRow(siz, w),
  interleaved,
  tlut: fmt === FMT.CI ? tlut ?? 'rgba16' : undefined,
});

/**
 * Every chain reading that fills `size` bytes exactly: the formats and widths above; any height that is a multiple
 * of 4, up to 8:1 either way; 2 levels up to 4 more than log2 of the longer side (the decided chains of US, debug
 * and ECTS end at most 3 levels after their first 1-texel side: CI8 64x16 +9 mips); odd rows swapped or linear;
 * and for CI both palette entry types.
 */
export function mipCandidates(size: number): TexInfo[] {
  const out: TexInfo[] = [];
  for (const [fmt, siz] of FORMATS)
    for (const tlut of fmt === FMT.CI ? (['rgba16', 'ia16'] as const) : [undefined])
      for (const w of WIDTHS) {
        // A width that leaves part of each stored row unread is no reading of its own: the index reads whole stored
        // rows (texinfo.ts add, "the stored rows hold N texels"), and CI4 24 wide reads the bytes of CI4 32 wide.
        if ((w * SIZ_BITS[siz]) % 64) continue;
        for (let h = Math.max(4, Math.ceil(w / 32) * 4); h <= w * 8; h += 4) {
          const most = Math.ceil(Math.log2(Math.max(w, h))) + 4;
          for (let mips = 2; mips <= most; mips++) {
            const n = chainBytes(chainInfo(fmt, siz, w, h, mips, true, tlut));
            if (n === size) for (const il of [true, false]) out.push(chainInfo(fmt, siz, w, h, mips, il, tlut));
            if (n >= size) break;
          }
        }
      }
  return out;
}

export interface MipScore {
  /** Summed |box(level k-1) - level k| over channels and texels of the reduced levels (in 1/4-units of 0-255). */
  err: number;
  /** The same sum expected for unrelated texels. */
  null: number;
  /** err / null: about 1 for unrelated levels, far below for a true chain. */
  ratio: number;
  /** Texels of the reduced levels compared. */
  texels: number;
  /** Mean pair difference per channel, 0-255 units: below FLAT the image is flat. */
  spread: number;
}


type Level = { w: number; h: number; px: Uint8Array };

/**
 * Reads every level of `info` as RGBA8. `cache` keeps, per file, each level read: readings that differ only in
 * chain length share their first levels.
 */
function readLevels(b: Uint8Array, info: TexInfo, cache?: Map<string, Uint8Array>): Level[] {
  const pb = paletteBytes(info.fmt, info.siz);
  // src: src/game/Texture/TextureLoad/textureload.c:texture_resolveDl - the palette is the file's last 0x200 (CI8)
  // or 0x20 (CI4) bytes (palette flags 1 and 2 add size - 0x200 / size - 0x20).
  const palette = pb ? decodePalette(b, b.length - pb, pb / 2, info.tlut ?? 'rgba16') : undefined;
  return chainLevels(info).map((l, k) => {
    const key = `${info.fmt}/${info.siz}/${info.tlut}/${info.interleaved}/${info.w}x${info.h}/${k}`;
    let px = cache?.get(key);
    if (!px) {
      px = decodeTexels(b, l.at, info.fmt, info.siz, l.w, l.h, { interleaved: info.interleaved, palette }, l.stride);
      cache?.set(key, px);
    }
    return { w: l.w, h: l.h, px };
  });
}

// Value histograms of the two levels compared, at 4x scale (reused: scoring runs for every candidate of every file).
const HIST_BOX = new Float64Array(255 * 4 + 1);
const HIST_C = new Float64Array(255 * 4 + 1);

/** Sum of |X - Y| over every pair of X in histogram a and Y in histogram b, both zero outside lo..hi. */
function pairSum(a: Float64Array, b: Float64Array, lo: number, hi: number): number {
  // For each value v of a: sum_b |v - y| = v * cnt(<=v) - sum(<=v) + sum(>v) - v * cnt(>v).
  let totalCnt = 0, totalSum = 0;
  for (let y = lo; y <= hi; y++) {
    totalCnt += b[y];
    totalSum += b[y] * y;
  }
  let cnt = 0, sum = 0, out = 0;
  for (let v = lo; v <= hi; v++) {
    cnt += b[v];
    sum += b[v] * v;
    if (a[v]) out += a[v] * (v * cnt - sum + (totalSum - sum) - v * (totalCnt - cnt));
  }
  return out;
}

/** The mip-consistency score of a chain reading of file `b` (undefined when no level is a reduction of another). */
export function mipScore(b: Uint8Array, info: TexInfo, cache?: Map<string, Uint8Array>): MipScore | undefined {
  const L = readLevels(b, info, cache);
  let err = 0, nul = 0, texels = 0, pairs = 0;
  // Values are compared at 4x scale: a 2x2 box sum against 4 x the stored texel (2x1 and 1x2 boxes are doubled).
  const hBox = HIST_BOX, hC = HIST_C;
  for (let k = 1; k < L.length; k++) {
    const P = L[k - 1], C = L[k];
    const fx = P.w / C.w, fy = P.h / C.h;
    if (!Number.isInteger(fx) || !Number.isInteger(fy) || fx > 2 || fy > 2 || fx * fy === 1) continue;
    const scale = 4 / (fx * fy);
    const n = C.w * C.h;
    for (let ch = 0; ch < 4; ch++) {
      let lo = 1020, hi = 0;
      for (let y = 0; y < C.h; y++)
        for (let x = 0; x < C.w; x++) {
          let s = 0;
          for (let j = 0; j < fy; j++) for (let i = 0; i < fx; i++) s += P.px[((y * fy + j) * P.w + x * fx + i) * 4 + ch];
          s *= scale;
          const c = C.px[(y * C.w + x) * 4 + ch] * 4;
          err += Math.abs(s - c);
          hBox[s]++;
          hC[c]++;
          lo = Math.min(lo, s, c);
          hi = Math.max(hi, s, c);
        }
      nul += pairSum(hBox, hC, lo, hi) / n;
      hBox.fill(0, lo, hi + 1);
      hC.fill(0, lo, hi + 1);
    }
    texels += n;
    pairs += n * 4;
  }
  if (!texels) return undefined;
  return { err, null: nul, ratio: nul > 0 ? err / nul : Infinity, texels, spread: nul / pairs / 4 };
}

export type Scored = { info: TexInfo; score: MipScore };

/**
 * A reading's texel layout: texel size, width, height, chain length and row layout. Readings of one layout read the
 * same bits per texel from the same bytes and differ only in what a texel means (CI with either palette type, IA16
 * against RGBA16, I4 against IA4, I8 against IA8).
 */
export const layoutKey = (i: TexInfo): string => `${i.siz}/${i.w}x${i.h}/${i.mips}/${i.interleaved}`;

/**
 * How many times worse the best other meaning of the same texel layout must score, by the winner's kind. 4- and
 * 8-bit I and IA are never decided: on ECTS a proven IA4 chain (tex 1649) scores 5.8 times better read as I4.
 */
export function interpMargin(i: TexInfo): number {
  if (i.fmt === FMT.CI) return TLUT_MARGIN;
  if (i.siz === SIZ.b16) return MEANING_MARGIN_16;
  if (i.siz === SIZ.b32) return 1;
  return Infinity;
}

export interface MipDecision {
  /** The accepted reading, when one is clearly the only chain that fits. */
  pick?: TexInfo;
  /** The best-scoring reading. */
  best?: Scored;
  /** The best reading with another texel layout. */
  second?: Scored;
  /** The best other meaning of the best's texel layout (CI's other palette type, IA16 for RGBA16, ...). */
  otherMeaning?: Scored;
  /** second / best ratio, and otherMeaning / best. */
  margin?: number;
  meaningMargin?: number;
  /** Why the module abstained, when it did. */
  abstain?: string;
  /** Every scored reading, best first. */
  scored: Scored[];
}

/**
 * Scores every chain reading of file `b` and applies the acceptance rule. Two decisions: the texel layout (the best
 * reading's ratio at most ACCEPT_RATIO, every reading of another layout MARGIN times worse), then what a texel means
 * (every other meaning of that layout interpMargin times worse).
 */
export function decideChain(b: Uint8Array, candidates = mipCandidates(b.length)): MipDecision {
  const cache = new Map<string, Uint8Array>();
  const scored = candidates.map((info) => ({ info, score: mipScore(b, info, cache) })).filter((c): c is Scored => !!c.score);
  if (!scored.length) return { abstain: 'no chain reading fills the file', scored };
  scored.sort((x, y) => x.score.ratio - y.score.ratio);
  const best = scored[0];
  const key = layoutKey(best.info);
  const second = scored.find((x) => layoutKey(x.info) !== key);
  const otherMeaning = scored.find((x) => x !== best && layoutKey(x.info) === key);
  const margin = second ? second.score.ratio / best.score.ratio : Infinity;
  const meaningMargin = otherMeaning ? otherMeaning.score.ratio / best.score.ratio : Infinity;
  const out: MipDecision = { best, second, otherMeaning, margin, meaningMargin, scored };
  const r = best.score.ratio.toFixed(3);
  const need = interpMargin(best.info);
  if (best.score.texels < MIN_TEXELS) out.abstain = `only ${best.score.texels} texels in the smaller levels`;
  else if (!(best.score.spread >= FLAT)) out.abstain = 'flat image: nothing to compare';
  else if (best.score.ratio > ACCEPT_RATIO) out.abstain = `best ratio ${r} is above ${ACCEPT_RATIO}`;
  else if (margin < MARGIN) out.abstain = `another layout scores ${second!.score.ratio.toFixed(3)}, within ${MARGIN}x of ${r}`;
  else if (need === Infinity) out.abstain = 'a 4- or 8-bit I/IA chain: the test cannot tell I from IA';
  else if (meaningMargin < need) out.abstain = `another meaning of the same texels scores ${otherMeaning!.score.ratio.toFixed(3)}, within ${need}x of ${r}`;
  else out.pick = best.info;
  return out;
}

/** A chain reading as numbers: id, fmt, siz, w, h, mips, flags (1: odd rows not swapped, 2: IA16 palette). */
export type ChainRow = [id: number, fmt: number, siz: number, w: number, h: number, mips: number, flags: number];

export const rowInfo = (r: ChainRow): TexInfo => chainInfo(r[1], r[2], r[3], r[4], r[5], !(r[6] & 1), r[6] & 2 ? 'ia16' : 'rgba16');
export const infoRow = (id: number, i: TexInfo): ChainRow => [id, i.fmt, i.siz, i.w, i.h, i.mips, (i.interleaved ? 0 : 1) | (i.tlut === 'ia16' ? 2 : 0)];

/**
 * The readings decideChain accepts, per version, for the mip-chain package of the texture gap (textures that no
 * other source decides and whose size fits a base image plus a chain). Numbers only: the test
 * (test/texture-evidence-mipchain.test.ts) derives this list again from each local ROM, by scoring every candidate,
 * and fails when it differs. Searching every candidate takes seconds per ROM, so the index only checks the listed
 * reading (mipScore at most ACCEPT_RATIO).
 */
const US_CHAIN_READINGS: ChainRow[] = [
    [0x37a, 0, 2, 32, 32, 7, 0], [0x3d4, 2, 1, 64, 16, 3, 0], [0x3d5, 2, 1, 64, 16, 3, 0], [0x3d6, 2, 1, 64, 16, 3, 0],
    [0x455, 2, 1, 32, 32, 7, 0], [0x461, 2, 1, 32, 32, 7, 0], [0x463, 2, 1, 32, 32, 7, 0], [0x49d, 2, 1, 32, 32, 4, 0],
    [0x5cd, 2, 1, 32, 32, 7, 0], [0x69b, 2, 1, 32, 32, 4, 0], [0x6a0, 2, 1, 16, 32, 3, 0], [0x6aa, 2, 1, 32, 16, 3, 0],
    [0x6f7, 2, 1, 32, 32, 7, 0], [0x6f9, 2, 1, 32, 32, 7, 0], [0x762, 2, 1, 32, 32, 7, 0], [0x763, 2, 1, 32, 32, 7, 0],
    [0x7b3, 2, 1, 64, 16, 3, 0], [0xb7f, 2, 1, 32, 32, 7, 0], [0xce8, 2, 1, 16, 32, 4, 0], [0xce9, 2, 1, 32, 32, 7, 0],
    [0xd43, 2, 0, 64, 32, 7, 0], [0x1e09, 2, 1, 32, 32, 7, 0], [0x1e0a, 2, 1, 32, 32, 7, 0], [0x1e0b, 2, 1, 32, 32, 7, 0],
    [0x1e0d, 2, 1, 32, 32, 7, 0],
];

export const MIP_CHAIN_READINGS: Partial<Record<string, ChainRow[]>> = {
  // 25 of the 84 US ids of the package.
  us: US_CHAIN_READINGS,
  // The same files on EU: the EU pool holds every US file, at the US id or 2 past it (census.ts EU_POOL_INSERT).
  eu: US_CHAIN_READINGS.map(([id, ...r]): ChainRow => [censusId('eu', id), ...r]),
};

export const mipchain: EvidenceModule = {
  key: 'mipchain',
  readings(ctx: EvidenceCtx): Reading[] {
    const out: Reading[] = [];
    for (const r of MIP_CHAIN_READINGS[ctx.ex.version.id] ?? []) {
      const info = rowInfo(r);
      if (ctx.sizes.get(r[0]) !== chainBytes(info)) continue;
      let b: Uint8Array;
      try {
        b = ctx.ex.unpacked(`tex/${r[0]}`);
      } catch {
        continue;
      }
      const s = mipScore(b, info);
      if (!s || s.ratio > ACCEPT_RATIO || s.texels < MIN_TEXELS || !(s.spread >= FLAT)) continue;
      out.push({
        id: r[0],
        kind: 'structure',
        src: 'evidence/mipchain.ts: every mip level is the 2x2 box average of the level above (MIP_CHAIN_READINGS)',
        info,
        note: `mip-chain ratio ${s.ratio.toFixed(3)} over ${s.texels} texels of the smaller levels (accepted at ${ACCEPT_RATIO} or below, every other layout ${MARGIN}x worse and every other meaning of the texels ${TLUT_MARGIN}x worse: decideChain, test/texture-evidence-mipchain.test.ts)`,
      });
    }
    return out;
  },
};
