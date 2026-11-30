// Text banks: the context (hint) texts with the voice clips they play, and the front-end string banks.
//
// Context text, bank 0x1A [language][textId] (src: src/game/Text/ContextText/contexttext.c:text_openContextText,
// src/game/Text/TextInit/textinit.c:text_initAvailable). rom_loadPathTable(.., 3, 0x1A, gTextLanguage, id)
// loads one file and relocates it as a table (rom_relocateTable), giving a TextResource:
//   entry 0 {offset, size} -> text: one NUL-terminated string, pages separated by 0xBD
//   entry 1 {offset, size} -> sounds: u16 voice ids (mp3_startTrack -> bank 0x16), one per page shown
//                              (text_soundCallback on TEXTBOX_STATE_SHOW)
// A compressed resource is one asset (t/26/lang/id). An uncompressed one is a ROM table in the asset tree,
// so its two entries are separate assets (t/26/lang/id/0 and /1); each decodes the whole resource and
// covers only its own bytes.
//
// Front-end strings, bank 0x1C [language][file] (src: src/game/Save/FrontEnd/frontend.c:save_loadTextBank):
// strings separated by runs of NULs; gTextStrings[i] is the i-th string. File 0 holds the menu strings,
// file 1 the pause menu's (front-end state 0), file 2 the 80 strings of gTextBank2Strings (the list page)
// and file 3 the credits (state 8; save_updateCredits, hud_drawFadingMessage). ECTS languages 1-4 are
// rzip-packed twice (decodeMenu).

import type { Asset } from '../../core/asset.ts';
import { mergeRanges, u16, type Range } from '../../core/bytes.ts';
import type { Explorer } from '../../core/explorer.ts';
import type { FormatModule } from '../../core/format.ts';
import { fileTable, pathId } from '../../core/romtable.ts';
import { nestedRzip } from '../../core/rzip.ts';
import { physicalBank, VERSIONS, type VersionId } from '../../core/versions.ts';
import { fontCharset } from '../font/glyphs.ts';
import { languageName, markup, plainLine, splitPages, textCodes, tokenize, type TextCodes, type Token } from './codes.ts';

/**
 * This ROM's indices of the text banks: retail 0x1A (context text), 0x1C (menu strings) and 0x16 (voice), mapped
 * by the version bank map (versions.ts `banks`). US/EU: 0x1A, 0x1C, 0x16; debug 0x1B, 0x1D, 0x16; ECTS 0x1C,
 * 0x1E, 0x17.
 */
export const TEXT_BANKS: Record<VersionId, { context: number; menu: number; voice: number }> = Object.fromEntries(
  Object.values(VERSIONS).map((v) => [v.id, { context: physicalBank(v, 0x1a)!, menu: physicalBank(v, 0x1c)!, voice: physicalBank(v, 0x16)! }]),
) as Record<VersionId, { context: number; menu: number; voice: number }>;

/** Context text ids the C treats specially (src: src/game/Text/ContextText/contexttext.c). */
export const CONTEXT_TEXT_NOTES: Record<number, string> = {
  0x1a: 'shown instead of a text whose gSeenTextBits bit is clear (text_queueObjectText)',
  0x2a: 'shown for texts 0x2B and 0x2C, whose trigger zone is then disabled (text_queueObjectText)',
  0x42: 'B on the last page restarts it (text_openContextText sets TEXTBOX_B_RESTARTS)',
  0x43: 'header page put before a text while gSeenTextBits[8] bit 4 is clear (text_openContextText)',
};

export const MENU_FILES: Record<number, string> = {
  0: 'Menu strings',
  1: 'Pause menu strings',
  2: 'List page strings',
  3: 'Credits',
};

export interface TextPage {
  bytes: number[];
  tokens: Token[];
  /** Voice id played when this page is shown, 0 = none. */
  voice?: number;
}

export interface LangRef {
  lang: number;
  name: string;
  id: string;
}

export interface ContextTextValue {
  kind: 'context';
  version: VersionId;
  bank: number;
  lang: number;
  textId: number;
  /** Which part of the resource this asset is. */
  part: 'resource' | 'text' | 'sounds';
  bytes: number[];
  tokens: Token[];
  pages: TextPage[];
  sounds: number[];
  voiceBank: number;
  languages: LangRef[];
  charset: number[];
  note?: string;
}

