// Runs a block of a build's own code on chosen state, for the tests that read a prototype (debug, ECTS) from its
// code (test/texture-evidence-census-proto-icons.test.ts). A small interpreter: the integer instructions and the
// single-precision ones that IDO's -mips2 code uses, branches with their delay slots, branch-likely. It stops with
// an error at an instruction it does not know, at a load of memory that nobody gave a value, and at a call that the
// caller of `run` did not describe. So a run that ends says what the code does on that state, and nothing is guessed.
// Holds no game data.

import { u32 } from '../src/core/bytes.ts';
import type { CodeView } from './iconargs.ts';

export interface Store {
  pc: number;
  addr: number;
  width: number;
  value: number;
}

export interface Env {
  view: CodeView;
  /** One byte of memory that the run has not written: constant data or the chosen state. Undefined stops the run. */
  read(addr: number): number | undefined;
  /** A `jal`: what the callee does to the machine. Without it a call stops the run. */
  call?(target: number, m: Machine): void;
}

const conv = new DataView(new ArrayBuffer(4));
/** The single-precision value of a bit pattern, and back. */
export const bitsToFloat = (b: number): number => (conv.setInt32(0, b), conv.getFloat32(0));
export const floatToBits = (x: number): number => (conv.setFloat32(0, x), conv.getInt32(0));

export class Machine {
  r = new Int32Array(32);
  /** FP registers as bit patterns. */
  f = new Int32Array(32);
  hi = 0;
  lo = 0;
  cond = false;
  pc = 0;
  steps = 0;
  mem = new Map<number, number>();
  stores: Store[] = [];
  private words = new Map<number, number>();
  readonly env: Env;
  constructor(env: Env) {
    this.env = env;
  }

  word(a: number): number {
    let w = this.words.get(a);
    if (w === undefined) {
      const s = this.env.view.segs.find((x) => a >= x.base && a < x.base + x.code.length);
      if (!s) throw new Error(`run: no code at ${a.toString(16)}`);
      this.words.set(a, (w = u32(s.code, a - s.base)));
    }
    return w;
  }

  load(addr: number, n: number): number {
    let v = 0;
    for (let k = 0; k < n; k++) {
      const a = (addr + k) >>> 0;
      const b = this.mem.get(a) ?? this.env.read(a);
      if (b === undefined) throw new Error(`run: load of ${a.toString(16)} at ${this.pc.toString(16)}, which has no value`);
      v = (v << 8) | b;
    }
    return v;
  }

  store(addr: number, n: number, v: number) {
    this.stores.push({ pc: this.pc, addr: addr >>> 0, width: n, value: v });
    for (let k = 0; k < n; k++) this.mem.set((addr + k) >>> 0, (v >>> (8 * (n - 1 - k))) & 0xff);
  }

  /** Sets memory without recording a store (the chosen state). */
  poke(addr: number, n: number, v: number) {
    for (let k = 0; k < n; k++) this.mem.set((addr + k) >>> 0, (v >>> (8 * (n - 1 - k))) & 0xff);
  }

