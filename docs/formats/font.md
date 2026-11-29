# Fonts

The game has two fonts. The proportional font draws all game text: hints, menus, credits and HUD
messages. The fixed-width font is an 8×12 font used by the debug text routines. The Explorer
decodes both: `font` (`viewer/src/formats/font/`) and `fixedfont` (`viewer/src/formats/fixedfont/`).

## Proportional font (`fixed/font`)

### Where it is
`text_loadFont(0)` (`game/Text/FontLoad/fontload.c`, called by `game/Boot/GameMain/gamemain.c`) reads
the ROM range in `gFontRomRanges[0]`: from `font_ROM_START` to the start of the compressed game code.
The array is in the game's `.data`. The extractor reads the font region from this array and checks
it:

| version | font region | glyphs | `gFontRomRanges` | zero fill at the end |
|---|---|---|---|---|
| US | 0x40F10–0x42450 | 95 | `.data`+0x460 | 13 bytes |
| EU | 0x41270–0x427B0 | 95 | `.data`+0x460 | 13 bytes |
| debug | 0x20D10–0x22240 | 95 | `.data`+0x460 | 9 bytes |
| ECTS | 0x20550–0x21A30 | 94 | ROM 0x20FF20 (uncompressed code) | 5 bytes |

`func_15015910` in the same file only clears the byte `D_800CBD4C`, at each level start (`levelstart.c`).
Nothing reads that byte: the only relocations that name it are that `lui`/`sb` pair
(`viewer/scripts/triage/xref.ts ../conker/build D_800CBD4C`). It does not concern the font data.

### Glyph records
The region is a list of records, one per glyph. `text_loadFont` steps through it while at least 16
bytes remain (`record + 15 < end`). Record *i* is glyph *i*.

| offset | type | meaning (`text_unpackGlyph`) |
|---|---|---|
| +0 | u8 | `FontGlyph.w` − 1 (texels, includes the blank first column) |
| +1 | u8 | `FontGlyph.h` − 1 (rows) |
| +2 | u8 | `FontGlyph.x`: advance before the glyph |
| +3 | u8 | `FontGlyph.y`: drop below the line top |
| +4 | u32 BE | size of this record in bytes |
| +8 | u8[] | run-length rows |

The rows are decoded like this. For each of the `h` rows, column 0 is blank and has no byte. Each
following byte is one run: the low nibble is the length − 1, and the high nibble is the intensity
(`shade = byte & 0xF0`). The runs continue until the row's `w` columns are full. A run can go past
the end of the row (in 81 of the 95 US glyphs). The game writes those texels into the row padding,
and they are never drawn.

**The record size does not include the last rows.** Every record in every version ends before its
run bytes do. `text_unpackGlyph` does not check the size, so it reads on into the next record. The
first bytes of the next record (`w − 1`, `h − 1`, `x`, `y`, the size) have a high nibble of 0, so
they work as blank runs. The last record reads the zero fill. In the US font, glyphs borrow between
1 and 9 bytes this way. The decoder does the same reads as the game and reports a warning if a
borrowed byte is not blank. This never happens in the four ROMs. Coverage counts each record's own
`size` bytes.

The game unpacks each glyph into `gFont0Bitmaps[glyph]` (0xE0 bytes, `u8` per texel, so **I8** and
not I4 as the declaration comment says). Each row is padded to `(w + 7) & ~7` texels. There is a
blank row above and below, and the 4-byte halves of odd rows are swapped (`x ^ 4`, the TMEM layout
that `gDPLoadBlock` with dxt 0 needs). The largest glyph fills exactly 0xE0 bytes. The decoder
returns plain `w × h` rows without the border and without the swap.

### Drawing (`text_drawString`, `game/Text/FontDraw/fontdraw.c`)
- A byte becomes a glyph through `text_findGlyph`. 'a'–'z' fold to upper case, a space returns 0x60,
  and a byte found in `gFontCharset` returns its index. Every other byte comes back unchanged (see
  [text.md](text.md) for the codes).
- A glyph is drawn at pen + `x`, line top + `y`, `w × h` texels from texture row 1. The pen then
  moves by `w − 1`, so the advance is `x + w − 1`. A space advances 4.
- The combiner is `PRIM` colour × `TEXEL0` alpha (`gText2DSetupDL`). The glyph intensity (max 0xF0)
  is the alpha of the caller's colour.
- `gFontCharset` has 95 entries in US, EU and debug, and 94 in ECTS, which has no '@'. The extractor
  reads it from each ROM's `.data`. The entries for `ê` (index 83) and `ô` (91) repeat earlier
  entries (81 and 89), so `text_findGlyph` never returns those glyphs. The charset lists its accented
  letters in capital/small pairs; four pairs do not match (`È ë`, `Ë ê`, `Û ô` and `Ù ú`), which
  suggests typos for `è`, `ë`, `û` and `ù`. Open question: what do glyphs 79, 83, 91 and 93 show?

