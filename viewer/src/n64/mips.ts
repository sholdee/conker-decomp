// A MIPS III (VR4300) disassembler, written for Conker Explorer from the public MIPS instruction-set
// encoding (no code ported from another project). Output follows the spimdisasm style that the decomp's
// own .s files use: `lw $t0, 0x10($sp)`, `addiu $sp, $sp, -0x18`, `%hi(sym)` / `%lo(sym)` for paired
// address halves, and the usual pseudo-instructions (nop, move, b, beqz, bnez, negu, not).
//
// decode() is pure and table-driven. format() turns a decoded instruction into tokens: a token can
// carry the address it names, so a view can make it a link.

export const GPR = [
  'zero', 'at', 'v0', 'v1', 'a0', 'a1', 'a2', 'a3',
  't0', 't1', 't2', 't3', 't4', 't5', 't6', 't7',
  's0', 's1', 's2', 's3', 's4', 's5', 's6', 's7',
  't8', 't9', 'k0', 'k1', 'gp', 'sp', 'fp', 'ra',
];

export const COP0_REGS = [
  'Index', 'Random', 'EntryLo0', 'EntryLo1', 'Context', 'PageMask', 'Wired', 'Reserved07',
  'BadVaddr', 'Count', 'EntryHi', 'Compare', 'Status', 'Cause', 'EPC', 'PRevID',
  'Config', 'LLAddr', 'WatchLo', 'WatchHi', 'XContext', 'Reserved21', 'Reserved22', 'Reserved23',
  'Reserved24', 'Reserved25', 'PErr', 'CacheErr', 'TagLo', 'TagHi', 'ErrorEPC', 'Reserved31',
];

/** What an instruction does to control flow and memory (for analysis passes). */
export type Flow =
  | 'none'
  | 'branch' // conditional branch (has a delay slot)
  | 'jump' // j / b: unconditional, static target
  | 'call' // jal / bal / bgezal...: static target
  | 'jr' // jr: indirect (jr $ra is a return)
  | 'jalr'; // indirect call

export type Operand =
  | { t: 'gpr'; r: number }
  | { t: 'fpr'; r: number }
  | { t: 'cop'; s: string }
  | { t: 'imm'; v: number; signed?: boolean; dec?: boolean }
  | { t: 'mem'; off: number; base: number }
  | { t: 'target'; v: number };

export interface Insn {
  word: number;
  /** Mnemonic, after pseudo-instruction folding. 'invalid' for undefined encodings. */
  op: string;
  ops: Operand[];
  flow: Flow;
  /** Static target of a branch, jump or call. */
  target?: number;
  /** Branch-likely: the delay slot runs only when the branch is taken. */
  likely?: boolean;
  /** Fields used by address-pairing (lui + addiu / load / store). */
  rs: number;
  rt: number;
  rd: number;
  /** Signed 16-bit immediate. */
  simm: number;
  /** 'lui', 'addiu' (addiu/daddiu), 'load', 'store', 'ori' or undefined. */
  pair?: 'lui' | 'addiu' | 'load' | 'store' | 'ori';
  /** GPR written by the instruction (for invalidating tracked registers), or -1. */
  writes: number;
}

const sx16 = (v: number) => (v << 16) >> 16;

const LOADS: Record<number, string> = {
  0x1a: 'ldl', 0x1b: 'ldr', 0x20: 'lb', 0x21: 'lh', 0x22: 'lwl', 0x23: 'lw', 0x24: 'lbu', 0x25: 'lhu',
  0x26: 'lwr', 0x27: 'lwu', 0x30: 'll', 0x34: 'lld', 0x37: 'ld',
};
const STORES: Record<number, string> = {
  0x28: 'sb', 0x29: 'sh', 0x2a: 'swl', 0x2b: 'sw', 0x2c: 'sdl', 0x2d: 'sdr', 0x2e: 'swr', 0x38: 'sc',
  0x3c: 'scd', 0x3f: 'sd',
};
const FP_MEM: Record<number, string> = { 0x31: 'lwc1', 0x35: 'ldc1', 0x39: 'swc1', 0x3d: 'sdc1', 0x32: 'lwc2', 0x36: 'ldc2', 0x3a: 'swc2', 0x3e: 'sdc2' };

