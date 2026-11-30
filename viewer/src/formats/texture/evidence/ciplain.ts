// Texture evidence module 'ciplain' (see types.ts): the format, row length and palette of a pool texture, read
// from the layout of the file itself. Kind 'structure': it ranks below every use the game makes of a texture,
// and texinfo.ts counts it as covered only with a never-loaded proof from another module.
//
// The layout it reads: a pool texture loaded with a dxt = 0 G_LOADBLOCK is stored with its odd rows
// word-swapped (the 32-bit halves of every 64-bit word exchanged, 64-bit halves of every 128 bits for 32-bit
// texels; n64/texels.ts), because the RDP reads odd TMEM rows that way. Which words are swapped therefore
// repeats every 2 x stride bytes, and restarts at row 0 in each mip level. A CI palette after the texels is
// loaded by G_LOADTLUT, which does no swap, so the pattern stops where the palette starts.
// src: src/game/Texture/TextureLoad/textureload.c:texture_resolveDl (a segment-0 G_SETTIMG names a pool texture);
// the loads the display lists make of such textures (texinfo.ts dlEvidence): G_LOADBLOCK with dxt 0, then
// G_LOADTLUT of the last 0x200 / 0x20 bytes.
//
// The test (scoreReadings): read the file in a format, and for every 64-bit word measure whether its texels
// join their neighbours better as stored or with its halves swapped. Every reading that uses the whole file
// (format, width, height, mip levels) predicts which words are swapped; its score is the agreement of those
// predictions with the measured preferences, in standard deviations. A reading is emitted only when it is a
// single-level CI reading that beats every other reading by the calibrated margins (STRUCTURE_RULE).

import { FMT, SIZ, decodePalette, decodeTexels } from '../../../n64/texels.ts';
import type { TexInfo } from '../texinfo.ts';
import type { EvidenceCtx, EvidenceModule, Reading } from './types.ts';

/**
 * The acceptance rule, calibrated on the textures the game itself describes, on US, EU, debug and ECTS
 * (docs/formats/textures.md, "Structure readings"): none is misread at these margins. The nearest misreadings:
 * a margin of 1 over another format (z 6.6: a CI4 mip chain read as CI8 16x64), and a margin of 0.5 inside the
 * family (mip chains read as one taller image, at any z).
 */
export const STRUCTURE_RULE = {
  /** Minimum agreement of the winning reading, in standard deviations. */
  z: 7,
  /** Margin over the best reading of another format or row length. */
  other: 2,
  /** Margin over the best other reading of the same format and row length (another height or mip chain). */
  family: 1.5,
  /** Maximum agreement of the palette region with the rows continued (a palette is not swapped). */
  tail: 3,
};

/** A single-frame reading of a whole file. */
export interface Shape {
  fmt: number;
  siz: number;
  w: number;
  h: number;
  /** Levels, the full-size one included. */
  mips: number;
}

export interface ShapeScore {
  shape: Shape;
  z: number;
}

const BITS = [4, 8, 16, 32];
const pad8 = (bits: number, w: number): number => Math.ceil((w * bits) / 64) * 8;
const palOf = (fmt: number, siz: number): number => (fmt !== FMT.CI ? 0 : siz === SIZ.b4 ? 0x20 : 0x200);
/** The swap unit doubles for 32-bit texels (n64/texels.ts). */
const groupOf = (siz: number): number => (siz === SIZ.b32 ? 16 : 8);

/** Offsets, strides and heights of the levels of a reading (texinfo.ts mipLevel: rows padded to 64 bits). */
export function levels(s: Shape): { at: number; stride: number; h: number }[] {
  const out: { at: number; stride: number; h: number }[] = [];
  let at = 0;
  for (let k = 0; k < s.mips; k++) {
    const stride = pad8(BITS[s.siz], Math.max(1, s.w >> k));
    const h = Math.max(1, s.h >> k);
    out.push({ at, stride, h });
    at += stride * h;
  }
  return out;
}

/** Bytes the reading uses: its levels, then the palette for CI. */
export function shapeBytes(s: Shape): number {
  let n = 0;
  for (let k = 0; k < s.mips; k++) n += pad8(BITS[s.siz], Math.max(1, s.w >> k)) * Math.max(1, s.h >> k);
  return n + palOf(s.fmt, s.siz);
}

