// The fixed-width font: gFixedFontTexture, a 64x128 I4 texture in the game's .data that text_setupFixedFont loads
// whole into TMEM and text_drawFixedGlyph draws from in 8x12 cells, 8 cells per row
// (src: src/game/Text/FixedFont/fixedfont.c). Exposed as the derived asset game/data/fixedfont
// (core/dataassets.ts).

import type { ExportFile } from '../../core/asset.ts';
import { FIXED_FONT_CHARSET } from '../../core/dataassets.ts';
import type { FormatModule } from '../../core/format.ts';
import { encodePng, intensityToRgba } from '../font/png.ts';

/** src: src/game/Text/FixedFont/fixedfont.c (FONT_* defines and gDPLoadTextureBlock_4b 64 x 128). */
export const FIXED = { width: 64, height: 128, cellW: 8, cellH: 12, perRow: 8, count: 80 } as const;

export interface FixedFontValue {
  /** 64 * 128 intensities, 0..255 (I4 nibble * 17). */
  pixels: Uint8Array;
  /** gFixedFontCharset: glyph i shows charset[i]. */
  charset: string;
  glyphs: { index: number; char: string; reachable: boolean; x: number; y: number }[];
}

/** N64 I4: two texels per byte, the first in the high nibble. */
export function decodeI4(b: Uint8Array, w: number, h: number): Uint8Array {
  const out = new Uint8Array(w * h);
  for (let i = 0; i < w * h; i++) {
    const n = i & 1 ? b[i >> 1] & 15 : b[i >> 1] >> 4;
    out[i] = n * 17;
  }
  return out;
}

export const fixedfont: FormatModule<FixedFontValue> = {
  id: 'fixedfont',
  label: 'Fixed-width font (I4 texture)',
  category: 'fonts',
  match: (a) => a.id === 'game/data/fixedfont',
  decode(b) {
    if (b.length !== (FIXED.width * FIXED.height) / 2) throw new Error(`fixed font is ${b.length} bytes, expected 4096`);
    const pixels = decodeI4(b, FIXED.width, FIXED.height);
    const cs = FIXED_FONT_CHARSET;
    const glyphs = [...cs].slice(0, FIXED.count).map((char, index) => {
      // src: src/game/Text/FixedFont/fixedfont.c:text_drawFixedGlyph (column = glyph % 8, row = glyph / 8)
      const col = index % FIXED.perRow;
      return { index, char, reachable: cs.indexOf(char) === index, x: col * FIXED.cellW, y: ((index - col) / FIXED.perRow) * FIXED.cellH };
    });
    // The whole texture is loaded into TMEM; rows 120..127 are below the last cell row.
    return { value: { pixels, charset: cs, glyphs }, covered: [{ start: 0, end: b.length }] };
  },
  exporters: [
    {
      id: 'png',
      label: 'PNG texture + JSON',
      run(v) {
        const json = {
          texture: 'fixedfont.png',
          format: 'N64 I4, 64x128 (alpha = intensity)',
          cell: { width: FIXED.cellW, height: FIXED.cellH, advance: FIXED.cellW },
          glyphs: v.glyphs,
        };
        const files: ExportFile[] = [
          { name: 'fixedfont.png', mime: 'image/png', data: encodePng(FIXED.width, FIXED.height, intensityToRgba(v.pixels)) },
          { name: 'fixedfont.json', mime: 'application/json', data: JSON.stringify(json, null, 1) },
        ];
        return files;
      },
    },
  ],
};