const SPECIAL: Record<number, string> = {
  0x00: 'sll', 0x02: 'srl', 0x03: 'sra', 0x04: 'sllv', 0x06: 'srlv', 0x07: 'srav', 0x08: 'jr', 0x09: 'jalr',
  0x0c: 'syscall', 0x0d: 'break', 0x0f: 'sync', 0x10: 'mfhi', 0x11: 'mthi', 0x12: 'mflo', 0x13: 'mtlo',
  0x14: 'dsllv', 0x16: 'dsrlv', 0x17: 'dsrav', 0x18: 'mult', 0x19: 'multu', 0x1a: 'div', 0x1b: 'divu',
  0x1c: 'dmult', 0x1d: 'dmultu', 0x1e: 'ddiv', 0x1f: 'ddivu', 0x20: 'add', 0x21: 'addu', 0x22: 'sub',
  0x23: 'subu', 0x24: 'and', 0x25: 'or', 0x26: 'xor', 0x27: 'nor', 0x2a: 'slt', 0x2b: 'sltu',
  0x2c: 'dadd', 0x2d: 'daddu', 0x2e: 'dsub', 0x2f: 'dsubu', 0x30: 'tge', 0x31: 'tgeu', 0x32: 'tlt',
  0x33: 'tltu', 0x34: 'teq', 0x36: 'tne', 0x38: 'dsll', 0x3a: 'dsrl', 0x3b: 'dsra', 0x3c: 'dsll32',
  0x3e: 'dsrl32', 0x3f: 'dsra32',
};

const REGIMM: Record<number, string> = {
  0x00: 'bltz', 0x01: 'bgez', 0x02: 'bltzl', 0x03: 'bgezl', 0x08: 'tgei', 0x09: 'tgeiu', 0x0a: 'tlti',
  0x0b: 'tltiu', 0x0c: 'teqi', 0x0e: 'tnei', 0x10: 'bltzal', 0x11: 'bgezal', 0x12: 'bltzall', 0x13: 'bgezall',
};

const FP_OPS: Record<number, [string, 'fd_fs_ft' | 'fd_fs' | 'fs_ft']> = {
  0x00: ['add', 'fd_fs_ft'], 0x01: ['sub', 'fd_fs_ft'], 0x02: ['mul', 'fd_fs_ft'], 0x03: ['div', 'fd_fs_ft'],
  0x04: ['sqrt', 'fd_fs'], 0x05: ['abs', 'fd_fs'], 0x06: ['mov', 'fd_fs'], 0x07: ['neg', 'fd_fs'],
  0x08: ['round.l', 'fd_fs'], 0x09: ['trunc.l', 'fd_fs'], 0x0a: ['ceil.l', 'fd_fs'], 0x0b: ['floor.l', 'fd_fs'],
  0x0c: ['round.w', 'fd_fs'], 0x0d: ['trunc.w', 'fd_fs'], 0x0e: ['ceil.w', 'fd_fs'], 0x0f: ['floor.w', 'fd_fs'],
  0x20: ['cvt.s', 'fd_fs'], 0x21: ['cvt.d', 'fd_fs'], 0x24: ['cvt.w', 'fd_fs'], 0x25: ['cvt.l', 'fd_fs'],
};
const FP_COND = ['f', 'un', 'eq', 'ueq', 'olt', 'ult', 'ole', 'ule', 'sf', 'ngle', 'seq', 'ngl', 'lt', 'nge', 'le', 'ngt'];
const FP_FMT: Record<number, string> = { 16: 's', 17: 'd', 20: 'w', 21: 'l' };

const gpr = (r: number): Operand => ({ t: 'gpr', r });
const fpr = (r: number): Operand => ({ t: 'fpr', r });
const imm = (v: number, signed = false): Operand => ({ t: 'imm', v, signed });
const dec = (v: number): Operand => ({ t: 'imm', v, dec: true });

