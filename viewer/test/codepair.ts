// Pairs the US code with the code of another build (EU) for the tests that carry US code proofs to that build.
// Both code segments (init and game), the US functions of the linker map (src/gen/map.us.ts), the function map
// (core/codemap.ts), the instruction pairs of every function, and the address map that the pairs give: each US
// %hi/%lo address and the address the paired instruction builds in the other build. Numbers only.

import { u32 } from '../src/core/bytes.ts';
import { alignFunctions, isBranch, looseMaskWord, mapFunctions, maskWord, type FuncMatch, type FuncSym, type InsnPair } from '../src/core/codemap.ts';
import type { Explorer } from '../src/core/explorer.ts';
import { scanPairs } from '../src/formats/code/pairs.ts';
import * as M from '../src/gen/map.us.ts';
import { decode, formatInsn } from '../src/n64/mips.ts';

export interface Seg {
  base: number;
  code: Uint8Array;
}

/** The init code (VRAM 0x10001000, ROM 0x1000 up to the init data) and the game code (VRAM 0x15000000). */
export function codeSegs(ex: Explorer): Seg[] {
  const init = ex.version.fixed.find((r) => r.id === 'init')!;
  return [
    { base: ex.version.initVram, code: ex.rom.subarray(init.start, init.end) },
    { base: 0x15000000, code: ex.game.code },
  ];
}

export interface UsSym {
  name: string;
  vram: number;
  size: number;
  text: boolean;
}

/** The symbols of the US linker map, sorted by VRAM, with whether each lies in a .text section. */
export function usSymbols(): UsSym[] {
  const names = M.MAP_NAMES.split(' ');
  const secs: { kind: number; vram: number; size: number }[] = [];
  let v = 0;
  for (let i = 0; i < M.MAP_SECTIONS.length; i += 4) {
    v += M.MAP_SECTIONS[i + 1];
    secs.push({ kind: M.MAP_SECTIONS[i], vram: v, size: M.MAP_SECTIONS[i + 2] });
  }
  const out: UsSym[] = [];
  v = 0;
  let k = 0;
  for (let i = 0; i < M.MAP_SYMBOLS.length; i += 2) {
    v += M.MAP_SYMBOLS[i];
    while (k + 1 < secs.length && secs[k].vram + secs[k].size <= v) k++;
    out.push({ name: names[i / 2], vram: v, size: M.MAP_SYMBOLS[i + 1], text: secs[k].kind === 0 && v >= secs[k].vram });
  }
  return out;
}

export const usSymbol = (syms: UsSym[], name: string): UsSym => {
  const s = syms.find((x) => x.name === name);
  if (!s) throw new Error(`no US symbol ${name}`);
  return s;
};

export interface CodePairing {
  us: Seg[];
  other: Seg[];
  /** Every US function (one per address) and where it is in the other build. */
  funcs: FuncMatch[];
  byName: Map<string, FuncMatch>;
  /** The instruction pairs of a function (cached). */
  pairs(m: FuncMatch): InsnPair[];
  /** The US function that holds a US address, and the matched function that holds an address of the other build. */
  usFuncAt(a: number): FuncMatch | undefined;
  otherFuncAt(a: number): FuncMatch | undefined;
  /** The other build's address of a US function start (undefined when the function is unknown). */
  funcTarget(usVram: number): number | undefined;
  /** %hi/%lo pairs: the address the low half at an instruction builds. */
  usLo: Map<number, number>;
  otherLo: Map<number, number>;
  usLui: Set<number>;
  otherLui: Set<number>;
  /** US %hi/%lo address -> the addresses the paired instructions build in the other build. */
  addrMap: Map<number, Set<number>>;
  word(seg: 'us' | 'other', a: number): number;
  insn(seg: 'us' | 'other', a: number): string;
}

const segOf = (segs: Seg[], a: number) => segs.find((s) => a >= s.base && a < s.base + s.code.length);

