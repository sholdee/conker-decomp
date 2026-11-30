// The icon argument of every '#' format call of a build, read from its code: the census's bound on the gHudIcons index
// (evidence/census.ts hudSpriteCalls) for a build that is not the decomp (EU, debug, ECTS). Numbers only.
//
// Two readings, over the same control-flow graph of a function (branches with their delay slots, branch-likely, calls
// that clobber the caller-saved registers, and the cases of a switch: .data words that point into the function):
//
// iconArgs (EU and its US control). A '#' site is a %hi/%lo pair of a word-aligned "#\0" string:
//  - forward from the site, every path, to the calls of text_print (the format in $a0, the icon in $a1) and
//    text_printAt (the format in $a3, the icon in the stack slot 0x10($sp)) that get the address;
//  - backward from each such call, every path, to the instructions that write the icon (reaching definitions), and
//    from each of those to the definitions of its operands.
//
// printCalls (the prototypes, and the check that no format is held in .data on US and EU). It starts from the calls,
// not from the strings: every jal to text_print and text_printAt of the code, with the format register resolved
// backward to the set of constant addresses it can hold. A call whose format is not a constant on every path is
// `variable`, and the caller must explain it. For a constant format, text_parseFormat is run on the string: each '#'
// takes the next argument word (after the words its '%' conversions took), and that argument is evaluated as above.
//
// Constants, comparisons (0 or 1), masks, sums and differences are evaluated as intervals over every path; a load is a
// leaf that the caller bounds (`bound`). A loop that feeds the value back, or a value that comes from the function's
// caller, makes the icon unresolved, and the caller must explain it.

import { u32 } from '../src/core/bytes.ts';
import type { Explorer } from '../src/core/explorer.ts';
import { scanPairs } from '../src/formats/code/pairs.ts';
import { decode, formatInsn, type Insn } from '../src/n64/mips.ts';
import { codeSegs, type CodePairing, type Seg } from './codepair.ts';

export interface IconLeaf {
  /** The instruction that loads the value. */
  at: number;
  insn: string;
  /** The address it loads from, when its base is a %hi/%lo pair. */
  addr?: number;
}

export interface IconArg {
  /** The '#' %hi/%lo low half and the call that prints with it. */
  site: number;
  call: number;
  fn: string;
  callee: 'text_print' | 'text_printAt';
  /** The icon as an interval over every path, with the leaves bounded by `bound`; undefined when not resolved. */
  lo?: number;
  hi?: number;
  leaves: IconLeaf[];
  fail?: string;
  /** The instructions that compute the icon. */
  chain: string[];
}

/** The code of one build as the readings need it. */
export interface CodeView {
  segs: Seg[];
  /** %hi/%lo pairs: the address the low half at an instruction builds. */
  lo: Map<number, number>;
  /** The function that holds an address: its name and [start, end). */
  fnAt(a: number): { name: string; start: number; end: number } | undefined;
  /**
   * Set when the function ranges come from the code and not from a linker map (protoView): a range can then hold
   * a second function whose start was not found. A search for the definitions of a value that reaches an
   * instruction with no predecessor then fails (that instruction can be the entry of such a function), where a
   * view with a map takes it as dead code. One kind of dead instruction is known and passed over: the copy that
   * IDO leaves in front of the target of a branch-likely (the same word as the branch's delay slot).
   */
  strict?: boolean;
}

/** One side of a US/EU pairing as a CodeView. */
export function pairingView(cp: CodePairing, side: 'us' | 'other'): CodeView {
  const fnAt = side === 'us' ? cp.usFuncAt : cp.otherFuncAt;
  return {
    segs: side === 'us' ? cp.us : cp.other,
    lo: side === 'us' ? cp.usLo : cp.otherLo,
    fnAt: (a) => {
      const f = fnAt(a);
      if (!f) return undefined;
      const start = side === 'us' ? f.f.vram : f.at;
      return { name: f.f.name, start, end: start + (side === 'us' ? f.f.size : f.size) };
    },
  };
}

/**
 * The function starts of code that has no linker map (a prototype), from the code itself: the segment start, every
 * jal target, and the first instruction after a `jr $ra` and its delay slot that no branch of the function before it
 * reaches or passes (IDO puts one return at the end of a function). A start that is missed joins two functions (a
 * function that does not end with a return, before one that only a pointer calls). The readings are made so that
 * this cannot narrow a bound: the first instruction of the second function has no predecessor, and a search for
 * definitions that reaches such an instruction fails (CodeView.strict); test/statewriters.ts starts its pass at
 * every instruction of a range.
 */
