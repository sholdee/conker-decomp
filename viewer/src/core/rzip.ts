// Rare's "rzip": a big-endian u32 unpacked size, then a raw DEFLATE stream (no zlib/gzip header).
// Game side: boot_decompress (init/Boot/Inflate/*.s), called from rom_loadInto/rom_loadAlloc
// (game/Rom/RomTable/romtable.c). Reference: tools/rareunzip.py.

import { inflateSync } from 'fflate';
import { u32 } from './bytes.ts';

/** The unpacked size stored in the rzip header (bit 31 is masked off, as rom_loadInto does). */
export const rzipSize = (src: Uint8Array, off = 0): number => u32(src, off) & 0x7fffffff;

/**
 * Inflates the rzip stream at src[off, off + inLen). Throws if the output size disagrees with the
 * header: the same check rom_loadInto makes before it traps (gDebugStatusCode 0x0C000036).
 */
export function unrzip(src: Uint8Array, off = 0, inLen = src.length - off): Uint8Array {
  const want = rzipSize(src, off);
  const out = new Uint8Array(want);
  const res = inflateSync(src.subarray(off + 4, off + inLen), { out });
  if (res.length !== want) throw new Error(`rzip: got ${res.length} bytes, header says ${want}`);
  return res;
}
