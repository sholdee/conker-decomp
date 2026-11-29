// Unit tests for the MIPS (VR4300) and RSP disassemblers. The words below are hand-encoded from the
// instruction-set encoding (they are not taken from a ROM).

import { readdirSync, readFileSync, statSync } from 'node:fs';
import { join } from 'node:path';
import { describe, expect, it } from 'vitest';
import { decode, formatInsn } from '../src/n64/mips.ts';
import { decode as decodeRsp, formatRsp, elementSuffix } from '../src/n64/rsp.ts';

const m = (w: number, pc = 0x80001000) => formatInsn(decode(w, pc)).replace(/\s+/g, ' ');
const r = (w: number, pc = 0x04001080) => formatRsp(decodeRsp(w, pc)).replace(/\s+/g, ' ');

describe('MIPS disassembler', () => {
  it('decodes ALU, memory and pseudo-instructions', () => {
    expect(m(0x00000000)).toBe('nop');
    expect(m(0x27bdffe8)).toBe('addiu $sp, $sp, -0x18');
    expect(m(0xafbf0014)).toBe('sw $ra, 0x14($sp)');
    expect(m(0x8fbf0014)).toBe('lw $ra, 0x14($sp)');
    expect(m(0x3c088003)).toBe('lui $t0, 0x8003');
    expect(m(0x00801025)).toBe('move $v0, $a0');
    expect(m(0x000f7080)).toBe('sll $t6, $t7, 2');
    expect(m(0x0085001a)).toBe('div $zero, $a0, $a1');
    expect(m(0x00a40019)).toBe('multu $a1, $a0');
    expect(m(0x00041023)).toBe('negu $v0, $a0');
    expect(m(0x35296690)).toBe('ori $t1, $t1, 0x6690');
    expect(m(0x2129fff8)).toBe('addi $t1, $t1, -0x8');
    expect(m(0xdfbf0018)).toBe('ld $ra, 0x18($sp)');
    expect(m(0xbd010000)).toBe('cache 0x1, 0x0($t0)');
    expect(m(0x0000000d)).toBe('break');
    expect(m(0x0007000d)).toBe('break 0x7');
  });

  it('decodes control flow with targets', () => {
    expect(m(0x03e00008)).toBe('jr $ra');
    expect(decode(0x03e00008, 0).flow).toBe('jr');
    const jal = decode(0x0c000400, 0x10001000);
    expect(jal.flow).toBe('call');
    expect(jal.target).toBe(0x10001000);
    expect(m(0x0c000400, 0x10001000)).toBe('jal 0x10001000');
    const b = decode(0x1000ffff, 0x80001000);
    expect(b.op).toBe('b');
    expect(b.target).toBe(0x80001000);
    expect(m(0x1520fffc, 0x1000101c)).toBe('bnez $t1, 0x10001010');
    expect(m(0x10850003, 0x80000000)).toBe('beq $a0, $a1, 0x80000010');
    expect(decode(0x50850003, 0).likely).toBe(true);
    expect(m(0x04110001, 0x80000000)).toBe('bal 0x80000008');
    expect(m(0x0320f809)).toBe('jalr $t9');
  });

  it('decodes COP0 and COP1', () => {
    expect(m(0x40886000)).toBe('mtc0 $t0, $Status');
    expect(m(0x42000018)).toBe('eret');
    expect(m(0x46062000)).toBe('add.s $f0, $f4, $f6');
    expect(m(0x460e603c)).toBe('c.lt.s $f12, $f14');
    expect(m(0x440e2000)).toBe('mfc1 $t6, $f4');
    expect(m(0xc7a40010)).toBe('lwc1 $f4, 0x10($sp)');
    expect(m(0x46000021)).toBe('cvt.d.s $f0, $f0');
    expect(m(0x45010003, 0x80000000)).toBe('bc1t 0x80000010');
  });

  it('formats paired address halves with a symbol', () => {
    const ctx = { pairAddr: 0x8002d4b0, sym: (a: number) => (a === 0x8002d4b0 ? 'gIdleThreadStack' : undefined) };
    expect(formatInsn(decode(0x3c088003, 0), ctx).replace(/\s+/g, ' ')).toBe('lui $t0, %hi(gIdleThreadStack)');
    expect(formatInsn(decode(0x2508d4b0, 0), ctx).replace(/\s+/g, ' ')).toBe('addiu $t0, $t0, %lo(gIdleThreadStack)');
    expect(formatInsn(decode(0x8d08d4b0, 0), ctx).replace(/\s+/g, ' ')).toBe('lw $t0, %lo(gIdleThreadStack)($t0)');
  });

  it('marks undefined encodings invalid', () => {
    expect(decode(0xec000000, 0).op).toBe('invalid');
    expect(decode(0x0000003d, 0).op).toBe('invalid');
  });
});