/** Decodes one big-endian instruction word at address `pc`. */
export function decode(word: number, pc: number): Insn {
  word >>>= 0;
  const opc = word >>> 26;
  const rs = (word >>> 21) & 31;
  const rt = (word >>> 16) & 31;
  const rd = (word >>> 11) & 31;
  const sa = (word >>> 6) & 31;
  const fn = word & 63;
  const simm = sx16(word & 0xffff);
  const uimm = word & 0xffff;
  const i: Insn = { word, op: 'invalid', ops: [], flow: 'none', rs, rt, rd, simm, writes: -1 };
  const branchTo = () => (pc + 4 + (simm << 2)) >>> 0;
  const set = (op: string, ops: Operand[], writes = -1) => {
    i.op = op;
    i.ops = ops;
    i.writes = writes;
    return i;
  };

  if (word === 0) return set('nop', []);

  switch (opc) {
    case 0x00: {
      const m = SPECIAL[fn];
      if (!m) return i;
      switch (fn) {
        case 0x00: case 0x02: case 0x03: case 0x38: case 0x3a: case 0x3b: case 0x3c: case 0x3e: case 0x3f:
          return set(m, [gpr(rd), gpr(rt), dec(sa)], rd);
        case 0x04: case 0x06: case 0x07: case 0x14: case 0x16: case 0x17:
          return set(m, [gpr(rd), gpr(rt), gpr(rs)], rd);
        case 0x08:
          i.flow = 'jr';
          return set('jr', [gpr(rs)]);
        case 0x09:
          i.flow = 'jalr';
          return rd === 31 ? set('jalr', [gpr(rs)], 31) : set('jalr', [gpr(rd), gpr(rs)], rd);
        case 0x0c: case 0x0f:
          return set(m, []);
        case 0x0d: {
          const code = (word >>> 6) & 0xfffff;
          return set('break', code ? [imm(code >>> 10)] : []);
        }
        case 0x10: case 0x12:
          return set(m, [gpr(rd)], rd);
        case 0x11: case 0x13:
          return set(m, [gpr(rs)]);
        case 0x18: case 0x19: case 0x1a: case 0x1b: case 0x1c: case 0x1d: case 0x1e: case 0x1f:
          // IDO and spimdisasm write the three-operand form with $zero for div/divu.
          return fn === 0x1a || fn === 0x1b || fn === 0x1e || fn === 0x1f
            ? set(m, [gpr(0), gpr(rs), gpr(rt)])
            : set(m, [gpr(rs), gpr(rt)]);
        case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x36:
          return set(m, [gpr(rs), gpr(rt)]);
        default:
          // Three-register ALU ops, with the usual pseudo-instructions.
          if ((fn === 0x21 || fn === 0x25 || fn === 0x2d) && rt === 0) return set('move', [gpr(rd), gpr(rs)], rd);
          if ((fn === 0x21 || fn === 0x25 || fn === 0x2d) && rs === 0) return set('move', [gpr(rd), gpr(rt)], rd);
          if (fn === 0x23 && rs === 0) return set('negu', [gpr(rd), gpr(rt)], rd);
          if (fn === 0x22 && rs === 0) return set('neg', [gpr(rd), gpr(rt)], rd);
          if (fn === 0x27 && rt === 0) return set('not', [gpr(rd), gpr(rs)], rd);
          return set(m, [gpr(rd), gpr(rs), gpr(rt)], rd);
      }
    }
    case 0x01: {
      const m = REGIMM[rt];
      if (!m) return i;
      if (rt >= 0x08 && rt <= 0x0e) return set(m, [gpr(rs), imm(simm, true)]);
      i.target = branchTo();
      i.likely = (rt & 2) !== 0;
      if (rt >= 0x10) {
        i.flow = 'call';
        if (rt === 0x11 && rs === 0) return set('bal', [{ t: 'target', v: i.target }], 31);
        return set(m, [gpr(rs), { t: 'target', v: i.target }], 31);
      }
      i.flow = 'branch';
      return set(m, [gpr(rs), { t: 'target', v: i.target }]);
    }
    case 0x02:
    case 0x03: {
      i.target = (((pc + 4) & 0xf0000000) | ((word & 0x3ffffff) << 2)) >>> 0;
      i.flow = opc === 3 ? 'call' : 'jump';
      return set(opc === 3 ? 'jal' : 'j', [{ t: 'target', v: i.target }], opc === 3 ? 31 : -1);
    }
    case 0x04: case 0x05: case 0x14: case 0x15: {
      i.target = branchTo();
      i.likely = opc >= 0x14;
      const l = i.likely ? 'l' : '';
      const eq = (opc & 1) === 0;
      if (eq && rs === 0 && rt === 0 && !i.likely) {
        i.flow = 'jump';
        return set('b', [{ t: 'target', v: i.target }]);
      }
      i.flow = 'branch';
      // spimdisasm spells only the non-likely forms with the beqz/bnez pseudo-instructions.
      if (rt === 0 && !i.likely) return set(eq ? 'beqz' : 'bnez', [gpr(rs), { t: 'target', v: i.target }]);
      return set((eq ? 'beq' : 'bne') + l, [gpr(rs), gpr(rt), { t: 'target', v: i.target }]);
    }
    case 0x06: case 0x07: case 0x16: case 0x17: {
      if (rt !== 0) return i;
      i.target = branchTo();
      i.likely = opc >= 0x16;
      i.flow = 'branch';
      return set(((opc & 1) === 0 ? 'blez' : 'bgtz') + (i.likely ? 'l' : ''), [gpr(rs), { t: 'target', v: i.target }]);
    }
    case 0x08: case 0x09: case 0x18: case 0x19: {
      const m = { 0x08: 'addi', 0x09: 'addiu', 0x18: 'daddi', 0x19: 'daddiu' }[opc]!;
      if (opc === 0x09 || opc === 0x19) i.pair = 'addiu';
      return set(m, [gpr(rt), gpr(rs), imm(simm, true)], rt);
    }
    case 0x0a: case 0x0b:
      return set(opc === 0x0a ? 'slti' : 'sltiu', [gpr(rt), gpr(rs), imm(simm, true)], rt);
    case 0x0c: case 0x0d: case 0x0e:
      if (opc === 0x0d) i.pair = 'ori';
      return set(['andi', 'ori', 'xori'][opc - 0x0c], [gpr(rt), gpr(rs), imm(uimm)], rt);
    case 0x0f:
      if (rs !== 0) return i;
      i.pair = 'lui';
      return set('lui', [gpr(rt), imm(uimm)], rt);
    case 0x10:
      return cop0(i, word, set);
    case 0x11:
      return cop1(i, word, pc, set);
    case 0x2f:
      return set('cache', [imm(rt), { t: 'mem', off: simm, base: rs }]);
  }
  if (LOADS[opc]) {
    i.pair = 'load';
    return set(LOADS[opc], [gpr(rt), { t: 'mem', off: simm, base: rs }], rt);
  }
  if (STORES[opc]) {
    i.pair = 'store';
    return set(STORES[opc], [gpr(rt), { t: 'mem', off: simm, base: rs }], opc === 0x38 || opc === 0x3c ? rt : -1);
  }
  if (FP_MEM[opc]) {
    i.pair = (opc & 8) === 0 ? 'load' : 'store';
    const cop2 = (opc & 3) === 2;
    return set(FP_MEM[opc], [cop2 ? { t: 'cop', s: `$${rt}` } : fpr(rt), { t: 'mem', off: simm, base: rs }]);
  }
  return i;
}

