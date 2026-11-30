// Fonts and text: unit tests for the tricky decoding, then every font/text asset of every local ROM.

import { deflateSync, unzlibSync } from 'fflate';
import { describe, expect, it } from 'vitest';
import { rangeBytes, u32 } from '../src/core/bytes.ts';
import { locateFixedFont } from '../src/core/dataassets.ts';
import { nestedRzip } from '../src/core/rzip.ts';
import { decodeI4 } from '../src/formats/fixedfont/index.ts';
import { decodeRgba, locateTextIcons, unpackGlyph, US_FONT_CHARSET } from '../src/formats/font/glyphs.ts';
import type { FontValue } from '../src/formats/font/index.ts';
import { readGlyphs } from '../src/formats/font/index.ts';
import { crc32, encodePng } from '../src/formats/font/png.ts';
import { linesOf, measure, renderPage } from '../src/formats/font/render.ts';
import { findGlyph, markup, pagesOf, parseMarkup, splitPages, textCodes, tokenize, type Token } from '../src/formats/text/codes.ts';
import { splitStrings, TEXT_BANKS, type ContextTextValue, type MenuTextValue } from '../src/formats/text/index.ts';
import { ALL, explorer, hasRom } from './roms.ts';

const US = textCodes('us');
const ascii = (s: string) => Array.from(s, (c) => c.charCodeAt(0));

describe('glyph records (text_unpackGlyph)', () => {
  it('expands runs after the blank first column', () => {
    // w-1 = 3, h-1 = 1, x = 1, y = 2, size 11; row 0: run 3 of 0xF0; row 1: run 1 of 0, run 2 of 0x50.
    const rec = new Uint8Array([3, 1, 1, 2, 0, 0, 0, 11, 0xf2, 0x00, 0x51]);
    const g = unpackGlyph(rec, 0);
    expect([g.w, g.h, g.x, g.y, g.advance]).toEqual([4, 2, 1, 2, 4]);
    expect(Array.from(g.bitmap)).toEqual([0, 0xf0, 0xf0, 0xf0, 0, 0, 0x50, 0x50]);
    expect(g.used).toBe(11);
    expect(g.borrowed).toBe(0);
  });

  it('reads the last row from the next record when the record stops short', () => {
    // Record 0 has runs for row 0 only; row 1 takes the next record's first byte (w-1 = 7: a blank run of 8).
    const font = new Uint8Array([3, 1, 0, 0, 0, 0, 0, 9, 0xf2, 7, 0, 0, 0, 0, 0, 0, 8, 0, 0, 0, 0]);
    const g = unpackGlyph(font, 0);
    expect(g.used).toBe(10);
    expect(g.borrowed).toBe(1);
    expect(g.pastShade).toBe(0);
    expect(Array.from(g.bitmap.subarray(4))).toEqual([0, 0, 0, 0]);
    expect(g.overrun).toBe(5); // 8 texels from column 1 of a 4-wide row
  });

  it('chains records while 16 bytes remain', () => {
    const one = [0, 0, 0, 0, 0, 0, 0, 8];
    const b = new Uint8Array([...one, ...one, ...one, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]);
    const w: string[] = [];
    const r = readGlyphs(b, [0x30, 0x31, 0x32, 0x33], w);
    // 36 bytes: records at 0, 8, 16; at 24 only 12 bytes remain.
    expect(r.glyphs.length).toBe(3);
    expect(r.end).toBe(24);
  });
});

