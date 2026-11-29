# Text

Two banks hold the game's text. Bank 0x1A has the context (hint) texts and the voice clips that
play with them. Bank 0x1C has the front-end string files: menus, the pause menu, the list page and
the credits. The Explorer decodes them with `contexttext` and `menutext`
(`viewer/src/formats/text/`). It draws the text with the ROM's own font ([font.md](font.md)).

## Byte codes
A string is Latin-1 bytes, ended by NUL. The text renderer treats each byte like this
(`game/Text/FontDraw/fontdraw.c:text_drawString`, `text_findGlyph`, `text_measureString`):

| byte | meaning | token |
|---|---|---|
| 'a'–'z' | drawn with the capital's glyph | text |
| ' ' | advance 4 (glyph index 0x60) | text |
| byte in `gFontCharset` | that glyph | text |
| `\n` | new line (`text_drawBoxText`; `text_parseFormat`) | `{br}` / newline |
| 0xA1 | back to the caller's colour; flashing and waving off | `{reset}` |
| 0xA2 / A3 / A4 / A5 | colour red / green / blue / yellow (FF0000, 00FF00, 0000FF, FFFF00) | `{red}` … |
| 0xA6 | flashing on (alpha = `(a − 127) · (cos(phase) + 1) / 2 + 127`) | `{flash}` |
| 0xA7 | waving on (each glyph is raised by `(cos(phase) + 1) · 1.5`, the phase steps 0x4E per glyph) | `{wave}` |
| 0xA8–0xBB | icon sprite (see [font.md](font.md), "Inline icons") | `{icon XX}` |
| 0xBC | escape: `text_measureString` skips it and the byte after it. `text_drawString` (fontdraw.c:214) does not skip: it sets `gTextControlCode` to 0xFF but keeps the previous `c`, so it repeats the previous byte's effect (the previous glyph, the space advance or the previous icon), then draws the argument byte normally. As the first byte it draws glyph 0 with `font` uninitialised. The Explorer's renderer follows `text_measureString` | `{esc BC XX}` |
| 0xBD | page break (`textboxcreate.c:text_splitPages`; `contexttext.c` joins the header text with it) | `{page}` |
| 0xBE–0xFF not in the charset | `text_getIconSize`'s default size with no texture | `{XX}` |
| other bytes not in the charset | `text_drawString` draws glyph number *byte* | `{XX}` |

The front-end strings are passed to `text_print`/`text_printAt` as the **format**
(`game/Save/FrontEnd/frontend.c`), so `text_parseFormat` also handles `%…d/x/X/f/F/s/%` and `#?`
(the next argument becomes an icon node; the character after `#` is skipped). The tokens show these
as `{%d}`, `{#x}`. None of the four ROMs uses them in bank strings, and none uses 0xBC.

**ECTS** (from its machine code compared with the US functions): `text_splitPages` compares with
**0xBB**, and `text_getIconSize`'s jump table has 0x12 cases (0xA8–0xB9). The page break is 0xBB.
The meanings of 0xBA and 0xBC–0xBF are not known (`{XX}` tokens). Space is glyph 0x5F (94 glyphs).
EU and debug have the same code as US.

## Context text: bank 0x1A `[language][text id]`
`text_openContextText` (`game/Text/ContextText/contexttext.c`) loads
`rom_loadPathTable(.., 3, 0x1A, gTextLanguage, id)`. This is one file that `rom_relocateTable` turns
into a `TextResource` (`include/structs.h`):

| entry | `TextResource` field | contents |
|---|---|---|
| 0 | `text`, `unk4` (= the byte size of the text) | one NUL-terminated string, pages split by 0xBD, then zero fill |
| 1 (bit 31 of info set) | `sounds`, `soundsSize` | big-endian `u16` voice ids, may be empty |

- Voice id *k* is played (`mp3_startTrack(id, 0x7FFF, 0x40)` → `rom_findPath(.., 2, 22, id)`,
  bank 0x16) when page *k* is fully shown. `text_soundCallback` runs on event 0x20 =
  `TEXTBOX_STATE_SHOW`. An id of 0 is silent. The decoder links each page to `t/22/<id>`.
- `text_initAvailable` sets bit *i* of `gAvailableTexts` when entry (0x1A, lang, *i*) has a size, for
  *i* < 0x43.
- Special ids: 0x1A is shown in place of a text whose `gSeenTextBits` bit is clear. 0x2A is shown
  for 0x2B and 0x2C. On 0x42, B on the last page restarts the text. 0x43 is a header page put
  before a text while `gSeenTextBits[8]` bit 4 is clear.
- Text box: flags 0x38013 (+0x60, +0x80), drawn black on the bubble (no `TEXTBOX_WHITE_TEXT` or
  `TEXTBOX_DARK`), each line centred (`TEXTBOX_CENTERED`).

**Two forms in the ROM.** A compressed resource is one leaf of the asset tree (`t/26/<lang>/<id>`):
the decoder relocates it and covers the 16-byte table, the text, the voice list and the zero fill.
An uncompressed resource looks like a ROM table to the tree walker (`BANK_DEPTH` 3), so its two
entries are separate assets (`t/26/<lang>/<id>/0` and `/1`). Each decodes the whole resource
(through its sibling) and covers only its own bytes. The table itself is counted as `meta`.