export function pairCode(us: Explorer, other: Explorer): CodePairing {
  const U = codeSegs(us), O = codeSegs(other);
  const syms = usSymbols();
  const funcs: FuncMatch[] = [];
  U.forEach((s, k) => {
    const seen = new Set<number>();
    const fs: FuncSym[] = [];
    for (const x of syms)
      if (x.text && x.vram >= s.base && x.vram < s.base + s.code.length && !seen.has(x.vram)) {
        seen.add(x.vram);
        fs.push({ name: x.name, vram: x.vram, size: x.size });
      }
    funcs.push(...mapFunctions(s.code, O[k].code, s.base, fs));
  });
  const byName = new Map(funcs.map((m) => [m.f.name, m]));
  const byVram = new Map(funcs.map((m) => [m.f.vram, m]));
  const sortedU = [...funcs].sort((a, b) => a.f.vram - b.f.vram);
  const sortedO = [...funcs].sort((a, b) => a.at - b.at);
  const find = (xs: FuncMatch[], a: number, start: (m: FuncMatch) => number, size: (m: FuncMatch) => number) => {
    let lo = 0, hi = xs.length - 1;
    while (lo < hi) {
      const mid = (lo + hi + 1) >> 1;
      if (start(xs[mid]) <= a) lo = mid;
      else hi = mid - 1;
    }
    const m = xs[lo];
    return m && a >= start(m) && a < start(m) + size(m) ? m : undefined;
  };
  // %hi/%lo pairs: scanPairs follows the code in order. A low half that it cannot pair (the lui is in another basic
  // block, reached by a branch) gets the last lui of its base register before it in the same function, when no
  // other instruction in between writes that register (IDO's indexed addu excepted).
  const lo = (segs: Seg[], starts: Set<number>, spans: [number, number][]) => {
    const m = new Map<number, number>();
    const l = new Set<number>();
    for (const s of segs)
      scanPairs(s.code, 0, s.code.length, s.base, {
        funcStart: (pc) => starts.has(pc),
        pair: (luiOff, loOff, addr) => {
          m.set(s.base + loOff, addr);
          l.add(s.base + luiOff);
        },
      });
    for (const [start, size] of spans) {
      const s = segOf(segs, start);
      if (!s) continue;
      for (let a = start; a < start + size; a += 4) {
        if (m.has(a)) continue;
        const i = decode(u32(s.code, a - s.base), a);
        if ((i.pair !== 'addiu' && i.pair !== 'load' && i.pair !== 'store') || i.rs === 0 || i.rs === 29) continue;
        for (let b = a - 4; b >= start; b -= 4) {
          const j = decode(u32(s.code, b - s.base), b);
          if (j.pair === 'lui' && j.rt === i.rs) {
            m.set(a, ((j.word & 0xffff) * 0x10000 + i.simm) >>> 0);
            l.add(b);
            break;
          }
          // IDO's indexed form: addu base, base, index keeps the high half (pairs.ts)
          if (j.op === 'addu' && j.rd === i.rs && (j.rs === i.rs) !== (j.rt === i.rs)) continue;
          if (j.writes === i.rs) break;
        }
      }
    }
    return { m, l };
  };
  const ul = lo(U, new Set(funcs.map((m) => m.f.vram)), funcs.map((m) => [m.f.vram, m.f.size])),
    ol = lo(O, new Set(funcs.map((m) => m.at)), funcs.map((m) => [m.at, m.size]));
  const cache = new Map<FuncMatch, InsnPair[]>();
  const pairs = (m: FuncMatch) => {
    let p = cache.get(m);
    if (!p) {
      const s = segOf(U, m.f.vram)!, t = segOf(O, m.at) ?? O[U.indexOf(s)];
      p = alignFunctions(s.code, m.f.vram, m.f.size, t.code, m.at, m.size, s.base);
      cache.set(m, p);
    }
    return p;
  };
  const addrMap = new Map<number, Set<number>>();
  for (const m of funcs)
    for (const p of pairs(m)) {
      if (p.from === undefined || p.to === undefined) continue;
      const a = ul.m.get(p.from), b = ol.m.get(p.to);
      if (a !== undefined && b !== undefined) (addrMap.get(a) ?? addrMap.set(a, new Set()).get(a)!).add(b);
    }
  const word = (seg: 'us' | 'other', a: number) => {
    const s = segOf(seg === 'us' ? U : O, a)!;
    return u32(s.code, a - s.base);
  };
  return {
    us: U,
    other: O,
    funcs,
    byName,
    pairs,
    usFuncAt: (a) => find(sortedU, a, (m) => m.f.vram, (m) => m.f.size),
    otherFuncAt: (a) => find(sortedO, a, (m) => m.at, (m) => m.size),
    funcTarget: (v) => byVram.get(v)?.at,
    usLo: ul.m,
    otherLo: ol.m,
    usLui: ul.l,
    otherLui: ol.l,
    addrMap,
    word,
    insn: (seg, a) => formatInsn(decode(word(seg, a), a)),
  };
}

/** Every j / jal in the segments whose target is `target`: the instruction addresses. */
export function callsTo(segs: Seg[], target: number): number[] {
  const out: number[] = [];
  for (const s of segs)
    for (let o = 0; o + 4 <= s.code.length; o += 4) {
      const w = u32(s.code, o);
      const op = w >>> 26;
      if ((op === 2 || op === 3) && (((w & 0x3ffffff) << 2) | ((s.base + o) & 0xf0000000)) >>> 0 === target >>> 0) out.push(s.base + o);
    }
  return out;
}

