// The byte codes of the game's text, as the text renderer reads them, and a tokenizer that makes every
// code visible. Pure: used by the decoders (worker) and by the views and the canvas text renderer (UI).
//
// How a byte is drawn (src: src/game/Text/FontDraw/fontdraw.c:text_drawString, text_findGlyph):
//   text_findGlyph folds 'a'-'z' to upper case, maps ' ' to glyph 0x60 and any byte found in gFontCharset
//   to its index there; every other byte comes back unchanged. text_drawString then treats the result c:
//     c == 0x60          space: advance 4 px
//     0xA1..0xA7         control code: 0xA1 resets colour, flashing and waving; 0xA2 red, 0xA3 green,
//                        0xA4 blue, 0xA5 yellow; 0xA6 starts flashing, 0xA7 starts waving
//     0xA8..0xFF         icon sprite (text_getIconSize gives its size); only 0xA8..0xBB have a texture
//     anything else      font glyph c (a byte below 0xA1 that is not in the charset draws glyph number c)
//   0xBC: text_measureString skips it together with the byte after it (an escape with an argument).
//         text_drawString does not: it sets gTextControlCode = 0xFF but leaves c as it was, so the draw
//         step repeats the previous byte's effect (the previous glyph, the space advance or the previous
//         icon); as the first byte it draws glyph 0 with `font` uninitialised. The byte after it is then
//         drawn normally. No ROM string uses 0xBC; the canvas renderer (font/render.ts) follows
//         text_measureString and skips both bytes.
// Around the renderer:
//   0xBD                 page break (game/Text/TextBoxCreate/textboxcreate.c:text_splitPages, and
//                        game/Text/ContextText/contexttext.c:text_openContextText joins pages with it)
//   '\n'                 line break (game/Text/TextBox/textbox.c:text_drawBoxText,
//                        game/Text/TextQueue/textqueue.c:text_parseFormat)
//   '%' '#'              printf conversions and icon arguments, for strings that are passed to text_print as
//                        a format (the front-end strings: game/Text/TextQueue/textqueue.c:text_parseFormat)
//
// The ECTS prototype's code differs (ROM evidence, its machine code compared with the US functions):
// text_splitPages compares with 0xBB, and text_getIconSize's jump table has 0x12 cases (0xA8..0xB9).
// Its 0xBA and 0xBC..0xBF meanings are not known (docs/formats/open-questions.md, "Text and font").

import type { VersionId } from '../../core/versions.ts';

export interface TextCodes {
  pageBreak: number;
  /** Escape byte that takes one argument byte (text_measureString), or -1 when not known. */
  escape: number;
  /** Icon codes with a texture: [first, last]. */
  icons: [number, number];
  /** Codes in 0xA1..0xFF whose meaning is not known for this version. */
  unknown: number[];
}

export function textCodes(v: VersionId): TextCodes {
  if (v === 'ects') return { pageBreak: 0xbb, escape: -1, icons: [0xa8, 0xb9], unknown: [0xba, 0xbc, 0xbd, 0xbe, 0xbf] };
  return { pageBreak: 0xbd, escape: 0xbc, icons: [0xa8, 0xbb], unknown: [0xbe, 0xbf] };
}

/** Control codes 0xA1..0xA7 (src: src/game/Text/FontDraw/fontdraw.c:text_drawString). */
export const CONTROL_NAMES: Record<number, string> = {
  0xa1: 'reset',
  0xa2: 'red',
  0xa3: 'green',
  0xa4: 'blue',
  0xa5: 'yellow',
  0xa6: 'flash',
  0xa7: 'wave',
};

/** RGB set by the colour codes; null = back to the caller's colour. */
export const CONTROL_COLORS: Record<number, [number, number, number] | null> = {
  0xa1: null,
  0xa2: [0xff, 0, 0],
  0xa3: [0, 0xff, 0],
  0xa4: [0, 0, 0xff],
  0xa5: [0xff, 0xff, 0],
};

export type Token =
  | { k: 'text'; s: string }
  | { k: 'nl' }
  | { k: 'page' }
  | { k: 'ctl'; code: number; name: string }
  | { k: 'icon'; code: number }
  | { k: 'esc'; code: number; arg: number }
  /** printf conversion ('%d', '%s', '%%' ...) or '#' icon argument, in a format string. */
  | { k: 'fmt'; s: string }
  /** A byte the font cannot draw as intended (no glyph, no icon texture or unknown code). */
  | { k: 'raw'; code: number; why: string };

