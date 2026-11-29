// Unit tests of the RSP interpreter (viewer/wasm/rsp/rsp.c, ported from ares): a handful of scalar,
// vector, load/store and DMA cases against hand-computed expectations. They need no ROM, only the built
// module (npm run build:wasm).

import { beforeAll, describe, expect, it } from 'vitest';
import { instantiateEngine, type EngineModule } from '../src/audio/engine.ts';
import { hasWasm, wasmBytes } from './wasm.ts';

// ---- a tiny assembler ----------------------------------------------------------------------------------
const BREAK = 0x0000000d;
const NOP = 0;
const I = (op: number, rs: number, rt: number, imm: number) => ((op << 26) | (rs << 21) | (rt << 16) | (imm & 0xffff)) >>> 0;
const R = (rs: number, rt: number, rd: number, sa: number, fn: number) => ((rs << 21) | (rt << 16) | (rd << 11) | (sa << 6) | fn) >>> 0;
const ADDIU = (rt: number, rs: number, imm: number) => I(0x09, rs, rt, imm);
const ORI = (rt: number, rs: number, imm: number) => I(0x0d, rs, rt, imm);
const LUI = (rt: number, imm: number) => I(0x0f, 0, rt, imm);
const BNE = (rs: number, rt: number, off: number) => I(0x05, rs, rt, off);
const JAL = (target: number) => ((0x03 << 26) | (target >>> 2)) >>> 0;
const JR = (rs: number) => R(rs, 0, 0, 0, 0x08);
const SLT = (rd: number, rs: number, rt: number) => R(rs, rt, rd, 0, 0x2a);
const SLTU = (rd: number, rs: number, rt: number) => R(rs, rt, rd, 0, 0x2b);
const SRA = (rd: number, rt: number, sa: number) => R(0, rt, rd, sa, 0x03);
const LW = (rt: number, rs: number, imm: number) => I(0x23, rs, rt, imm);
const LH = (rt: number, rs: number, imm: number) => I(0x21, rs, rt, imm);
const SW = (rt: number, rs: number, imm: number) => I(0x2b, rs, rt, imm);
const SB = (rt: number, rs: number, imm: number) => I(0x28, rs, rt, imm);
const MTC0 = (rt: number, rd: number) => ((0x10 << 26) | (4 << 21) | (rt << 16) | (rd << 11)) >>> 0;
const MFC0 = (rt: number, rd: number) => ((0x10 << 26) | (rt << 16) | (rd << 11)) >>> 0;
/** A vector computational instruction: fn vd, vs, vt[e]. */
const V = (fn: number, vd: number, vs: number, vt: number, e = 0) => ((0x12 << 26) | (1 << 25) | (e << 21) | (vt << 16) | (vs << 11) | (vd << 6) | fn) >>> 0;
const MFC2 = (rt: number, vs: number, e: number) => ((0x12 << 26) | (rt << 16) | (vs << 11) | (e << 7)) >>> 0;
const MTC2 = (rt: number, vs: number, e: number) => ((0x12 << 26) | (4 << 21) | (rt << 16) | (vs << 11) | (e << 7)) >>> 0;
const CFC2 = (rt: number, rd: number) => ((0x12 << 26) | (2 << 21) | (rt << 16) | (rd << 11)) >>> 0;
const CTC2 = (rt: number, rd: number) => ((0x12 << 26) | (6 << 21) | (rt << 16) | (rd << 11)) >>> 0;
/** LWC2 / SWC2: op vt[e], offset(base), where `offset` is in units of the access size. */
const LS = (major: number, op: number, vt: number, e: number, base: number, off: number) =>
  ((major << 26) | (base << 21) | (vt << 16) | (op << 11) | (e << 7) | (off & 0x7f)) >>> 0;