  /** One instruction that is not a branch or a jump. */
  private plain(w: number) {
    const r = this.r, f = this.f;
    const op = w >>> 26, rs = (w >>> 21) & 31, rt = (w >>> 16) & 31, rd = (w >>> 11) & 31, sa = (w >>> 6) & 31, fn = w & 63;
    const imm = (w << 16) >> 16, uimm = w & 0xffff;
    const set = (k: number, v: number) => {
      if (k) r[k] = v;
    };
    const ea = (r[rs] + imm) >>> 0;
    const bad = () => new Error(`run: instruction ${w.toString(16).padStart(8, '0')} at ${this.pc.toString(16)} is not known`);
    if (op === 0) {
      if (fn === 0x00) set(rd, r[rt] << sa);
      else if (fn === 0x02) set(rd, r[rt] >>> sa);
      else if (fn === 0x03) set(rd, r[rt] >> sa);
      else if (fn === 0x04) set(rd, r[rt] << (r[rs] & 31));
      else if (fn === 0x06) set(rd, r[rt] >>> (r[rs] & 31));
      else if (fn === 0x07) set(rd, r[rt] >> (r[rs] & 31));
      else if (fn === 0x10) set(rd, this.hi);
      else if (fn === 0x12) set(rd, this.lo);
      else if (fn === 0x18) {
        const p = BigInt(r[rs]) * BigInt(r[rt]);
        this.lo = Number(BigInt.asIntN(32, p));
        this.hi = Number(BigInt.asIntN(32, p >> 32n));
      } else if (fn === 0x19) {
        const p = BigInt(r[rs] >>> 0) * BigInt(r[rt] >>> 0);
        this.lo = Number(BigInt.asIntN(32, p));
        this.hi = Number(BigInt.asIntN(32, p >> 32n));
      } else if (fn === 0x1a) {
        if (r[rt] === 0) throw new Error(`run: division by zero at ${this.pc.toString(16)}`);
        this.lo = (r[rs] / r[rt]) | 0;
        this.hi = r[rs] % r[rt] | 0;
      } else if (fn === 0x20 || fn === 0x21) set(rd, r[rs] + r[rt]);
      else if (fn === 0x22 || fn === 0x23) set(rd, r[rs] - r[rt]);
      else if (fn === 0x24) set(rd, r[rs] & r[rt]);
      else if (fn === 0x25) set(rd, r[rs] | r[rt]);
      else if (fn === 0x26) set(rd, r[rs] ^ r[rt]);
      else if (fn === 0x27) set(rd, ~(r[rs] | r[rt]));
      else if (fn === 0x2a) set(rd, r[rs] < r[rt] ? 1 : 0);
      else if (fn === 0x2b) set(rd, r[rs] >>> 0 < r[rt] >>> 0 ? 1 : 0);
      else throw bad();
    } else if (op === 0x08 || op === 0x09) set(rt, r[rs] + imm);
    else if (op === 0x0a) set(rt, r[rs] < imm ? 1 : 0);
    else if (op === 0x0b) set(rt, r[rs] >>> 0 < imm >>> 0 ? 1 : 0);
    else if (op === 0x0c) set(rt, r[rs] & uimm);
    else if (op === 0x0d) set(rt, r[rs] | uimm);
    else if (op === 0x0e) set(rt, r[rs] ^ uimm);
    else if (op === 0x0f) set(rt, uimm << 16);
    else if (op === 0x20) set(rt, (this.load(ea, 1) << 24) >> 24);
    else if (op === 0x21) set(rt, (this.load(ea, 2) << 16) >> 16);
    else if (op === 0x23) set(rt, this.load(ea, 4) | 0);
    else if (op === 0x24) set(rt, this.load(ea, 1));
    else if (op === 0x25) set(rt, this.load(ea, 2));
    else if (op === 0x28) this.store(ea, 1, r[rt] & 0xff);
    else if (op === 0x29) this.store(ea, 2, r[rt] & 0xffff);
    else if (op === 0x2b) this.store(ea, 4, r[rt]);
    else if (op === 0x31) f[rt] = this.load(ea, 4) | 0;
    else if (op === 0x39) this.store(ea, 4, f[rt]);
    else if (op === 0x11) {
      const fs = rd, ft = rt, fd = sa;
      if (rs === 0) set(rt, f[fs]);
      else if (rs === 4) f[fs] = r[rt];
      else if (rs === 16) {
        const a = bitsToFloat(f[fs]), b = bitsToFloat(f[ft]);
        if (fn === 0) f[fd] = floatToBits(a + b);
        else if (fn === 1) f[fd] = floatToBits(a - b);
        else if (fn === 2) f[fd] = floatToBits(a * b);
        else if (fn === 3) f[fd] = floatToBits(a / b);
        else if (fn === 6) f[fd] = f[fs];
        else if (fn === 7) f[fd] = floatToBits(-a);
        else if (fn === 0x0d) f[fd] = Math.trunc(a) | 0;
        else if (fn === 0x32) this.cond = a === b;
        else if (fn === 0x3c) this.cond = a < b;
        else if (fn === 0x3e) this.cond = a <= b;
        else throw bad();
      } else if (rs === 20 && fn === 0x20) f[fd] = floatToBits(f[fs]);
      else throw bad();
    } else throw bad();
  }

  /**
   * Runs from `from` until the next instruction to run is one that `until` accepts. A branch runs its delay slot
   * first; a branch-likely that is not taken skips it.
   */
  run(from: number, until: (pc: number) => boolean, max = 200_000): this {
    const r = this.r;
    this.pc = from;
    while (!until(this.pc)) {
      if (++this.steps > max) throw new Error(`run: no end after ${max} instructions (at ${this.pc.toString(16)})`);
      const pc = this.pc, w = this.word(pc);
      const op = w >>> 26, rs = (w >>> 21) & 31, rt = (w >>> 16) & 31, fn = w & 63;
      const target = (pc + 4 + (((w << 16) >> 16) << 2)) >>> 0;
      let taken: boolean | undefined, to = target, likely = false, call = false;
      if (op === 0 && fn === 0x08) (taken = true), (to = r[rs] >>> 0);
      else if (op === 0 && (fn === 0x09 || fn === 0x0c || fn === 0x0d)) throw new Error(`run: jalr, syscall or break at ${pc.toString(16)}`);
      else if (op === 1 && (rt & 0x1c) === 0) (taken = rt & 1 ? r[rs] >= 0 : r[rs] < 0), (likely = (rt & 2) !== 0);
      else if (op === 2 || op === 3) (taken = true), (to = (((pc + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2)) >>> 0), (call = op === 3);
      else if (op === 4 || op === 0x14) (taken = r[rs] === r[rt]), (likely = op === 0x14);
      else if (op === 5 || op === 0x15) (taken = r[rs] !== r[rt]), (likely = op === 0x15);
      else if (op === 6 || op === 0x16) (taken = r[rs] <= 0), (likely = op === 0x16);
      else if (op === 7 || op === 0x17) (taken = r[rs] > 0), (likely = op === 0x17);
      else if (op === 0x11 && rs === 8) (taken = this.cond === ((rt & 1) !== 0)), (likely = (rt & 2) !== 0);
      if (taken === undefined) {
        this.plain(w);
        this.pc = pc + 4;
        continue;
      }
      if (taken || !likely) {
        this.pc = pc + 4;
        this.plain(this.word(pc + 4));
      }
      if (call) {
        if (!this.env.call) throw new Error(`run: call of ${to.toString(16)} at ${pc.toString(16)}`);
        this.pc = pc;
        this.env.call(to, this);
        this.pc = pc + 8;
      } else this.pc = taken ? to : pc + 8;
    }
    return this;
  }
}

/**
 * What a call does when the run does not follow it: every register that the callee may change (the o32
 * caller-saved ones, and $f0 to $f19) gets a value that is no address and no small number, so that code which
 * reads one after the call shows up.
 */
export function clobberCall(m: Machine) {
  for (const k of [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 24, 25]) m.r[k] = 0x7bad0000 | k;
  for (let k = 0; k < 20; k++) m.f[k] = 0x7fc00000 | k;
}