export interface MenuString {
  index: number;
  offset: number;
  bytes: number[];
  tokens: Token[];
}

export interface MenuTextValue {
  kind: 'menu';
  version: VersionId;
  bank: number;
  lang: number;
  file: number;
  title: string;
  strings: MenuString[];
  /** Strings the game indexes (file 2: 80); more than `strings.length` means it reads past the file. */
  gameReads?: number;
  credits: boolean;
  /** Set when the file is rzip-packed a second time (ECTS languages 1-4): string offsets are then in the
   * inner bytes (`size` long); the stream ends at `streamEnd` of the unpacked file. */
  nested?: { size: number; streamEnd: number };
  languages: LangRef[];
  charset: number[];
}

export type TextValue = ContextTextValue | MenuTextValue;

const banks = (ex: Explorer) => TEXT_BANKS[ex.version.id];

/** Asset id of the text of resource [bank, lang, id] in whichever form it takes, or undefined. */
function contextTextId(ex: Explorer, bank: number, lang: number, id: number): string | undefined {
  const whole = pathId([bank, lang, id]);
  if (ex.asset(whole)) return whole;
  const part = pathId([bank, lang, id, 0]);
  return ex.asset(part) ? part : undefined;
}

function languagesOf(ex: Explorer, bank: number, find: (lang: number) => string | undefined): LangRef[] {
  const out: LangRef[] = [];
  const n = ex.node([bank])?.children?.length ?? 0;
  for (let l = 0; l < n; l++) {
    const id = find(l);
    if (id) out.push({ lang: l, name: languageName(l), id });
  }
  return out;
}

/** The text up to its NUL; the bytes after it must be zero fill. */
function cString(b: Uint8Array, start: number, end: number): { bytes: number[]; nul: number } {
  let i = start;
  while (i < end && b[i] !== 0) i++;
  return { bytes: Array.from(b.subarray(start, i)), nul: i };
}

/**
 * A game text as a text box shows it: split into pages at the page breaks (text_splitPages), each page tokenized the
 * way text_drawString reads it. The decoder of every text box: the context texts here, the cutscene subtitles
 * (cutscene/timeline.ts).
 * src: src/game/Text/TextBoxCreate/textboxcreate.c:text_splitPages; src/game/Text/FontDraw/fontdraw.c:text_drawString
 */
export function textPages(bytes: ArrayLike<number>, codes: TextCodes, charset: number[]): TextPage[] {
  return splitPages(bytes, codes).map((p) => ({ bytes: p, tokens: tokenize(p, { codes, charset }) }));
}

function pagesWithVoices(bytes: number[], sounds: number[], codes: TextCodes, charset: number[]): TextPage[] {
  return textPages(bytes, codes, charset).map((p, i) => ({ ...p, voice: sounds[i] }));
}

interface RawResource {
  text: { at: number; size: number; bytes: Uint8Array } | undefined;
  sounds: { at: number; size: number; bytes: Uint8Array } | undefined;
  tableEnd: number;
  entries: number;
}

/** src: src/game/Rom/RomTable/romtable.c:rom_relocateTable over a TextResource file. */
function readResource(b: Uint8Array): RawResource {
  const t = fileTable(b);
  if (t.length < 1 || t.length > 2) throw new Error(`text resource has ${t.length} entries, expected 2`);
  const part = (e: (typeof t)[number]) => {
    if (!e) return undefined;
    if (e.compressed) throw new Error('compressed entry inside a text resource');
    if (e.offset < t.length * 8 || e.offset + e.size > b.length) throw new Error('text resource entry out of range');
    return { at: e.offset, size: e.size, bytes: b.subarray(e.offset, e.offset + e.size) };
  };
  return { text: part(t[0]), sounds: part(t[1]), tableEnd: t.length * 8, entries: t.length };
}