const lowCache = new WeakMap<CodePairing, Set<number>>();
/** The (US low 16 bits, other low 16 bits) of every unambiguous addrMap entry, as one number. */
function lowHalves(cp: CodePairing): Set<number> {
  let s = lowCache.get(cp);
  if (!s) {
    s = new Set();
    for (const [a, bs] of cp.addrMap) if (bs.size === 1) for (const b of bs) s.add(((a & 0xffff) << 16) | (b & 0xffff));
    lowCache.set(cp, s);
  }
  return s;
}

/** How one paired instruction differs between the builds. */
export type Diff =
  | { kind: 'call'; from: number; to: number; ok: boolean }
  | { kind: 'address'; from: number; to: number; ok: boolean }
  | { kind: 'constant'; from: number; to: number; ok: boolean }
  | { kind: 'branch'; from: number; to: number; ok: boolean }
  | { kind: 'frame'; from: number; to: number }
  | { kind: 'other'; from?: number; to?: number };

/**
 * Classifies every instruction of a function whose words differ between the builds: a j / jal (ok when it targets
 * the other build's copy of the US target), a %hi/%lo half (ok when the address is the one addrMap gives), a
 * link-time constant (a %hi/%lo of an address below 0x8000, ok when `constant(us)` gives the other build's value),
 * or another difference (an instruction only one build has, or a changed word): those are the code changes.
 */
export function diffFunction(cp: CodePairing, m: FuncMatch, constant: (us: number) => number): Diff[] {
  const out: Diff[] = [];
  const counterpart = new Map<number, number>();
  for (const p of cp.pairs(m)) if (p.from !== undefined && p.to !== undefined) counterpart.set(p.from, p.to);
  for (const p of cp.pairs(m)) {
    if (p.from === undefined || p.to === undefined) {
      out.push({ kind: 'other', from: p.from, to: p.to });
      continue;
    }
    const a = cp.word('us', p.from), b = cp.word('other', p.to);
    if (a === b) continue;
    const op = a >>> 26;
    if ((op === 2 || op === 3) && maskWord(a) === maskWord(b)) {
      const ta = (((a & 0x3ffffff) << 2) | (p.from & 0xf0000000)) >>> 0, tb = (((b & 0x3ffffff) << 2) | (p.to & 0xf0000000)) >>> 0;
      out.push({ kind: 'call', from: p.from, to: p.to, ok: cp.funcTarget(ta) === tb });
      continue;
    }
    const la = cp.usLo.get(p.from), lb = cp.otherLo.get(p.to);
    if (la !== undefined && lb !== undefined) {
      if (la < 0x8000) out.push({ kind: 'constant', from: p.from, to: p.to, ok: constant(la) === lb });
      else out.push({ kind: 'address', from: p.from, to: p.to, ok: [...(cp.addrMap.get(la) ?? [])].length === 1 && cp.addrMap.get(la)!.has(lb) });
      continue;
    }
    if (cp.usLui.has(p.from) && cp.otherLui.has(p.to) && maskWord(a) === maskWord(b)) continue; // its low halves are checked
    // A low half whose lui neither scan found (its base comes from another path): ok when some address pair of
    // addrMap has these two low halves.
    if (maskWord(a) === maskWord(b) && maskWord(a) !== a && !isBranch(a)) {
      out.push({ kind: 'address', from: p.from, to: p.to, ok: lowHalves(cp).has(((a & 0xffff) << 16) | (b & 0xffff)) });
      continue;
    }
    // A branch whose offset differs: ok when it goes to the counterpart of the US target.
    if (isBranch(a) && looseMaskWord(a) === looseMaskWord(b)) {
      const ta = (p.from + 4 + ((a << 16) >> 14)) >>> 0, tb = (p.to + 4 + ((b << 16) >> 14)) >>> 0;
      out.push({ kind: 'branch', from: p.from, to: p.to, ok: counterpart.get(ta) === tb });
      continue;
    }
    // A stack slot at another offset (another frame size).
    if (((a >>> 21) & 31) === 29 && looseMaskWord(a) === looseMaskWord(b)) {
      out.push({ kind: 'frame', from: p.from, to: p.to });
      continue;
    }
    out.push({ kind: 'other', from: p.from, to: p.to });
  }
  return out;
}