const FORMATS: [number, number][] = [
  [FMT.CI, SIZ.b8],
  [FMT.CI, SIZ.b4],
  [FMT.RGBA, SIZ.b16],
  [FMT.IA, SIZ.b16],
  [FMT.IA, SIZ.b8],
  [FMT.I, SIZ.b8],
  [FMT.IA, SIZ.b4],
  [FMT.I, SIZ.b4],
  [FMT.RGBA, SIZ.b32],
];

interface CachedShape {
  shape: Shape;
  lv: { at: number; stride: number; h: number }[];
  family: string;
}

const shapeCache = new Map<number, CachedShape[]>();
const family = (s: Shape): string => `${s.fmt}/${s.siz}/${pad8(BITS[s.siz], s.w)}`;

/**
 * Every single-frame reading that uses exactly `size` bytes: each format above, every width up to 512 whose rows
 * fill whole 64-bit words (a narrower tile over the same rows has the same swap pattern, and texinfo.ts add()
 * reads such a texture at its stored row width too), at least two rows, and mip chains of 2 to 11 levels.
 */
export const shapes = (size: number): Shape[] => cachedShapes(size).map((c) => c.shape);

function cachedShapes(size: number): CachedShape[] {
  const hit = shapeCache.get(size);
  if (hit) return hit;
  const out: Shape[] = [];
  for (const [fmt, siz] of FORMATS) {
    const body = size - palOf(fmt, siz);
    if (body <= 0 || body % groupOf(siz)) continue;
    for (let w = 64 / BITS[siz]; w <= 512; w += 64 / BITS[siz]) {
      const stride = pad8(BITS[siz], w);
      if (stride * 2 > body) break;
      if (body % stride === 0) out.push({ fmt, siz, w, h: body / stride, mips: 1 });
      for (let mips = 2; mips <= 11; mips++)
        for (let h = 2; h * stride < body; h++) {
          const s = { fmt, siz, w, h, mips };
          const n = shapeBytes(s);
          if (n === size) out.push(s);
          if (n >= size) break;
        }
    }
  }
  const cached = out.map((shape) => ({ shape, lv: levels(shape), family: family(shape) }));
  shapeCache.set(size, cached);
  return cached;
}

const dist = (c: Uint8Array, i: number, j: number): number =>
  Math.abs(c[i * 4] - c[j * 4]) + Math.abs(c[i * 4 + 1] - c[j * 4 + 1]) + Math.abs(c[i * 4 + 2] - c[j * 4 + 2]) + Math.abs(c[i * 4 + 3] - c[j * 4 + 3]);

/**
 * For each swap group (64 bits; 128 for 32-bit texels) of `colours` (RGBA8 texels in stored order, `tpg` per
 * group): how much better its texels join their neighbours with its halves swapped than as stored. Counted: the
 * join inside the group and the join with the group before it (assumed to be in the same row, so swapped alike).
 * Positive: the group looks swapped.
 */
export function swapPreferences(colours: Uint8Array, tpg: number): Float64Array {
  const groups = Math.floor(colours.length / 4 / tpg);
  const half = tpg / 2;
  const pref = new Float64Array(groups);
  for (let k = 0; k < groups; k++) {
    const a = k * tpg;
    let stored = dist(colours, a + half - 1, a + half);
    let swapped = dist(colours, a + tpg - 1, a);
    if (k > 0) {
      stored += dist(colours, a - 1, a);
      swapped += dist(colours, a - tpg + half - 1, a + half);
    }
    pref[k] = stored - swapped;
  }
  return pref;
}

const luts = new Map<string, Uint32Array>();

