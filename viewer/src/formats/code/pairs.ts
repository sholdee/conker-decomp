// %hi/%lo pairs in MIPS code: `lui rX, %hi(sym)` followed by `addiu/load/store ..., %lo(sym)(rX)`.
// The high half stays live until rX is written again, with one exception: IDO's indexed form
//   lui   $at, %hi(sym)
//   addu  $at, $at, $tN        (or addu $at, $tN, $at)
//   lw    $x, %lo(sym)($at)
// adds an index to the high half and keeps using it as the base, so the pair is still sym (+ index).
// Tracking resets at function starts, and after an unconditional jump and its delay slot.

import { u32 } from '../../core/bytes.ts';
import { decode, type Insn } from '../../n64/mips.ts';

export interface PairVisitor {
  /** True when a new function starts at `pc` (clears the tracked high halves). */
  funcStart?: (pc: number) => boolean;
  /** Every decoded non-zero word. */
  insn?: (i: Insn, pc: number, off: number) => void;
  /** A resolved pair: offsets of the lui and of the low half, and the address they build. */
  pair: (luiOff: number, loOff: number, addr: number, pc: number) => void;
}

/** Scans MIPS code bytes [start, end) (VRAM of `start` = `vram`) for %hi/%lo pairs. */
export function scanPairs(b: Uint8Array, start: number, end: number, vram: number, v: PairVisitor): void {
  const hi = new Int32Array(32).fill(-1);
  const hiAt = new Int32Array(32);
  let resetAfter = -1;
  for (let o = start; o + 4 <= end; o += 4) {
    const pc = (vram + o - start) >>> 0;
    if (o === resetAfter || v.funcStart?.(pc)) hi.fill(-1);
    const w = u32(b, o);
    if (w === 0) continue;
    const i = decode(w, pc);
    v.insn?.(i, pc, o);
    if (i.flow === 'jump' || i.flow === 'jr') resetAfter = o + 8;
    if (i.pair === 'lui') {
      hi[i.rt] = (i.word & 0xffff) << 16;
      hiAt[i.rt] = o;
      continue;
    }
    if ((i.pair === 'addiu' || i.pair === 'load' || i.pair === 'store') && hi[i.rs] !== -1) {
      v.pair(hiAt[i.rs], o, (hi[i.rs] + i.simm) >>> 0, pc);
    }
    // addu rd, rd, rX / addu rd, rX, rd: an index added to the high half (see the header comment).
    if (i.op === 'addu' && i.rd !== 0 && hi[i.rd] !== -1 && (i.rs === i.rd) !== (i.rt === i.rd)) continue;
    if (i.writes > 0) hi[i.writes] = -1;
  }
}

/** Every address that a %hi/%lo pair in the code builds, with its count. */
export function pairTargets(b: Uint8Array, start: number, end: number, vram: number): Map<number, number> {
  const out = new Map<number, number>();
  scanPairs(b, start, end, vram, { pair: (_l, _o, a) => out.set(a, (out.get(a) ?? 0) + 1) });
  return out;
}
