// Every store to a piece of game state, found in the code of a build without a decomp (test/iconargs.ts CodeView).
//
// The state is a range of static memory [base, base + size). Code reaches it in two ways: by a %hi/%lo pair that
// builds an address inside it (a direct load or store, or an `addiu` that makes a pointer), or through a pointer
// variable that holds its address (`pointer`: for example gMenuState, which points at the static gMenuStateData).
// A forward pass over each function that does either follows the registers and stack slots that can hold a pointer
// into the state, with the offset from `base` when the code adds only constants:
//  - a load or store whose base register holds such a pointer is an access of the state (`stores`, `loads`);
//  - a pointer that leaves the pass is an `escape`: an argument register at a call, a store of the pointer to memory
//    other than the frame, the return value. The caller of this module must explain every escape.
// What the pass cannot see: a store through a pointer that it did not follow (an escape, or an address that other
// code computes without naming the state). The callers check that no .data word holds an address of the state.
// An access is reported for every way the pass can reach it, also for paths that the code cannot take, so the
// lists can hold more than the code does, never less.

import { u32 } from '../src/core/bytes.ts';
import { decode, formatInsn, type Insn } from '../src/n64/mips.ts';
import type { CodeView } from './iconargs.ts';

export interface StateAccess {
  at: number;
  fn: string;
  insn: string;
  /** The offsets from the state's base that the access can have, when the code adds only constants (sorted). */
  offsets: number[];
  /** The code adds an index (a register) to the pointer on some path: the offset is not known. */
  indexed: boolean;
  /** Bytes written or read. */
  width: number;
}

export interface StateEscape {
  at: number;
  fn: string;
  insn: string;
  why: string;
}

export interface StateWriters {
  /** Stores to the pointer variable itself (`pointer`): what the pointer can be. */
  pointerStores: StateAccess[];
  stores: StateAccess[];
  loads: StateAccess[];
  escapes: StateEscape[];
  /** The functions the pass ran on. */
  functions: string[];
}

type Off = number | '?';
/** key: register number, or 0x100 + stack offset for a slot of the frame */
type Taint = Map<number, Set<string>>;

const CALLER_SAVED = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 24, 25, 31];
const WIDTH: Record<number, number> = { 0x20: 1, 0x24: 1, 0x21: 2, 0x25: 2, 0x23: 4, 0x28: 1, 0x29: 2, 0x2b: 4, 0x31: 4, 0x39: 4, 0x35: 8, 0x3d: 8, 0x22: 4, 0x26: 4, 0x2a: 4, 0x2e: 4 };

const dec = (s: string): { off: Off; c: number } => (s[0] === '?' ? { off: '?', c: Number(s.slice(1)) } : { off: Number(s), c: Number(s) });

/**
 * The stores, loads and escapes of the state [base, base + size) (the header comment). `pointer` is the address of
 * a pointer variable whose value is `base`: a word load of it gives a pointer with offset 0.
 */