/** RGBA8 (as one 32-bit word) of every texel value of a non-CI format, from decodeTexels itself. */
function lutOf(fmt: number, siz: number): Uint32Array {
  const key = `${fmt}/${siz}`;
  let t = luts.get(key);
  if (!t) {
    const values = 1 << BITS[siz];
    const src = new Uint8Array((values * BITS[siz]) / 8);
    if (siz === SIZ.b16) for (let v = 0; v < values; v++) (src[v * 2] = v >> 8), (src[v * 2 + 1] = v & 255);
    else if (siz === SIZ.b8) for (let v = 0; v < values; v++) src[v] = v;
    else for (let v = 0; v < values; v += 2) src[v >> 1] = (v << 4) | (v + 1);
    t = new Uint32Array(decodeTexels(src, 0, fmt, siz, values, 1).buffer);
    luts.set(key, t);
  }
  return t;
}

/** The texels of b[at, at + bytes) in stored order as RGBA8, read as fmt/siz (CI: against `palette`), as decodeTexels reads them. */
export function interpret(b: Uint8Array, at: number, bytes: number, fmt: number, siz: number, palette?: Uint8Array): Uint8Array {
  if (siz === SIZ.b32) return b.slice(at, at + bytes);
  const n = (bytes * 8) / BITS[siz];
  const out = new Uint32Array(n);
  const t = fmt === FMT.CI ? new Uint32Array(palette!.slice().buffer) : lutOf(fmt, siz);
  if (siz === SIZ.b16) for (let i = 0; i < n; i++) out[i] = t[(b[at + i * 2] << 8) | b[at + i * 2 + 1]];
  else if (siz === SIZ.b8) for (let i = 0; i < n; i++) out[i] = t[b[at + i]];
  else for (let i = 0; i < n; i++) out[i] = t[i & 1 ? b[at + (i >> 1)] & 15 : b[at + (i >> 1)] >> 4];
  return new Uint8Array(out.buffer);
}

/** Preferences of one way of reading the file, with prefix sums for fast row sums. */
interface Prefs {
  pref: Float64Array;
  /** sum[k] = pref[0] + ... + pref[k - 1]. */
  sum: Float64Array;
  norm: number;
  group: number;
}

function prefsOf(pref: Float64Array, group: number): Prefs {
  const sum = new Float64Array(pref.length + 1);
  let ss = 0;
  for (let k = 0; k < pref.length; k++) {
    sum[k + 1] = sum[k] + pref[k];
    ss += pref[k] * pref[k];
  }
  return { pref, sum, norm: Math.sqrt(ss), group };
}

/** Agreement of `p` with the odd-row pattern of levels `lv` (rows continue past the last level), groups from `from`. */
function levelZ(p: Prefs, lv: { at: number; stride: number; h: number }[], from = 0): number {
  if (!p.norm) return 0;
  const n = p.pref.length;
  const end = from + n * p.group;
  let raw = 0;
  for (let li = 0; li < lv.length; li++) {
    const { at, stride } = lv[li];
    const stop = li + 1 < lv.length ? lv[li + 1].at : end;
    if (stride % p.group || at % p.group) {
      // Rows that do not start on a swap group (a 2-texel RGBA32 level): assign each group by its first byte.
      for (let g = Math.max(0, (at - from) / p.group); g < n && from + g * p.group < stop; g++) {
        const row = Math.floor((from + g * p.group - at) / stride);
        raw += row & 1 ? p.pref[g] : -p.pref[g];
      }
      continue;
    }
    for (let row = Math.max(0, Math.floor((from - at) / stride)); at + row * stride < stop; row++) {
      const s = Math.max(0, (at + row * stride - from) / p.group);
      const e = Math.min(n, (Math.min(stop, at + (row + 1) * stride) - from) / p.group);
      if (e <= s) continue;
      const part = p.sum[e] - p.sum[s];
      raw += row & 1 ? part : -part;
    }
  }
  return raw / p.norm;
}

export interface StructureVerdict {
  best: ShapeScore;
  /** The best reading of another format or row length. */
  other?: ShapeScore;
  /** The best other reading of the same format and row length. */
  family?: ShapeScore;
  /** CI: the palette region read as more texels, scored with the rows continued. */
  tailZ?: number;
  accepted: boolean;
}