export interface TokenizeOptions {
  codes: TextCodes;
  /** gFontCharset bytes (index = glyph number). */
  charset: number[];
  /** The string is a text_print format: '%' and '#' are conversions. */
  format?: boolean;
}

/** src: src/game/Text/FontDraw/fontdraw.c:text_findGlyph. Returns the glyph index, 0x60 for space, or ch. */
export function findGlyph(ch: number, charset: number[]): number {
  const c = ch >= 0x61 && ch <= 0x7a ? ch - 0x20 : ch;
  if (ch === 0x20) return 0x60;
  const i = charset.indexOf(c);
  return i >= 0 ? i : ch;
}

/** True when text_findGlyph finds ch (after case folding) in the charset. */
export function hasGlyph(ch: number, charset: number[]): boolean {
  return charset.indexOf(ch >= 0x61 && ch <= 0x7a ? ch - 0x20 : ch) >= 0;
}

const hex2 =(n: number) => n.toString(16).toUpperCase().padStart(2, '0');

/** Splits text bytes (no NUL) into tokens. Every byte ends up in exactly one token. */
export function tokenize(b: ArrayLike<number>, o: TokenizeOptions): Token[] {
  const out: Token[] = [];
  let text = '';
  const flush = () => {
    if (text) out.push({ k: 'text', s: text });
    text = '';
  };
  const push = (t: Token) => {
    flush();
    out.push(t);
  };
  const { codes, charset } = o;
  for (let i = 0; i < b.length; i++) {
    const ch = b[i];
    if (ch === 0x0a) push({ k: 'nl' });
    else if (ch === codes.pageBreak) push({ k: 'page' });
    else if (ch === codes.escape) {
      // A page break is never the argument: text_splitPages has already turned it into the page's NUL.
      const hasArg = i + 1 < b.length && b[i + 1] !== codes.pageBreak;
      push({ k: 'esc', code: ch, arg: hasArg ? b[i + 1] : -1 });
      if (hasArg) i++;
    } else if (o.format && ch === 0x25 /* % */) {
      // src: src/game/Text/TextQueue/textqueue.c:text_parseFormat (flags/width copied until d x X f F s %)
      let j = i + 1;
      while (j < b.length && !'dxXfFs%'.includes(String.fromCharCode(b[j]))) j++;
      const end = Math.min(j, b.length - 1);
      let s = '';
      for (let k = i; k <= end; k++) s += String.fromCharCode(b[k]);
      push({ k: 'fmt', s });
      i = end;
    } else if (o.format && ch === 0x23 /* # */) {
      // '#' takes the next argument as an icon and skips the character after it.
      push({ k: 'fmt', s: '#' + (i + 1 < b.length ? String.fromCharCode(b[i + 1]) : '') });
      i++;
    } else {
      if (ch === 0x20 || hasGlyph(ch, charset)) text += String.fromCharCode(ch);
      else if (ch >= 0xa1 && ch <= 0xa7) push({ k: 'ctl', code: ch, name: CONTROL_NAMES[ch] });
      else if (ch >= codes.icons[0] && ch <= codes.icons[1]) push({ k: 'icon', code: ch });
      else if (codes.unknown.includes(ch)) push({ k: 'raw', code: ch, why: 'meaning not known' });
      else if (ch >= 0xa8) push({ k: 'raw', code: ch, why: 'icon code without a texture' });
      else push({ k: 'raw', code: ch, why: ch < charset.length ? `not in the charset: draws glyph ${ch}` : 'not in the charset' });
    }
  }
  flush();
  return out;
}

/** Visible markup for a token: '{red}', '{icon A8}', '{page}', ... (text tokens as-is). */
export function tokenMarkup(t: Token): string {
  switch (t.k) {
    case 'text':
      return t.s;
    case 'nl':
      return '\n';
    case 'page':
      return '{page}';
    case 'ctl':
      return `{${t.name}}`;
    case 'icon':
      return `{icon ${hex2(t.code)}}`;
    case 'esc':
      return `{esc ${hex2(t.code)} ${t.arg < 0 ? '??' : hex2(t.arg)}}`;
    case 'fmt':
      return `{${t.s}}`;
    case 'raw':
      return `{${hex2(t.code)}}`;
  }
}

