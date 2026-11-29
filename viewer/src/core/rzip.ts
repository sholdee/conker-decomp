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

/**
 * Detects a second rzip layer inside unpacked bytes: a u32 size, then a raw DEFLATE stream that inflates
 * to exactly that size. Returns the inner bytes and where the stream ends (the shortest prefix that
 * inflates in full; any bytes after it are the outer file's alignment fill), or undefined.
 */
export function nestedRzip(b: Uint8Array, maxSize = 0x100000): { inner: Uint8Array; streamEnd: number } | undefined {
  if (b.length < 6) return undefined;
  const want = u32(b, 0);
  if (want === 0 || want > maxSize) return undefined;
  const inflates = (end: number) => {
    try {
      // One spare byte: a stream that inflates to more than the header says fails the length check.
      return inflateSync(b.subarray(4, end), { out: new Uint8Array(want + 1) }).length === want;
    } catch {
      return false;
    }
  };
  if (!inflates(b.length)) return undefined;
  let lo = 5;
  let hi = b.length;
  while (lo < hi) {
    const mid = (lo + hi) >> 1;
    if (inflates(mid)) hi = mid;
    else lo = mid + 1;
  }
  return { inner: inflateSync(b.subarray(4, lo), { out: new Uint8Array(want + 1) }).slice(0, want), streamEnd: lo };
}
