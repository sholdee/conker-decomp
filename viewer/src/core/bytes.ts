// Big-endian byte helpers. Every N64 structure is big-endian; all decoders read through these.

export const u8 = (b: Uint8Array, o: number): number => b[o];
export const s8 = (b: Uint8Array, o: number): number => (b[o] << 24) >> 24;
export const u16 = (b: Uint8Array, o: number): number => (b[o] << 8) | b[o + 1];
export const s16 = (b: Uint8Array, o: number): number => ((b[o] << 24) >> 16) | b[o + 1];
export const u32 = (b: Uint8Array, o: number): number =>
  ((b[o] << 24) | (b[o + 1] << 16) | (b[o + 2] << 8) | b[o + 3]) >>> 0;
export const s32 = (b: Uint8Array, o: number): number =>
  (b[o] << 24) | (b[o + 1] << 16) | (b[o + 2] << 8) | b[o + 3];

const f32Scratch = new DataView(new ArrayBuffer(4));
export const f32 = (b: Uint8Array, o: number): number => {
  f32Scratch.setUint32(0, u32(b, o));
  return f32Scratch.getFloat32(0);
};

export const hex = (n: number, width = 0): string =>
  (n >>> 0).toString(16).toUpperCase().padStart(width, '0');

/** A half-open byte range [start, end). */
export interface Range {
  start: number;
  end: number;
}

/** Sorts and merges overlapping/adjacent ranges. */
export function mergeRanges(ranges: Range[]): Range[] {
  const sorted = ranges.filter((r) => r.end > r.start).sort((a, b) => a.start - b.start);
  const out: Range[] = [];
  for (const r of sorted) {
    const last = out[out.length - 1];
    if (last && r.start <= last.end) last.end = Math.max(last.end, r.end);
    else out.push({ start: r.start, end: r.end });
  }
  return out;
}

export const rangeBytes = (ranges: Range[]): number =>
  mergeRanges(ranges).reduce((n, r) => n + r.end - r.start, 0);

/** True when every byte of b[start, end) equals `fill`. */
export function isFill(b: Uint8Array, start: number, end: number, fill: number): boolean {
  for (let i = start; i < end; i++) if (b[i] !== fill) return false;
  return true;
}

/** Reads a NUL-terminated ASCII string. */
export function cstr(b: Uint8Array, o: number, max = 0x1000): string {
  let s = '';
  for (let i = o; i < b.length && i < o + max && b[i] !== 0; i++) s += String.fromCharCode(b[i]);
  return s;
}