/** The explanations of the code changes of one function (unexplainedDiffs). */
export interface DiffRules {
  /** [US address, EU address] of one object that the address map does not pair unambiguously (checked by the caller). */
  reloc?: [number, number][];
  /** [US, EU] 16-bit immediates that change (PAL frame counts and rates). */
  imm?: [number, number][];
  /** [US target, EU target] of a jal whose EU callee the function map does not pair (checked by the caller). */
  calls?: [number, number][];
  /** Instruction words that only one build has, in this function (US first, EU second), with the reason. */
  only?: { us?: number[]; eu?: number[]; why: string }[];
}

const imm16 = (w: number) => w & 0xffff;
const sameButImm = (a: number, b: number) => (a & 0xffff0000) === (b & 0xffff0000);

/**
 * The code changes of a function that `rules` does not explain. The diffs of diffFunction, then: an address diff whose
 * two halves are a `reloc` pair; a call to a `calls` target; a word changed only in its immediate by an `imm` pair (in
 * place, or an instruction that one build has where the other has the same instruction with that immediate, in the
 * same run of changes); an instruction moved within a run of changes (the same word on both sides); and `only` words.
 */
export function unexplainedDiffs(cp: CodePairing, m: FuncMatch, constant: (us: number) => number, rules: DiffRules): { from?: number; to?: number; insn: string }[] {
  const bad = new Set(diffFunction(cp, m, constant).filter((d) => d.kind === 'other' || (d.kind !== 'frame' && !d.ok)).map((d) => `${d.from}:${d.to}`));
  const relocOk = (wu: number, wo: number, la?: number, lb?: number) =>
    (rules.reloc ?? []).some(([u, e]) => (la === u && lb === e) || (sameButImm(wu, wo) && imm16(wu) === (u & 0xffff) && imm16(wo) === (e & 0xffff)));
  const immOk = (wu: number, wo: number) => sameButImm(wu, wo) && (rules.imm ?? []).some(([u, e]) => imm16(wu) === (u & 0xffff) && imm16(wo) === (e & 0xffff));
  const target = (w: number, a: number) => (((w & 0x3ffffff) << 2) | (a & 0xf0000000)) >>> 0;
  const out: { from?: number; to?: number; insn: string }[] = [];
  const onlyUs = (rules.only ?? []).flatMap((o) => o.us ?? []), onlyEu = (rules.only ?? []).flatMap((o) => o.eu ?? []);
  let run: InsnPair[] = [];
  const flush = () => {
    const us: { a: number; w: number }[] = [], eu: { a: number; w: number }[] = [];
    for (const p of run) {
      if (p.from !== undefined && p.to !== undefined) {
        const wu = cp.word('us', p.from), wo = cp.word('other', p.to);
        const call = (wu >>> 26 === 3 || wu >>> 26 === 2) && (rules.calls ?? []).some(([u, e]) => target(wu, p.from!) === u && target(wo, p.to!) === e);
        if (call || relocOk(wu, wo, cp.usLo.get(p.from), cp.otherLo.get(p.to)) || immOk(wu, wo)) continue;
        us.push({ a: p.from, w: wu });
        eu.push({ a: p.to, w: wo });
      } else if (p.from !== undefined) us.push({ a: p.from, w: cp.word('us', p.from) });
      else if (p.to !== undefined) eu.push({ a: p.to, w: cp.word('other', p.to) });
    }
    // The US words of the run against its EU words: the same word (moved), or the word with an imm or reloc change.
    const used = new Set<number>();
    const left: { a: number; w: number }[] = [];
    for (const x of us) {
      const k = eu.findIndex((y, i) => !used.has(i) && (y.w === x.w || immOk(x.w, y.w) || relocOk(x.w, y.w, cp.usLo.get(x.a), cp.otherLo.get(y.a))));
      if (k >= 0) used.add(k);
      else left.push(x);
    }
    for (const x of left) {
      const k = onlyUs.indexOf(x.w);
      if (k >= 0) onlyUs.splice(k, 1);
      else out.push({ from: x.a, insn: `US ${cp.insn('us', x.a)}` });
    }
    eu.forEach((y, i) => {
      if (used.has(i)) return;
      const k = onlyEu.indexOf(y.w);
      if (k >= 0) onlyEu.splice(k, 1);
      else out.push({ to: y.a, insn: `EU ${cp.insn('other', y.a)}` });
    });
    run = [];
  };
  for (const p of cp.pairs(m)) {
    if (bad.has(`${p.from}:${p.to}`)) run.push(p);
    else if (run.length) flush();
  }
  if (run.length) flush();
  // every `only` word must be used: a rule that explains nothing is a stale rule
  for (const w of onlyUs) out.push({ insn: `unused US rule word ${w.toString(16)}` });
  for (const w of onlyEu) out.push({ insn: `unused EU rule word ${w.toString(16)}` });
  return out;
}
