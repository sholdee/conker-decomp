// The proportional text font and the icons that text_drawString draws inline. Pure helpers shared by the
// font decoder, the text decoders and the UI text renderer.

import { u16, u32 } from '../../core/bytes.ts';
import { findBytes } from '../../core/dataassets.ts';
import type { Explorer } from '../../core/explorer.ts';
import type { GameCode } from '../../core/gamecode.ts';
import type { VersionInfo } from '../../core/versions.ts';
import { textCodes } from '../text/codes.ts';

export interface Glyph {
  /** Glyph number = index in gFontCharset. */
  index: number;
  /** The charset byte that selects it (Latin-1). */
  byte: number;
  /** False when an earlier charset entry has the same byte (text_findGlyph returns the first). */
  reachable: boolean;
  /** FontGlyph: width and height in texels (the record stores w - 1 and h - 1). */
  w: number;
  h: number;
  /** FontGlyph.x: advance before the glyph; FontGlyph.y: drop below the line top. */
  x: number;
  y: number;
  /** Pen advance after the glyph: x + w - 1 (text_drawString). */
  advance: number;
  /** w * h intensities (0x00..0xF0), row-major, without the TMEM border rows and swizzle. */
  bitmap: Uint8Array;
  /** Record offset and size in the font region. */
  offset: number;
  size: number;
  /** Texels of runs past the row end (written into the row padding, not drawn). */
  overrun: number;
  /** Run bytes read past the record's own size (from the next record or the fill). */
  borrowed: number;
}

/**
 * src: src/game/Text/FontLoad/fontload.c:text_unpackGlyph. A record: u8 w-1, u8 h-1, u8 x, u8 y, u32 record
 * size, then one run byte per run (low nibble = length - 1, high nibble = intensity), row by row. Column 0
 * of every row is blank and has no run byte. The game writes rows of (w + 7) & ~7 texels with a blank row
 * above and below and swaps the 4-byte halves of odd rows (TMEM layout); this returns plain rows.
 */
export function unpackGlyph(
  rec: Uint8Array,
  at: number,
): Omit<Glyph, 'index' | 'byte' | 'reachable'> & { used: number; pastShade: number } {
  const w = rec[at] + 1;
  const h = rec[at + 1] + 1;
  const x = rec[at + 2];
  const y = rec[at + 3];
  const size = u32(rec, at + 4);
  const bitmap = new Uint8Array(w * h);
  let off = 8;
  let overrun = 0;
  let pastShade = 0;
  for (let row = 0; row < h; row++) {
    for (let col = 0; col < w; col++) {
      if (col === 0) continue; // blank first column
      // The run bytes of a record do not always reach its last row: the loop then reads on into the next
      // record (whose first bytes, w - 1 and h - 1, are runs of intensity 0) or the zero fill after the last.
      const byte = at + off < rec.length ? rec[at + off] : 0;
      const run = (byte & 0xf) + 1;
      const shade = byte & 0xf0;
      if (off >= size) pastShade = Math.max(pastShade, shade);
      off++;
      for (let i = 0; i < run; i++) {
        if (col + i < w) bitmap[row * w + col + i] = shade;
        else overrun++;
      }
      col += run - 1;
    }
  }
  return { w, h, x, y, advance: x + w - 1, bitmap, offset: at, size, overrun, borrowed: Math.max(0, off - size), used: off, pastShade };
}

/** The font's charset, read from the game's .data (gFontCharset), or undefined if not found. */
export function findFontCharset(data: Uint8Array | undefined): number[] | undefined {
  if (!data) return undefined;
  // src: src/game/Text/FontDraw/fontdraw.c:gFontCharset starts with the digits and the capitals.
  const at = findBytes(data, Uint8Array.from('0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ', (c) => c.charCodeAt(0)));
  if (at < 0) return undefined;
  const out: number[] = [];
  for (let i = at; i < data.length && data[i] !== 0 && out.length < 256; i++) out.push(data[i]);
  return out;
}

/** src: src/game/Text/FontDraw/fontdraw.c:gFontCharset (the US build), used when .data has no copy. */
export const US_FONT_CHARSET: number[] = Array.from(
  '0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ&\\^:,$"=!.>#{([<-%+?})];/~\'' +
    '\xC4\xE4\xD6\xF6\xDC\xFC\xDF\xC0\xE0\xC2\xE2\xC7\xE7\xC9\xE9\xC8\xEB\xCA\xEA\xCB\xEA\xCE\xEE\xCF\xEF\xD4\xF4\xDB\xF4\xD9\xFA@',
  (c) => c.charCodeAt(0),
);

const charsetCache = new WeakMap<Explorer, number[]>();
export function fontCharset(ex: Explorer): number[] {
  let c = charsetCache.get(ex);
  if (!c) {
    c = findFontCharset(ex.game.data) ?? US_FONT_CHARSET;
    charsetCache.set(ex, c);
  }
  return c;
}

// ---- icons ---------------------------------------------------------------------------------------

