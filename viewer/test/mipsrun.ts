// Runs a block of a build's own code on chosen state, for the tests that read a prototype (debug, ECTS) from its
// code (test/texture-evidence-census-proto-icons.test.ts). A small interpreter: the integer instructions and the
// single-precision ones that IDO's -mips2 code uses, branches with their delay slots, branch-likely. It stops with
// an error at an instruction it does not know, at a read of a register that nothing set (every register but $zero
// starts unknown, also hi, lo and the FP condition), at a load of memory that nobody gave a value, and at a call that
// the caller of `run` did not describe. So a run that ends says what the code does on that state, and nothing is
// guessed. Limit: a call that the run does not follow (`Env.call`, for example `clobberCall`) is modelled by its
// effect on the registers only. It is taken to write no memory that the run reads later; the caller of `run` has to
// show that, or say that it does not. Holds no game data.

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

const hex = (n: number) => (n >>> 0).toString(16);

export class Machine {
  // The registers, and whether each holds a value. Only setR, setF, forget and the instructions set them.
  private readonly r = new Int32Array(32);
  /** FP registers as bit patterns. */
  private readonly f = new Int32Array(32);
  /** $zero is the only register that holds a value at the start. */
  private readonly rSet = Uint8Array.from({ length: 32 }, (_, k) => (k === 0 ? 1 : 0));
  private readonly fSet = new Uint8Array(32);
  private hiV: number | undefined;
  private loV: number | undefined;
  private condV: boolean | undefined;
  pc = 0;
  steps = 0;
  mem = new Map<number, number>();
  stores: Store[] = [];
  private words = new Map<number, number>();
  readonly env: Env;
  constructor(env: Env) {
    this.env = env;
  }

  /** The value of a GPR. A register that nothing set stops the run. */
  reg(k: number): number {
    if (!this.rSet[k]) throw new Error(`run: read of $${k} at ${hex(this.pc)}, which nothing set`);
    return this.r[k];
  }
  /** The bit pattern of an FP register. A register that nothing set stops the run. */
  freg(k: number): number {
    if (!this.fSet[k]) throw new Error(`run: read of $f${k} at ${hex(this.pc)}, which nothing set`);
    return this.f[k];
  }
  setR(k: number, v: number) {
    if (k === 0) return;
    this.r[k] = v;
    this.rSet[k] = 1;
  }
  setF(k: number, bits: number) {
    this.f[k] = bits;
    this.fSet[k] = 1;
  }
  /** Makes registers unknown again: GPRs by number, FPRs as 'f' + number, and 'hi', 'lo', 'cond'. */
  forget(...regs: (number | string)[]) {
    for (const x of regs) {
      if (typeof x === 'number') {
        if (x !== 0) this.rSet[x] = 0;
      } else if (x === 'hi') this.hiV = undefined;
      else if (x === 'lo') this.loV = undefined;
      else if (x === 'cond') this.condV = undefined;
      else this.fSet[Number(x.slice(1))] = 0;
    }
  }
  private get hi(): number {
    if (this.hiV === undefined) throw new Error(`run: read of hi at ${hex(this.pc)}, which nothing set`);
    return this.hiV;
  }
  private get lo(): number {
    if (this.loV === undefined) throw new Error(`run: read of lo at ${hex(this.pc)}, which nothing set`);
    return this.loV;
  }
  private get cond(): boolean {
    if (this.condV === undefined) throw new Error(`run: read of the FP condition at ${hex(this.pc)}, which nothing set`);
    return this.condV;
  }

  word(a: number): number {
    let w = this.words.get(a);
    if (w === undefined) {
      const s = this.env.view.segs.find((x) => a >= x.base && a < x.base + x.code.length);
      if (!s) throw new Error(`run: no code at ${hex(a)}`);
      this.words.set(a, (w = u32(s.code, a - s.base)));
    }
    return w;
  }

