// The proportional text font: the fixed ROM region `fixed/font` (US 0x40F10..0x42450), loaded once at
// boot by text_loadFont into gFont0Glyphs / gFont0Bitmaps and drawn by text_drawString. The decoded value
// also carries the icons that text_drawString draws inline (from the texture pool), so the text views can
// render strings exactly as the game lays them out.

import type { Range } from '../../core/bytes.ts';
import type { FormatModule } from '../../core/format.ts';
import type { ExportFile } from '../../core/asset.ts';
import type { VersionId } from '../../core/versions.ts';
import { fontCharset, loadTextIcons, unpackGlyph, type Glyph, type TextIcon } from './glyphs.ts';
import { encodePng, intensityToRgba } from './png.ts';

export interface FontValue {
  version: VersionId;
  glyphs: Glyph[];
  /** gFontCharset bytes, read from this ROM's .data. */
  charset: number[];
  icons: TextIcon[];
  /** Pen advance of a space (text_drawString: 4 px). */
  spaceAdvance: number;
  /** Minimum line height (text_measureString: 12). */
  lineHeight: number;
}

/** src: src/game/Text/FontLoad/fontload.c:text_loadFont: records follow each other while 16 bytes remain. */
export function readGlyphs(b: Uint8Array, charset: number[], warnings: string[]): { glyphs: Glyph[]; covered: Range[]; end: number } {
  const glyphs: Glyph[] = [];
  const covered: Range[] = [];
  let at = 0;
  while (at + 15 < b.length) {
    const { used, pastShade, ...g } = unpackGlyph(b, at);
    if (g.size < 8 || at + g.size > b.length) throw new Error(`glyph ${glyphs.length}: bad record size ${g.size}`);
    // Run bytes borrowed from the next record must be blank (intensity 0); unused record bytes stay uncovered.
    if (pastShade) warnings.push(`glyph ${glyphs.length}: its last row reads non-blank runs from the next record`);
    if (used < g.size) warnings.push(`glyph ${glyphs.length}: ${g.size - used} record bytes unused`);
    covered.push({ start: at, end: at + Math.min(used, g.size) });
    const index = glyphs.length;
    const byte = charset[index] ?? -1;
    glyphs.push({ ...g, index, byte, reachable: byte >= 0 && charset.indexOf(byte) === index });
    at += g.size;
  }
  if (glyphs.length !== charset.length) warnings.push(`${glyphs.length} glyph records but ${charset.length} charset entries`);
  return { glyphs, covered, end: at };
}

const latin1 = (b: number) => (b < 0 ? '' : String.fromCharCode(b));

/** Packs glyph bitmaps into a grid atlas (cell = largest glyph + 1 px gap). */
export function atlas(glyphs: { w: number; h: number; bitmap: Uint8Array }[], perRow = 16) {
  const cw = Math.max(...glyphs.map((g) => g.w)) + 1;
  const ch = Math.max(...glyphs.map((g) => g.h)) + 1;
  const W = cw * perRow;
  const H = ch * Math.ceil(glyphs.length / perRow);
  const i8 = new Uint8Array(W * H);
  const rects = glyphs.map((g, i) => {
    const x0 = (i % perRow) * cw;
    const y0 = Math.floor(i / perRow) * ch;
    for (let y = 0; y < g.h; y++) for (let x = 0; x < g.w; x++) i8[(y0 + y) * W + x0 + x] = g.bitmap[y * g.w + x];
    return { x: x0, y: y0 };
  });
  return { W, H, i8, rects };
}

export const font: FormatModule<FontValue> = {
  id: 'font',
  label: 'Proportional font',
  category: 'fonts',
  match: (a) => a.id === 'fixed/font',
  describe: () => ({ label: 'Font (proportional text font)' }),
  decode(b, _a, ex) {
    const warnings: string[] = [];
    const charset = fontCharset(ex);
    const { glyphs, covered, end } = readGlyphs(b, charset, warnings);
    // The loop stops with fewer than 16 bytes left; those must be the zero fill before the game code.
    const padding: Range[] = [];
    if (b.subarray(end).every((x) => x === 0)) padding.push({ start: end, end: b.length });
    else warnings.push(`${b.length - end} trailing bytes are not zero`);
    const icons = loadTextIcons(ex, warnings);
    return {
      value: { version: ex.version.id, glyphs, charset, icons, spaceAdvance: 4, lineHeight: 12 },
      covered,
      padding,
      warnings: warnings.length ? warnings : undefined,
      links: icons.flatMap((ic) => [...new Set(ic.tex)].filter((t) => ex.asset(`tex/${t}`)).map((t) => ({ id: `tex/${t}`, rel: `icon ${ic.code.toString(16).toUpperCase()}` }))),
    };
  },
  exporters: [
    {
      id: 'bmfont',
      label: 'PNG atlas + BMFont JSON',
      run(v) {
        const { W, H, i8, rects } = atlas(v.glyphs);
        const chars: object[] = [];
        const add = (id: number, g: Glyph, i: number) =>
          chars.push({
            id,
            char: String.fromCharCode(id),
            glyph: g.index,
            x: rects[i].x,
            y: rects[i].y,
            width: g.w,
            height: g.h,
            xoffset: g.x,
            yoffset: g.y,
            xadvance: g.advance,
            page: 0,
          });
        v.glyphs.forEach((g, i) => {
          if (!g.reachable) return;
          add(g.byte, g, i);
          // text_findGlyph folds 'a'..'z' to the capitals.
          if (g.byte >= 0x41 && g.byte <= 0x5a) add(g.byte + 0x20, g, i);
        });
        chars.push({ id: 32, char: ' ', x: 0, y: 0, width: 0, height: 0, xoffset: 0, yoffset: 0, xadvance: v.spaceAdvance, page: 0 });
        const json = {
          info: { face: 'Conker font 0', size: v.lineHeight, unicode: 0, charset: 'latin1', note: 'ids are Latin-1 codes; glyph alpha = N64 I8 intensity (max 0xF0)' },
          common: { lineHeight: v.lineHeight, base: v.lineHeight, scaleW: W, scaleH: H, pages: 1 },
          pages: ['font.png'],
          chars: chars.sort((a, b) => (a as { id: number }).id - (b as { id: number }).id),
          glyphs: v.glyphs.map((g) => ({ index: g.index, byte: g.byte, char: latin1(g.byte), reachable: g.reachable, w: g.w, h: g.h, x: g.x, y: g.y, advance: g.advance })),
          kernings: [],
        };
        const files: ExportFile[] = [
          { name: 'font.png', mime: 'image/png', data: encodePng(W, H, intensityToRgba(i8)) },
          { name: 'font.json', mime: 'application/json', data: JSON.stringify(json, null, 1) },
        ];
        return files;
      },
    },
    {
      id: 'icons',
      label: 'Icons (PNG + JSON)',
      run(v) {
        const files: ExportFile[] = [];
        const meta = v.icons.map((ic) => {
          const names = ic.frames.map((f, i) => {
            const name = `icon_${ic.code.toString(16).toUpperCase()}${ic.frames.length > 1 ? `_${i}` : ''}.png`;
            files.push({ name, mime: 'image/png', data: encodePng(ic.w, ic.h, f) });
            return name;
          });
          return { code: ic.code, textures: ic.tex, width: ic.w, height: ic.h, layout: ic.layout, anim: ic.anim, files: names };
        });
        files.push({ name: 'icons.json', mime: 'application/json', data: JSON.stringify(meta, null, 1) });
        return files;
      },
    },
  ],
};
