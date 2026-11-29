// N64 RDP texel formats -> RGBA8. General N64 knowledge (libultra gbi.h G_IM_FMT_* / G_IM_SIZ_*); nothing
// here is Conker-specific except the choice, made by callers, of whether the data is stored TMEM-interleaved.
//
// TMEM interleave: the RDP reads odd texture rows with their 32-bit words swapped within each 64-bit word
// (64-bit words swapped within each 128-bit pair for 32-bit texels, whose red/green and blue/alpha halves
// live in the two TMEM banks). G_LOADBLOCK with dxt = 0 copies DRAM to TMEM unchanged, so data meant to be
// loaded that way must already be stored with the odd rows swapped. G_LOADBLOCK with a non-zero dxt and
// G_LOADTILE do the swap while loading, so their DRAM data is linear.

/** G_IM_FMT_* */
export const FMT = { RGBA: 0, YUV: 1, CI: 2, IA: 3, I: 4 } as const;
/** G_IM_SIZ_* */
export const SIZ = { b4: 0, b8: 1, b16: 2, b32: 3 } as const;

export const FMT_NAMES = ['RGBA', 'YUV', 'CI', 'IA', 'I'];
export const SIZ_BITS = [4, 8, 16, 32];

/** Palette (TLUT) type, G_TT_RGBA16 / G_TT_IA16 in the other mode. */
export type TlutType = 'rgba16' | 'ia16';

export interface TexelFormat {
  fmt: number;
  siz: number;
}

/** 'CI8', 'RGBA16', 'IA4', ... */
export const formatName = (fmt: number, siz: number): string => `${FMT_NAMES[fmt] ?? `fmt${fmt}`}${SIZ_BITS[siz] ?? '?'}`;

/** Parses 'CI8' / 'rgba16' back into fmt/siz. */
export function parseFormat(name: string): TexelFormat | undefined {
  const m = /^(RGBA|YUV|CI|IA|I)(4|8|16|32)$/i.exec(name.trim());
  if (!m) return undefined;
  return { fmt: FMT_NAMES.indexOf(m[1].toUpperCase()), siz: SIZ_BITS.indexOf(Number(m[2])) };
}

/** Whether the RDP can sample this combination at all. */
export function validFormat(fmt: number, siz: number): boolean {
  switch (fmt) {
    case FMT.RGBA:
      return siz === SIZ.b16 || siz === SIZ.b32;
    case FMT.YUV:
      return siz === SIZ.b16;
    case FMT.CI:
      return siz === SIZ.b4 || siz === SIZ.b8;
    case FMT.IA:
      return siz === SIZ.b4 || siz === SIZ.b8 || siz === SIZ.b16;
    case FMT.I:
      return siz === SIZ.b4 || siz === SIZ.b8;
  }
  return false;
}

/** Bytes of texel data for w x h texels. */
export const texelBytes = (siz: number, w: number, h: number): number => Math.ceil((w * h * SIZ_BITS[siz]) / 8);

/** Palette bytes that follow CI texels (16 or 256 RGBA16/IA16 entries). */
export const paletteBytes = (fmt: number, siz: number): number => (fmt !== FMT.CI ? 0 : siz === SIZ.b4 ? 0x20 : 0x200);

/** Bytes per row, rounded up to whole bytes (4-bit rows of odd width). */
export const rowBytes = (siz: number, w: number): number => Math.ceil((w * SIZ_BITS[siz]) / 8);

const c5 = (v: number) => (v << 3) | (v >> 2);

/** One RGBA16 (5551) colour into out[o..o+3]. */
function rgba16(out: Uint8Array, o: number, v: number) {
  out[o] = c5((v >> 11) & 31);
  out[o + 1] = c5((v >> 6) & 31);
  out[o + 2] = c5((v >> 1) & 31);
  out[o + 3] = v & 1 ? 255 : 0;
}

/** One IA16 colour (8-bit intensity, 8-bit alpha). */
function ia16(out: Uint8Array, o: number, v: number) {
  const i = v >> 8;
  out[o] = out[o + 1] = out[o + 2] = i;
  out[o + 3] = v & 0xff;
}

/** Decodes a palette of `count` big-endian 16-bit entries into RGBA8. */
export function decodePalette(src: Uint8Array, at: number, count: number, tlut: TlutType = 'rgba16'): Uint8Array {
  const out = new Uint8Array(count * 4);
  for (let i = 0; i < count; i++) {
    const o = at + i * 2;
    const v = o + 1 < src.length ? (src[o] << 8) | src[o + 1] : 0;
    if (tlut === 'ia16') ia16(out, i * 4, v);
    else rgba16(out, i * 4, v);
  }
  return out;
}