const LSV = (vt: number, e: number, base: number, off: number) => LS(0x32, 1, vt, e, base, off);
const LDV = (vt: number, e: number, base: number, off: number) => LS(0x32, 3, vt, e, base, off);
const LQV = (vt: number, e: number, base: number, off: number) => LS(0x32, 4, vt, e, base, off);
const LRV = (vt: number, e: number, base: number, off: number) => LS(0x32, 5, vt, e, base, off);
const LPV = (vt: number, e: number, base: number, off: number) => LS(0x32, 6, vt, e, base, off);
const SSV = (vt: number, e: number, base: number, off: number) => LS(0x3a, 1, vt, e, base, off);
const SDV = (vt: number, e: number, base: number, off: number) => LS(0x3a, 3, vt, e, base, off);
const SQV = (vt: number, e: number, base: number, off: number) => LS(0x3a, 4, vt, e, base, off);
const VMULF = 0x00, VMUDL = 0x04, VMUDM = 0x05, VMUDN = 0x06, VMUDH = 0x07, VMACF = 0x08, VMADN = 0x0e, VMADH = 0x0f;
const VADD = 0x10, VSUB = 0x11, VADDC = 0x14, VSAR = 0x1d, VLT = 0x20, VGE = 0x23, VCL = 0x24, VCH = 0x25, VMRG = 0x27;
const VAND = 0x28, VXOR = 0x2c, VRCP = 0x30, VRCPH = 0x32, VMOV = 0x33;

