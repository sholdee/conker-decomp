// Code signatures: finds a function of one version in the game code of another, and lines the two up
// instruction by instruction. signature.ts does the same for tables in .data.
//
// Only the US code has a decomp. The other versions hold mostly the same C, compiled by the same compiler,
// at other addresses. Two compilations of one function differ only in what the linker fills in:
//   - the target of a jal or j,
//   - the two halves of an address: `lui rX, %hi(sym)` and the `%lo(sym)` of an addiu, ori, load or store that
//     uses rX as its base (pairs are tracked as in formats/code/pairs.ts),
//   - the stack frame, when a local changed size: the offset of an sp-relative load or store.
// maskCode() zeroes those bits. Equal masked words are the same instruction of the same C.
//
// locateCode() finds where a run of US instructions lies in another version (votes of 6-instruction windows for
// one displacement). alignCode() is the longest common subsequence of the masked words of two ranges: the pairs
// of instructions that are the same. matchFunction() does both for one function.
//
// The browser has one ROM, so results are recorded where they are used (for example
// formats/texture/evidence/protocensus.ts) and the tests repeat the search on the local ROMs.

import { decode } from '../n64/mips.ts';

export interface MaskedCode {
  /** VRAM of word 0. */
  vram: number;
  /** The instruction words. */
  words: Uint32Array;
  /** The words with the link-dependent bits zeroed. */
  masked: Uint32Array;
  /**
   * At the low half of a %hi/%lo pair: the address or constant the pair builds. -1 elsewhere. A pair whose high
   * half is `lui rX, 0` builds a link-time absolute symbol (linkConstants).
   */
  resolved: Float64Array;
}

/** Reads MIPS code (big-endian words) and masks the link-dependent bits. */
export function maskCode(code: Uint8Array, vram: number): MaskedCode {
  const n = code.length >> 2;
  const words = new Uint32Array(n);
  const masked = new Uint32Array(n);
  const resolved = new Float64Array(n).fill(-1);
  const hi = new Float64Array(32).fill(-1);
  let resetAfter = -1;
  for (let k = 0; k < n; k++) {
    const o = k * 4;
    const x = ((code[o] << 24) | (code[o + 1] << 16) | (code[o + 2] << 8) | code[o + 3]) >>> 0;
    words[k] = masked[k] = x;
    // The tracked high halves end after an unconditional jump and its delay slot (pairs.ts).
    if (k === resetAfter) hi.fill(-1);
    if (x === 0) continue;
    const i = decode(x, vram + o);
    if (i.flow === 'jump' || i.flow === 'jr') resetAfter = k + 2;
    const opc = x >>> 26;
    if (opc === 2 || opc === 3) {
      masked[k] = x & 0xfc000000;
      continue;
    }
    if (i.pair === 'lui') {
      hi[i.rt] = (x & 0xffff) * 0x10000;
      masked[k] = x & 0xffff0000;
      continue;
    }
    if ((i.pair === 'addiu' || i.pair === 'load' || i.pair === 'store') && hi[i.rs] !== -1) {
      resolved[k] = (hi[i.rs] + i.simm) >>> 0;
      masked[k] = x & 0xffff0000;
    } else if (i.pair === 'ori' && hi[i.rs] !== -1) {
      resolved[k] = (hi[i.rs] + (x & 0xffff)) >>> 0;
      masked[k] = x & 0xffff0000;
    } else if (i.rs === 29 && ((opc === 9 && i.rt !== 29) || opc >= 0x20)) {
      // sp-relative: `addiu rX, $sp, N` (the address of a local) and loads and stores of the frame
      masked[k] = x & 0xffff0000;
    }
    // IDO's indexed form `addu $at, $at, $tN` keeps the high half (pairs.ts).
    if (i.op === 'addu' && i.rd !== 0 && hi[i.rd] !== -1 && (i.rs === i.rd) !== (i.rt === i.rd)) continue;
    if (i.writes > 0) hi[i.writes] = -1;
  }
  return { vram, words, masked, resolved };
}

const GRAM = 6;

function gram(m: Uint32Array, k: number): number {
  let h = 2166136261;
  for (let j = 0; j < GRAM; j++) {
    h ^= m[k + j];
    h = Math.imul(h, 16777619);
    h ^= h >>> 13;
  }
  return h >>> 0;
}

const indexes = new WeakMap<MaskedCode, Map<number, number[]>>();

function gramIndex(c: MaskedCode): Map<number, number[]> {
  let ix = indexes.get(c);
  if (ix) return ix;
  ix = new Map();
  for (let k = 0; k + GRAM <= c.masked.length; k++) {
    const h = gram(c.masked, k);
    const a = ix.get(h);
    if (a) a.push(k);
    else ix.set(h, [k]);
  }
  indexes.set(c, ix);
  return ix;
}

export interface CodeLocation {
  /** Word index in `b` minus word index in `a`, for most of the windows. */
  delta: number;
  /** Windows of GRAM instructions that vote for `delta`, of `grams`. */
  votes: number;
  grams: number;
  /** The votes of the next best displacement. */
  runnerUp: number;
}

/** Where the words [start, end) of `a` lie in `b`: the displacement most of their 6-instruction windows agree on. */
export function locateCode(a: MaskedCode, start: number, end: number, b: MaskedCode): CodeLocation | undefined {
  const ix = gramIndex(b);
  const votes = new Map<number, number>();
  let grams = 0;
  for (let k = start; k + GRAM <= end; k++) {
    grams++;
    const hits = ix.get(gram(a.masked, k));
    // A window that occurs all over the code (a run of nops, a common prologue) says nothing.
    if (!hits || hits.length > 50) continue;
    for (const h of hits) votes.set(h - k, (votes.get(h - k) ?? 0) + 1);
  }
  let best = 0;
  let delta = 0;
  let runnerUp = 0;
  for (const [d, n] of votes) {
    if (n > best) {
      runnerUp = best;
      best = n;
      delta = d;
    } else if (n > runnerUp) runnerUp = n;
  }
  return best ? { delta, votes: best, grams, runnerUp } : undefined;
}