Contents (US and EU, identical): language 0 has ids 0x02, 0x03, 0x2B, 0x2C, 0x42 and 0x43 (five
compressed, one uncompressed). Languages 1–4 have 0x02, 0x03 and 0x43 (uncompressed). They are
placeholder copies of the English texts.

## Front-end strings: bank 0x1C `[language][file]`
`save_loadTextBank(bank)` loads `rom_loadPath(.., 3, 0x1C, gTextLanguage, bank − 1)`. It indexes the
file's strings into `gTextStrings`: each string, then one or more NULs. A run of NULs inside the file
never makes an empty string, but string 0 always starts at offset 0, so a file that starts with a NUL
has an empty string 0 (the decoder warns; no ROM file does this). The files are:

| file | loaded for | use |
|---|---|---|
| 0 | every front-end state except 0 and 8 | menu strings (`gTextStrings[i]`) |
| 1 | state 0, `save_updatePauseMenu` | pause menu |
| 2 | with file 0 | `gTextBank2Strings`: 80 pointers, drawn by `save_updateListPage` |
| 3 | state 8, `save_updateCredits` | credits |

- File 2 has only **71** strings in US, EU and debug, but the loop reads 80. The last nine pointers
  point past the file into the heap. The decoder warns about this. The game never uses them:
  `save_updateListPage` draws string `list[i] + offset`, where `offset` is 1 plus the entry counts
  `D_800AB804[9] = {4, 9, 10, 9, 5, 10, 5, 14, 5}` of the categories before the current one, and `list[i]`
  is at most the current category's count − 2 (the mask loop runs to `count − 1`; the extra entry of
  category 8 is bit 3). The highest index is 1 + 66 + 3 = 70, and the counts add up to exactly 71
  (`frontend.c`).
- Credits: `hud_drawFadingMessage` (`game/Hud/HudOverlay/hudoverlay.c`) draws the lines from
  `gCreditsLine` up to a line that starts with `*`. The first line is red and the others are white.
  `save_updateCredits` steps past the `*` line every 445 frames, and a line that starts with `=` ends
  the credits. The view groups and colours the lines in the same way.
- US and EU have only language 0 (languages 1–4 are empty entries). Debug has all five languages (20
  files). ECTS has three files per language.
- **ECTS languages 1–4 are rzip-packed twice.** After the table entry is unpacked, each of the 12 files
  is again a big-endian `u32` size and a raw DEFLATE stream, padded with zeros to 8 bytes (ROM
  evidence). The inner file is a byte-for-byte copy of language 0's file. The decoder detects this
  (`nestedRzip` in `core/rzip.ts`: the size is plausible and the stream inflates to exactly that
  size), decodes the inner strings, covers the outer bytes up to the end of the stream and counts the
  zeros after it as padding. String offsets are then offsets in the inner file.

## Other versions
The bank numbers move. The decoder maps them per version (`TEXT_BANKS`). The evidence is the ROM
structure: the same `TextResource` tables and string files, and the voice ids resolve to MP3 streams.

| version | context text | front-end strings | voice |
|---|---|---|---|
| US, EU | 0x1A | 0x1C | 0x16 |
| debug | 0x1B | 0x1D | 0x16 |
| ECTS | 0x1C (62 ids; 0x3D is in every language, as 0x43 is in US) | 0x1E (3 files) | 0x17 |

ECTS stores every context resource uncompressed.

## Language
`gTextLanguage` is `gSettings[10]` and picks the second index of both banks. Cutscene subtitle
events also use it: types 7, 0x12, 0xF, 0x10 and 0xE are languages 0–4 (`seqevents.c`). The C does
not name the languages. The views name them English, Spanish, French, German and Japanese. This is
ROM evidence: the placeholder hint texts of languages 1, 3 and 4 name their language, and language
2's text is in French.

## Exports
- Context text: **JSON** (pages, markup, tokens, voice ids) and **TXT** (one block per page, with the
  voice id).
- Front-end strings: **JSON** (index, offset, markup, tokens) and **TXT** (`index<TAB>markup` per
  line; `\n` inside a string is written as `{br}`).

## Open questions
- Uncompressed context resources are walked as ROM tables because the bank depth is pinned at 3. A
  per-bank "file is a table" flag in `romtable.ts` would make each resource one asset.
- What does the 0xBC escape's argument do? No ROM uses it.
- File 2 of bank 0x1C: what do the game's pointers 71–79 point to?
- ECTS: what do codes 0xBA and 0xBC–0xBF do, and which code draws which icon? Its icon chain is found
  ([font.md](font.md)): its first descs are RGBA16, so the US `00000020 00200003` pattern is not there.
- ECTS: does its `save_loadTextBank` (or its `rom_loadPath`) inflate the twice-packed files of
  languages 1–4 a second time? If not, the game would print the compressed bytes for those languages.
  Its machine code was not checked. Bank 0x0A ids 221 and 224 (not text) are also packed twice.