  load(addr: number, n: number): number {
    let v = 0;
    for (let k = 0; k < n; k++) {
      const a = (addr + k) >>> 0;
      const b = this.mem.get(a) ?? this.env.read(a);
      if (b === undefined) throw new Error(`run: load of ${hex(a)} at ${hex(this.pc)}, which has no value`);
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
    const g = (k: number) => this.reg(k), fg = (k: number) => this.freg(k);
    const op = w >>> 26, rs = (w >>> 21) & 31, rt = (w >>> 16) & 31, rd = (w >>> 11) & 31, sa = (w >>> 6) & 31, fn = w & 63;
    const imm = (w << 16) >> 16, uimm = w & 0xffff;
    const set = (k: number, v: number) => this.setR(k, v);
    const ea = () => (g(rs) + imm) >>> 0;
    const bad = () => new Error(`run: instruction ${w.toString(16).padStart(8, '0')} at ${hex(this.pc)} is not known`);
    if (op === 0) {
      if (fn === 0x00) set(rd, g(rt) << sa);
      else if (fn === 0x02) set(rd, g(rt) >>> sa);
      else if (fn === 0x03) set(rd, g(rt) >> sa);
      else if (fn === 0x04) set(rd, g(rt) << (g(rs) & 31));
      else if (fn === 0x06) set(rd, g(rt) >>> (g(rs) & 31));
      else if (fn === 0x07) set(rd, g(rt) >> (g(rs) & 31));
      else if (fn === 0x10) set(rd, this.hi);
      else if (fn === 0x12) set(rd, this.lo);
      else if (fn === 0x18) {
        const p = BigInt(g(rs)) * BigInt(g(rt));
        this.loV = Number(BigInt.asIntN(32, p));
        this.hiV = Number(BigInt.asIntN(32, p >> 32n));
      } else if (fn === 0x19) {
        const p = BigInt(g(rs) >>> 0) * BigInt(g(rt) >>> 0);
        this.loV = Number(BigInt.asIntN(32, p));
        this.hiV = Number(BigInt.asIntN(32, p >> 32n));
      } else if (fn === 0x1a) {
        const a = g(rs), b = g(rt);
        if (b === 0) throw new Error(`run: division by zero at ${hex(this.pc)}`);
        this.loV = (a / b) | 0;
        this.hiV = a % b | 0;
      } else if (fn === 0x20 || fn === 0x21) set(rd, g(rs) + g(rt));
      else if (fn === 0x22 || fn === 0x23) set(rd, g(rs) - g(rt));
      else if (fn === 0x24) set(rd, g(rs) & g(rt));
      else if (fn === 0x25) set(rd, g(rs) | g(rt));
      else if (fn === 0x26) set(rd, g(rs) ^ g(rt));
      else if (fn === 0x27) set(rd, ~(g(rs) | g(rt)));
      else if (fn === 0x2a) set(rd, g(rs) < g(rt) ? 1 : 0);
      else if (fn === 0x2b) set(rd, g(rs) >>> 0 < g(rt) >>> 0 ? 1 : 0);
      else throw bad();
    } else if (op === 0x08 || op === 0x09) set(rt, g(rs) + imm);
    else if (op === 0x0a) set(rt, g(rs) < imm ? 1 : 0);
    else if (op === 0x0b) set(rt, g(rs) >>> 0 < imm >>> 0 ? 1 : 0);
    else if (op === 0x0c) set(rt, g(rs) & uimm);
    else if (op === 0x0d) set(rt, g(rs) | uimm);
    else if (op === 0x0e) set(rt, g(rs) ^ uimm);
    else if (op === 0x0f) set(rt, uimm << 16);
    else if (op === 0x20) set(rt, (this.load(ea(), 1) << 24) >> 24);
    else if (op === 0x21) set(rt, (this.load(ea(), 2) << 16) >> 16);
    else if (op === 0x23) set(rt, this.load(ea(), 4) | 0);
    else if (op === 0x24) set(rt, this.load(ea(), 1));
    else if (op === 0x25) set(rt, this.load(ea(), 2));
    else if (op === 0x28) this.store(ea(), 1, g(rt) & 0xff);
    else if (op === 0x29) this.store(ea(), 2, g(rt) & 0xffff);
    else if (op === 0x2b) this.store(ea(), 4, g(rt));
    else if (op === 0x31) this.setF(rt, this.load(ea(), 4) | 0);
    else if (op === 0x39) this.store(ea(), 4, fg(rt));
    else if (op === 0x11) {
      const fs = rd, ft = rt, fd = sa;
      if (rs === 0) set(rt, fg(fs));
      else if (rs === 4) this.setF(fs, g(rt));
      else if (rs === 16) {
        const a = () => bitsToFloat(fg(fs)), b = () => bitsToFloat(fg(ft));
        if (fn === 0) this.setF(fd, floatToBits(a() + b()));
        else if (fn === 1) this.setF(fd, floatToBits(a() - b()));
        else if (fn === 2) this.setF(fd, floatToBits(a() * b()));
        else if (fn === 3) this.setF(fd, floatToBits(a() / b()));
        else if (fn === 6) this.setF(fd, fg(fs));
        else if (fn === 7) this.setF(fd, floatToBits(-a()));
        else if (fn === 0x0d) this.setF(fd, Math.trunc(a()) | 0);
        else if (fn === 0x32) this.condV = a() === b();
        else if (fn === 0x3c) this.condV = a() < b();
        else if (fn === 0x3e) this.condV = a() <= b();
        else throw bad();
      } else if (rs === 20 && fn === 0x20) this.setF(fd, floatToBits(fg(fs)));
      else throw bad();
    } else throw bad();
  }

  /**
   * Runs from `from` until the next instruction to run is one that `until` accepts. A branch runs its delay slot
   * first; a branch-likely that is not taken skips it. A `jal` sets $ra to its address + 8.
   */
  run(from: number, until: (pc: number) => boolean, max = 200_000): this {
    const g = (k: number) => this.reg(k);
    this.pc = from;
    while (!until(this.pc)) {
      if (++this.steps > max) throw new Error(`run: no end after ${max} instructions (at ${hex(this.pc)})`);
      const pc = this.pc, w = this.word(pc);
      const op = w >>> 26, rs = (w >>> 21) & 31, rt = (w >>> 16) & 31, fn = w & 63;
      const target = (pc + 4 + (((w << 16) >> 16) << 2)) >>> 0;
      let taken: boolean | undefined, to = target, likely = false, call = false;
      if (op === 0 && fn === 0x08) (taken = true), (to = g(rs) >>> 0);
      else if (op === 0 && (fn === 0x09 || fn === 0x0c || fn === 0x0d)) throw new Error(`run: jalr, syscall or break at ${hex(pc)}`);
      else if (op === 1 && (rt & 0x1c) === 0) (taken = rt & 1 ? g(rs) >= 0 : g(rs) < 0), (likely = (rt & 2) !== 0);
      else if (op === 2 || op === 3) (taken = true), (to = (((pc + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2)) >>> 0), (call = op === 3);
      else if (op === 4 || op === 0x14) (taken = g(rs) === g(rt)), (likely = op === 0x14);
      else if (op === 5 || op === 0x15) (taken = g(rs) !== g(rt)), (likely = op === 0x15);
      else if (op === 6 || op === 0x16) (taken = g(rs) <= 0), (likely = op === 0x16);
      else if (op === 7 || op === 0x17) (taken = g(rs) > 0), (likely = op === 0x17);
      else if (op === 0x11 && rs === 8) (taken = this.cond === ((rt & 1) !== 0)), (likely = (rt & 2) !== 0);
      if (taken === undefined) {
        this.plain(w);
        this.pc = pc + 4;
        continue;
      }
      // jal writes $ra before its delay slot runs
      if (call) this.setR(31, (pc + 8) | 0);
      if (taken || !likely) {
        this.pc = pc + 4;
        this.plain(this.word(pc + 4));
      }
      if (call) {
        if (!this.env.call) throw new Error(`run: call of ${hex(to)} at ${hex(pc)}`);
        this.pc = pc;
        this.env.call(to, this);
        this.pc = pc + 8;
      } else this.pc = taken ? to : pc + 8;
    }
    return this;
  }
}

/**
 * What a call does when the run does not follow it, as far as the registers go: every register that the callee may
 * change (the o32 caller-saved ones, $f0 to $f19, hi, lo and the FP condition) becomes unknown, so that code which
 * reads one after the call stops the run. It does nothing to memory: it assumes that the callee writes no memory that
 * the run reads later (the header comment). $ra keeps the return address that `jal` set.
 */
export function clobberCall(m: Machine) {
  m.forget(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 24, 25, 'hi', 'lo', 'cond');
  for (let k = 0; k < 20; k++) m.forget(`f${k}`);
}
