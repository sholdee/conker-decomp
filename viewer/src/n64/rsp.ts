// An RSP (Reality Signal Processor) disassembler: the scalar unit (a MIPS I subset with 12-bit IMEM
// addresses) and the vector unit (COP2 computational ops, vector loads/stores, mfc2/mtc2/cfc2/ctc2).
// Written for Conker Explorer from the public RSP encoding (no code ported from another project).
// Syntax: `vmudh $v1, $v2, $v3[0]`, `lqv $v4[0], 0x10($t0)` (offsets already scaled by the access size),
// `mfc0 $t0, SP_STATUS`.

import { decode as decodeMips, type Insn, type Operand, type Tok, type FormatCtx, formatOps, GPR } from './mips.ts';

/** RSP COP0: the SP and DP (RDP command) registers, by number. */
export const RSP_COP0 = [
  'SP_MEM_ADDR', 'SP_DRAM_ADDR', 'SP_RD_LEN', 'SP_WR_LEN', 'SP_STATUS', 'SP_DMA_FULL', 'SP_DMA_BUSY', 'SP_SEMAPHORE',
  'DPC_START', 'DPC_END', 'DPC_CURRENT', 'DPC_STATUS', 'DPC_CLOCK', 'DPC_BUFBUSY', 'DPC_PIPEBUSY', 'DPC_TMEM',
];

/** IMEM is mapped at 0x04001000; DMEM at 0x04000000. */
export const IMEM = 0x04001000;
export const DMEM = 0x04000000;

const VU_OPS: Record<number, string> = {
  0x00: 'vmulf', 0x01: 'vmulu', 0x02: 'vrndp', 0x03: 'vmulq', 0x04: 'vmudl', 0x05: 'vmudm', 0x06: 'vmudn', 0x07: 'vmudh',
  0x08: 'vmacf', 0x09: 'vmacu', 0x0a: 'vrndn', 0x0b: 'vmacq', 0x0c: 'vmadl', 0x0d: 'vmadm', 0x0e: 'vmadn', 0x0f: 'vmadh',
  0x10: 'vadd', 0x11: 'vsub', 0x13: 'vabs', 0x14: 'vaddc', 0x15: 'vsubc', 0x1d: 'vsar',
  0x20: 'vlt', 0x21: 'veq', 0x22: 'vne', 0x23: 'vge', 0x24: 'vcl', 0x25: 'vch', 0x26: 'vcr', 0x27: 'vmrg',
  0x28: 'vand', 0x29: 'vnand', 0x2a: 'vor', 0x2b: 'vnor', 0x2c: 'vxor', 0x2d: 'vnxor',
  0x30: 'vrcp', 0x31: 'vrcpl', 0x32: 'vrcph', 0x33: 'vmov', 0x34: 'vrsq', 0x35: 'vrsql', 0x36: 'vrsqh', 0x37: 'vnop',
  0x3f: 'vnull',
};
/** The single-lane ops take `$vd[de], $vt[e]` (de, the destination lane, sits in the vs field). */
const VU_LANE = new Set([0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36]);

const VLOAD = ['lbv', 'lsv', 'llv', 'ldv', 'lqv', 'lrv', 'lpv', 'luv', 'lhv', 'lfv', 'lwv', 'ltv'];
const VSTORE = ['sbv', 'ssv', 'slv', 'sdv', 'sqv', 'srv', 'spv', 'suv', 'shv', 'sfv', 'swv', 'stv'];
/** Offset scale of each vector load/store type (bytes per offset unit). */
const VSCALE = [1, 2, 4, 8, 16, 16, 8, 8, 16, 16, 16, 16];

const VCTRL = ['$vco', '$vcc', '$vce'];

/** Element (broadcast) suffix of a vector operand: e = 0..15. */
export function elementSuffix(e: number): string {
  if (e <= 1) return '';
  if (e <= 3) return `[${e - 2}q]`;
  if (e <= 7) return `[${e - 4}h]`;
  return `[${e - 8}]`;
}

/** Scalar opcodes the RSP has (everything else in the MIPS table is invalid on the RSP). */
const SCALAR_SPECIAL = new Set([0x00, 0x02, 0x03, 0x04, 0x06, 0x07, 0x08, 0x09, 0x0d, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2a, 0x2b]);
const SCALAR_PRIMARY = new Set([0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x20, 0x21, 0x23, 0x24, 0x25, 0x28, 0x29, 0x2b]);

const vreg = (r: number, e = 0): Operand => ({ t: 'cop', s: `$v${r}${elementSuffix(e)}` });