export function stateWriters(view: CodeView, data: { bytes: Uint8Array; vram: number }, state: { base: number; size: number; pointer?: number; margin?: number }): StateWriters {
  const { base, size, pointer } = state;
  const margin = state.margin ?? 0;
  // the cases of a switch: .data words that point into code
  const caseTargets: number[] = [];
  for (let o = 0; o + 4 <= data.bytes.length; o += 4) {
    const w = u32(data.bytes, o);
    if ((w & 3) === 0 && view.segs.some((x) => w >= x.base && w < x.base + x.code.length)) caseTargets.push(w);
  }
  const word = (a: number): number => {
    const s = view.segs.find((x) => a >= x.base && a < x.base + x.code.length)!;
    return u32(s.code, a - s.base);
  };
  const insn = (a: number): Insn => decode(word(a), a);
  const fmt = (a: number) => formatInsn(insn(a)).replace(/\s+/g, ' ');
  // a pair can build an address just outside the state and reach it with an offset (`&table[i - 1]`): `margin`
  const inState = (a: number) => a >= base - margin && a < base + size + margin;
  // the functions that name the state or load the pointer variable
  const fns = new Map<number, { name: string; start: number; end: number }>();
  for (const [pc, a] of view.lo) {
    if (!(inState(a) || (pointer !== undefined && a === pointer))) continue;
    const f = view.fnAt(pc);
    if (f) fns.set(f.start, f);
  }
  const out: StateWriters = { pointerStores: [], stores: [], loads: [], escapes: [], functions: [] };
  const seenAccess = new Map<string, StateAccess>();
  const access = (list: StateAccess[], at: number, fn: string, off: Off, _c: number, width: number) => {
    const k = `${list === out.stores ? 's' : list === out.loads ? 'l' : 'p'}${at}`;
    let x = seenAccess.get(k);
    if (!x) {
      x = { at, fn, insn: fmt(at), offsets: [], indexed: false, width };
      seenAccess.set(k, x);
      list.push(x);
    }
    if (off === '?') x.indexed = true;
    else if (!x.offsets.includes(off)) x.offsets.push(off), x.offsets.sort((p, q) => p - q);
  };
  const seenEscape = new Set<string>();
  const escape = (at: number, fn: string, why: string) => {
    const k = `${at}:${why}`;
    if (seenEscape.has(k)) return;
    seenEscape.add(k);
    out.escapes.push({ at, fn, insn: fmt(at), why });
  };

  for (const f of [...fns.values()].sort((a, b) => a.start - b.start)) {
    out.functions.push(f.name);
    // successors with delay slots: the instruction pairs (branch, slot) run slot before the transfer
    const inAt = new Map<number, Taint>();
    const merge = (a: number, t: Taint): boolean => {
      if (a < f.start || a >= f.end) return false;
      let cur = inAt.get(a);
      if (!cur) {
        cur = new Map();
        inAt.set(a, cur);
        for (const [k, v] of t) cur.set(k, new Set(v));
        return true;
      }
      let changed = false;
      for (const [k, v] of t) {
        let s = cur.get(k);
        if (!s) cur.set(k, (s = new Set()));
        for (const x of v)
          if (!s.has(x)) {
            // more than a few offsets for one register: an index loop; keep it as unknown
            if (s.size > 8) {
              if (!s.has('?0')) {
                s.add('?0');
                changed = true;
              }
            } else {
              s.add(x);
              changed = true;
            }
          }
      }
      return changed;
    };
    const step = (a: number, t0: Taint): Taint => {
      const t: Taint = new Map();
      for (const [k, v] of t0) t.set(k, new Set(v));
      const i = insn(a);
      const w = i.word, opc = w >>> 26, fn = w & 0x3f;
      const lo = view.lo.get(a);
      const get = (r: number) => t0.get(r);
      const set = (r: number, v: Set<string> | undefined) => {
        if (r === 0) return;
        if (v && v.size) t.set(r, v);
        else t.delete(r);
      };
      const isLoad = opc === 0x20 || opc === 0x24 || opc === 0x21 || opc === 0x25 || opc === 0x23 || opc === 0x22 || opc === 0x26 || opc === 0x31 || opc === 0x35;
      const isStore = opc === 0x28 || opc === 0x29 || opc === 0x2b || opc === 0x2a || opc === 0x2e || opc === 0x39 || opc === 0x3d;
      if (isLoad || isStore) {
        // the pointer variable, by its pair or through a register that holds its address ('P')
        const viaP = pointer !== undefined && (lo === pointer || (get(i.rs)?.has('P') && i.simm === 0));
        if (viaP && isStore) access(out.pointerStores, a, f.name, 0, 0, WIDTH[opc] ?? 4);
        // a direct access by a %hi/%lo pair (also the indexed form: lui, addu index, access)
        if (lo !== undefined && inState(lo)) {
          const indexed = (() => {
            // IDO's indexed form adds a register to the high half: the pair gives only the constant part
            for (let b = a - 4; b >= f.start && b >= a - 16; b -= 4) {
              const j = insn(b);
              if (j.op === 'lui' && j.rt === i.rs) return false;
              if (j.op === 'addu' && j.rd === i.rs) return true;
            }
            return false;
          })();
          access(isStore ? out.stores : out.loads, a, f.name, indexed ? '?' : lo - base, lo - base, WIDTH[opc] ?? 4);
        }
        const b = get(i.rs);
        if (b && i.rs !== 29)
          for (const s of b) {
            if (s === 'P') continue;
            const { off, c } = dec(s);
            access(isStore ? out.stores : out.loads, a, f.name, off === '?' ? '?' : off + i.simm, c + i.simm, WIDTH[opc] ?? 4);
          }
        if (isStore) {
          const v = opc === 0x39 || opc === 0x3d ? undefined : get(i.rt);
          if (i.rs === 29) {
            // a slot of the frame keeps the pointer
            if (opc === 0x2b && v) t.set(0x100 + i.simm, new Set(v));
            else t.delete(0x100 + i.simm);
          } else if (v && !viaP) escape(a, f.name, 'the pointer is stored to memory');
          return t;
        }
        // a load: from the frame it gives the slot's pointer back; the pointer variable gives offset 0
        if (opc === 0x23 && i.rs === 29) set(i.rt, t0.get(0x100 + i.simm) && new Set(t0.get(0x100 + i.simm)));
        else if (opc === 0x23 && viaP) set(i.rt, new Set(['0']));
        else if (opc < 0x30) set(i.rt, undefined);
        return t;
      }
      if (opc === 0x09) {
        // addiu: a pair that builds an address in the state, or a constant added to a pointer
        if (lo !== undefined && inState(lo)) set(i.rt, new Set([String(lo - base)]));
        else if (pointer !== undefined && lo === pointer) set(i.rt, new Set(['P']));
        else {
          const b = get(i.rs);
          // (the address of the pointer variable plus a constant is another variable: dropped)
          set(i.rt, b && new Set([...b].filter((s) => s !== 'P' || i.simm === 0).map((s) => (s[0] === '?' || s === 'P' ? s : String(Number(s) + i.simm)))));
        }
        return t;
      }
      if (opc === 0 && (fn === 0x21 || fn === 0x20 || fn === 0x25 || fn === 0x23 || fn === 0x22)) {
        // addu / or / subu: a pointer plus or minus something that is not a constant is a pointer with an index
        const a1 = get(i.rs), a2 = fn === 0x23 || fn === 0x22 ? undefined : get(i.rt);
        const res = new Set<string>();
        for (const [src, other] of [[a1, i.rt], [a2, i.rs]] as const) {
          if (!src) continue;
          for (const s of src) {
            if (s === 'P') {
              if (other === 0) res.add(s);
            } else res.add(other === 0 ? s : `?${dec(s).c}`);
          }
        }
        set(i.rd, res);
        return t;
      }
      if (i.writes > 0) set(i.writes, undefined);
      return t;
    };
    // The pass starts at every instruction, with no pointer known: a range from test/iconargs.ts functionStarts
    // can hold a second function, whose code no path from the first instruction reaches.
    const work: number[] = [];
    for (let a = f.end - 4; a >= f.start; a -= 4) {
      inAt.set(a, new Map());
      work.push(a);
    }
    const flow = (_from: number, to: number, t: Taint, clobber = false) => {
      let x = t;
      if (clobber) {
        x = new Map(t);
        for (const r of CALLER_SAVED) x.delete(r);
      }
      if (merge(to, x)) work.push(to);
    };
    let guard = 0;
    while (work.length) {
      if (++guard > 2_000_000) throw new Error(`stateWriters: no fixpoint in ${f.name}`);
      const a = work.pop()!;
      const t0 = inAt.get(a)!;
      const i = insn(a);
      const t1 = step(a, t0);
      if (i.flow === 'branch' || i.flow === 'jump' || i.flow === 'jr' || i.flow === 'call' || i.flow === 'jalr') {
        // the delay slot runs with the state after the branch instruction (which writes nothing but $ra)
        const ds = a + 4;
        if (ds >= f.end) continue;
        const t2 = step(ds, t1);
        if (i.flow === 'call' || i.flow === 'jalr') {
          for (const r of [4, 5, 6, 7]) if (t2.get(r)) escape(a, f.name, `the pointer is in $${r} at a call`);
          // the outgoing argument words of the frame (0x10($sp) up; a frame keeps its locals above them)
          for (const [k] of t2) if (k >= 0x110 && k < 0x130) escape(a, f.name, `the pointer is in the stack argument 0x${(k - 0x100).toString(16)}($sp) at a call`);
          flow(a, a + 8, t2, true);
        } else if (i.flow === 'jr') {
          if (i.rs === 31 && t2.get(2)) escape(a, f.name, 'the pointer is the return value');
          // an indirect jump (a switch): its cases are the .data words that point into the function
          if (i.rs !== 31) for (const c of caseTargets) if (c >= f.start && c < f.end) flow(a, c, t2);
        } else if (i.flow === 'jump') {
          if (i.target !== undefined) flow(a, i.target, t2);
        } else {
          if (i.target !== undefined) flow(a, i.target, t2);
          // not taken: a likely branch skips its slot
          flow(a, a + 8, i.likely ? t1 : t2);
        }
        continue;
      }
      flow(a, a + 4, t1);
    }
  }
  const byAt = (x: { at: number }, y: { at: number }) => x.at - y.at;
  out.stores.sort(byAt);
  out.loads.sort(byAt);
  out.escapes.sort(byAt);
  return out;
}