describe.skipIf(!hasWasm())('RSP interpreter', () => {
  let m: EngineModule;
  let base = 0;
  const off = (i: number) => base + m.x.rsp_offset(i);
  let gpr: Uint32Array;
  let vreg: Uint16Array;
  let acc: BigUint64Array;
  let dmem: Uint8Array;
  let imem: Uint8Array;
  const flags = (which: number) => [...m.mem.subarray(off(which), off(which) + 8)];

  beforeAll(async () => {
    m = await instantiateEngine(wasmBytes());
    base = m.x.rsp_state() >>> 0;
    const buf = m.x.memory.buffer;
    gpr = new Uint32Array(buf, off(0), 32);
    vreg = new Uint16Array(buf, off(1), 32 * 8);
    acc = new BigUint64Array(buf, off(2), 8);
    dmem = new Uint8Array(buf, off(8), 0x1000);
    imem = new Uint8Array(buf, off(8) + 0x1000, 0x1000);
  });

  /** Resets the RSP, loads `program` at IMEM 0 (a BREAK is appended) and runs it. Returns the instruction count. */
  function run(program: number[], setup?: () => void): number {
    m.x.rsp_reset();
    const code = [...program, BREAK, NOP];
    code.forEach((w, i) => new DataView(imem.buffer, imem.byteOffset).setUint32(i * 4, w));
    setup?.();
    m.x.rsp_setPc(0);
    const n = m.x.rsp_run(10_000);
    expect(m.x.rsp_status() & 3, 'halted and broken').toBe(3);
    return n;
  }
  const setV = (r: number, v: number[]) => v.forEach((x, i) => (vreg[r * 8 + i] = x & 0xffff));
  const getV = (r: number) => [...vreg.subarray(r * 8, r * 8 + 8)];
  const s16 = (v: number[]) => v.map((x) => (x << 16) >> 16);
  const accSlices = (n: number) => [Number((acc[n] >> 32n) & 0xffffn), Number((acc[n] >> 16n) & 0xffffn), Number(acc[n] & 0xffffn)];

  it('sees audiomgr.c\'s bank state as one struct (the aliasing of viewer/wasm/audio/audiomgr_unit.c)', () => {
    // No ROM needed, so this also runs in CI: a rename in audiomgr.c that slips past the build guards
    // would break the bank loader at run time, where CI has no ROM to notice.
    expect(m.x.ae_selfCheck()).toBe(0);
  });

  it('runs scalar arithmetic, sign extension and comparisons', () => {
    run([ADDIU(1, 0, -5), ORI(2, 0, 0xffff), LUI(3, 0x8000), SLT(4, 1, 2), SLTU(5, 1, 2), SRA(6, 3, 4), ADDIU(0, 0, 7)]);
    expect(gpr[1]).toBe(0xfffffffb);
    expect(gpr[2]).toBe(0x0000ffff);
    expect(gpr[3]).toBe(0x80000000);
    expect(gpr[4]).toBe(1); // -5 < 65535 signed
    expect(gpr[5]).toBe(0); // 0xFFFFFFFB > 0xFFFF unsigned
    expect(gpr[6]).toBe(0xf8000000);
    expect(gpr[0]).toBe(0); // $zero stays 0
  });

  it('executes the delay slot of a taken branch and links 12-bit return addresses', () => {
    // 0: addiu r1,r0,3  4: addiu r2,r2,1  8: addiu r1,r1,-1  c: bne r1,r0,-3 (to 4)  10: addiu r3,r3,1 (delay slot)
    const n = run([ADDIU(1, 0, 3), ADDIU(2, 2, 1), ADDIU(1, 1, -1), BNE(1, 0, -3), ADDIU(3, 3, 1)]);
    expect(gpr[2]).toBe(3);
    expect(gpr[3]).toBe(3); // the delay slot ran on every pass, taken or not
    expect(n).toBe(1 + 3 * 4 + 1);
    // 0: jal 0x10  4: addiu r4,r0,1 (delay)  8: break  ...  10: addiu r5,r0,2  14: jr ra  18: nop
    run([JAL(0x10), ADDIU(4, 0, 1), BREAK, NOP, ADDIU(5, 0, 2), JR(31), NOP]);
    expect(gpr[31]).toBe(8);
    expect([gpr[4], gpr[5]]).toEqual([1, 2]);
  });

  it('reads and writes DMEM big-endian and wraps addresses at 4 KB', () => {
    run([LUI(1, 0x1234), ORI(1, 1, 0x5678), SW(1, 0, 0x100), LH(2, 0, 0x102), LW(3, 0, 0x100), ADDIU(4, 0, 0xab), SB(4, 0, 0xfff), SW(1, 0, 0xffe), LW(5, 0, 0xffe)]);
    expect([...dmem.subarray(0x100, 0x104)]).toEqual([0x12, 0x34, 0x56, 0x78]);
    expect(gpr[2]).toBe(0x5678);
    expect(gpr[3]).toBe(0x12345678);
    // the word at 0xFFE wraps: bytes 0xFFE, 0xFFF, 0x000, 0x001
    expect([dmem[0xffe], dmem[0xfff], dmem[0], dmem[1]]).toEqual([0x12, 0x34, 0x56, 0x78]);
    expect(gpr[5]).toBe(0x12345678);
  });

  it('VADD saturates, takes the carry in and clears VCO; VADDC sets the carry', () => {
    run([CTC2(1, 0), V(VADD, 3, 1, 2)], () => {
      gpr[1] = 0x0001; // VCO: carry on element 0
      setV(1, [1, 0x7fff, 0x8000, 100, -100, 0, 0x7000, 0xffff]);
      setV(2, [10, 1, 0xffff, 200, -200, 0, 0x7000, 1]);
    });
    expect(s16(getV(3))).toEqual([12, 32767, -32768, 300, -300, 0, 32767, 0]);
    expect(accSlices(1)[2]).toBe(0x8000); // the accumulator keeps the wrapped sum
    expect(flags(3)).toEqual([0, 0, 0, 0, 0, 0, 0, 0]);
    run([V(VADDC, 3, 1, 2), CFC2(5, 0)], () => {
      setV(1, [0xffff, 1, 0x8000, 0, 0, 0, 0, 0]);
      setV(2, [1, 1, 0x8000, 0, 0, 0, 0, 0]);
    });
    expect(getV(3).slice(0, 3)).toEqual([0, 2, 0]);
    expect(gpr[5]).toBe(0b101); // carry out of elements 0 and 2
  });

  it('VSUB and the logical operations', () => {
    run([V(VSUB, 3, 1, 2), V(VAND, 4, 1, 2), V(VXOR, 5, 1, 2)], () => {
      setV(1, [5, 0x8000, 0x7fff, 0x00ff, 0, 0, 0, 0]);
      setV(2, [7, 1, 0xffff, 0x0f0f, 0, 0, 0, 0]);
    });
    expect(s16(getV(3)).slice(0, 3)).toEqual([-2, -32768, 32767]);
    expect(getV(4)[3]).toBe(0x000f);
    expect(getV(5)[3]).toBe(0x0ff0);
  });

  it('selects elements of vt: quarters, halves and whole', () => {
    const vt = [1, 2, 3, 4, 5, 6, 7, 8];
    const cases: [number, number[]][] = [
      [0, vt],
      [2, [1, 1, 3, 3, 5, 5, 7, 7]],
      [3, [2, 2, 4, 4, 6, 6, 8, 8]],
      [4, [1, 1, 1, 1, 5, 5, 5, 5]],
      [7, [4, 4, 4, 4, 8, 8, 8, 8]],
      [8, [1, 1, 1, 1, 1, 1, 1, 1]],
      [12, [5, 5, 5, 5, 5, 5, 5, 5]],
      [15, [8, 8, 8, 8, 8, 8, 8, 8]],
    ];
    for (const [e, want] of cases) {
      run([V(VADD, 3, 0, 2, e)], () => setV(2, vt)); // v0 is all zero after reset
      expect(getV(3), `e=${e}`).toEqual(want);
    }
  });

  it('VMULF rounds, doubles and saturates', () => {
    run([V(VMULF, 3, 1, 2)], () => {
      setV(1, [0x4000, 0x8000, 0x7fff, 2, -2, 0, 0, 0]);
      setV(2, [0x4000, 0x8000, 0x7fff, 3, 3, 0, 0, 0]);
    });
    // 0.5 * 0.5 = 0.25; -1 * -1 overflows to +0x7FFF; 0x7FFF^2*2+0x8000 >> 16 = 0x7FFE; 2*3*2+0x8000 >> 16 = 0; -12+0x8000 >> 16 = 0
    expect(getV(3).slice(0, 5)).toEqual([0x2000, 0x7fff, 0x7ffe, 0, 0]);
    expect(accSlices(0)).toEqual([0, 0x2000, 0x8000]);
    expect(accSlices(1)).toEqual([0, 0x8000, 0x8000]);
    expect(accSlices(4)).toEqual([0, 0, 0x7ff4]);
  });

  it('multiply-accumulates across the 48-bit accumulator', () => {
    // VMUDN: unsigned vs * signed vt -> acc; result is the low slice.
    // VMADH: adds signed vs * signed vt at the middle slice; result is the middle slice, clamped by the high one.
    run([V(VMUDN, 3, 1, 2), V(VMADH, 4, 5, 6), V(VSAR, 7, 0, 0, 8), V(VSAR, 8, 0, 0, 9), V(VSAR, 9, 0, 0, 10)], () => {
      setV(1, [0xffff, 0xffff, 0x8000, 0, 0, 0, 0, 0]);
      setV(2, [2, -1, 0x4000, 0, 0, 0, 0, 0]);
      setV(5, [3, 1, 0x7fff, 0, 0, 0, 0, 0]);
      setV(6, [4, 1, 0x7fff, 0, 0, 0, 0, 0]);
    });
    // element 0: 65535 * 2 = 0x1FFFE, then + 12 << 16 -> 0x000D_FFFE
    // element 1: 65535 * -1 = -65535 = 0xFFFF_FFFF_0001, then + 1 << 16 -> 0x0000_0000_0001
    // element 2: 32768 * 16384 = 0x2000_0000, then + 0x3FFF0001 << 16 -> high 0x3FFF, mid 0x2001: clamps to 0x7FFF
    expect(getV(3).slice(0, 3)).toEqual([0xfffe, 0x0001, 0x0000]);
    expect(getV(4).slice(0, 3)).toEqual([0x000d, 0x0000, 0x7fff]);
    expect([getV(7)[2], getV(8)[2], getV(9)[2]]).toEqual([0x3fff, 0x2001, 0x0000]);
    expect([getV(7)[0], getV(8)[0], getV(9)[0]]).toEqual([0, 0x000d, 0xfffe]);
  });

  it('VMUDL, VMUDM, VMUDH and VMACF, VMADN', () => {
    run([V(VMUDL, 3, 1, 2), V(VMUDM, 4, 1, 2), V(VMUDH, 5, 1, 2), V(VMACF, 6, 1, 2), V(VMADN, 7, 1, 2)], () => {
      setV(1, [0x8000, -2, 0x4000, 0, 0, 0, 0, 0]);
      setV(2, [0x8000, 0x8000, 0x0100, 0, 0, 0, 0, 0]);
    });
    // VMUDL: (u * u) >> 16:  0x8000*0x8000 >> 16 = 0x4000;  0xFFFE*0x8000 >> 16 = 0x7FFF;  0x4000*0x100 >> 16 = 0x40
    expect(getV(3).slice(0, 3)).toEqual([0x4000, 0x7fff, 0x0040]);
    // VMUDM: signed * unsigned, result = middle slice: -32768*32768 >> 16 = 0xC000;  -2*32768 >> 16 = 0xFFFF;  0x4000*0x100 >> 16 = 0x40
    expect(getV(4).slice(0, 3)).toEqual([0xc000, 0xffff, 0x0040]);
    // VMUDH: signed * signed << 16, result = clamped middle: +2^30 -> 0x7FFF;  -2*-32768 = 0x10000 -> 0x7FFF;  0x400000 -> 0x7FFF
    expect(getV(5).slice(0, 3)).toEqual([0x7fff, 0x7fff, 0x7fff]);
    // VMACF adds 2 * s * s to the VMUDH accumulator, which stays clamped; VMADN's result is the low slice, clamped unsigned
    expect(getV(6).slice(0, 3)).toEqual([0x7fff, 0x7fff, 0x7fff]);
    expect(getV(7).slice(0, 3)).toEqual([0xffff, 0xffff, 0xffff]);
  });

  it('compares and merges: VLT is a minimum, VGE a maximum, VMRG picks by VCC', () => {
    run([V(VLT, 3, 1, 2), CFC2(5, 1), V(VGE, 4, 1, 2), CFC2(6, 1), V(VMRG, 7, 8, 9)], () => {
      setV(1, [1, 5, -3, 100, 0, 0, 0, 0]);
      setV(2, [2, 5, -4, -100, 0, 0, 0, 0]);
      setV(8, [11, 12, 13, 14, 15, 16, 17, 18]);
      setV(9, [21, 22, 23, 24, 25, 26, 27, 28]);
    });
    expect(s16(getV(3)).slice(0, 4)).toEqual([1, 5, -4, -100]);
    expect(gpr[5] & 0xff).toBe(0b00000001); // vs < vt only for element 0
    expect(s16(getV(4)).slice(0, 4)).toEqual([2, 5, -3, 100]);
    expect(gpr[6] & 0xff).toBe(0b11111110); // vs >= vt everywhere but element 0
    expect(getV(7)).toEqual([21, 12, 13, 14, 15, 16, 17, 18]);
  });

  it('VCH then VCL clamp a 32-bit value to a signed 16-bit range', () => {
    // The standard clip idiom: VCH on the high words, VCL on the low words, with bound vt = 0x7FFF (high: 0).
    // Element 0: 0x0001_2345 clips to 0x7FFF. Element 1: 0x0000_1234 stays. Element 2: 0xFFFF_8000 stays.
    run([V(VCH, 3, 1, 5), V(VCL, 4, 2, 6)], () => {
      setV(1, [0x0001, 0x0000, 0xffff, 0, 0, 0, 0, 0]);
      setV(2, [0x2345, 0x1234, 0x8000, 0, 0, 0, 0, 0]);
      setV(5, [0, 0, 0, 0, 0, 0, 0, 0]);
      setV(6, [0x7fff, 0x7fff, 0x7fff, 0, 0, 0, 0, 0]);
    });
    expect(getV(3).slice(0, 3)).toEqual([0, 0, 0]);
    expect(getV(4).slice(0, 3)).toEqual([0x7fff, 0x1234, 0x8001]);
  });

  it('VRCP of 1 and of 0, and VRCPH returns the high half', () => {
    run([V(VRCP, 3, 0, 1, 0), V(VRCPH, 4, 0, 0, 0), V(VRCP, 5, 1, 1, 1), V(VMOV, 6, 2, 1, 2)], () => {
      setV(1, [1, 0, 0x1234, 0, 0, 0, 0, 0]);
    });
    // 1/1: table entry 0 is 0xFFFF, so the result is 0x7FFF_C000 >> 0
    expect(getV(3)[0]).toBe(0xc000);
    expect(getV(4)[0]).toBe(0x7fff);
    // 1/0 is 0x7FFF_FFFF
    expect(getV(5)[1]).toBe(0xffff);
    expect(getV(6)[2]).toBe(0x1234);
  });

  it('moves between scalar and vector registers', () => {
    run([MTC2(1, 3, 2), MFC2(2, 3, 2), MFC2(4, 3, 3), MTC2(5, 6, 15)], () => {
      gpr[1] = 0x1234abcd;
      gpr[5] = 0x000055aa;
    });
    expect(getV(3)[1]).toBe(0xabcd);
    expect(gpr[2]).toBe(0xffffabcd); // sign-extended
    expect(gpr[4]).toBe(0xffffcd00); // bytes 3 and 4: low byte of element 1, high byte of element 2
    expect(getV(6)[7]).toBe(0x0055); // element 15 writes one byte only
  });

  it('loads and stores vectors: LQV/LRV at unaligned addresses, LSV, LDV, LPV, SQV, SDV, SSV', () => {
    const bytes = Array.from({ length: 0x40 }, (_, i) => (i * 7 + 1) & 0xff);
    const put = () => dmem.set(bytes, 0x200);
    const w = (o: number) => (bytes[o] << 8) | bytes[o + 1];
    run([ADDIU(1, 0, 0x200), LQV(2, 0, 1, 0), ADDIU(3, 0, 0x214), LQV(4, 0, 3, 0), LRV(5, 0, 3, 0), LSV(6, 4, 1, 3), LDV(7, 8, 1, 1), LPV(8, 0, 1, 0)], put);
    expect(getV(2)).toEqual([0, 2, 4, 6, 8, 10, 12, 14].map(w));
    // LQV at 0x214 loads the 12 bytes up to the 16-byte boundary into elements 0-5
    expect(getV(4).slice(0, 6)).toEqual([0x14, 0x16, 0x18, 0x1a, 0x1c, 0x1e].map(w));
    expect(getV(4).slice(6)).toEqual([0, 0]);
    // LRV at 0x214 loads the 4 bytes below it (0x210-0x213) into the last two elements
    expect(getV(5)).toEqual([0, 0, 0, 0, 0, 0, w(0x10), w(0x12)]);
    expect(getV(6)[2]).toBe(w(6)); // LSV element 4 (bytes 4-5) from 0x200 + 3*2
    expect(getV(7).slice(4)).toEqual([8, 10, 12, 14].map(w)); // LDV bytes 8-15 from 0x200 + 1*8
    expect(getV(8)).toEqual(bytes.slice(0, 8).map((b) => b << 8)); // LPV: one byte per element, in the high byte

    run([ADDIU(1, 0, 0x300), SQV(2, 0, 1, 0), ADDIU(3, 0, 0x324), SQV(2, 0, 3, 0), SDV(2, 4, 1, 4), SSV(2, 14, 1, 0x30)], () =>
      setV(2, [0x0102, 0x0304, 0x0506, 0x0708, 0x090a, 0x0b0c, 0x0d0e, 0x0f10]),
    );
    const seq = Array.from({ length: 16 }, (_, i) => i + 1);
    expect([...dmem.subarray(0x300, 0x310)]).toEqual(seq);
    // SQV at 0x324 stores only up to the 16-byte boundary: 12 bytes. SDV then stores bytes 4-11 at 0x320,
    // over the first four of them.
    expect([...dmem.subarray(0x320, 0x328)]).toEqual([5, 6, 7, 8, 9, 10, 11, 12]);
    expect([...dmem.subarray(0x328, 0x334)]).toEqual([...seq.slice(4, 12), 0, 0, 0, 0]);
    expect([...dmem.subarray(0x360, 0x362)]).toEqual([15, 16]);
  });

  it('DMA copies between RDRAM and DMEM/IMEM, with row count and skip', () => {
    const scratch = m.x.ae_scratch() >>> 0; // a KSEG0 pointer: physical address = low 24 bits
    const src = Array.from({ length: 64 }, (_, i) => 0x80 + i);
    run(
      [
        // read 16 bytes to DMEM 0x400
        ORI(1, 0, 0x400), MTC0(1, 0), MTC0(2, 1), ORI(3, 0, 15), MTC0(3, 2),
        // write DMEM 0x400.. back to RDRAM + 0x100: 2 rows of 8 bytes, skipping 8 bytes after each row
        MTC0(1, 0), MTC0(4, 1), LUI(5, 0x0080), ORI(5, 5, 0x1007), MTC0(5, 3),
        MFC0(6, 4), MFC0(7, 6), MFC0(8, 1),
      ],
      () => {
        m.mem.set(src, scratch);
        m.mem.fill(0xee, scratch + 0x100, scratch + 0x120);
        gpr[2] = scratch & 0xffffff;
        gpr[4] = (scratch + 0x100) & 0xffffff;
      },
    );
    expect([...dmem.subarray(0x400, 0x410)]).toEqual(src.slice(0, 16));
    expect([...m.mem.subarray(scratch + 0x100, scratch + 0x120)]).toEqual([
      ...src.slice(0, 8), ...Array(8).fill(0xee), ...src.slice(8, 16), ...Array(8).fill(0xee),
    ]);
    expect(gpr[6] & 0xc).toBe(0); // SP_STATUS: no DMA busy or full
    expect(gpr[7]).toBe(0);
    expect(gpr[8]).toBe(((scratch + 0x100) & 0xffffff) + 24); // SP_DRAM_ADDR: two rows and the skip between them
  });

  it('BREAK halts with SP_STATUS halt and broke; the signal bits follow SP_STATUS writes', () => {
    run([ORI(1, 0, 0x4000 | 0x400), MTC0(1, 4)]); // set signal 2 (task done) and signal 0 (yield)
    expect(m.x.rsp_status()).toBe(0x3 | (1 << 7) | (1 << 9));
    m.x.rsp_ioWrite(4, 0x2000 | 0x200); // clear both
    expect(m.x.rsp_status()).toBe(0x3);
  });

  it('has the DP command registers a graphics microcode hands its RDP commands to (COP0 8-11)', () => {
    // DPC_START and DPC_END take 24-bit addresses of 64-bit words; the RDP is never busy, so
    // DPC_CURRENT is at DPC_END as soon as it is written. DPC_STATUS: bit 0 is XBUS_DMEM_DMA (set by
    // writing bit 1, cleared by bit 0), bit 7 "command buffer ready".
    run([
      ORI(1, 0, 0x1234), MTC0(1, 8), MFC0(2, 10), // start = current = 0x1230
      ORI(3, 0, 0x1255), MTC0(3, 9), MFC0(4, 9), MFC0(5, 10), // end = current = 0x1250
      MFC0(6, 11), ORI(7, 0, 2), MTC0(7, 11), MFC0(8, 11), ORI(7, 0, 1), MTC0(7, 11), MFC0(9, 11),
      MFC0(10, 8),
    ]);
    expect(gpr[2]).toBe(0x1230);
    expect(gpr[4]).toBe(0x1250);
    expect(gpr[5]).toBe(0x1250);
    expect(gpr[6]).toBe(0x80);
    expect(gpr[8]).toBe(0x81);
    expect(gpr[9]).toBe(0x80);
    expect(gpr[10]).toBe(0x1230);
  });
});