/** Decodes one RSP instruction at IMEM address `pc` (0x04001000-based). */
export function decode(word: number, pc: number): Insn {
  word >>>= 0;
  const opc = word >>> 26;
  const rs = (word >>> 21) & 31;
  const rt = (word >>> 16) & 31;
  const rd = (word >>> 11) & 31;
  const invalid = (): Insn => ({ word, op: 'invalid', ops: [], flow: 'none', rs, rt, rd, simm: 0, writes: -1 });
  const base: Insn = { word, op: 'invalid', ops: [], flow: 'none', rs, rt, rd, simm: (word << 16) >> 16, writes: -1 };

  if (word === 0) return { ...base, op: 'nop' };
  if (opc === 0x10) {
    // COP0: the SP/DP registers.
    const c: Operand = { t: 'cop', s: RSP_COP0[rd & 15] };
    if (rs === 0) return { ...base, op: 'mfc0', ops: [{ t: 'gpr', r: rt }, c], writes: rt };
    if (rs === 4) return { ...base, op: 'mtc0', ops: [{ t: 'gpr', r: rt }, c] };
    return invalid();
  }
  if (opc === 0x12) {
    if (word & (1 << 25)) {
      // Vector computational op: e (21..24), vt (16..20), vs (11..15), vd (6..10), funct (0..5).
      const fn = word & 63;
      const e = (word >>> 21) & 15;
      const vt = (word >>> 16) & 31;
      const vs = (word >>> 11) & 31;
      const vd = (word >>> 6) & 31;
      const m = VU_OPS[fn];
      if (!m) return invalid();
      if (fn === 0x37 || fn === 0x3f) return { ...base, op: m };
      if (VU_LANE.has(fn)) return { ...base, op: m, ops: [{ t: 'cop', s: `$v${vd}[${vs & 7}]` }, vreg(vt, e)] };
      return { ...base, op: m, ops: [vreg(vd), vreg(vs), vreg(vt, e)] };
    }
    // Moves: mfc2/mtc2 rt, $vd[e] (e = byte lane, bits 7..10); cfc2/ctc2 rt, $vco/$vcc/$vce.
    const e = (word >>> 7) & 15;
    switch (rs) {
      case 0: return { ...base, op: 'mfc2', ops: [{ t: 'gpr', r: rt }, { t: 'cop', s: `$v${rd}[${e}]` }], writes: rt };
      case 4: return { ...base, op: 'mtc2', ops: [{ t: 'gpr', r: rt }, { t: 'cop', s: `$v${rd}[${e}]` }] };
      case 2: return { ...base, op: 'cfc2', ops: [{ t: 'gpr', r: rt }, { t: 'cop', s: VCTRL[rd & 3] ?? `$${rd}` }], writes: rt };
      case 6: return { ...base, op: 'ctc2', ops: [{ t: 'gpr', r: rt }, { t: 'cop', s: VCTRL[rd & 3] ?? `$${rd}` }] };
    }
    return invalid();
  }
  if (opc === 0x32 || opc === 0x3a) {
    // LWC2/SWC2: base (21..25), vt (16..20), type (11..15), element (7..10), signed 7-bit offset (0..6).
    const type = (word >>> 11) & 31;
    const names = opc === 0x32 ? VLOAD : VSTORE;
    if (type >= names.length) return invalid();
    const el = (word >>> 7) & 15;
    const off = ((word & 0x7f) << 25) >> 25;
    return {
      ...base,
      op: names[type],
      ops: [{ t: 'cop', s: `$v${rt}[${el}]` }, { t: 'mem', off: off * VSCALE[type], base: rs }],
    };
  }
  if (opc === 0 ? !SCALAR_SPECIAL.has(word & 63) : opc === 1 ? ![0, 1, 0x10, 0x11].includes(rt) : !SCALAR_PRIMARY.has(opc)) return invalid();
  const i = decodeMips(word, pc);
  if (i.target !== undefined) {
    // The scalar PC is 12 bits: targets wrap inside IMEM.
    const t = (IMEM | (i.target & 0xfff)) >>> 0;
    i.target = t;
    for (const o of i.ops) if (o.t === 'target') o.v = t;
  }
  return i;
}

export function formatRspOps(i: Insn, ctx: FormatCtx = {}): Tok[] {
  return formatOps(i, ctx, GPR);
}

/** Plain-text form. */
export function formatRsp(i: Insn, ctx: FormatCtx = {}): string {
  const ops = formatRspOps(i, ctx).map((t) => t.s).join('');
  return ops ? `${i.op.padEnd(8)} ${ops}` : i.op;
}