/** The parts of [start, end) that no range covers. */
function gapsOf(rs: Range[], start: number, end: number): Range[] {
  const out: Range[] = [];
  let at = start;
  for (const r of mergeRanges(rs)) {
    if (r.start > at) out.push({ start: at, end: Math.min(r.start, end) });
    at = Math.max(at, r.end);
  }
  if (at < end) out.push({ start: at, end });
  return out.filter((r) => r.end > r.start);
}

const readSounds = (b: Uint8Array): number[] => Array.from({ length: b.length >> 1 }, (_, i) => u16(b, i * 2));

export const contexttext: FormatModule<ContextTextValue> = {
  id: 'contexttext',
  label: 'Context (hint) text',
  category: 'text',
  match(a) {
    const p = a.path;
    if (!p || a.bank !== 0x1a) return false;
    return p.length === 3 || (p.length === 4 && p[3] <= 1);
  },
  describe(a, ex) {
    const p = a.path!;
    const lang = p[1];
    const id = p[2];
    let first = '';
    try {
      const v = decodeContext(ex.unpacked(a), a, ex);
      first = plainLine(v.value.pages[0]?.tokens ?? []);
    } catch {
      /* reported by decode */
    }
    const what = p.length === 4 && p[3] === 1 ? 'voices of ' : '';
    return {
      label: `Hint text ${hexId(id)} · ${what}${languageName(lang)}${first ? ' · ' + first : ''}`,
      name: `${languageName(lang).toLowerCase()} text 0x${hexId(id)}`,
      note: CONTEXT_TEXT_NOTES[id],
    };
  },
  decode: (b, a, ex) => decodeContext(b, a, ex),
  exporters: [
    { id: 'json', label: 'JSON', run: (v, a) => [{ name: `${fileBase(a)}.json`, mime: 'application/json', data: JSON.stringify(contextJson(v), null, 1) }] },
    { id: 'txt', label: 'TXT', run: (v, a) => [{ name: `${fileBase(a)}.txt`, mime: 'text/plain', data: contextTxt(v) }] },
  ],
};

const hexId = (n: number) => n.toString(16).toUpperCase().padStart(2, '0');
const fileBase = (a: Asset) => a.id.replace(/[^A-Za-z0-9]+/g, '_');

