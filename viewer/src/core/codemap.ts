// Maps the functions of one build's MIPS code onto another build of the same game (US onto EU): the same functions
// at shifted addresses, with other jal targets, other %hi/%lo addresses and other link-time constants.
//
// A function's signature is its instruction words with the parts a relink changes masked out (maskWord): the target
// of a j / jal, the immediate of a lui, and the immediate of an addiu / ori / load / store whose base is neither $sp
// nor $zero (the %lo half of an address, or a link-time constant such as a texture id). Everything else (registers,
// branch offsets, slti / andi / li constants, stack offsets) must be equal. A function whose masked words occur
// exactly once in the other code is an exact match. A function whose words occur several times (a short getter)
// takes the address its neighbours give. A run of functions that do not occur (the other build changed them) takes
// the range between its neighbours, split by aligning the run. alignFunctions pairs the instructions of two ranges:
// one to one for equal masked words, else by a longest common subsequence of the loosely masked words
// (looseMaskWord: branch offsets and stack offsets masked too).
//
// Used by the tests that carry US proofs to EU (test/codepair.ts, test/texture-evidence-census-eu.test.ts). Pure:
// bytes in, numbers out.

import { u32 } from './bytes.ts';

export interface FuncSym {
  name: string;
  vram: number;
  size: number;
}

export interface FuncMatch {
  f: FuncSym;
  /** VRAM of the function in the other code, and its size there. */
  at: number;
  size: number;
  /**
   * 'exact': the masked words occur once, at `at`. 'repeated': they occur several times, and `at` is the one at the
   * address the previous match gives. 'changed': they do not occur; `at`/`size` is the range between the neighbours.
   */
  how: 'exact' | 'repeated' | 'changed';
}

// I-type opcodes whose immediate a relink can change (when the base is not $sp): addiu, ori, the loads and stores.
const RELOC_IMM = new Set([0x09, 0x0d, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x28, 0x29, 0x2a, 0x2b, 0x2e, 0x31, 0x35, 0x39, 0x3d]);

/** The word with the parts a relink changes set to zero (see the header). */
export function maskWord(w: number): number {
  const op = w >>> 26;
  if (op === 2 || op === 3) return (op << 26) >>> 0;
  if (op === 0x0f) return (w & 0xffff0000) >>> 0;
  const rs = (w >>> 21) & 31;
  if (RELOC_IMM.has(op) && rs !== 29 && rs !== 0) return (w & 0xffff0000) >>> 0;
  return w >>> 0;
}

function masked(code: Uint8Array): Uint32Array {
  const m = new Uint32Array(code.length >>> 2);
  for (let i = 0; i < m.length; i++) m[i] = maskWord(u32(code, i * 4));
  return m;
}

/**
 * Maps every function of `funcs` (VRAM in `from`, sorted or not) onto `to`. Both codes start at VRAM `base`.
 * Functions shorter than `minWords` never anchor (they occur too often to place on their own).
 */
export function mapFunctions(from: Uint8Array, to: Uint8Array, base: number, funcs: FuncSym[], minWords = 6): FuncMatch[] {
  const fs = [...funcs].filter((f) => f.size > 0 && f.vram >= base && f.vram + f.size <= base + from.length).sort((a, b) => a.vram - b.vram);
  const tm = masked(to);
  const index = new Map<number, number[]>();
  for (let i = 0; i + 1 < tm.length; i++) {
    const k = tm[i] * 31 + tm[i + 1];
    (index.get(k) ?? index.set(k, []).get(k)!).push(i);
  }
  const hits = fs.map((f) => {
    const n = f.size >>> 2;
    const sig = Array.from({ length: n }, (_, k) => maskWord(u32(from, f.vram - base + k * 4)));
    if (n < 2) return [] as number[];
    return (index.get(sig[0] * 31 + sig[1]) ?? []).filter((c) => c + n <= tm.length && sig.every((s, k) => tm[c + k] === s)).map((c) => base + c * 4);
  });
  // Anchors: unique hits of functions of at least minWords, kept only while their addresses increase.
  const out: FuncMatch[] = [];
  let lastAnchor = -1;
  const isAnchor = fs.map((f, i) => {
    if (hits[i].length !== 1 || f.size >>> 2 < minWords || hits[i][0] <= lastAnchor) return false;
    lastAnchor = hits[i][0];
    return true;
  });
  for (let i = 0; i < fs.length; i++) {
    const f = fs[i];
    if (isAnchor[i]) {
      out.push({ f, at: hits[i][0], size: f.size, how: 'exact' });
      continue;
    }
    const prev = out[i - 1];
    const expect = prev ? prev.at + prev.size + (f.vram - (prev.f.vram + prev.f.size)) : f.vram;
    if (hits[i].includes(expect)) {
      out.push({ f, at: expect, size: f.size, how: hits[i].length === 1 ? 'exact' : 'repeated' });
      continue;
    }
    // Changed: a run of functions [i, k) that do not match where the previous one ends. The run's range in the
    // other code goes from there to the next function that matches at an address after it; the run is aligned
    // as one block (alignFunctions), and each function takes the span of its paired instructions.
    let k = i + 1;
    let end = base + to.length;
    for (; k < fs.length; k++) {
      const h = hits[k].length === 1 && hits[k][0] >= expect ? hits[k][0] : undefined;
      if (h !== undefined) {
        end = h - (fs[k].vram - (fs[k - 1].vram + fs[k - 1].size));
        break;
      }
    }
    const runEnd = fs[k - 1].vram + fs[k - 1].size;
    const pairs = alignFunctions(from, f.vram, runEnd - f.vram, to, expect, Math.max(0, end - expect), base);
    let cursor = expect;
    for (let j = i; j < k; j++) {
      const g = fs[j];
      const mine = pairs.filter((p) => p.from !== undefined && p.from >= g.vram && p.from < g.vram + g.size && p.to !== undefined).map((p) => p.to!);
      // the next function's first paired instruction bounds this one
      const nextFirst = j + 1 < k ? pairs.find((p) => p.from !== undefined && p.from >= fs[j + 1].vram && p.to !== undefined)?.to : undefined;
      const start = j === i ? expect : cursor;
      const stop = j + 1 < k ? (nextFirst ?? (mine.length ? mine[mine.length - 1] + 4 : start)) - (fs[j + 1].vram - (g.vram + g.size)) : end;
      out.push({ f: g, at: start, size: Math.max(0, stop - start), how: 'changed' });
      cursor = stop + (j + 1 < k ? fs[j + 1].vram - (g.vram + g.size) : 0);
    }
    i = k - 1;
  }
  return out;
}