export interface IconLayout {
  w: number;
  h: number;
  yOffset: number;
  noCombine: boolean;
  scale: number;
}

/** src: src/game/Text/FontDraw/fontdraw.c:text_getIconSize. */
export function iconLayout(code: number): IconLayout {
  if (code < 0xa8 || code >= 0x100) return { w: 0, h: 0, yOffset: 0, noCombine: false, scale: 1 };
  switch (code) {
    case 0xa8:
    case 0xa9:
      return { w: 0x20, h: 0x12, yOffset: 3.1, noCombine: true, scale: 1 };
    case 0xaa:
    case 0xab:
    case 0xac:
    case 0xad:
      return { w: 0x20, h: 0x1b, yOffset: 2, noCombine: true, scale: 0.603 };
    case 0xae:
      return { w: 0x10, h: 0x11, yOffset: -1.6, noCombine: true, scale: 1 };
    case 0xaf:
    case 0xb0:
      return { w: 0x2e, h: 0x10, yOffset: 2, noCombine: true, scale: 1 };
    case 0xb6:
    case 0xb7:
    case 0xb8:
    case 0xb9:
      return { w: 0x10, h: 0xc, yOffset: 2, noCombine: false, scale: 1 };
    case 0xba:
      return { w: 0x37, h: 0xc, yOffset: 0.2, noCombine: false, scale: 1 };
    case 0xb1:
      return { w: 0x26, h: 0x18, yOffset: 2, noCombine: true, scale: 0.726 };
    default:
      return { w: 0xc, h: 0x10, yOffset: 2, noCombine: false, scale: 1 };
  }
}

/**
 * The icon TextureDescs in .data order (src: src/game/Texture/TextureTables/texturetables.c, D_800915D8 ..
 * D_80091764): each is a static array of `ids` texture ids followed by its TextureDesc {addr = the array,
 * frameCount, pad, width, height, fmt, siz}. `code` is the text_drawString case that draws it, and `anim`
 * how it picks the frame from gTextAnimClock.
 */
const ICON_DESCS: { code: number; ids: number; frames: number; w: number; h: number; fmt: number; siz: number; anim?: { shift: number; mod: number } }[] = [
  { code: 0xa8, ids: 1, frames: 0, w: 32, h: 32, fmt: 0, siz: 3 },
  { code: 0xa9, ids: 1, frames: 0, w: 32, h: 32, fmt: 0, siz: 3 },
  { code: 0xae, ids: 1, frames: 0, w: 16, h: 32, fmt: 0, siz: 2 },
  { code: 0xaf, ids: 1, frames: 0, w: 32, h: 16, fmt: 0, siz: 2 },
  { code: 0xb0, ids: 1, frames: 0, w: 32, h: 16, fmt: 0, siz: 2 },
  { code: 0xaa, ids: 1, frames: 0, w: 32, h: 32, fmt: 0, siz: 2 },
  { code: 0xab, ids: 1, frames: 0, w: 32, h: 32, fmt: 0, siz: 2 },
  { code: 0xac, ids: 1, frames: 0, w: 32, h: 32, fmt: 0, siz: 2 },
  { code: 0xad, ids: 1, frames: 0, w: 32, h: 32, fmt: 0, siz: 2 },
  { code: 0xb1, ids: 10, frames: 10, w: 32, h: 32, fmt: 0, siz: 3, anim: { shift: 8, mod: 10 } },
  { code: 0xb2, ids: 4, frames: 3, w: 16, h: 16, fmt: 0, siz: 2, anim: { shift: 8, mod: 4 } },
  { code: 0xb4, ids: 4, frames: 3, w: 16, h: 16, fmt: 0, siz: 2, anim: { shift: 8, mod: 4 } },
  { code: 0xb3, ids: 4, frames: 3, w: 16, h: 16, fmt: 0, siz: 2, anim: { shift: 8, mod: 4 } },
  { code: 0xb5, ids: 4, frames: 3, w: 16, h: 16, fmt: 0, siz: 2, anim: { shift: 8, mod: 4 } },
  { code: 0xb6, ids: 1, frames: 1, w: 16, h: 16, fmt: 0, siz: 2 },
  { code: 0xb7, ids: 1, frames: 1, w: 16, h: 16, fmt: 0, siz: 2 },
  { code: 0xb8, ids: 1, frames: 1, w: 16, h: 16, fmt: 0, siz: 2 },
  { code: 0xb9, ids: 1, frames: 1, w: 16, h: 16, fmt: 0, siz: 2 },
  { code: 0xba, ids: 1, frames: 1, w: 32, h: 16, fmt: 0, siz: 2 },
  { code: 0xbb, ids: 2, frames: 2, w: 16, h: 16, fmt: 0, siz: 2, anim: { shift: 10, mod: 2 } },
];

export interface IconDesc {
  code: number;
  /** Texture pool ids, one per frame. */
  tex: number[];
  w: number;
  h: number;
  fmt: number;
  siz: number;
  /** Frame = (gTextAnimClock >> shift) % mod; absent = frame 0. */
  anim?: { shift: number; mod: number };
  /** Offset of the TextureDesc in .data. */
  at: number;
}