function decodeContext(b: Uint8Array, a: Asset, ex: Explorer) {
  const p = a.path!;
  const [bank, lang, textId] = p;
  const codes = textCodes(ex.version.id);
  const charset = fontCharset(ex);
  const warnings: string[] = [];
  const covered: Range[] = [];
  const padding: Range[] = [];
  let textBytes: Uint8Array | undefined;
  let soundBytes: Uint8Array | undefined;
  let part: ContextTextValue['part'];

  // Covers a text part [at, at+size): the string and its NUL decode, the zeros after are padding.
  const coverText = (at: number, t: Uint8Array) => {
    const { nul } = cString(t, 0, t.length);
    if (nul >= t.length) warnings.push('text has no NUL terminator');
    covered.push({ start: at, end: at + Math.min(t.length, nul + 1) });
    if (nul + 1 < t.length) {
      if (t.subarray(nul + 1).every((x) => x === 0)) padding.push({ start: at + nul + 1, end: at + t.length });
      else warnings.push(`${t.length - nul - 1} bytes after the text are not zero`);
    }
  };
  const coverSounds = (at: number, s: Uint8Array) => {
    covered.push({ start: at, end: at + (s.length & ~1) });
    if (s.length & 1) warnings.push('odd-sized voice list');
  };

  if (p.length === 3) {
    part = 'resource';
    const r = readResource(b);
    covered.push({ start: 0, end: r.tableEnd });
    let end = r.tableEnd;
    if (r.text) {
      coverText(r.text.at, r.text.bytes);
      textBytes = r.text.bytes;
      end = Math.max(end, r.text.at + r.text.size);
    }
    if (r.sounds) {
      coverSounds(r.sounds.at, r.sounds.bytes);
      soundBytes = r.sounds.bytes;
      end = Math.max(end, r.sounds.at + r.sounds.size);
    }
    // Alignment gaps between the parts and after the last one: zero fill.
    for (const gap of gapsOf([...covered, ...padding], r.tableEnd, b.length)) {
      if (b.subarray(gap.start, gap.end).every((x) => x === 0)) padding.push(gap);
      else warnings.push(`${gap.end - gap.start} unknown bytes at ${gap.start}`);
    }
  } else {
    // One entry of an uncompressed resource; the sibling entry comes from the ROM table.
    const sib = (i: number) => {
      const s = ex.asset(pathId([bank, lang, textId, i]));
      return s ? ex.unpacked(s) : undefined;
    };
    if (p[3] === 0) {
      part = 'text';
      textBytes = b;
      soundBytes = sib(1);
      coverText(0, b);
    } else {
      part = 'sounds';
      soundBytes = b;
      textBytes = sib(0);
      coverSounds(0, b);
    }
  }

  const bytes = textBytes ? cString(textBytes, 0, textBytes.length).bytes : [];
  const sounds = soundBytes ? readSounds(soundBytes) : [];
  const tokens = tokenize(bytes, { codes, charset });
  const pages = pagesWithVoices(bytes, sounds, codes, charset);
  if (sounds.length && sounds.length !== pages.length) warnings.push(`${pages.length} pages but ${sounds.length} voice ids`);
  const voiceBank = banks(ex).voice;
  const links: { id: string; rel: string }[] = [];
  sounds.forEach((s, i) => {
    if (s === 0) return;
    const id = pathId([voiceBank, s]);
    if (ex.asset(id)) links.push({ id, rel: `voice, page ${i + 1}` });
    else warnings.push(`voice ${s} (page ${i + 1}) is not in bank ${hexId(voiceBank)}`);
  });
  if (part !== 'resource') {
    const other = pathId([bank, lang, textId, part === 'text' ? 1 : 0]);
    if (ex.asset(other)) links.unshift({ id: other, rel: part === 'text' ? 'voice list' : 'text' });
  }
  const languages = languagesOf(ex, bank, (l) => contextTextId(ex, bank, l, textId));
  return {
    value: {
      kind: 'context' as const,
      version: ex.version.id,
      bank,
      lang,
      textId,
      part,
      bytes,
      tokens,
      pages,
      sounds,
      voiceBank,
      languages,
      charset,
      note: CONTEXT_TEXT_NOTES[textId],
    },
    covered,
    padding,
    warnings: warnings.length ? warnings : undefined,
    links,
  };
}

function contextJson(v: ContextTextValue) {
  return {
    version: v.version,
    bank: v.bank,
    language: { index: v.lang, name: languageName(v.lang) },
    textId: v.textId,
    note: v.note,
    markup: markup(v.tokens),
    pages: v.pages.map((p, i) => ({ page: i + 1, markup: markup(p.tokens), voice: p.voice ?? null, tokens: p.tokens })),
    voices: v.sounds,
    voiceBank: v.voiceBank,
  };
}

function contextTxt(v: ContextTextValue): string {
  return v.pages
    .map((p, i) => `--- page ${i + 1}${p.voice ? ` (voice ${p.voice})` : ''} ---\n${markup(p.tokens)}`)
    .join('\n') + '\n';
}

// ---- front-end strings ---------------------------------------------------------------------------

/** src: src/game/Save/FrontEnd/frontend.c:save_loadTextBank: each string, then one or more NULs. */
export function splitStrings(b: Uint8Array): { offset: number; end: number }[] {
  const out: { offset: number; end: number }[] = [];
  let i = 0;
  while (i < b.length) {
    const start = i;
    while (i < b.length && b[i] !== 0) i++;
    out.push({ offset: start, end: i });
    while (i < b.length && b[i] === 0) i++;
  }
  return out;
}