describe('text codes', () => {
  it('folds case like text_findGlyph', () => {
    expect(findGlyph(0x61, US_FONT_CHARSET)).toBe(findGlyph(0x41, US_FONT_CHARSET));
    expect(findGlyph(0x20, US_FONT_CHARSET)).toBe(0x60);
    expect(findGlyph(0xa2, US_FONT_CHARSET)).toBe(0xa2);
    expect(findGlyph(0xc4, US_FONT_CHARSET)).toBe(US_FONT_CHARSET.indexOf(0xc4));
  });

  it('makes every code visible and round-trips through markup', () => {
    const b = [...ascii('Hi'), 0x0a, 0xa2, 0x78, 0xa1, 0xbd, 0xa8, 0xbc, 0x05, 0x2a, 0xbe];
    const t = tokenize(b, { codes: US, charset: US_FONT_CHARSET });
    expect(t.map((x) => x.k)).toEqual(['text', 'nl', 'ctl', 'text', 'ctl', 'page', 'icon', 'esc', 'raw', 'raw']);
    const m = markup(t);
    expect(m).toBe('Hi\n{red}x{reset}{page}{icon A8}{esc BC 05}{2A}{BE}');
    expect(parseMarkup(m, US)).toEqual(b);
    expect(pagesOf(t).length).toBe(2);
  });

  it('reads printf conversions only in format strings', () => {
    const b = ascii('%2d #x 50%%');
    expect(tokenize(b, { codes: US, charset: US_FONT_CHARSET, format: true }).filter((x) => x.k === 'fmt').map((x) => (x as { s: string }).s)).toEqual(['%2d', '#x', '%%']);
    expect(tokenize(b, { codes: US, charset: US_FONT_CHARSET }).some((x) => x.k === 'fmt')).toBe(false);
  });

  it('uses the ECTS page break', () => {
    const e = textCodes('ects');
    expect(e.pageBreak).toBe(0xbb);
    expect(tokenize([0x41, 0xbb, 0x42], { codes: e, charset: US_FONT_CHARSET }).map((x) => x.k)).toEqual(['text', 'page', 'text']);
  });

  it('splits pages at every page break, as text_splitPages does', () => {
    // An escape before 0xBD does not protect it; an escape as the last byte has no argument.
    expect(splitPages([0x41, 0xbc, 0xbd, 0x42, 0xbc], US)).toEqual([[0x41, 0xbc], [0x42, 0xbc]]);
    const t = tokenize([0x41, 0xbc, 0xbd, 0x42], { codes: US, charset: US_FONT_CHARSET });
    expect(t.map((x) => x.k)).toEqual(['text', 'esc', 'page', 'text']);
    expect(markup(t)).toBe('A{esc BC ??}{page}B');
  });

  it('splits front-end strings at runs of NULs (save_loadTextBank)', () => {
    const b = new Uint8Array([...ascii('A'), 0, ...ascii('BC'), 0, 0, ...ascii('D'), 0, 0]);
    expect(splitStrings(b)).toEqual([
      { offset: 0, end: 1 },
      { offset: 2, end: 4 },
      { offset: 6, end: 7 },
    ]);
  });
});

describe('nested rzip (ECTS front-end strings of languages 1-4)', () => {
  const pack = (inner: Uint8Array, align = 8) => {
    const z = deflateSync(inner, { level: 9 });
    const n = (4 + z.length + align - 1) & ~(align - 1);
    const out = new Uint8Array(n);
    new DataView(out.buffer).setUint32(0, inner.length);
    out.set(z, 4);
    return { out, end: 4 + z.length };
  };
  it('unpacks a second layer and finds where its stream ends', () => {
    const inner = new Uint8Array([...ascii('MENU'), 0, ...ascii('STRINGS'), 0, 0, 0]);
    const { out, end } = pack(inner);
    const r = nestedRzip(out)!;
    expect(Array.from(r.inner)).toEqual(Array.from(inner));
    expect(r.streamEnd).toBe(end);
  });
  it('leaves plain strings and wrong sizes alone', () => {
    expect(nestedRzip(new Uint8Array([...ascii('PLAIN TEXT'), 0]))).toBeUndefined();
    const { out } = pack(new Uint8Array(ascii('ABCDEFGH')));
    out[3]++; // the header says 9 bytes, the stream gives 8
    expect(nestedRzip(out)).toBeUndefined();
  });
});

describe('icon textures', () => {
  it('undoes the odd-row TMEM swap (texel x stored at x ^ 2)', () => {
    // 4x2 RGBA16, opaque texels with red = 1, 2, 3, 4 per row; row 1 stored as 3 4 1 2.
    const t = (r: number) => [(r << 3) & 0xff, 1];
    const b = new Uint8Array([...t(1), ...t(2), ...t(3), ...t(4), ...t(3), ...t(4), ...t(1), ...t(2)]);
    const out = decodeRgba(b, 4, 2, 2);
    const reds = Array.from({ length: 8 }, (_, i) => out[i * 4] >> 3);
    expect(reds).toEqual([1, 2, 3, 4, 1, 2, 3, 4]);
  });
});

