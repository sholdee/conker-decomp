// The icon argument of every '#' format call of a build, read from its code: the census's bound on the gHudIcons index
// (evidence/census.ts hudSpriteCalls) for a build that is not the decomp (EU). Numbers only.
//
// A '#' site is a %hi/%lo pair of a word-aligned "#\0" string. The code is followed as a control-flow graph of the
// function (branches with their delay slots, branch-likely, calls that clobber the caller-saved registers):
//  - forward from the site, every path, to the calls of text_print (the format in $a0, the icon in $a1) and
//    text_printAt (the format in $a3, the icon in the stack slot 0x10($sp)) that get the address;
//  - backward from each such call, every path, to the instructions that write the icon (reaching definitions), and
//    from each of those to the definitions of its operands.
// Constants, comparisons (0 or 1), sums and differences are evaluated as intervals over every path; a load is a leaf
// that the caller bounds (`bound`). An indirect jump (a switch) or a loop that feeds the value back makes the icon
// unresolved, and the caller must explain it.

import { u32 } from '../src/core/bytes.ts';
import type { Explorer } from '../src/core/explorer.ts';
import { decode, type Insn } from '../src/n64/mips.ts';
import type { CodePairing, Seg } from './codepair.ts';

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

const CALLER_SAVED = new Set([1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 24, 25, 31]);

/** The successors of each instruction of a function [start, end): the delay slot runs after its branch. */
function successors(insn: (a: number) => Insn, start: number, end: number): Map<number, { to: number; clobber?: boolean }[]> {
  const out = new Map<number, { to: number; clobber?: boolean }[]>();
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

export function iconArgs(
  cp: CodePairing,
  side: 'us' | 'other',
  ex: Explorer,
  callees: { print: number; printAt: number },
  bound: (leaf: IconLeaf, call: number) => [number, number] | undefined,
): { args: IconArg[]; orphans: number[] } {
  const segs: Seg[] = side === 'us' ? cp.us : cp.other;
  const lo = side === 'us' ? cp.usLo : cp.otherLo;
  const fnAt = side === 'us' ? cp.usFuncAt : cp.otherFuncAt;
  const insn = (a: number): Insn => decode(cp.word(side, a), a);
  const fmt = (a: number) => `${a.toString(16)} ${cp.insn(side, a).replace(/\s+/g, ' ')}`;
  const d = ex.game.data!, dv = ex.game.dataVram!;
  const isHash = (a: number) => {
    if (a & 3) return false;
    for (const s of segs) if (a >= s.base && a + 1 < s.base + s.code.length) return s.code[a - s.base] === 0x23 && s.code[a - s.base + 1] === 0;
    return a >= dv && a + 1 < dv + d.length && d[a - dv] === 0x23 && d[a - dv + 1] === 0;
  };
  const cfgs = new Map<number, { succ: Map<number, { to: number; clobber?: boolean }[]>; pred: Map<number, { from: number; clobber?: boolean }[]>; indirect: number[] }>();
  const cfgOf = (start: number, end: number) => {
    let g = cfgs.get(start);
    if (g) return g;
    const succ = successors(insn, start, end);
    const pred = new Map<number, { from: number; clobber?: boolean }[]>();
    for (const [a, xs] of succ) for (const x of xs) (pred.get(x.to) ?? pred.set(x.to, []).get(x.to)!).push({ from: a, clobber: x.clobber });
    // an indirect jump (jr of another register than $ra) leaves the graph: a switch whose cases the walk cannot follow
    const indirect: number[] = [];
    for (let a = start; a < end; a += 4) if (insn(a).flow === 'jr' && insn(a).rs !== 31) indirect.push(a);
    // the cases of such a switch: .data words that point into the function are block starts entered from it
    for (let o = 0; o + 4 <= d.length; o += 4) {
      const w = u32(d, o);
      if (w >= start && w < end && (w & 3) === 0) for (const j of indirect) (pred.get(w) ?? pred.set(w, []).get(w)!).push({ from: j + 4 });
    }
    g = { succ, pred, indirect };
    cfgs.set(start, g);
    return g;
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
      const f = fnAt(a);
      if (!f) continue;
      const fs = side === 'us' ? f.f.vram : f.at, fe = fs + (side === 'us' ? f.f.size : f.size);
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
    const f = fnAt(site);
    if (!f) {
      orphans.push(site);
      continue;
    }
    const start = side === 'us' ? f.f.vram : f.at, end = start + (side === 'us' ? f.f.size : f.size);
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
      const chain: string[] = [];
      const leaves: IconLeaf[] = [];
      let fail: string | undefined;
      // reaching definitions of register r at `reader` (the instruction that reads it), over every backward path
      const defsOf = (r: number, reader: number): number[] | undefined => {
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
          work.push(...ps); // (an instruction that nothing reaches is dead code: no path)
        }
        return [...out];
      };
      const evalReg = (r: number, reader: number, depth = 0): [number, number] | undefined => {
        if (r === 0) return [0, 0];
        if (depth > 10) {
          fail ??= `the value of $${r} at ${reader.toString(16)} depends on itself (a loop)`;
          return undefined;
        }
        const defs = defsOf(r, reader);
        if (!defs?.length) {
          fail ??= `the value of $${r} read at ${reader.toString(16)} is not set on every path in this function`;
          return undefined;
        }
        let lo = Infinity, hi = -Infinity;
        for (const at of defs) {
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
        if ((opc === 0 && (fn === 0x21 || fn === 0x20)) || (opc === 0 && fn === 0x25 && (i.rs === 0 || i.rt === 0))) {
          const a = sub(i.rs), b = sub(i.rt); // addu (and move), or with $zero (move)
          return a && b && [a[0] + b[0], a[1] + b[1]];
        }
        if (opc === 0 && (fn === 0x23 || fn === 0x22)) {
          const a = sub(i.rs), b = sub(i.rt); // subu (and negu)
          return a && b && [a[0] - b[1], a[1] - b[0]];
        }
        if (opc === 0x20 || opc === 0x24 || opc === 0x21 || opc === 0x25 || opc === 0x23) {
          const leaf: IconLeaf = { at, insn: fmt(at), addr: lo.get(at) }; // a load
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
      if (callee === 'text_print') v = ds.writes === 5 ? evalDef(call + 4, 0) : evalReg(5, call);
      else {
        // the stores to 0x10($sp) that reach the call (its delay slot first), over every backward path; no call in between
        const stores = new Set<number>();
        const seen = new Set<number>();
        const inSlot = ds.op === 'sw' && ds.rs === 29 && ds.simm === 0x10;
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
          if (i.op === 'sw' && i.rs === 29 && i.simm === 0x10) {
            stores.add(p.from);
            continue;
          }
          if (p.from === start) bad = true;
          work.push(...(g.pred.get(p.from) ?? []));
        }
        if (bad || !stores.size) fail = 'the stack slot 0x10($sp) is not stored on every path to the call';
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
      args.push({ site, call, fn: f.f.name, callee, lo: v?.[0], hi: v?.[1], leaves, fail: v ? undefined : (fail ?? 'unresolved'), chain });
    }
  }
  return { args, orphans };
}