function decodeMenu(outer: Uint8Array, a: Asset, ex: Explorer) {
  const [bank, lang, file] = a.path!;
  const codes = textCodes(ex.version.id);
  const charset = fontCharset(ex);
  const warnings: string[] = [];
  const covered: Range[] = [];
  const padding: Range[] = [];
  // ECTS languages 1-4 store each file rzip-packed twice: the unpacked file is another u32 size and raw
  // DEFLATE stream (ROM evidence; it inflates to a copy of language 0's file). Decode the inner bytes.
  // The outer bytes count as the stream that was interpreted, up to its end; the fill after is padding.
  let b = outer;
  let nested: MenuTextValue['nested'];
  const n = nestedRzip(outer);
  if (n) {
    b = n.inner;
    nested = { size: n.inner.length, streamEnd: n.streamEnd };
    covered.push({ start: 0, end: n.streamEnd });
    const tail = outer.subarray(n.streamEnd);
    if (tail.every((x) => x === 0)) padding.push({ start: n.streamEnd, end: outer.length });
    else warnings.push(`${tail.length} bytes after the nested rzip stream are not zero`);
  } else {
    // Every byte is a string byte or part of the NUL run after it.
    covered.push({ start: 0, end: outer.length });
  }
  const parts = splitStrings(b);
  if (parts.length && b[parts[parts.length - 1].end] !== 0) warnings.push('the last string has no NUL');
  const strings: MenuString[] = parts.map((s, index) => {
    const bytes = Array.from(b.subarray(s.offset, s.end));
    // The strings are passed to text_print/text_printAt as the format (frontend.c), so '%' and '#' count.
    return { index, offset: s.offset, bytes, tokens: tokenize(bytes, { codes, charset, format: true }) };
  });
  // src: frontend.c:save_loadTextBank: the first string starts at offset 0, so a leading NUL makes it empty.
  if (b.length && b[0] === 0) warnings.push('string 0 is empty (the file starts with a NUL)');
  const gameReads = file === 2 && ex.version.id !== 'ects' ? 80 : undefined;
  if (gameReads && strings.length < gameReads)
    // src: frontend.c:save_updateListPage draws at most string 70 (1 + the gMenuListCategorySizes counts before category 8, + 3).
    warnings.push(`save_loadTextBank indexes ${gameReads} strings here but the file has ${strings.length}; the rest point past it (save_updateListPage never draws past string 70)`);
  const credits = file === 3 && ex.version.id !== 'ects';
  return {
    value: {
      kind: 'menu' as const,
      version: ex.version.id,
      bank,
      lang,
      file,
      title: MENU_FILES[file] ?? `String file ${file}`,
      strings,
      gameReads,
      credits,
      nested,
      languages: languagesOf(ex, bank, (l) => (ex.asset(pathId([bank, l, file])) ? pathId([bank, l, file]) : undefined)),
      charset,
    },
    covered,
    padding,
    warnings: warnings.length ? warnings : undefined,
  };
}

export const menutext: FormatModule<MenuTextValue> = {
  id: 'menutext',
  label: 'Front-end string bank',
  category: 'text',
  match: (a) => !!a.path && a.path.length === 3 && a.bank === 0x1c,
  describe(a, ex) {
    const [, lang, file] = a.path!;
    let first = '';
    try {
      const v = decodeMenu(ex.unpacked(a), a, ex).value;
      first = plainLine(v.strings.slice(0, 6).flatMap((s, i) => (i ? [{ k: 'text' as const, s: ', ' }, ...s.tokens] : s.tokens)));
    } catch {
      /* reported by decode */
    }
    return {
      label: `${MENU_FILES[file] ?? 'Strings ' + file} · ${languageName(lang)}${first ? ' · ' + first : ''}`,
      name: `${languageName(lang).toLowerCase()} strings ${file}`,
    };
  },
  decode: (b, a, ex) => decodeMenu(b, a, ex),
  exporters: [
    {
      id: 'json',
      label: 'JSON',
      run: (v, a) => [
        {
          name: `${fileBase(a)}.json`,
          mime: 'application/json',
          data: JSON.stringify(
            {
              version: v.version,
              bank: v.bank,
              language: { index: v.lang, name: languageName(v.lang) },
              file: v.file,
              title: v.title,
              strings: v.strings.map((s) => ({ index: s.index, offset: s.offset, markup: markup(s.tokens), tokens: s.tokens })),
            },
            null,
            1,
          ),
        },
      ],
    },
    {
      id: 'txt',
      label: 'TXT',
      // One string per line: index, tab, markup ('\n' inside a string written as {br}).
      run: (v, a) => [{ name: `${fileBase(a)}.txt`, mime: 'text/plain', data: v.strings.map((s) => `${s.index}\t${markup(s.tokens).replace(/\n/g, '{br}')}`).join('\n') + '\n' }],
    },
  ],
};