describe('RSP disassembler', () => {
  it('decodes vector computational ops with element suffixes', () => {
    expect(r(0x4b031047)).toBe('vmudh $v1, $v2, $v3[0]');
    expect(r(0x4a00002c)).toBe('vxor $v0, $v0, $v0');
    expect(r(0x4b220070)).toBe('vrcp $v1[0], $v2[1]');
    expect(elementSuffix(0)).toBe('');
    expect(elementSuffix(2)).toBe('[0q]');
    expect(elementSuffix(5)).toBe('[1h]');
    expect(elementSuffix(15)).toBe('[7]');
  });

  it('decodes vector loads/stores with scaled offsets', () => {
    expect(r(0xc9012001)).toBe('lqv $v1[0], 0x10($t0)');
    expect(r(0xe901207f)).toBe('sqv $v1[0], -0x10($t0)');
  });

  it('decodes COP0/COP2 moves and the scalar unit', () => {
    expect(r(0x40082000)).toBe('mfc0 $t0, SP_STATUS');
    expect(r(0x48880900)).toBe('mtc2 $t0, $v1[2]');
    expect(r(0x27bdffe8)).toBe('addiu $sp, $sp, -0x18');
    const j = decodeRsp(0x08000420, 0x04001000);
    expect(j.target).toBe(0x04001080);
    expect(decodeRsp(0x0c000440, 0x04001ffc).target).toBe(0x04001100);
  });

  it('rejects CPU-only opcodes', () => {
    expect(decodeRsp(0x0000001c, 0x04001000).op).toBe('invalid'); // dmult
    expect(decodeRsp(0xc7a40010, 0x04001000).op).toBe('invalid'); // lwc1
    expect(decodeRsp(0xdfbf0018, 0x04001000).op).toBe('invalid'); // ld
  });
});

describe('MIPS disassembler against the decomp', () => {
  // The decomp's hand-written .s files (conker/src/**/*.s) carry spimdisasm's text for every word:
  // `/* ROM VRAM WORD */  mnemonic operands`. Our text must agree (spimdisasm writes COP0 registers
  // as numbers and some moves as `or`; those differences are allowed).
  it('agrees with spimdisasm on every instruction of the hand-written asm', () => {
    const files: string[] = [];
    const walk = (d: string) => {
      for (const f of readdirSync(d)) {
        const p = join(d, f);
        if (statSync(p).isDirectory()) walk(p);
        else if (p.endsWith('.s')) files.push(p);
      }
    };
    walk(join(import.meta.dirname, '../../conker/src'));
    const norm = (s: string) => s.replace(/\s+/g, ' ').trim();
    let n = 0;
    const bad: string[] = [];
    for (const f of files) {
      for (const line of readFileSync(f, 'utf8').split('\n')) {
        const mm = /\/\* [0-9A-F]+ ([0-9A-F]{8}) ([0-9A-F]{8}) \*\/\s+(\S+)\s*(.*?)\s*(\/\*.*)?$/.exec(line);
        if (!mm || mm[3].startsWith('.')) continue;
        const word = parseInt(mm[2], 16);
        const i = decode(word, parseInt(mm[1], 16));
        let op = mm[3];
        if (op === 'or' && i.op === 'move') op = 'move';
        if (op === 'li') op = word >>> 26 === 0x0d ? 'ori' : 'addiu';
        n++;
        if (op !== i.op) {
          bad.push(`${mm[1]}: ${mm[3]} ${mm[4]} / ${formatInsn(i)}`);
          continue;
        }
        // Operands: only where spimdisasm wrote plain registers and numbers (no symbols or labels).
        const theirs = mm[4];
        if (!/^[$0-9a-zA-Z\-(), ]*$/.test(theirs) || /(^|, )[a-z_]/.test(theirs) || i.op.endsWith('c0') || i.op === 'move') continue;
        const ours = norm(formatInsn(i)).replace(/^\S+ ?/, '');
        const t = norm(theirs).replace(/^(\d+)$/, (_, d) => '0x' + Number(d).toString(16)).replace(/^0x0([0-9A-F]),/, '0x$1,');
        if (t !== ours && !(i.op === 'syscall' && t === '0x0')) bad.push(`${mm[1]}: ${mm[3]} ${theirs} / ${formatInsn(i)}`);
      }
    }
    expect(n).toBeGreaterThan(10000);
    expect(bad.slice(0, 10)).toEqual([]);
  });
});