describe('fixed font and PNG', () => {
  it('decodes I4 high nibble first', () => {
    expect(Array.from(decodeI4(new Uint8Array([0x1f]), 2, 1))).toEqual([17, 255]);
  });

  it('writes a valid PNG', () => {
    const rgba = new Uint8Array([1, 2, 3, 4, 5, 6, 7, 8]);
    const png = encodePng(2, 1, rgba);
    expect(Array.from(png.subarray(0, 8))).toEqual([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);
    // IHDR chunk: length 13, CRC over type + data.
    expect(u32(png, 8)).toBe(13);
    expect(u32(png, 29)).toBe((crc32(png.subarray(12, 29)) ^ 0xffffffff) >>> 0);
    const idatLen = u32(png, 33);
    const raw = unzlibSync(png.subarray(41, 41 + idatLen));
    expect(Array.from(raw)).toEqual([0, ...rgba]);
  });
});

describe('layout (text_measureString / text_drawBoxText)', () => {
  const glyph = (w: number, h: number, x = 0, y = 0) => ({
    index: 0, byte: 0, reachable: true, w, h, x, y, advance: x + w - 1, bitmap: new Uint8Array(w * h).fill(0xf0), offset: 0, size: 0, overrun: 0, borrowed: 0,
  });
  const font: FontValue = {
    version: 'us',
    glyphs: [glyph(5, 10), glyph(7, 11, 1, 1)],
    charset: [0x41, 0x42],
    icons: [],
    spaceAdvance: 4,
    lineHeight: 12,
  };
  it('measures glyph advances, spaces and lines', () => {
    expect(measure(font, ascii('AB'), US)).toEqual({ width: 4 + 7, height: 12, depth: 0 });
    expect(measure(font, ascii('A A'), US).width).toBe(4 + 4 + 4);
    expect(measure(font, [0x41, 0x0a, 0x42], US)).toEqual({ width: 7, height: 12 + 12, depth: 0 });
    expect(measure(font, [], US).height).toBe(12);
    // An icon: 0xA8 is 32 wide, 18 high, raised 3.1: (s32)(18 - 3.1) + 1 = 15.
    expect(measure(font, [0xa8], US)).toEqual({ width: 32, height: 15, depth: 3 });
  });
  it('splits lines and renders', () => {
    expect(linesOf([0x0a, 0x0a, 0x41, 0x0a, 0x42])).toEqual([[0x41], [0x42]]);
    const r = renderPage(font, ascii('AB'), { codes: US, ink: [255, 0, 0] });
    expect(r.rgba.length).toBe(r.width * r.height * 4);
    expect(r.rgba.some((x, i) => i % 4 === 3 && x > 0)).toBe(true);
  });
});

const TEXT_FORMATS = ['font', 'fixedfont', 'contexttext', 'menutext'];

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`fonts and text: ${v}`, () => {
    it('finds the font region through gFontRomRanges', async () => {
      const ex = await explorer(v);
      const a = ex.asset('fixed/font')!;
      expect(a.format).toBe('font');
      // src/game/Text/FontLoad/fontload.c:gFontRomRanges = { font_ROM_START, game rzip start }.
      const where = v === 'ects' ? { buf: ex.rom, at: 0x20ff20 } : { buf: ex.game.data!, at: 0x460 };
      expect(u32(where.buf, where.at)).toBe(a.rom.start);
      expect(u32(where.buf, where.at + 4)).toBe(a.rom.end);
    });

    it('decodes every glyph', async () => {
      const ex = await explorer(v);
      const d = await ex.decode('fixed/font');
      const f = d.value as FontValue;
      expect(f.glyphs.length).toBe(f.charset.length);
      expect(f.glyphs.length).toBe(v === 'ects' ? 94 : 95);
      expect(rangeBytes([...d.covered, ...(d.padding ?? [])])).toBe(ex.unpacked('fixed/font').length);
      for (const g of f.glyphs) expect(g.bitmap.length).toBe(g.w * g.h);
      expect(d.warnings ?? []).toEqual([]);
      // ECTS: the US chain without 0xB1 and the two after 0xB9 (glyphs.ts ECTS_ICON_DESCS).
      expect(f.icons.length).toBe(v === 'ects' ? 17 : 20);
      for (const ic of f.icons) expect(ic.frames.length).toBe(ic.tex.length);
    });

    it('finds the fixed font in .data', async () => {
      const ex = await explorer(v);
      const a = ex.asset('game/data/fixedfont')!;
      expect(a.format).toBe('fixedfont');
      const d = await ex.decode(a);
      expect(rangeBytes(d.covered)).toBe(4096);
      // The signature searches agree with the addresses the linker map (US) or versions.ts (the others) gives.
      const bySig = locateFixedFont(ex.game, { ...ex.version, symbols: {} });
      expect(bySig).toEqual(a.inData);
      expect(ex.version.dataVram + a.inData!.start).toBe(ex.version.symbols.gFixedFontTexture);
      const icons = locateTextIcons(ex.game, ex.version)!;
      expect(locateTextIcons(ex.game, { ...ex.version, symbols: {} })!.map((i) => i.at)).toEqual(icons.map((i) => i.at));
      expect(ex.version.dataVram + icons[0].at).toBe(ex.version.symbols.gTextIconA8Texture);
    });

    it('decodes every text asset with full coverage', async () => {
      const ex = await explorer(v);
      const counts: Record<string, number> = {};
      const voiceBank = TEXT_BANKS[v].voice;
      for (const a of ex.assets.values()) {
        if (!TEXT_FORMATS.includes(a.format)) continue;
        counts[a.format] = (counts[a.format] ?? 0) + 1;
        const d = await ex.decode(a);
        const len = ex.unpacked(a).length;
        expect(rangeBytes([...d.covered, ...(d.padding ?? [])]), a.id).toBe(len);
        for (const l of d.links ?? []) expect(ex.asset(l.id), `${a.id} -> ${l.id}`).toBeDefined();
        // The bytes must read as text: no warnings but the known file-2 one, and on US, EU and debug
        // the only byte outside the charset is '*' (0x2A, the credits page marker); ECTS has none.
        if (a.format === 'contexttext' || a.format === 'menutext') {
          const allowed = /^save_loadTextBank indexes 80 strings here/;
          expect((d.warnings ?? []).filter((w) => !allowed.test(w)), a.id).toEqual([]);
          const val = d.value as ContextTextValue | MenuTextValue;
          const toks: Token[] = val.kind === 'menu' ? val.strings.flatMap((s) => s.tokens) : val.tokens;
          const odd = toks.filter((t) => t.k === 'raw' || t.k === 'fmt' || t.k === 'esc');
          for (const t of odd) expect(t.k === 'raw' && t.code === 0x2a && v !== 'ects', `${a.id}: ${markup([t])}`).toBe(true);
          if (val.kind === 'menu' && val.file === 3) expect(odd.length).toBeGreaterThan(0);
        }
        if (a.format === 'contexttext') {
          const val = d.value as { sounds: number[]; pages: unknown[] };
          const voices = (d.links ?? []).filter((l) => l.rel.startsWith('voice,'));
          expect(voices.length).toBe(val.sounds.filter((s) => s).length);
          for (const l of voices) expect(l.id.startsWith(`t/${voiceBank}/`)).toBe(true);
          expect(val.pages.length).toBeGreaterThan(0);
        }
        expect(a.label.length).toBeGreaterThan(0);
      }
      expect(counts.contexttext).toBeGreaterThan(0);
      expect(counts.menutext).toBeGreaterThan(0);
    });

    it('unpacks the twice-packed front-end files (ECTS only)', async () => {
      const ex = await explorer(v);
      const bank = TEXT_BANKS[v].menu;
      let nested = 0;
      for (const a of ex.assets.values()) {
        if (a.format !== 'menutext') continue;
        const val = (await ex.decode(a)).value as MenuTextValue;
        if (!val.nested) continue;
        nested++;
        // The inner file is a copy of language 0's file.
        const l0 = (await ex.decode(`t/${bank}/0/${val.file}`)).value as MenuTextValue;
        expect(val.lang).toBeGreaterThan(0);
        expect(val.strings.map((s) => s.bytes)).toEqual(l0.strings.map((s) => s.bytes));
      }
      expect(nested).toBe(v === 'ects' ? 12 : 0);
    });

    it('exports', async () => {
      const ex = await explorer(v);
      const files = await ex.export('fixed/font', 'bmfont');
      expect(files.map((f) => f.name)).toEqual(['font.png', 'font.json']);
      expect((await ex.export('game/data/fixedfont', 'png')).length).toBe(2);
      const ctx = [...ex.assets.values()].find((a) => a.format === 'contexttext')!;
      const menu = [...ex.assets.values()].find((a) => a.format === 'menutext')!;
      for (const a of [ctx, menu]) {
        const [json] = await ex.export(a.id, 'json');
        expect(() => JSON.parse(json.data as string)).not.toThrow();
        const [txt] = await ex.export(a.id, 'txt');
        expect((txt.data as string).length).toBeGreaterThan(0);
      }
    });
  });
}