export function functionStarts(segs: Seg[]): Map<Seg, number[]> {
  const targets = new Set<number>();
  for (const s of segs)
    for (let o = 0; o + 4 <= s.code.length; o += 4) {
      const w = u32(s.code, o);
      if (w >>> 26 === 3) targets.add((((s.base + o + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2)) >>> 0);
    }
  const out = new Map<Seg, number[]>();
  for (const s of segs) {
    const starts = [s.base];
    let reach = s.base; // the farthest branch target of the current function
    for (let o = 0; o + 4 <= s.code.length; o += 4) {
      const a = s.base + o;
      const w = u32(s.code, o);
      if (a !== s.base && targets.has(a) && starts[starts.length - 1] !== a) {
        starts.push(a);
        reach = a;
      }
      if (w === 0) continue;
      const i = decode(w, a);
      if ((i.flow === 'branch' || i.flow === 'jump') && i.target !== undefined && i.target > reach && i.target < s.base + s.code.length) reach = i.target;
      if (i.flow === 'jr' && i.rs === 31 && a + 4 >= reach) {
        let n = o + 8;
        while (n + 4 <= s.code.length && u32(s.code, n) === 0) n += 4;
        if (n + 4 <= s.code.length && starts[starts.length - 1] !== s.base + n) {
          starts.push(s.base + n);
          reach = s.base + n;
        }
        o = n - 4;
      }
    }
    out.set(s, starts);
  }
  return out;
}

/** The code of a build without a map (debug, ECTS): the init and the game code, functions from functionStarts. */
export function protoView(ex: Explorer): CodeView {
  const segs = codeSegs(ex);
  const starts = functionStarts(segs);
  const all: { start: number; end: number }[] = [];
  for (const s of segs) {
    const xs = starts.get(s)!;
    xs.forEach((a, k) => all.push({ start: a, end: k + 1 < xs.length ? xs[k + 1] : s.base + s.code.length }));
  }
  all.sort((a, b) => a.start - b.start);
  const fnAt = (a: number) => {
    let lo = 0, hi = all.length - 1;
    while (lo < hi) {
      const mid = (lo + hi + 1) >> 1;
      if (all[mid].start <= a) lo = mid;
      else hi = mid - 1;
    }
    const f = all[lo];
    return f && a >= f.start && a < f.end ? { name: `fn_${f.start.toString(16).toUpperCase()}`, start: f.start, end: f.end } : undefined;
  };
  // %hi/%lo pairs, as test/codepair.ts builds them: scanPairs in order, then the last lui of the base register in the
  // same function for a low half whose lui is in another basic block.
  const startSet = new Set(all.map((f) => f.start));
  const lo = new Map<number, number>();
  for (const s of segs) scanPairs(s.code, 0, s.code.length, s.base, { funcStart: (pc) => startSet.has(pc), pair: (_l, loOff, addr) => lo.set(s.base + loOff, addr) });
  for (const f of all) {
    const s = segs.find((x) => f.start >= x.base && f.start < x.base + x.code.length)!;
    for (let a = f.start; a < f.end; a += 4) {
      if (lo.has(a)) continue;
      const i = decode(u32(s.code, a - s.base), a);
      if ((i.pair !== 'addiu' && i.pair !== 'load' && i.pair !== 'store') || i.rs === 0 || i.rs === 29) continue;
      for (let b = a - 4; b >= f.start; b -= 4) {
        const j = decode(u32(s.code, b - s.base), b);
        if (j.pair === 'lui' && j.rt === i.rs) {
          lo.set(a, ((j.word & 0xffff) * 0x10000 + i.simm) >>> 0);
          break;
        }
        if (j.op === 'addu' && j.rd === i.rs && (j.rs === i.rs) !== (j.rt === i.rs)) continue;
        if (j.writes === i.rs) break;
      }
    }
  }
  return { segs, lo, fnAt, strict: true };
}

const CALLER_SAVED = new Set([1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 24, 25, 31]);

type Succ = Map<number, { to: number; clobber?: boolean }[]>;
type Pred = Map<number, { from: number; clobber?: boolean }[]>;
interface Cfg {
  succ: Succ;
  pred: Pred;
  indirect: number[];
  /** Instructions in front of the target of a branch-likely that repeat its delay slot: dead when nothing reaches them. */
  likelyCopies: Set<number>;
}

/** The successors of each instruction of a function [start, end): the delay slot runs after its branch. */
function successors(insn: (a: number) => Insn, start: number, end: number): Succ {
  const out: Succ = new Map();
  const add = (a: number, to: number, clobber?: boolean) => {
    if (to >= start && to < end) (out.get(a) ?? out.set(a, []).get(a)!).push({ to, clobber });
  };
  for (let a = start; a < end; a += 4) {
    const i = insn(a);
    if (i.flow === 'branch') {
      add(a, a + 4); // the delay slot (for a likely branch: only when taken)
      if (i.likely) add(a, a + 8);
      add(a + 4, i.target!);
      if (!i.likely) add(a + 4, a + 8);
      a += 4;
    } else if (i.flow === 'jump') {
      add(a, a + 4);
      add(a + 4, i.target!);
      a += 4;
    } else if (i.flow === 'jr') {
      add(a, a + 4); // then out of the function (or an indirect jump: no successor; the caller sees `indirect`)
      a += 4;
    } else if (i.flow === 'call' || i.flow === 'jalr') {
      add(a, a + 4);
      add(a + 4, a + 8, true);
      a += 4;
    } else add(a, a + 4);
  }
  return out;
}

/** The flow reading of one build: instruction access, the graphs, reaching definitions. */
function flowOf(view: CodeView, ex: Explorer) {
  const segs = view.segs;
  const word = (a: number): number => {
    const s = segs.find((x) => a >= x.base && a < x.base + x.code.length)!;
    return u32(s.code, a - s.base);
  };
  const insn = (a: number): Insn => decode(word(a), a);
  const fmt = (a: number) => `${a.toString(16)} ${formatInsn(insn(a)).replace(/\s+/g, ' ')}`;
  const d = ex.game.data!, dv = ex.game.dataVram!;
  const cfgs = new Map<number, Cfg>();
  const cfgOf = (start: number, end: number): Cfg => {
    let g = cfgs.get(start);
    if (g) return g;
    const succ = successors(insn, start, end);
    const pred: Pred = new Map();
    for (const [a, xs] of succ) for (const x of xs) (pred.get(x.to) ?? pred.set(x.to, []).get(x.to)!).push({ from: a, clobber: x.clobber });
    // an indirect jump (jr of another register than $ra) leaves the graph: a switch whose cases the walk cannot follow
    const indirect: number[] = [];
    for (let a = start; a < end; a += 4) if (insn(a).flow === 'jr' && insn(a).rs !== 31) indirect.push(a);
    // the cases of such a switch: .data words that point into the function are block starts entered from it
    for (let o = 0; o + 4 <= d.length; o += 4) {
      const w = u32(d, o);
      if (w >= start && w < end && (w & 3) === 0) for (const j of indirect) (pred.get(w) ?? pred.set(w, []).get(w)!).push({ from: j + 4 });
    }
    // `bxxl r, T` with the delay slot D, and the same word as D at T - 4: IDO moved the instruction into the slot
    const likelyCopies = new Set<number>();
    for (let a = start; a + 4 < end; a += 4) {
      const i = insn(a);
      if (i.flow === 'branch' && i.likely && i.target !== undefined && i.target - 4 >= start && i.target - 4 !== a + 4 && word(i.target - 4) === word(a + 4)) likelyCopies.add(i.target - 4);
    }
    g = { succ, pred, indirect, likelyCopies };
    cfgs.set(start, g);
    return g;
  };
  /**
   * Reaching definitions of register r at `reader` (the instruction that reads it), over every backward path, and
   * the instructions those paths go through without writing r (`through`).
   */
  const walkBack = (g: Cfg, start: number, r: number, reader: number): { defs: number[]; through: Set<number> } | undefined => {
    const out = new Set<number>();
    const seen = new Set<number>();
    const work = [...(g.pred.get(reader) ?? [])];
    if (!work.length) return undefined;
    while (work.length) {
      const p = work.pop()!;
      if (p.clobber && CALLER_SAVED.has(r)) return undefined; // a call between: clobbered
      if (seen.has(p.from)) continue;
      seen.add(p.from);
      if (insn(p.from).writes === r) {
        out.add(p.from);
        continue;
      }
      const ps = g.pred.get(p.from) ?? [];
      if (p.from === start) return undefined; // the function start: an argument or an unknown value
      if (view.strict && !ps.length && !g.likelyCopies.has(p.from)) return undefined; // the entry of a function whose start was not found
      work.push(...ps); // (an instruction that nothing reaches is dead code: no path)
    }
    for (const a of out) seen.delete(a);
    return { defs: [...out], through: seen };
  };
  const defsOf = (g: Cfg, start: number, r: number, reader: number): number[] | undefined => walkBack(g, start, r, reader)?.defs;
  /**
   * The bound of a loop counter. `inc` is `addiu r, r, 1`. When control goes from it straight to `slti $at, r, N`
   * and a branch on $at, and the side of that branch that r >= N takes cannot reach `reader` again without a new
   * definition of r (`through`: the instructions between the definitions and the reader), r is below N at the
   * reader whenever `inc` was its last definition. Returns N, or undefined when the code has another shape.
   */
  const counterBound = (inc: number, r: number, through: Set<number>): number | undefined => {
    const before = insn(inc - 4);
    let test: number;
    if (before.flow === 'branch' && (before.likely || before.op === 'b') && before.target !== undefined) test = before.target; // in the delay slot of a taken branch
    else if (before.flow === 'branch' || before.flow === 'jump' || before.flow === 'jr' || before.flow === 'call' || before.flow === 'jalr') return undefined;
    else test = inc + 4;
    const t = insn(test);
    if (t.word >>> 26 !== 0x0a || t.rs !== r || t.rt !== 1) return undefined; // slti $at, r, N
    const b = insn(test + 4);
    const opc = b.word >>> 26;
    if (!((b.rs === 1 && b.rt === 0) || (b.rs === 0 && b.rt === 1)) || b.target === undefined) return undefined;
    let exit: number;
    if (opc === 0x05 || opc === 0x15) exit = test + 12; // bne / bnel $at, $zero: taken while r < N
    else if (opc === 0x04 || opc === 0x14) exit = b.target; // beq / beql $at, $zero: taken when r >= N
    else return undefined;
    return through.has(exit) || exit === inc ? undefined : t.simm;
  };
  return { word, insn, fmt, d, dv, cfgOf, defsOf, walkBack, counterBound };
}

type Flow = ReturnType<typeof flowOf>;
type Bound = (leaf: IconLeaf, call: number) => [number, number] | undefined;

/**
 * Where a value is: an argument word of a call (a register that the call's delay slot can still write, or a stack
 * slot of the caller's frame), or a register as the instruction at `call` reads it (`read`).
 */
type ArgAt = { reg: number } | { slot: number } | { read: number };

/**
 * Evaluates one argument word of the call at `call` as an interval over every path. `entries` are instructions inside
 * the function range that another function may be entered at (functionStarts can miss a start): a definition search
 * that reaches one fails.
 */
function evalArg(F: Flow, view: CodeView, g: Cfg, start: number, call: number, where: ArgAt, bound: Bound): { v?: [number, number]; leaves: IconLeaf[]; chain: string[]; fail?: string } {
  const { insn, fmt } = F;
  const chain: string[] = [];
  const leaves: IconLeaf[] = [];
  let fail: string | undefined;
  const evalReg = (r: number, reader: number, depth = 0): [number, number] | undefined => {
    if (r === 0) return [0, 0];
    if (depth > 10) {
      fail ??= `the value of $${r} at ${reader.toString(16)} depends on itself (a loop)`;
      return undefined;
    }
    const back = F.walkBack(g, start, r, reader);
    const defs = back?.defs;
    if (!back || !defs?.length) {
      fail ??= `the value of $${r} read at ${reader.toString(16)} is not set on every path in this function`;
      return undefined;
    }
    let lo = Infinity, hi = -Infinity;
    // A loop counter: some definitions are `addiu r, r, 1`. Each must be bounded by the loop's test (counterBound).
    // The lowest value is that of the other definitions, also of those that only reach an increment.
    // (an `addiu r, r, 1` whose own value does not come back to it is no counter: a plain sum, evaluated below)
    const plusOne = (at: number) => {
      const i = insn(at);
      return i.word >>> 26 === 0x09 && i.rs === r && i.rt === r && i.simm === 1;
    };
    const feedsItself = (at: number) => {
      const seen = new Set<number>();
      const todo = [at];
      while (todo.length) {
        for (const x of F.walkBack(g, start, r, todo.pop()!)?.defs ?? []) {
          if (x === at) return true;
          if (plusOne(x) && !seen.has(x)) seen.add(x), todo.push(x);
        }
      }
      return false;
    };
    const incMemo = new Map<number, boolean>();
    const isInc = (at: number) => incMemo.get(at) ?? incMemo.set(at, plusOne(at) && feedsItself(at)).get(at)!;
    let others = defs;
    if (defs.some(isInc)) {
      const incs = new Set(defs.filter(isInc));
      const rest = new Set(defs.filter((at) => !isInc(at)));
      for (const inc of defs.filter(isInc)) {
        const n = F.counterBound(inc, r, back.through);
        if (n === undefined) {
          fail ??= `the value of $${r} at ${reader.toString(16)} depends on itself (a loop), and ${fmt(inc)} has no test that bounds it`;
          return undefined;
        }
        chain.push(`${fmt(inc)} (below ${n} at the reader: the loop test)`);
        hi = Math.max(hi, n - 1);
      }
      const todo = [...incs];
      while (todo.length) {
        const w = F.walkBack(g, start, r, todo.pop()!);
        if (!w) {
          fail ??= `the value of $${r} before an increment is not set on every path in this function`;
          return undefined;
        }
        for (const at of w.defs) {
          if (!isInc(at)) rest.add(at);
          else if (!incs.has(at)) incs.add(at), todo.push(at);
        }
      }
      others = [...rest];
      if (!others.length) {
        fail ??= `the loop counter $${r} at ${reader.toString(16)} has no first value`;
        return undefined;
      }
    }
    for (const at of others) {
      const v = evalDef(at, depth);
      if (!v) return undefined;
      lo = Math.min(lo, v[0]);
      hi = Math.max(hi, v[1]);
    }
    return [lo, hi];
  };
  const evalDef = (at: number, depth: number): [number, number] | undefined => {
    const i = insn(at);
    chain.push(fmt(at));
    const sub = (x: number) => evalReg(x, at, depth + 1);
    const w = i.word, opc = w >>> 26, fn = w & 0x3f;
    if (opc === 0x09) {
      const s = sub(i.rs); // addiu
      return s && [s[0] + i.simm, s[1] + i.simm];
    }
    if (opc === 0x0a || opc === 0x0b || (opc === 0 && (fn === 0x2a || fn === 0x2b))) return [0, 1]; // slti, sltiu, slt, sltu
    if (opc === 0x0c) return [0, w & 0xffff]; // andi: a mask
    if (opc === 0x0e && (w & 0xffff) === 1) {
      const s = sub(i.rs); // xori 1 of a 0 or 1 is a 0 or 1 (the negation of a comparison)
      if (s && s[0] >= 0 && s[1] <= 1) return [0, 1];
      if (s) fail ??= `${fmt(at)} of a value that is not 0 or 1`;
      return undefined;
    }
    if ((opc === 0 && (fn === 0x21 || fn === 0x20)) || (opc === 0 && fn === 0x25 && (i.rs === 0 || i.rt === 0))) {
      const a = sub(i.rs), b = sub(i.rt); // addu (and move), or with $zero (move)
      return a && b && [a[0] + b[0], a[1] + b[1]];
    }
    if (opc === 0 && (fn === 0x23 || fn === 0x22)) {
      const a = sub(i.rs), b = sub(i.rt); // subu (and negu)
      return a && b && [a[0] - b[1], a[1] - b[0]];
    }
    if (opc === 0x20 || opc === 0x24 || opc === 0x21 || opc === 0x25 || opc === 0x23) {
      const leaf: IconLeaf = { at, insn: fmt(at), addr: view.lo.get(at) }; // a load
      leaves.push(leaf);
      const b = bound(leaf, call);
      if (!b) fail ??= `the load ${fmt(at)} is not bounded`;
      return b;
    }
    fail ??= `${fmt(at)} is not followed`;
    return undefined;
  };
  let v: [number, number] | undefined;
  // The callee reads its arguments after the delay slot of the call: a write there is the definition.
  const ds = insn(call + 4);
  if ('read' in where) v = evalReg(where.read, call);
  else if ('reg' in where) v = ds.writes === where.reg ? evalDef(call + 4, 0) : evalReg(where.reg, call);
  else {
    // the stores to the slot that reach the call (its delay slot first), over every backward path; no call in between
    const stores = new Set<number>();
    const seen = new Set<number>();
    const inSlot = ds.op === 'sw' && ds.rs === 29 && ds.simm === where.slot;
    const work = inSlot ? [] : [...(g.pred.get(call) ?? [])];
    if (inSlot) stores.add(call + 4);
    let bad = false;
    while (work.length && !bad) {
      const p = work.pop()!;
      if (seen.has(p.from)) continue;
      seen.add(p.from);
      const i = insn(p.from);
      if (i.flow === 'call') {
        bad = true;
        break;
      }
      if (i.op === 'sw' && i.rs === 29 && i.simm === where.slot) {
        stores.add(p.from);
        continue;
      }
      if (p.from === start) bad = true;
      const ps = g.pred.get(p.from) ?? [];
      if (view.strict && !ps.length && !g.likelyCopies.has(p.from)) bad = true; // as in defsOf
      work.push(...ps);
    }
    if (bad || !stores.size) fail = `the stack slot 0x${where.slot.toString(16)}($sp) is not stored on every path to the call`;
    else {
      let lo = Infinity, hi = -Infinity;
      for (const st of stores) {
        chain.push(fmt(st));
        const x = evalReg(insn(st).rt, st);
        if (!x) {
          lo = NaN;
          break;
        }
        lo = Math.min(lo, x[0]);
        hi = Math.max(hi, x[1]);
      }
      if (!Number.isNaN(lo)) v = [lo, hi];
    }
  }
  return { v, leaves, chain, fail: v ? undefined : (fail ?? 'unresolved') };
}

export function iconArgs(
  cp: CodePairing,
  side: 'us' | 'other',
  ex: Explorer,
  callees: { print: number; printAt: number },
  bound: Bound,
): { args: IconArg[]; orphans: number[] } {
  const view = pairingView(cp, side);
  const F = flowOf(view, ex);
  const { insn, d, dv, cfgOf } = F;
  const segs = view.segs;
  const lo = view.lo;
  const isHash = (a: number) => {
    if (a & 3) return false;
    for (const s of segs) if (a >= s.base && a + 1 < s.base + s.code.length) return s.code[a - s.base] === 0x23 && s.code[a - s.base + 1] === 0;
    return a >= dv && a + 1 < dv + d.length && d[a - dv] === 0x23 && d[a - dv + 1] === 0;
  };

  const args: IconArg[] = [];
  const orphans: number[] = [];
  // The sites: the %hi/%lo pairs of a '#' string, and every addiu with the low half of one whose base register's
  // reaching definitions (over every path, as below) are all the lui of its high half (the pair scan misses a lui in
  // another block, for example in the delay slot of a branch).
  const hashes = new Set<number>();
  for (let o = 0; o + 2 <= d.length; o += 4) if (d[o] === 0x23 && d[o + 1] === 0) hashes.add(dv + o);
  for (const s of segs) for (let o = 0; o + 2 <= s.code.length; o += 4) if (s.code[o] === 0x23 && s.code[o + 1] === 0) hashes.add(s.base + o);
  const lows = new Map<number, number[]>();
  for (const a of hashes) (lows.get(a & 0xffff) ?? lows.set(a & 0xffff, []).get(a & 0xffff)!).push(a);
  const siteSet = new Set([...lo].filter(([, a]) => isHash(a)).map(([pc]) => pc));
  const extra: number[] = [];
  for (const s of segs)
    for (let o = 0; o + 4 <= s.code.length; o += 4) {
      const a = s.base + o;
      const w = u32(s.code, o);
      if (w >>> 26 !== 0x09 || siteSet.has(a) || !lows.has(w & 0xffff)) continue;
      const f = view.fnAt(a);
      if (!f) continue;
      const fs = f.start, fe = f.end;
      const gg = cfgOf(fs, fe);
      const rs = (w >>> 21) & 31;
      // reaching definitions of rs at a
      const defs = new Set<number>();
      const seen = new Set<number>();
      const work = [...(gg.pred.get(a) ?? [])];
      let ok = work.length > 0;
      while (work.length && ok) {
        const p = work.pop()!;
        if (p.clobber && CALLER_SAVED.has(rs)) ok = false;
        if (seen.has(p.from)) continue;
        seen.add(p.from);
        if (insn(p.from).writes === rs) {
          defs.add(p.from);
          continue;
        }
        if (p.from === fs) ok = false;
        work.push(...(gg.pred.get(p.from) ?? []));
      }
      const his = [...defs].map((x) => insn(x)).map((i) => (i.op === 'lui' ? (i.word & 0xffff) << 16 : NaN));
      const addr = his.length && his.every((h) => h === his[0]) ? (his[0] + ((w << 16) >> 16)) >>> 0 : NaN;
      if (ok && hashes.has(addr)) extra.push(a);
    }
  const sites = [...siteSet, ...extra].sort((a, b) => a - b);
  for (const site of sites) {
    const f = view.fnAt(site);
    if (!f) {
      orphans.push(site);
      continue;
    }
    const start = f.start, end = f.end;
    const g = cfgOf(start, end);
    // forward: every path from the site, with the registers that hold the address
    const calls = new Map<number, 'text_print' | 'text_printAt'>();
    const seen = new Set<string>();
    const work: [number, number[]][] = [];
    const step = (a: number, held: Set<number>) => {
      const i = insn(a);
      const out = new Set(held);
      if (i.op === 'move' && held.has(i.rs)) out.add(i.rd);
      else if (i.writes >= 0) out.delete(i.writes);
      return out;
    };
    // the site in the delay slot of the call that prints with it
    const before = insn(site - 4);
    if (before.flow === 'call' && before.target === callees.print && insn(site).rt === 4) calls.set(site - 4, 'text_print');
    if (before.flow === 'call' && before.target === callees.printAt && insn(site).rt === 7) calls.set(site - 4, 'text_printAt');
    work.push([site + 4, [insn(site).rt]]);
    while (work.length) {
      const [a, h] = work.pop()!;
      const key = `${a}:${h.sort().join(',')}`;
      if (seen.has(key) || !h.length) continue;
      seen.add(key);
      const i = insn(a);
      if (i.flow === 'call') {
        // the call sees the registers after its delay slot
        const ds = step(a + 4, new Set(h));
        if (i.target === callees.print && ds.has(4)) calls.set(a, 'text_print');
        if (i.target === callees.printAt && ds.has(7)) calls.set(a, 'text_printAt');
      }
      const after = step(a, new Set(h));
      for (const x of g.succ.get(a) ?? []) work.push([x.to, [...after].filter((r) => !(x.clobber && CALLER_SAVED.has(r)))]);
    }
    if (!calls.size) orphans.push(site);

    for (const [call, callee] of [...calls].sort((x, y) => x[0] - y[0])) {
      const r = evalArg(F, view, g, start, call, callee === 'text_print' ? { reg: 5 } : { slot: 0x10 }, bound);
      args.push({ site, call, fn: f.name, callee, lo: r.v?.[0], hi: r.v?.[1], leaves: r.leaves, fail: r.fail, chain: r.chain });
    }
  }
  return { args, orphans };
}

/** One '#' of a constant format: which argument word it takes, and that word as an interval. */
export interface HashArg {
  /** The format string's address and the offset of the '#' in it. */
  format: number;
  offset: number;
  /** The index of the argument word after the format (0 is the first variadic argument). */
  word: number;
  lo?: number;
  hi?: number;
  leaves: IconLeaf[];
  fail?: string;
  chain: string[];
}

/** One call of text_print or text_printAt. */
export interface PrintCall {
  call: number;
  fn: string;
  callee: 'text_print' | 'text_printAt';
  /** The addresses the format register can hold when every path gives a constant; else undefined (`variable`). */
  formats?: number[];
  /** Why the format is not a constant: the instruction that the search stopped at. */
  variable?: string;
  /** The '#' of every constant format, in format order. */
  hashes: HashArg[];
}

/**
 * text_parseFormat on a NUL-terminated string (src: textqueue.c:text_parseFormat): the argument words its '#' take.
 * A '%' conversion ends at d, x, X, s, f, F (one argument word each) or '%' (none); '#' takes one word and skips the
 * character after it, which can be the terminator: then the parse goes on in the bytes after the string, so those are
 * read too (`bytes` runs to the end of the region). Returns the offsets of the '#' and their argument word indices,
 * and `runaway` when the parse leaves the string without a terminator in reach.
 */
export function parseFormatHashes(bytes: Uint8Array, at: number): { hashes: { offset: number; word: number }[]; end: number; runaway?: boolean } {
  const hashes: { offset: number; word: number }[] = [];
  let p = at, arg = 0;
  while (p < bytes.length && bytes[p] !== 0) {
    const ch = bytes[p];
    if (ch === 0x25) {
      p++;
      for (;;) {
        if (p >= bytes.length) return { hashes, end: p, runaway: true };
        const c = bytes[p++];
        if (c === 0x58 || c === 0x64 || c === 0x78 || c === 0x73 || c === 0x46 || c === 0x66) {
          arg++;
          break;
        }
        if (c === 0x25) break;
        // the game's loop has no terminator check here: a '%' that no conversion ends runs on through the bytes after
        if (p - at > 0x400) return { hashes, end: p, runaway: true };
      }
    } else if (ch === 0x23) {
      hashes.push({ offset: p - at, word: arg++ });
      p += 2;
    } else p++;
  }
  return { hashes, end: p, runaway: p >= bytes.length };
}

/**
 * Every call of text_print and text_printAt in the code, with its format resolved and the argument of each '#'
 * evaluated (the header comment). `callees` are the two functions; `bound` bounds the loads.
 */
export function printCalls(view: CodeView, ex: Explorer, callees: { print: number; printAt: number }, bound: Bound): PrintCall[] {
  const F = flowOf(view, ex);
  const { insn, fmt, d, dv } = F;
  const out: PrintCall[] = [];
  const bytesAt = (a: number): { bytes: Uint8Array; at: number } | undefined => {
    if (a >= dv && a < dv + d.length) return { bytes: d, at: a - dv };
    for (const s of view.segs) if (a >= s.base && a < s.base + s.code.length) return { bytes: s.code, at: a - s.base };
    return undefined;
  };
  for (const s of view.segs)
    for (let o = 0; o + 4 <= s.code.length; o += 4) {
      const call = s.base + o;
      const i = insn(call);
      if (i.flow !== 'call' || (i.target !== callees.print && i.target !== callees.printAt)) continue;
      const callee = i.target === callees.print ? 'text_print' : 'text_printAt';
      const f = view.fnAt(call);
      if (!f) {
        out.push({ call, fn: '?', callee, variable: 'the call is in no function', hashes: [] });
        continue;
      }
      const g = F.cfgOf(f.start, f.end);
      // The format register ($a0 or $a3) as a set of constants: lui, addiu / ori on a constant, a move of one.
      let variable: string | undefined;
      const constSet = (r: number, reader: number, depth: number): Set<number> | undefined => {
        if (r === 0) return new Set([0]);
        if (depth > 10) {
          variable ??= `$${r} at ${reader.toString(16)} depends on itself`;
          return undefined;
        }
        const defs = F.defsOf(g, f.start, r, reader);
        if (!defs?.length) {
          variable ??= `$${r} read at ${reader.toString(16)} is not set on every path in this function`;
          return undefined;
        }
        const set = new Set<number>();
        for (const at of defs) {
          const x = constDef(at, depth);
          if (!x) return undefined;
          for (const v of x) set.add(v);
        }
        return set;
      };
      const constDef = (at: number, depth: number): Set<number> | undefined => {
        const j = insn(at);
        const w = j.word, opc = w >>> 26, fn = w & 0x3f;
        if (opc === 0x0f) return new Set([((w & 0xffff) << 16) >>> 0]);
        if (opc === 0x09 || opc === 0x0d) {
          if (j.rs === 29) {
            variable ??= `${fmt(at)} (a buffer on the stack)`;
            return undefined;
          }
          const x = constSet(j.rs, at, depth + 1);
          return x && new Set([...x].map((v) => (v + (opc === 0x09 ? j.simm : w & 0xffff)) >>> 0));
        }
        if (opc === 0 && (fn === 0x21 || fn === 0x25) && (j.rs === 0 || j.rt === 0)) return constSet(j.rs === 0 ? j.rt : j.rs, at, depth + 1);
        variable ??= fmt(at);
        return undefined;
      };
      const reg = callee === 'text_print' ? 4 : 7;
      const ds = insn(call + 4);
      const set = ds.writes === reg ? constDef(call + 4, 0) : constSet(reg, call, 0);
      if (!set) {
        out.push({ call, fn: f.name, callee, variable: variable ?? 'unresolved', hashes: [] });
        continue;
      }
      const formats = [...set].sort((a, b) => a - b);
      const hashes: HashArg[] = [];
      for (const a of formats) {
        const b = bytesAt(a);
        if (!b) {
          hashes.push({ format: a, offset: -1, word: -1, leaves: [], chain: [], fail: 'the format address is in no code or data of the build' });
          continue;
        }
        const p = parseFormatHashes(b.bytes, b.at);
        if (p.runaway) hashes.push({ format: a, offset: -1, word: -1, leaves: [], chain: [], fail: 'the format has no terminator in reach' });
        for (const h of p.hashes) {
          // text_print(format, ...): the words are $a1, $a2, $a3, then 0x10($sp) up. text_printAt(x, y, flags, format, ...): 0x10($sp) up.
          const where: ArgAt = callee === 'text_print' ? (h.word < 3 ? { reg: 5 + h.word } : { slot: 0x10 + (h.word - 3) * 4 }) : { slot: 0x10 + h.word * 4 };
          const r = evalArg(F, view, g, f.start, call, where, bound);
          hashes.push({ format: a, offset: h.offset, word: h.word, lo: r.v?.[0], hi: r.v?.[1], leaves: r.leaves, fail: r.fail, chain: r.chain });
        }
      }
      out.push({ call, fn: f.name, callee, formats, hashes });
    }
  return out;
}

/** A value of the code as an interval over every path: what `valueAt` returns. */
export interface ValueAt {
  lo?: number;
  hi?: number;
  leaves: IconLeaf[];
  fail?: string;
  chain: string[];
}

/** A reader of register values: `at(pc, reg, bound)` is the value of `reg` as the instruction at `pc` reads it. */
export function valueReader(view: CodeView, ex: Explorer): (at: number, reg: number, bound: Bound) => ValueAt {
  const F = flowOf(view, ex);
  return (at, reg, bound) => {
    const f = view.fnAt(at);
    if (!f) return { leaves: [], chain: [], fail: 'the instruction is in no function' };
    const r = evalArg(F, view, F.cfgOf(f.start, f.end), f.start, at, { read: reg }, bound);
    return { lo: r.v?.[0], hi: r.v?.[1], leaves: r.leaves, fail: r.fail, chain: r.chain };
  };
}

/** Whether an instruction reads GPR `r` (a superset: an encoding this does not know counts as a read of rs and rt). */
function readsReg(i: Insn, r: number): boolean {
  if (r === 0) return false;
  const opc = i.word >>> 26, fn = i.word & 0x3f;
  const rs = i.rs === r, rt = i.rt === r;
  if (opc === 0) return fn === 0x10 || fn === 0x12 || fn === 0x0c || fn === 0x0d ? false : fn === 0 || fn === 2 || fn === 3 ? rt : rs || rt;
  if (opc === 2 || opc === 3 || opc === 0x0f) return false;
  if (opc === 1 || opc === 6 || opc === 7 || opc === 0x16 || opc === 0x17) return rs;
  if (opc >= 8 && opc <= 0x0e) return rs;
  if (opc >= 0x10 && opc <= 0x13) return (i.rs === 4 || i.rs === 6) && rt; // mtc, ctc
  if ((opc >= 0x20 && opc <= 0x27) || (opc >= 0x30 && opc <= 0x37)) return rs; // loads
  if (opc === 0x39 || opc === 0x3d || opc === 0x3a || opc === 0x3e) return rs; // FP stores
  return rs || rt; // branches on two registers, stores
}

/**
 * `live(pc, r)`: whether some path from the instruction at `pc` reads register `r` before it writes it, inside the
 * function that holds `pc`. A superset: $v0 or $v1 at a return counts as read, as does an indirect jump, a call
 * through a register and a path that leaves the function's range. An argument register that is still unwritten at a
 * `jal` is followed into the callee (from its first instruction). A caller-saved register is dead after a call.
 */
export function liveReader(view: CodeView, ex: Explorer): (pc: number, r: number, returned?: { hit: boolean }) => boolean {
  const F = flowOf(view, ex);
  // callee entry and register -> the answer; false while the question is open (a cycle of calls adds no read)
  const entries = new Map<string, boolean>();
  // `returned`: when given, a return with the value still in $v0 or $v1 is not counted as a read; it sets `hit`, and
  // the caller of this function asks the same question after each call of the function that returns.
  const live = (pc: number, r: number, returned?: { hit: boolean }): boolean => {
    const f = view.fnAt(pc);
    if (!f) return true;
    const g = F.cfgOf(f.start, f.end);
    const seen = new Set<number>();
    const work = [pc];
    while (work.length) {
      const a = work.pop()!;
      if (seen.has(a)) continue;
      seen.add(a);
      if (a < f.start || a >= f.end) return true;
      const i = F.insn(a);
      if (readsReg(i, r)) return true;
      if (i.flow === 'jr') {
        // the delay slot runs first
        const ds = F.insn(a + 4);
        if (readsReg(ds, r)) return true;
        if (i.rs !== 31) return true; // a switch: not followed
        if ((r === 2 || r === 3) && ds.writes !== r) {
          if (!returned) return true; // a return value
          returned.hit = true;
        }
        continue;
      }
      if (i.flow === 'call' || i.flow === 'jalr') {
        const ds = F.insn(a + 4);
        if (readsReg(ds, r)) return true;
        if (r >= 4 && r <= 7 && ds.writes !== r) {
          // an argument of the callee: read there, or not
          if (i.flow !== 'call' || i.target === undefined || view.fnAt(i.target)?.start !== i.target) return true;
          const key = `${i.target}:${r}`;
          if (!entries.has(key)) {
            entries.set(key, false);
            entries.set(key, live(i.target, r));
          }
          if (entries.get(key)) return true;
        }
        if (CALLER_SAVED.has(r)) continue; // dead after the call
        work.push(a + 8);
        continue;
      }
      if (i.writes === r) continue;
      const next = g.succ.get(a) ?? [];
      if (!next.length) return true;
      for (const x of next) work.push(x.to);
    }
    return false;
  };
  return live;
}

/**
 * `defs(at, r)`: the definitions of register `r` that reach the instruction at `at` over every path of its function,
 * and the instructions those paths go through without writing `r`. Undefined when a path comes from the function's
 * start or through a call that clobbers the register.
 */
export function defReader(view: CodeView, ex: Explorer): (at: number, r: number) => { defs: number[]; through: Set<number> } | undefined {
  const F = flowOf(view, ex);
  return (at, r) => {
    const f = view.fnAt(at);
    if (!f) return undefined;
    const w = F.walkBack(F.cfgOf(f.start, f.end), f.start, r, at);
    return w && { defs: w.defs.sort((a, b) => a - b), through: w.through };
  };
}

/**
 * `dead(at)`: the instruction is the copy that IDO leaves in front of the target of a branch-likely (the same word
 * as the branch's delay slot), and nothing reaches it: no instruction of its function falls into it or branches to it.
 */
export function deadCopyReader(view: CodeView, ex: Explorer): (at: number) => boolean {
  const F = flowOf(view, ex);
  return (at) => {
    const f = view.fnAt(at);
    if (!f) return false;
    const g = F.cfgOf(f.start, f.end);
    return g.likelyCopies.has(at) && !(g.pred.get(at) ?? []).length;
  };
}