export const markup = (ts: Token[]): string => ts.map(tokenMarkup).join('');

/** Splits tokens into pages at page breaks. */
export function pagesOf(ts: Token[]): Token[][] {
  const pages: Token[][] = [[]];
  for (const t of ts) {
    if (t.k === 'page') pages.push([]);
    else pages[pages.length - 1].push(t);
  }
  return pages;
}

/** Splits bytes at every page-break code, as text_splitPages does (it turns each 0xBD into a NUL, with
 * no regard for an escape before it). src: src/game/Text/TextBoxCreate/textboxcreate.c:text_splitPages */
export function splitPages(b: ArrayLike<number>, codes: TextCodes): number[][] {
  const pages: number[][] = [[]];
  for (let i = 0; i < b.length; i++) {
    if (b[i] === codes.pageBreak) pages.push([]);
    else pages[pages.length - 1].push(b[i]);
  }
  return pages;
}

/** Plain one-line summary of text bytes (codes dropped, lines joined): for labels and search. */
export function plainLine(ts: Token[], max = 48): string {
  let s = '';
  for (const t of ts) {
    if (t.k === 'text') s += t.s;
    else if (t.k === 'nl' || t.k === 'page') s += ' ';
    if (s.length > max * 2) break;
  }
  s = s.replace(/\s+/g, ' ').trim();
  return s.length > max ? s.slice(0, max - 1).trimEnd() + '…' : s;
}

/**
 * The text of tokens as plain text (subtitle files, tooltips): the glyphs and the line breaks. The colour, flash and
 * wave codes and the escapes draw nothing and are dropped; an icon becomes '[icon XX]' and a byte the font cannot
 * draw as intended its markup ('{XX}'), so no byte that shows on screen is lost.
 */
export function plainText(ts: Token[]): string {
  let s = '';
  for (const t of ts) {
    if (t.k === 'text' || t.k === 'fmt') s += t.s;
    else if (t.k === 'nl') s += '\n';
    else if (t.k === 'page') s += '\n\n';
    else if (t.k === 'icon') s += `[icon ${hex2(t.code)}]`;
    else if (t.k === 'raw') s += tokenMarkup(t);
  }
  return s;
}

/** Language names by gTextLanguage value. The C only numbers them; the names are ROM evidence (the
 * placeholder hint texts of languages 1, 3 and 4 name their language, language 2's is in French). */
export const LANGUAGES = ['English', 'Spanish', 'French', 'German', 'Japanese'];
export const languageName = (l: number) => LANGUAGES[l] ?? `Language ${l}`;

/**
 * Inverse of tokenMarkup, for typing test strings in the views: '{red}', '{icon A8}', '{page}', '{BD}'
 * (any hex byte), '{br}' or a newline -> bytes. Other characters become their Latin-1 code.
 */
export function parseMarkup(s: string, codes: TextCodes): number[] {
  const out: number[] = [];
  const byName: Record<string, number> = Object.fromEntries(Object.entries(CONTROL_NAMES).map(([k, v]) => [v, Number(k)]));
  for (let i = 0; i < s.length; i++) {
    if (s[i] === '{') {
      const j = s.indexOf('}', i);
      if (j > i) {
        const body = s.slice(i + 1, j).trim();
        let m: RegExpExecArray | null;
        if (body in byName) out.push(byName[body]);
        else if (body === 'page') out.push(codes.pageBreak);
        else if (body === 'br') out.push(0x0a);
        else if ((m = /^icon ([0-9a-f]{2})$/i.exec(body))) out.push(parseInt(m[1], 16));
        else if ((m = /^esc ([0-9a-f]{2}) ([0-9a-f]{2})$/i.exec(body))) out.push(parseInt(m[1], 16), parseInt(m[2], 16));
        else if ((m = /^([0-9a-f]{2})$/i.exec(body))) out.push(parseInt(m[1], 16));
        else if (body[0] === '%' || body[0] === '#') for (const ch of body) out.push(ch.charCodeAt(0) & 0xff);
        else for (let k = i; k <= j; k++) out.push(s.charCodeAt(k) & 0xff);
        i = j;
        continue;
      }
    }
    out.push(s.charCodeAt(i) & 0xff);
  }
  return out;
}