### Inline icons
`text_drawString` draws codes 0xA8–0xBB as sprites from `TextureDesc`s in `.data`
(`game/Texture/TextureTables/texturetables.c`, `D_800915D8`…`D_80091764`). Each `TextureDesc` follows
its static array of texture-pool ids. `text_getIconSize` gives the layout box, the vertical offset
and the scale. The font decoder finds the 20 descs with the US linker map (`D_800915DC`), or by
searching for the whole chain. It decodes the textures, so the text renderer can draw the icons:

| code | frames | texture | anim | layout (w×h, scale) | combiner |
|---|---|---|---|---|---|
| A8, A9 | 1 | 32×32 RGBA32 | – | 32×18 | texture |
| AA–AD | 1 | 32×32 RGBA16 | – | 32×27 ×0.603 | texture |
| AE | 1 | 16×32 RGBA16 | – | 16×17 | texture |
| AF, B0 | 1 | 32×16 RGBA16 | – | 46×16 | texture |
| B1 | 10 | 32×32 RGBA32 | `(clock >> 8) % 10` | 38×24 ×0.726 | texture |
| B2–B5 | 4 (`frameCount` 3) | 16×16 RGBA16 | `(clock >> 8) & 3` | 12×16 | text colour |
| B6–B9 | 1 | 16×16 RGBA16 | – | 16×12 | text colour |
| BA | 1 | 32×16 RGBA16 | – | 55×12 | text colour |
| BB | 2 | 16×16 RGBA16 | `(clock >> 10) & 1` | 12×16 | text colour |

The textures in the pool are in **TMEM order**: on odd rows, texel *x* is stored at *x* ^ 2. This
holds for the 16-bit and the 32-bit textures. Without the swap, the odd rows of every icon are
offset. With it, the icons are clean. This is ROM evidence, and it probably applies to the whole
texture pool. An icon is drawn centred on its layout box. The pen moves by ¾ of the box width,
because `x += dx` comes before the sprite and `x += dx / 2` after it. `text_measureString` counts the
full width.

ECTS (prototype only, ROM evidence; [proto.md](proto.md)): its chain starts at 0x80078B58 and holds 17 descs, the US
ones in the US order without the 10-frame 0xB1 desc and without the two after 0xB9, and its first two (US 0xA8, 0xA9)
are RGBA16, not RGBA32 (which is why a search for the US first pair found nothing). Its `text_getIconSize` has 0x12
cases (0xA8–0xB9). Which case draws which desc is not known; the codes are the US codes of the same positions
(inferred).

### Exports
- **PNG atlas + BMFont JSON** (`font.png`, `font.json`): a grid atlas that is white with alpha set to
  the intensity. The JSON has BMFont-style `chars` (Latin-1 ids; 'a'–'z' map to the capital's rect;
  `xoffset = x`, `yoffset = y`, `xadvance = x + w − 1`) and the raw per-glyph metrics.
- **Icons**: one PNG per icon frame, plus `icons.json` with the layout values.

## Fixed-width font (`game/data/fixedfont`)
`D_80084930` in `.data` (`game/Text/FixedFont/fixedfont.c`): a 64×128 **I4** texture, 4096 bytes,
two texels per byte with the high nibble first. `text_setupFixedFont` loads the whole texture
(`gDPLoadTextureBlock_4b`). `text_drawFixedGlyph` draws glyph *g* from the 8×12 cell at column
`g % 8`, row `g / 8`. `text_findFixedGlyph` maps a character through `gFixedFontCharset` (80
characters) and returns 80 when the character is missing. Cell 80 is below the last cell row, so a
missing character draws a blank. `_` appears twice in the charset (cells 30 and 67).

The texture lives inside the compressed `.data`, so the Explorer shows it as a derived asset
(`core/dataassets.ts`): US uses the linker map; other versions use the charset string, the 8-byte
`gsSPEndDisplayList` (`D_80084928`) after it, and the texture. All four ROMs have it. The whole texture
counts as covered: the game loads all of it.

Export: **PNG texture + JSON** (cell size, charset, cell positions).

## Open questions
- Glyphs 83 and 91 are unreachable duplicates, and the charset pairs around them look like typos.
  Does their art show other letters (ë, û)?
- `D_800CBD4C`, cleared by `func_15015910` in fontload.c: what is it for?
- ECTS: which text code draws which icon `TextureDesc`, and what do codes 0xBA and 0xBC–0xBF do there?