/** The longest common subsequence of a[s, e) and b[s2, e2): the pairs [index in a, index in b] of equal words. */
export function alignCode(a: Uint32Array, s: number, e: number, b: Uint32Array, s2: number, e2: number): [number, number][] {
  const n = e - s;
  const m = e2 - s2;
  const dp: Uint16Array[] = [];
  for (let i = 0; i <= n; i++) dp.push(new Uint16Array(m + 1));
  for (let i = n - 1; i >= 0; i--) {
    for (let j = m - 1; j >= 0; j--) dp[i][j] = a[s + i] === b[s2 + j] ? dp[i + 1][j + 1] + 1 : Math.max(dp[i + 1][j], dp[i][j + 1]);
  }
  const out: [number, number][] = [];
  let i = 0;
  let j = 0;
  while (i < n && j < m) {
    if (a[s + i] === b[s2 + j]) out.push([s + i++, s2 + j++]);
    else if (dp[i + 1][j] >= dp[i][j + 1]) i++;
    else j++;
  }
  return out;
}

export interface FunctionMatch {
  /** VRAM in `b` of the instruction that lines up with the first aligned instruction of the function. */
  vram: number;
  /** Instructions of the function that have an equal masked instruction in `b`, in order. */
  equal: number;
  /** Instructions of the function. */
  length: number;
  /** Word index in `a` to word index in `b`, for the equal instructions. */
  pairs: Map<number, number>;
  location: CodeLocation;
}

/**
 * Lines up the function at `vram` (`size` bytes) of `a` with `b`. `equal === length` means the two are the same
 * instructions apart from what the linker fills in: the same C. Returns undefined when no window of the function
 * occurs in `b`.
 */
export function matchFunction(a: MaskedCode, vram: number, size: number, b: MaskedCode, slack = 64): FunctionMatch | undefined {
  const k = (vram - a.vram) >> 2;
  const n = size >> 2;
  const location = locateCode(a, k, k + n, b);
  if (!location) return undefined;
  const s2 = Math.max(0, k + location.delta - slack);
  const e2 = Math.min(b.masked.length, k + n + location.delta + slack);
  const al = alignCode(a.masked, k, k + n, b.masked, s2, e2);
  if (!al.length) return undefined;
  return { vram: b.vram + (al[0][1] - (al[0][0] - k)) * 4, equal: al.length, length: n, pairs: new Map(al), location };
}

/** The target of the jal or j at word `k`, or -1. */
export function jumpTarget(c: MaskedCode, k: number): number {
  const x = c.words[k];
  const opc = x >>> 26;
  if (opc !== 2 && opc !== 3) return -1;
  return (((c.vram + k * 4 + 4) & 0xf0000000) | ((x & 0x3ffffff) << 2)) >>> 0;
}

/** The VRAM of every jal or j to `target`. */
export function callSites(c: MaskedCode, target: number): number[] {
  const out: number[] = [];
  for (let k = 0; k < c.words.length; k++) if (jumpTarget(c, k) === target) out.push(c.vram + k * 4);
  return out;
}

/** The VRAM of every low half of a %hi/%lo pair that builds an address in [lo, hi). */
export function addressRefs(c: MaskedCode, lo: number, hi = lo + 1): number[] {
  const out: number[] = [];
  for (let k = 0; k < c.resolved.length; k++) if (c.resolved[k] >= lo && c.resolved[k] < hi) out.push(c.vram + k * 4);
  return out;
}

export interface LinkConstant {
  /** VRAM of the instruction that adds the low half. */
  at: number;
  value: number;
}

/**
 * The link-time absolute symbols the code names: every %hi/%lo pair whose high half is `lui rX, 0`. The compiler
 * loads a small number with one `addiu rX, $zero, N`; only the address of a symbol gets the two halves, and a
 * symbol below 0x8000 gets a zero high half. The game's texture ids are such symbols (`AssetSym_0D0F` of
 * include/assetids.h; conker/assetsyms.us.txt has `AssetSym_0D0F = 0xD0F`). A pair whose low half sits behind a branch of the lui is found too:
 * the scan follows the register for `window` instructions, until something else writes it.
 */
export function linkConstants(c: MaskedCode, window = 16): LinkConstant[] {
  const out = new Map<number, number>();
  for (let k = 0; k < c.words.length; k++) {
    const x = c.words[k];
    // lui rt, 0 (rs is 0 in a lui; rt 0 is a float constant in a data island, not an instruction)
    if ((x & 0xffe0ffff) >>> 0 !== 0x3c000000) continue;
    const rt = (x >>> 16) & 31;
    if (rt === 0) continue;
    for (let j = k + 1; j < Math.min(c.words.length, k + 1 + window); j++) {
      const y = c.words[j];
      if (y === 0) continue;
      const i = decode(y, c.vram + j * 4);
      if ((i.pair === 'addiu' || i.pair === 'ori' || i.pair === 'load' || i.pair === 'store') && i.rs === rt) {
        out.set(c.vram + j * 4, i.pair === 'ori' ? y & 0xffff : i.simm >>> 0);
        if (i.writes === rt) break;
        continue;
      }
      if (i.writes === rt) break;
    }
  }
  return [...out].map(([at, value]) => ({ at, value })).sort((p, q) => p.at - q.at);
}