/**
 * Parses the icon chain starting at the first id array `p`. Returns the descs that match, in order, or
 * undefined when fewer than `min` do.
 */
function parseIconChain(d: Uint8Array, p: number, base?: number, min = ICON_DESCS.length): IconDesc[] | undefined {
  const out: IconDesc[] = [];
  for (const e of ICON_DESCS) {
    const desc = p + e.ids * 4;
    if (desc + 12 > d.length) break;
    const addr = u32(d, desc);
    if (base === undefined) base = addr - p;
    if (addr !== base + p) break;
    if (d[desc + 4] !== e.frames || u16(d, desc + 6) !== e.w || u16(d, desc + 8) !== e.h || d[desc + 10] !== e.fmt || d[desc + 11] !== e.siz) break;
    const tex = [];
    for (let i = 0; i < e.ids; i++) tex.push(u32(d, p + i * 4));
    out.push({ code: e.code, tex, w: e.w, h: e.h, fmt: e.fmt, siz: e.siz, anim: e.anim, at: desc });
    p = desc + 12;
  }
  return out.length >= min ? out : undefined;
}

/**
 * Finds the icon TextureDescs in .data: at D_800915DC when the version has the symbol, otherwise by
 * searching for the chain (array addresses, sizes and formats must all match). `count` is how many of
 * them the version's text_drawString has (ECTS: the first 0x12, see text/codes.ts).
 */
export function locateTextIcons(g: GameCode, v: VersionInfo, count = ICON_DESCS.length): IconDesc[] | undefined {
  const d = g.data;
  if (!d) return undefined;
  const known = v.symbols.D_800915DC;
  if (known !== undefined && g.dataVram !== undefined) return parseIconChain(d, known - g.dataVram - 4, g.dataVram, count)?.slice(0, count);
  for (let p = 0; p + 16 <= d.length; p += 4) {
    // Quick filter on the first TextureDesc's constant fields: 00 00 0020 0020 00 03.
    if (u32(d, p + 8) !== 0x20 || u32(d, p + 12) !== 0x00200003) continue;
    const r = parseIconChain(d, p, undefined, count);
    if (r) return r.slice(0, count);
  }
  return undefined;
}

/**
 * Decodes N64 RGBA16 (5551) or RGBA32 texels to RGBA8. The pool stores these textures in TMEM order: on
 * odd rows each pair of texels is swapped with the next pair (texel x is stored at x ^ 2), the layout a
 * gDPLoadBlock with dxt 0 leaves in TMEM and the sampler undoes. text_unpackGlyph writes its glyphs the
 * same way (x ^ 4 for 8-bit texels). ROM evidence: without the swap the icons' odd rows are offset.
 */
export function decodeRgba(b: Uint8Array, w: number, h: number, siz: number): Uint8Array {
  const out = new Uint8Array(w * h * 4);
  for (let y = 0; y < h; y++)
    for (let x = 0; x < w; x++) {
      const i = y * w + x;
      const src = y * w + (y & 1 ? x ^ 2 : x);
      if (siz === 3) {
        out.set(b.subarray(src * 4, src * 4 + 4), i * 4);
        continue;
      }
      const p = u16(b, src * 2);
      const r = (p >> 11) & 31;
      const gg = (p >> 6) & 31;
      const bb = (p >> 1) & 31;
      out[i * 4] = (r << 3) | (r >> 2);
      out[i * 4 + 1] = (gg << 3) | (gg >> 2);
      out[i * 4 + 2] = (bb << 3) | (bb >> 2);
      out[i * 4 + 3] = p & 1 ? 0xff : 0;
    }
  return out;
}

export interface TextIcon extends IconDesc {
  layout: IconLayout;
  /** RGBA8 frames (w * h * 4), one per texture id; empty when a texture was not found. */
  frames: Uint8Array[];
}

export function loadTextIcons(ex: Explorer, warnings: string[]): TextIcon[] {
  let descs: IconDesc[] | undefined;
  try {
    const codes = textCodes(ex.version.id);
    descs = locateTextIcons(ex.game, ex.version, codes.icons[1] - codes.icons[0] + 1);
  } catch (e) {
    warnings.push(`text icons: ${(e as Error).message}`);
  }
  if (!descs) {
    warnings.push('text icon TextureDescs not found in .data (icons are drawn as boxes)');
    return [];
  }
  const bpp = (siz: number) => (siz === 3 ? 4 : 2);
  return descs.map((d) => {
    const frames: Uint8Array[] = [];
    for (const id of d.tex) {
      const a = ex.asset(`tex/${id}`);
      const b = a && ex.unpacked(a);
      if (!b || b.length < d.w * d.h * bpp(d.siz)) {
        warnings.push(`icon ${d.code.toString(16)}: texture ${id} missing or too small`);
        continue;
      }
      frames.push(decodeRgba(b, d.w, d.h, d.siz));
    }
    return { ...d, layout: iconLayout(d.code), frames };
  });
}