/** Scores every reading of `shapes(b.length)` (or those `only` keeps), best first. */
export function scoreReadings(b: Uint8Array, only?: (s: Shape) => boolean): ShapeScore[] {
  const byFormat = new Map<string, Prefs>();
  const scores: ShapeScore[] = [];
  for (const { shape: s, lv } of cachedShapes(b.length)) {
    if (only && !only(s)) continue;
    const key = `${s.fmt}/${s.siz}`;
    let p = byFormat.get(key);
    if (!p) {
      const body = b.length - palOf(s.fmt, s.siz);
      const group = groupOf(s.siz);
      const palette = s.fmt === FMT.CI ? decodePalette(b, body, s.siz === SIZ.b4 ? 16 : 256) : undefined;
      p = prefsOf(swapPreferences(interpret(b, 0, body, s.fmt, s.siz, palette), (group * 8) / BITS[s.siz]), group);
      byFormat.set(key, p);
    }
    scores.push({ shape: s, z: levelZ(p, lv) });
  }
  return scores.sort((x, y) => y.z - x.z);
}

/** The structure test of one file: the best reading, its competitors and whether STRUCTURE_RULE accepts it. */
export function structureVerdict(b: Uint8Array): StructureVerdict | undefined {
  const scores = scoreReadings(b);
  const best = scores[0];
  if (!best) return undefined;
  const f = family(best.shape);
  const other = scores.find((x) => family(x.shape) !== f);
  const fam = scores.find((x) => x !== best && family(x.shape) === f);
  const s = best.shape;
  let tailZ: number | undefined;
  if (s.fmt === FMT.CI) {
    const body = b.length - palOf(s.fmt, s.siz);
    const pal = palOf(s.fmt, s.siz);
    const palette = decodePalette(b, body, s.siz === SIZ.b4 ? 16 : 256);
    tailZ = levelZ(prefsOf(swapPreferences(interpret(b, body, pal, s.fmt, s.siz, palette), (8 * 8) / BITS[s.siz]), 8), levels(s), body);
  }
  const R = STRUCTURE_RULE;
  const accepted =
    s.fmt === FMT.CI &&
    s.mips === 1 &&
    best.z >= R.z &&
    best.z - (other?.z ?? 0) >= R.other &&
    best.z - (fam?.z ?? 0) >= R.family &&
    (tailZ ?? 0) < R.tail;
  return { best, other, family: fam, tailZ, accepted };
}

const fmtName = (s: Shape): string => `${s.fmt === FMT.CI ? 'CI' : s.fmt === FMT.IA ? 'IA' : s.fmt === FMT.I ? 'I' : 'RGBA'}${BITS[s.siz]} ${s.w}x${s.h}${s.mips > 1 ? ` +${s.mips - 1} mips` : ''}`;

/** Pool sizes the test is run on: those a single-level CI reading can fill (texels in whole 64-bit rows, then the palette). */
const ciSize = (n: number): boolean => (n > 0x200 && (n - 0x200) % 8 === 0) || (n > 0x20 && (n - 0x20) % 8 === 0);

export const ciplain: EvidenceModule = {
  key: 'ciplain',
  readings(ctx: EvidenceCtx): Reading[] {
    const out: Reading[] = [];
    for (const [id, size] of ctx.sizes) {
      if (size > 0x2000 || !ciSize(size)) continue;
      let b: Uint8Array;
      try {
        b = ctx.ex.unpacked(`tex/${id}`);
      } catch {
        continue;
      }
      // Quick pass first: no single-level CI reading reaches the minimum, so none can be accepted.
      if (!scoreReadings(b, (s) => s.fmt === FMT.CI && s.mips === 1).some((x) => x.z >= STRUCTURE_RULE.z)) continue;
      const v = structureVerdict(b);
      if (!v?.accepted) continue;
      const s = v.best.shape;
      const info: TexInfo = ctx.plain(s.fmt, s.siz, s.w, s.h);
      out.push({
        id,
        kind: 'structure',
        src: `the file's odd-row word swap repeats every ${pad8(BITS[s.siz], s.w)} bytes and stops at the palette (z ${v.best.z.toFixed(1)}; next: ${v.other ? `${fmtName(v.other.shape)} ${v.other.z.toFixed(1)}` : 'none'})`,
        info,
        note: `measured, not a use by the game: ${fmtName(s)} beats every other reading of ${size} bytes by the calibrated margins (ciplain.ts STRUCTURE_RULE)`,
      });
    }
    return out;
  },
};
