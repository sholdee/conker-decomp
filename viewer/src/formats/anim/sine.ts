// The game's quarter sine table, read from the game code: gQuarterSineTableStart (0.0f, the last word of
// src/game/Math/MtxRotScaleF/mtxrotscalef.s) and gQuarterSineTable (src/game/Math/TriBoxFace/triboxface.s), 513 f32
// in all. The bone evaluator (bonemtxeval.s, bonematrices.s) indexes it from gQuarterSineTableStart.
// Found by signature (its first words), so it works for every version; cached per Explorer.

import { u32 } from '../../core/bytes.ts';
import type { Explorer } from '../../core/explorer.ts';

const SIG = [0x00000000, 0x3b491080, 0x3bc91080, 0x3c16cc60, 0x3c491080];
const cache = new WeakMap<Explorer, Float32Array | null>();

export function findSineTable(code: Uint8Array): Float32Array | null {
  const dv = new DataView(code.buffer, code.byteOffset, code.byteLength);
  outer: for (let o = 0; o + 513 * 4 <= code.length; o += 4) {
    for (let k = 0; k < SIG.length; k++) if (u32(code, o + k * 4) !== SIG[k]) continue outer;
    const t = new Float32Array(513);
    for (let i = 0; i <= 512; i++) t[i] = dv.getFloat32(o + i * 4);
    if (t[512] !== 1) continue;
    return t;
  }
  return null;
}

/** The ROM's table, or null when the game code has none (the evaluator then uses QUARTER_SINE). */
export function sineTable(ex: Explorer): Float32Array | null {
  if (!cache.has(ex)) cache.set(ex, ex.game.code ? findSineTable(ex.game.code) : null);
  return cache.get(ex)!;
}