/**
 * The escapes of a stateWriters pass that this does not explain. An escape is explained when the pointer cannot be
 * used where it goes: at a call, the callee writes the argument register before it reads it (`live` is
 * test/iconargs.ts liveReader); at a return, no caller reads $v0 after the call. A caller that returns with $v0
 * untouched passes the question on to its own callers. When a pair or a .data word holds the address of such a
 * function, its callers are the calls through a register: then no `jalr` of the code may read $v0 after it. What
 * this returns must be read by hand.
 */
export function unexplainedEscapes(
  view: CodeView,
  data: { bytes: Uint8Array; vram: number },
  escapes: StateEscape[],
  live: (pc: number, r: number, returned?: { hit: boolean }) => boolean,
): StateEscape[] {
  const word = (a: number): number => {
    const s = view.segs.find((x) => a >= x.base && a < x.base + x.code.length)!;
    return u32(s.code, a - s.base);
  };
  const held = new Set<number>(view.lo.values());
  for (let o = 0; o + 4 <= data.bytes.length; o += 4) held.add(u32(data.bytes, o));
  const jals = new Map<number, number[]>();
  const jalrs: number[] = [];
  for (const s of view.segs)
    for (let o = 0; o + 4 <= s.code.length; o += 4) {
      const w = u32(s.code, o);
      if (w >>> 26 === 3) {
        const t = (((s.base + o + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2)) >>> 0;
        (jals.get(t) ?? jals.set(t, []).get(t)!).push(s.base + o);
      } else if (w >>> 26 === 0 && (w & 0x3f) === 9 && view.fnAt(s.base + o)) jalrs.push(s.base + o);
    }
  // whether nothing reads $v0 after a return of the function at `start`
  const memo = new Map<number, boolean>();
  const afterCall = (c: number): boolean => {
    const r = { hit: false };
    if (live(c + 8, 2, r)) return false;
    return !r.hit || returnUnused(view.fnAt(c)!.start);
  };
  const returnUnused = (start: number): boolean => {
    if (memo.has(start)) return memo.get(start)!;
    memo.set(start, true); // a cycle of callers adds no read
    let ok = (jals.get(start) ?? []).every(afterCall);
    if (ok && held.has(start)) ok = jalrs.every(afterCall);
    memo.set(start, ok);
    return ok;
  };
  return escapes.filter((e) => {
    const arg = /^the pointer is in \$(\d) at a call$/.exec(e.why);
    if (arg) {
      const i = decode(word(e.at), e.at);
      return !(i.flow === 'call' && i.target !== undefined && view.fnAt(i.target)?.start === i.target && !live(i.target, Number(arg[1])));
    }
    if (e.why === 'the pointer is the return value') {
      const f = view.fnAt(e.at);
      return !(f && returnUnused(f.start));
    }
    return true;
  });
}