export interface DecodeOptions {
  /** Texel data is stored TMEM-interleaved (odd rows word-swapped); undo it. */
  interleaved?: boolean;
  /** Palette for CI formats, as RGBA8 (from decodePalette). */
  palette?: Uint8Array;
  /** When given, every source byte the decode reads is set to 1 here (for coverage). */
  touched?: Uint8Array;
}

/**
 * Byte address of the texel data for (row, byte-in-row) once the TMEM odd-row swap is undone. The swap unit is
 * 4 bytes (within 8) for 4/8/16-bit texels and 8 bytes (within 16) for 32-bit texels.
 */
const swapped = (rowStart: number, x: number, row: number, siz: number, interleaved: boolean): number =>
  rowStart + (interleaved && row & 1 ? x ^ (siz === SIZ.b32 ? 8 : 4) : x);

/**
 * Decodes w x h texels starting at src[at] into RGBA8 (w*h*4 bytes). Rows are `stride` bytes apart (default:
 * the packed row size). Bytes past the end of src read as 0. YUV16 is shown as greyscale luma.
 */
export function decodeTexels(
  src: Uint8Array,
  at: number,
  fmt: number,
  siz: number,
  w: number,
  h: number,
  opts: DecodeOptions = {},
  stride = rowBytes(siz, w),
): Uint8Array {
  const out = new Uint8Array(w * h * 4);
  const il = !!opts.interleaved;
  const pal = opts.palette;
  const touched = opts.touched;
  const rd = touched
    ? (o: number) => {
        if (o >= src.length) return 0;
        touched[o] = 1;
        return src[o];
      }
    : (o: number) => (o < src.length ? src[o] : 0);
  for (let y = 0; y < h; y++) {
    const rs = at + y * stride;
    for (let x = 0; x < w; x++) {
      const o = (y * w + x) * 4;
      switch (siz) {
        case SIZ.b4: {
          const byte = rd(swapped(rs, x >> 1, y, siz, il));
          const v = x & 1 ? byte & 15 : byte >> 4;
          if (fmt === FMT.CI) {
            if (pal) out.set(pal.subarray(v * 4, v * 4 + 4), o);
            else out[o] = out[o + 1] = out[o + 2] = v * 17, (out[o + 3] = 255);
          } else if (fmt === FMT.IA) {
            const i3 = v >> 1; // 3-bit intensity, widened by bit replication
            out[o] = out[o + 1] = out[o + 2] = (i3 << 5) | (i3 << 2) | (i3 >> 1);
            out[o + 3] = v & 1 ? 255 : 0;
          } else {
            out[o] = out[o + 1] = out[o + 2] = out[o + 3] = v * 17;
          }
          break;
        }
        case SIZ.b8: {
          const v = rd(swapped(rs, x, y, siz, il));
          if (fmt === FMT.CI) {
            if (pal) out.set(pal.subarray(v * 4, v * 4 + 4), o);
            else out[o] = out[o + 1] = out[o + 2] = v, (out[o + 3] = 255);
          } else if (fmt === FMT.IA) {
            out[o] = out[o + 1] = out[o + 2] = (v >> 4) * 17;
            out[o + 3] = (v & 15) * 17;
          } else {
            out[o] = out[o + 1] = out[o + 2] = out[o + 3] = v;
          }
          break;
        }
        case SIZ.b16: {
          const p = swapped(rs, x * 2, y, siz, il);
          const v = (rd(p) << 8) | rd(p + 1);
          if (fmt === FMT.IA) ia16(out, o, v);
          else if (fmt === FMT.YUV) {
            out[o] = out[o + 1] = out[o + 2] = v & 0xff; // UYVY: luma in the low byte of each texel
            out[o + 3] = 255;
          } else rgba16(out, o, v);
          break;
        }
        case SIZ.b32: {
          const p = swapped(rs, x * 4, y, siz, il);
          out[o] = rd(p);
          out[o + 1] = rd(p + 1);
          out[o + 2] = rd(p + 2);
          out[o + 3] = rd(p + 3);
          break;
        }
      }
    }
  }
  return out;
}

/**
 * The inverse of decodeTexels for the interleave only: returns a copy of w x h texels of size `siz` with the
 * odd rows word-swapped (what a dxt = 0 G_LOADBLOCK expects in DRAM). Used by tests to build synthetic data.
 */
export function interleave(src: Uint8Array, siz: number, w: number, h: number): Uint8Array {
  const out = src.slice();
  const rb = rowBytes(siz, w);
  const unit = siz === SIZ.b32 ? 8 : 4;
  for (let y = 1; y < h; y += 2)
    for (let x = 0; x < rb; x++) {
      const d = y * rb + (x ^ unit);
      if (d < (y + 1) * rb) out[d] = src[y * rb + x];
    }
  return out;
}