function cop0(i: Insn, word: number, set: (op: string, ops: Operand[], w?: number) => Insn): Insn {
  const rs = (word >>> 21) & 31;
  const rt = (word >>> 16) & 31;
  const rd = (word >>> 11) & 31;
  const c = { t: 'cop', s: `$${COP0_REGS[rd]}` } as Operand;
  switch (rs) {
    case 0: return set('mfc0', [gpr(rt), c], rt);
    case 1: return set('dmfc0', [gpr(rt), c], rt);
    case 4: return set('mtc0', [gpr(rt), c]);
    case 5: return set('dmtc0', [gpr(rt), c]);
  }
  if (rs === 16) {
    const m = { 1: 'tlbr', 2: 'tlbwi', 6: 'tlbwr', 8: 'tlbp', 24: 'eret' }[word & 63];
    if (m) {
      if (m === 'eret') i.flow = 'jr';
      return set(m, []);
    }
  }
  return i;
}

function cop1(i: Insn, word: number, pc: number, set: (op: string, ops: Operand[], w?: number) => Insn): Insn {
  const rs = (word >>> 21) & 31;
  const rt = (word >>> 16) & 31;
  const fs = (word >>> 11) & 31;
  const fd = (word >>> 6) & 31;
  const fn = word & 63;
  switch (rs) {
    case 0: return set('mfc1', [gpr(rt), fpr(fs)], rt);
    case 1: return set('dmfc1', [gpr(rt), fpr(fs)], rt);
    case 2: return set('cfc1', [gpr(rt), { t: 'cop', s: `$${fs}` }], rt);
    case 4: return set('mtc1', [gpr(rt), fpr(fs)]);
    case 5: return set('dmtc1', [gpr(rt), fpr(fs)]);
    case 6: return set('ctc1', [gpr(rt), { t: 'cop', s: `$${fs}` }]);
    case 8: {
      if (rt > 3) return i;
      i.target = (pc + 4 + (sx16(word & 0xffff) << 2)) >>> 0;
      i.flow = 'branch';
      i.likely = (rt & 2) !== 0;
      return set(['bc1f', 'bc1t', 'bc1fl', 'bc1tl'][rt], [{ t: 'target', v: i.target }]);
    }
  }
  const fmt = FP_FMT[rs];
  if (!fmt) return i;
  if (fn >= 0x30) return set(`c.${FP_COND[fn - 0x30]}.${fmt}`, [fpr(fs), fpr(rt)]);
  const e = FP_OPS[fn];
  if (!e) return i;
  const [m, form] = e;
  const ops = form === 'fd_fs_ft' ? [fpr(fd), fpr(fs), fpr(rt)] : form === 'fd_fs' ? [fpr(fd), fpr(fs)] : [fpr(fs), fpr(rt)];
  return set(`${m}.${fmt}`, ops);
}