/** One instruction of a function and its counterpart (undefined when the other build has no such instruction). */
export interface InsnPair {
  from?: number;
  to?: number;
}

/** Branches: the conditional ones of opcodes 1, 4-7 and 0x14-0x17, and the COP1 bc1f / bc1t family. */
export function isBranch(w: number): boolean {
  const op = w >>> 26;
  return op === 1 || (op >= 4 && op <= 7) || (op >= 0x14 && op <= 0x17) || (op === 0x11 && ((w >>> 21) & 31) === 8);
}

/**
 * maskWord, and also the offset of a branch and the immediate of an addiu / load / store on $sp: an insertion moves
 * the branch targets after it, and a larger frame moves every stack slot. Only for pairing a changed function.
 */
export function looseMaskWord(w: number): number {
  if (isBranch(w)) return (w & 0xffff0000) >>> 0;
  const op = w >>> 26;
  if (RELOC_IMM.has(op) && ((w >>> 21) & 31) === 29) return (w & 0xffff0000) >>> 0;
  return maskWord(w);
}

/**
 * Pairs the instructions of [fromAt, fromAt + fromSize) in `from` with those of [toAt, toAt + toSize) in `to`: one
 * to one when the masked words are equal, else by a longest common subsequence of the loosely masked words
 * (looseMaskWord). Unpaired instructions of either side come as pairs with one address missing, in order.
 */
export function alignFunctions(from: Uint8Array, fromAt: number, fromSize: number, to: Uint8Array, toAt: number, toSize: number, base: number): InsnPair[] {
  const wa = Array.from({ length: fromSize >>> 2 }, (_, k) => u32(from, fromAt - base + k * 4));
  const wb = Array.from({ length: toSize >>> 2 }, (_, k) => u32(to, toAt - base + k * 4));
  if (wa.length === wb.length && wa.every((x, k) => maskWord(x) === maskWord(wb[k]))) return wa.map((_, k) => ({ from: fromAt + k * 4, to: toAt + k * 4 }));
  const a = wa.map(looseMaskWord), b = wb.map(looseMaskWord);
  const n = a.length, m = b.length;
  // LCS table, rows of m + 1
  const L = new Uint16Array((n + 1) * (m + 1));
  for (let i = n - 1; i >= 0; i--)
    for (let j = m - 1; j >= 0; j--)
      L[i * (m + 1) + j] = a[i] === b[j] ? L[(i + 1) * (m + 1) + j + 1] + 1 : Math.max(L[(i + 1) * (m + 1) + j], L[i * (m + 1) + j + 1]);
  const out: InsnPair[] = [];
  let i = 0, j = 0;
  while (i < n || j < m) {
    if (i < n && j < m && a[i] === b[j]) out.push({ from: fromAt + i++ * 4, to: toAt + j++ * 4 });
    else if (j < m && (i >= n || L[i * (m + 1) + j + 1] >= L[(i + 1) * (m + 1) + j])) out.push({ to: toAt + j++ * 4 });
    else out.push({ from: fromAt + i++ * 4 });
  }
  return out;
}