// ---- formatting ----------------------------------------------------------------------------------

/** One piece of an operand string. `ref` is the address the text names (for links). */
export interface Tok {
  s: string;
  ref?: number;
}

export interface FormatCtx {
  /** Name for a branch/jump/call target, or undefined to print it as an address. */
  target?(addr: number): string | undefined;
  /** When this instruction is half of a resolved %hi/%lo pair: the full address it builds. */
  pairAddr?: number;
  /** Name for a paired address (with an optional +offset already applied). */
  sym?(addr: number): string | undefined;
}

export const hexs = (v: number): string => (v < 0 ? '-0x' + (-v).toString(16).toUpperCase() : '0x' + v.toString(16).toUpperCase());
export const hex32 = (v: number): string => (v >>> 0).toString(16).toUpperCase().padStart(8, '0');

/** Formats the operands of an instruction as tokens. */
export function formatOps(i: Insn, ctx: FormatCtx = {}, regs: string[] = GPR): Tok[] {
  const out: Tok[] = [];
  const pairName = ctx.pairAddr !== undefined ? (ctx.sym?.(ctx.pairAddr) ?? `0x${hex32(ctx.pairAddr)}`) : undefined;
  i.ops.forEach((o, k) => {
    if (k) out.push({ s: ', ' });
    switch (o.t) {
      case 'gpr':
        out.push({ s: `$${regs[o.r]}` });
        break;
      case 'fpr':
        out.push({ s: `$f${o.r}` });
        break;
      case 'cop':
        out.push({ s: o.s });
        break;
      case 'imm':
        if (pairName && (i.pair === 'lui' || i.pair === 'addiu')) {
          out.push({ s: `${i.pair === 'lui' ? '%hi' : '%lo'}(${pairName})`, ref: ctx.pairAddr });
        } else out.push({ s: o.dec ? String(o.v) : hexs(o.v) });
        break;
      case 'mem':
        if (pairName && (i.pair === 'load' || i.pair === 'store')) out.push({ s: `%lo(${pairName})`, ref: ctx.pairAddr }, { s: `($${regs[o.base]})` });
        else out.push({ s: `${hexs(o.off)}($${regs[o.base]})` });
        break;
      case 'target': {
        const n = ctx.target?.(o.v);
        out.push({ s: n ?? `0x${hex32(o.v)}`, ref: o.v });
        break;
      }
    }
  });
  return out;
}

/** Plain-text form, for tests and the .s exporter. */
export function formatInsn(i: Insn, ctx: FormatCtx = {}): string {
  const ops = formatOps(i, ctx).map((t) => t.s).join('');
  return ops ? `${i.op.padEnd(10)} ${ops}` : i.op;
}

/** Disassembles a buffer of words into text lines (no symbols). */
export function disassemble(b: Uint8Array, base: number, offset = 0, length = b.length - offset): string[] {
  const out: string[] = [];
  for (let o = offset; o + 4 <= offset + length; o += 4) {
    const w = ((b[o] << 24) | (b[o + 1] << 16) | (b[o + 2] << 8) | b[o + 3]) >>> 0;
    out.push(formatInsn(decode(w, base + o - offset)));
  }
  return out;
}
