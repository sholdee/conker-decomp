# Textures

Decoders: `viewer/src/formats/texture/` (`texinfo.ts` builds the texture-info index from the evidence sources
`codetex.ts`, `hudtex.ts`, `sprite2dtex.ts` and `runtimetex.ts`, `decode.ts` turns bytes into images, `index.ts`
holds the format modules), `viewer/src/n64/texels.ts` (N64 texel formats) and
`viewer/src/n64/gbi.ts` (the display-list walk). Paths below are under `conker/`.

Three formats:

| format id | assets | what |
|---|---|---|
| `texture` | `tex/N` (US 7760) | the texture pool |
| `particle-texture` | `t/0/N` (US 56) | particle sprite frames |
| `hud-image-ids` | `t/29` (bank 1D) | u16 texture ids of the HUD image panel |

## Texture pool files

A pool file (see [containers.md](containers.md) for the pool itself) is bare texel data. Nothing in it says
its format or size. `texture_getAddress` (`src/game/Texture/TextureLoad/textureload.c`) inflates it into a
buffer of `gTextureSizes[N]` bytes (`level_readTextureSizes` reads them from the rzip headers) and returns its
address. Everything else comes from the code that draws it.

Layout, in order:

1. **Frames.** Usually one. `sprite_loadTexture` (`src/game/Sprite/SpriteDraw/spritedraw.c`) steps
   `frame * (size + size)` bytes into one file for a `Texture` with `frames > 1`, where `size` is the frame in
   16-bit words.
2. **Mip levels** (optional). After the full-size image, each level halves the width and height, down to 1.
   Every row is padded to whole 8-byte TMEM words: an 8x4 CI4 level takes 8 bytes per row, not 4. The display
   lists load the base level and the chain in one `G_LOADBLOCK` and point render tiles 1 and up at the smaller
   levels. Found from the ROM: the files are larger than their base image by exactly such a chain. For example
   a 64x32 CI4 base has 1408 texel bytes, which is 64x32 + 32x16 + 16x8 + 8x4 + 4x2 + 2x1 + 1x1 with padded rows.
   The chain length varies. The index picks the length that fills the file.
3. **Palette** for CI: the last `0x200` bytes (CI8, 256 entries) or `0x20` bytes (CI4, 16 entries).
   `texture_resolveDl` adds `size - 0x200` to the address when bit 22 of a `G_SETTIMG` address is set, and
   `size - 0x20` when bit 23 is set. The entry format is RGBA16 unless the other mode selects `G_TT_IA16`.
   No IA16 palette was seen in the ROM.

**TMEM interleave.** Most pool textures are loaded with `G_LOADBLOCK` and `dxt = 0`: in display lists
(`F3000000 07xxx000`), in `sprite_loadTexture`, in `hud_drawSprite`, in `env_drawSkybox` and at every
code-cited site below. With `dxt = 0` the RDP copies DRAM to TMEM unchanged. The texture sampler swaps the
32-bit words of every odd row (the 64-bit words for 32-bit texels). So these files are stored with their odd
rows already swapped, and the decoder undoes that. The decoded mip levels match their base image, which
confirms the layout and the padding. Not every load is like that: on US the display lists also hold 72
`G_LOADTILE` uses, which read DRAM rows of the `G_SETTIMG` width, unpadded and linear, and 16 block loads with
a non-zero dxt (of 8763). The index reads a texture decided by a `G_LOADTILE` use as linear.

**Stored rows.** A dxt-0 block load copies whole TMEM rows (`line` words of 8 bytes), so a texture's rows are
stored that far apart whatever part of them the tile samples. The index always reads the whole stored row:
a CI4 tile 62 texels wide in a 64-texel line reads as 64 wide (the note says the tile samples 62), and the
1-texel-wide RGBA16 `Texture` of tex 256 (0x100) reads as 4 wide (its rows hold 4 texels, mostly repeats). Only the
row padding of small mip levels (an 8x4 CI4 level has 4 bytes of texels in an 8-byte row, 1x1 levels) is left
unread; it is zero fill in every file and counts as padding.

**TextureDesc fmt 5** (`include/structs.h`): an RGBA16 w×h image followed by an I4 w×h image (I4 rows padded
to 8 bytes). `sprite_loadTexture` loads both in one block and sets tile `tile + 1` to `G_IM_FMT_I, G_IM_SIZ_4b`
at `tmem + w*h/4`. The view shows colour from the RGBA16 image and alpha from the I4 image (the particle
combiner `0,0,0,TEXEL0, 0,0,0,TEXEL1`).

## The texture-info index (`texinfo.ts`)

The index collects candidate readings from evidence, strongest first. A candidate counts only when it uses
every byte of the file, with a mip chain when one is needed.

1. **`.data` structs and code-cited ids** (one rank). The structs name a texture by asset id (`addr < 0x10000000`). These are `TextureDesc`
   `{addr, frameCount, pad5, width, height, fmt, siz}`, `Texture` `{addr, width, height, fmt, siz, frames}`
   and `HudSprite` `{texId, pad4, width, height, fmt, siz}`, in `src/game/Texture/TextureTables/texturetables.c`
   and elsewhere. They are found by scanning `.data` at 4-byte alignment. Because of the exact-size rule,
   chance matches are rare. A `TextureDesc` whose `addr` points into `.data` names a list of `frameCount`
   frame ids; a `frameCount` of 0 is one frame (`sprite_loadTexture` uses frame 0 when `frames == 0`). Lists
   are read for `frameCount` ids only; the lists that code reads past it are code-cited (below). A `HudSprite`
   texture over 0x1000 bytes holds several w×h tiles stacked (`hud_drawSprite` streams them).
   `texturetables.c` is a data-only unit of texture tables, so a `TextureDesc` there whose reading does not fit
   the file is still recorded, as a **misfit**: the view lists it, and it decides nothing (not even through the
   height-from-size rule below, which would otherwise let it outrank a display list that fits). Examples:
   `gEffectTextures[32]` (IA8 64x64) names the 1-byte tex 0x4B8, `D_80091858` (I4 64x64, in the
   `objectlist.c` list) names the 4096-byte tex 0xEBF. One exception decides: a **one-row** desc. A row is a run
   of texels, so a shorter file is the start of the row. `gEffectTextures[120]` is I8 256x1, loaded with
   `math_gfxLoadTextureFrame` by `charactertrail.c` and `ribbontrail.c`; its file tex 0xB39 holds 128 bytes,
   read as I8 128x1 (the load reads the rest of the row from past the file). A desc with `addr` 0
   (`gEffectTextures[94]`) names no texture.
   The code-cited ids (`codetex.ts`) are textures the code names itself and loads with its own
   `gDPSetTextureImage` / `gDPSetTile` / `gDPLoadBlock` / `gDPSetTileSize` calls. They are the link-time
   constants (`texture_getAddress((s32)&D_7FB, ...)`; `undefined_syms.us.txt` has `D_7FB = 0x7FB`), the
   `gHudSprite.texId = &D_891` sites drawn by `hud_drawSprite`, and the s32 id words read by code that sets
   the tile (`gHudDigitTextures`, `gBarTopEdgeTexId`, `gBarBottomEdgeTexId`, `D_80090298`). Examples: tex 0x7FB is
   RGBA16 48x32 (`hud_drawImagePanel`: line 12, tile 0xBC x 0x7C), 0xD14 is RGBA32 32x32 (`hud_drawTeamScores`),
   0xD16 and 0xD17 are CI4 64x64 with a 16-entry palette at +0x800 (`hud_loadIconSheet`), 0x7A4 and 0x7A5 are
   I4 128 wide (`screen_drawLetterbox`; the files hold the 16 rows that the 30-pixel bar samples). Those ids are
   US ids. The other versions number their pools differently, so `CODE_TEXTURE_IDS` maps each one to the
   byte-identical texture of that version. The map was made by comparing the ROMs, and a test checks it. A
   texture that a prototype changed has no entry there (debug: 0x85D-0x85F; ECTS: 16 of the ids).
   Ranked with them (all `code` evidence):
   - **HUD sprite grids** (`hudtex.ts`). `hud_drawSprite` draws a columns × rows grid of the sprite's w×h tiles
     from the first id on (a file over 0x1000 bytes holds several tiles; then the next id), with one dxt-0 block
     load per tile and a render tile of the sprite's format (`hud_setupSpriteTiles`). The ids come from
     `.data`: `gHudIcons` (`src/game/Text/TextQueue/textqueue.c`, `HudIcon {u8 width, height, scale, flags; u8
     *image}`: width × height tiles of `gHudSprite`, RGBA32 32x32, or 16x16 with flag 2; icon 25 adds a pulse
     frame 0-5), found by its shape (the longest run of at least 40 such records); the function statics of
     `hud_drawMenuOverlay` and `hud_drawModeMenuOverlay` (`gMenuStopImages[6]` 3x1, `D_800900D8[8]` 2x1 / 3x1 /
     2x2, `D_800900FC[5]` and `+ 2`, 2x1), found after `gPlaceValues` = {1, 10, ..., 1000000} at +0x20, +0x3C and
     +0x60; and the `HudSprite` structs of `texturetables.c` with the grids their callers draw (`D_800917F8` 5x6,
     `D_80091804` / `D_80091810` 5x2, `D_8009181C` / `D_80091828` 8x3, `D_800917EC` 2x1).
   - **2D screen sprites** (`sprite2dtex.ts`). `sprite_drawImage` cuts a width × height image into tiles of its
     `TextureDesc`'s size, **one texture id per tile**: tile (column i, row j) of frame f is `addr + f * cols *
     rows + i * rows + j`. The last column is narrower and the first row of each column shorter; such a tile is
     stored at its own size, rows a whole number of 8-byte words apart (`sprite_loadTexture`: line = (bytes per
     texel * w + 7) >> 3). Draw flag 1 (`Sprite2DParams.flags & 0x10`) steps by the desc size - 2 and loads
     tiles 2 texels larger. The sites (`fadesprite.c`, `modelbeam.c:beam_showFadeSprite`, `spriteroutines.c`) give
     the image sizes and frames; the descs are read from the ROM. Example: `D_800918DC` (IA8 64x64) drawn 88x88
     in 15 frames is 60 files of 64x24, 64x64, 24x24 and 24x64.
   - **Id tables** of `texturetables.c` read by code with its own tile setup (`CODE_TEXTURE_TABLES`):
     `gBlobShadowTextures[3]` (`blobshadow.c:shadow_drawBlob`, I8 64x64) and `D_80091564[16]` (the motion trail
     textures, `gTrailTexture` RGBA32 16x64), and the four 4-word frame lists of `fontdraw.c:text_drawString`
   (cases 0xB2-0xB5: `D_800916AC`, `D_800916C8`, `D_800916E4`, `D_80091700` say frameCount 3, but the code
   sets `frame = (gTextAnimClock >> 8) & 3`, so frames 0-3 are drawn; RGBA16 16x16). And `D_A48`
   (`overlay.c:screen_drawOverlay`, IA8 64x64).
2. **Bank 1D ids** (see below), drawn through `gHudImagePanelSprite`, which is RGBA16 64x22 in stacked tiles.
3. **Skybox tiles.** `gSkyTextureSets` (`src/game/Env/Sky/sky.c`) is 7 sets of 5 first-tile ids. Each face is
   a 6x12 grid of 64x32 tiles (`gSkyFaces` are 360x360, drawn as 60x30 quads). Each tile is CI8 (palette at
   +0x800) or CI4 (palette at +0x400), with an RGBA16 TLUT (other mode `0x08AC0F`). The size tells the two
   apart: 0xA00 bytes or 0x420 bytes. The table is found by its shape: 7 pointers to the seven 20-byte arrays
   just before it. This also gives the VRAM base of `.data` for EU, debug and ECTS. `env_drawSkyFace` draws six
   more tiles in set 1, face 2, rows 4-6 of columns 2-3 once `D_800DBEAC` is set: `&D_1673[col * 3 + row - 10]`.
4. **Display lists** in retail banks 01, 03, 04, 06, 09, 10 and 11 (matched by `asset.bank` in every version), and the static `Gfx` lists in
   `.data`. `n64/gbi.ts` follows the RDP texture state through every 8-byte aligned command, and rejects
   commands whose reserved bits are set. These commands are used: `G_SETTIMG`, `G_SETTILE`, `G_LOADBLOCK`,
   `G_LOADTILE`, `G_LOADTLUT`, `G_SETTILESIZE`, the TLUT bits of `G_SETOTHERMODE_H` and `G_RDPSETOTHERMODE`.
   At each draw, the walk reports which loaded image feeds which render tile, matched by TMEM address. A draw
   is `G_VTX`, a triangle, a texture rectangle, or one of Conker's own commands `0x10`–`0x1F`. A segment-0
   `G_SETTIMG` address with no flag bits is a texture index (`texture_resolveDl`: the low 22 bits). The tile
   gives the format and the row length, `G_SETTILESIZE` gives the width, and the load gives the height. Many
   model materials use `G_IM_FMT_RGBA` 8-bit or 4-bit tiles with a TLUT. The RDP looks those texels up in the
   TLUT whatever the format says. When the texture's own palette was loaded (a palette-flagged `G_SETTIMG` on
   the same index), the reading is CI.
5. **Segment-bound loads** (`dl-runtime`, `runtimetex.ts`; ranked with the display lists). Game code binds many
   pool textures to a display-list segment (1-15) instead of a segment-0 `G_SETTIMG`. The model decoders run each
   model's display lists with the interpreter (`n64/dl.ts`), which keeps the tile state of every image it
   samples from a segment; the run-time ports (`src/runtime/`, `formats/model/runtime.ts`) say which textures
   the game binds there for that model. Each such texture gets the tile state of each segment image with offset
   0 (a non-zero offset is a mip level or sub-image) as a reading, made the same way as for a segment-0 load
   (`imageReading`; the texture's own palette is its last 0x200 / 0x20 bytes on the same segment, or the
   linked palette segment). The sweep only reads the display-list state and the slots, so it decodes the models
   without texels (`n64/texprovider.ts:withoutTexels`; US: about 0.35 s for the whole index). Bindings that count:
   - characters, segments 6/7 and 10/11: every texture-table entry the eye codes and the expressions select
     (`objectupdate.c:actor_bindSwapTextures`, `face.ts:faceCandidates`). A reading must have the width the
     model's texture table (`ObjTexture {addr, id, width, height}`) records for the texture, and takes the
     table's height (`actor_setTextureScroll` sizes tiles from these fields; a block load of a mip chain reads
     as a taller image). Without that check the segment's other materials, drawn while other code binds other
     textures, would give wrong readings;
   - attachments, segment 6: the hook's textures (`attach.ts`), and `D_800902D0` / `D_800902D4` for the models
     a Tediz holds. The cutscene table `D_80090214` is left out (`seqevents.c`: a part-set event sets
     `att->seg6Id` / `seg7Id` to `D_80090214[texture]`; the cutscene data, not the model, picks the attachment).
     That includes the stand-in an attachment with no hook id shows (the first cutscene choice): it is not
     evidence either. A test checks that no segment-bound evidence cites `D_80090214`;
   - levels: the per-level binds (`level.ts`), the tumbling prop, and per **object model**: its own `gTexAnims`
     row (`prop_animateTexture`: a frame on segment 4, its 16-colour palette on 5), and texture 0x2C1 / 0x1C0 on
     segment 4 with the last 0x200 bytes on 5 for the level models that run behaviour 37
     (`pendulum.c:prop_rampTextureScroll`), found in the level's spawn lists (banks 0x0B and 0x0C/2);
   - bank 9 models whose segments the HUD and text code bind (`CODE_BINDS`): the clock (0xBA, segments 1-4 =
     `&D_11AD + digit`, `playeroverlay.c:hud_drawClock`), the cash model (0xA4, segments 6 and 7 = `&D_507` or
     `&D_508`, `hudoverlay.c:hud_drawModel`), the underwater surface (0xB9, `hud_updateWaterSurface` /
     `hud_drawWaterSurface`: segments 6 and 7 = `D_80090258`, `D_80090264` or `D_80090260`, segments 10 and 11 =
     `D_8009026C` or `D_80090270`, by intensity) and the cash amount effect (0xA5,
     `amounttext.c:text_preDrawCashModel`: `particle_bindSegmentTexture(0xC3, 6 / 7)`, the first id of
     `gEffectTextures[0xC3]`). These walk the file with `n64/texwalk.ts` and read each load from the segment
     (`dlEvidence` with a bound texture). EU numbers bank 9 as US does; the debug prototype has these four
     models one lower (0xA3, 0xA4, 0xB8, 0xB9: found by comparing the files, which have the same size and differ
     in a few texture id bytes; a test checks it). ECTS is left out.
   - Not ported: `modelparticle.c:particle_bindSegmentTexture` for the model particles (`gModelParticleDrawFuncs`,
     index and segment from each spawner's particle data). Every texture it can bind is the first id of a
     `gEffectTextures` entry, and those entries are all scanned as `TextureDesc`s (rank 1), so porting it would
     only add readings to textures that a desc already names.
6. **Texture-table segments** (`dl-table`, a rank of its own below the display lists). `actor_bindSwapTextures`
   is the only code that binds a character's texture table (`gModelTextures`, every entry loaded by
   `model_load`): entries go to segments 6, 7, 10 and 11, and nothing else reads the addresses. So an entry
   the face code does not pick (other code sets `Actor.swapTexture` too: explosions, team colours, cutscenes)
   can only be drawn through one of these segments, at the size the table records. Each segment image of the
   model whose width is the entry's gives a reading; the table check and the exact-size rule must both hold.
   Entries the model's display lists also load through segment 0 are left to those uses.

The ranks are tried in order: tables and code, sky, display lists with segment-bound loads, texture-table
segments. In the first rank that has candidates that fit, the reading with the most uses wins. A use that reads a whole block as one tall image (32x43) counts for the mip reading that explains the
same bytes (32x32 + 16x16 + 8x8 + 4x4). If the use counts tie, the reading whose image is least noisy wins
(`roughness`, below). Either way, the entry is marked **conflicting evidence**. The view shows that as a badge,
and the decode warnings say what each reading had (US: 44 entries, mostly CI8 64x32 against 32x64 from
different models). When a candidate of a rank has the right format and width but the wrong height, and
nothing in that rank fits, the height comes from the file size, and a note says so. Examples are a tile size
that wraps, the leftover tile of a big image, or the letterbox edges above.

**Coverage.** `covered` is the bytes the decode reads: texels, palette. Bytes it does not read are padding
only when they are zero fill. On US every described texture is read or zero padding to the last byte (22,071
bytes of mip-row padding).

**Guesses.** Some textures have no fitting evidence. On US this is 1000 of 7760: 2,302,725 of the 16,305,205
unpacked texture bytes (14.1%; before the segment-bound and code sources: 1674 textures, 26.1%). The rest come
from display lists (3116), segment-bound loads (202), texture-table segments (45), tables (425), code (446) and
sky tiles (2526). For a guess, the index proposes readings that use every byte: first up to six readings of described
textures of the same size, then common shapes (power-of-two widths and the multiples of 8 that the game's tiles
use, such as 24, 40, 44, 48, 96). `decode()` then picks the least noisy one: neighbour differences divided by
the image's spread. A wrong width or format turns into noise.

The guesser is measured in `test/textures.test.ts`. The test guesses every fifth described non-sky texture on US
again, with that texture's own vote taken out of the priors: 724 of 838 (86.4%) come out exactly as the game
reads them, and 87.6% have the right format. One guess in eight is wrong, so guessed readings are **not
counted as covered**. The view shows them with a "guessed" badge and lists the other readings with their scores.

Deciding evidence per version (conflicting: entries whose deciding rank disagreed):

| version | display lists | segment-bound | texture-table segments | tables | code | sky | guessed | conflicting | notes |
|---|---|---|---|---|---|---|---|---|---|
| US | 3116 | 202 | 45 | 425 | 446 | 2526 | 1000 | 44 | |
| EU | 3116 | 202 | 45 | 425 | 448 | 2526 | 1000 | 44 | |
| debug | 3122 | 198 | 45 | 382 | 443 | 2526 | 1092 | 44 | bank 1D is not a flat id list here; `CODE_BINDS` models one lower in bank 9 |
| ECTS | 3151 | 0 | 0 | 457 | 115 | 2520 | 2184 | 47 | banks mean other things; all are scanned for display lists; no retail model formats, so no segment-bound evidence; `texturetables.c` is not found, so no code-cited id tables |

**Structure readings** (`evidence/ciplain.ts`, kind `structure`, the lowest rank). Some files that no use
explains still show their row length. A dxt = 0 `G_LOADBLOCK` copies the file to TMEM unchanged, and the RDP
reads odd TMEM rows with the two 32-bit halves of each 64-bit word swapped (64-bit halves of each 128 bits for
32-bit texels). So the pool stores the odd rows pre-swapped, and which words are swapped repeats every 2 x
stride bytes, from row 0 of each mip level. The palette after the texels goes through `G_LOADTLUT`, which
swaps nothing. The test:
1. Read the file in a format (CI8 or CI4 against its own palette, RGBA16, IA16, IA8, I8, IA4, I4, RGBA32). For
   each 64-bit word, compare how well its texels join their neighbours as stored and with its halves swapped
   (colour differences at the join inside the word and at the join with the word before it).
2. Every reading that uses the whole file (format, a width whose rows fill whole 64-bit words, a height, 1 to
   11 mip levels: 300-450 readings per size) predicts which words are swapped. Its score `z` is the agreement
   of those predictions with the measured preferences, in standard deviations.
3. Emit a reading only when the best one is a single-level CI reading with z >= 7, at least 2 above the best
   reading of another format or row length, at least 1.5 above the best other reading of the same format and
   row length (another height or a mip chain), and when the palette region, read as more rows, does not
   continue the pattern (z < 3).

Calibration (`test/texture-evidence-ciplain.test.ts` runs it on every local ROM). The controls are the textures
the game itself describes (tables, code, sky, display lists, segment-bound loads; not conflicting; up to 8 KB):

| version | controls | read by the test | misread |
|---|---|---|---|
| US | 6716 | 1441 | 0 |
| EU | 6718 | 1441 | 0 |
| debug | 6719 | 1440 | 0 |
| ECTS | 6683 | 1902 | 0 |

The versions share most files, so they are not independent samples. Every non-CI control (RGBA32 613, RGBA16
192, I8 130, IA8 129, I4 64, IA16 12, IA4 11, RGBA16+I4 12 on US) and every mip chain (CI8 238, CI4 157)
abstains. The rule has room on two sides: the nearest misreadings were at a margin of 1 over other formats
(z >= 6: one CI4 32x64 + 4 mips read as CI8 16x64) and at a margin of 0.5 inside the family (mip chains read
as one taller image, such as CI8 32x32 + 6 mips as 32x44). The palette check removes nothing from the controls
at these margins (the palettes of correctly read CI controls score at most 2.8); it is a guard. The other
palette check that was tried, whether the entries above the highest index used are zero, does not separate
formats (IA8 controls use index 255) and is not used. Held out: the 166 twins of the twins-prototypes group
(US guesses whose byte-identical twin or prototype file is decided). Of the 157 whose twin's own proof is not
conflicting, 65 are read and all 65 agree; the first guess of the index agrees for only 112 of all 166.

Conflicting entries are not controls. Where the test reads one (US: 8 of 44), it always picks one of the two
display-list readings. For 3 of them (0x5EB, 0x6D6, 0x1152) it picks CI8 64x32 where the vote picked 32x64.
The debug files behind the twins 0xDDA-0xDDE (debug 0xDFC-0xE00) are entries of the same kind: their twin
reading is the vote's 32x64, and the test reads 0xDDE as 64x32 (the one held-out disagreement).

On US the test reads 327 guessed files: 159 of the ci-plain group, 92 of the sky set 4 blocks (CI8 32x32), 68
twins, 6 of `D_800917BC[7]` (CI4 64x64) and 2 model-table entries (CI8 48x44). In the runs of the ci-plain
group (0x0F1C-0x0F33, 0x0D23-0x0D2B, 0x1215-0x121B, 0x1054-0x105A, ...) every file has its own palette, and
neighbours share only 0-11% of their texel bytes (one pair 39%): they are separate images, not frames. Within
each run, all files the test reads get the same reading. Index build cost: about 1 s per ROM.

Since the structure test (below), the index splits the textures that no use explains in two: guessed, and read
from the file's structure but not counted. Measured: US 673 + 327, EU 673 + 327, debug 707 + 338, ECTS 1294 + 403.
The "guessed" column above predates the split (on US and EU it is the sum of both). Neither kind is counted as covered, so the coverage is the same.

**What is still not counted, and why** (US, 1000 textures, 2,302,725 bytes: 673 guessed, 327 read from their
structure). None of them has a use by the game that fits. Two have a misfit `TextureDesc` (below); the rest have
no use at all.

| group | textures | bytes | why |
|---|---|---|---|
| sky set 4, the two 72-tile blocks between its faces (`gSkyTextureSets[4][0] + 72..143` and `+ 216..287`) | 144 | 221,184 | 1536-byte files, not sky tiles (0xA00 / 0x420). `collision_initMapBackground` preloads (with an expansion pak) and `env_setSky` releases `gSkyTextureSets[set][0] + i` for i < 360, which spans them, but `env_drawSkybox` draws only the five faces: never drawn |
| HUD and front-end id range (0x7BC-0x8B2, 0x96C-0xA31) | 63 | 236,544 | between the HUD grids above (for example 0x98A-0x9B1, 40 files right after the `D_800917F8` 5x6 grid); no `.data` word, constant or code arithmetic in the decomp names them |
| cutscene part-set textures, `D_80090214[0, 1, 2, 4]` (0x1063, 0x1065, 0x1064, 0x1C0C) | 4 | 6,688 | `seqevents.c` (event type 0xD, actions 2 and 3) sets `att->seg6Id` / `seg7Id` of the attachment of part set `value + 1` to `D_80090214[texture]`. Which attachment model draws them is cutscene data; that is not ported, so no tile state reads them. `D_80090214[3]` (0x1066) is decided by a segment-0 load |
| named by a `TextureDesc` that does not fit the file | 2 | 4,097 | 0x4B8: `gEffectTextures[32]` (IA8 64x64) for a 1-byte file. 0xEBF: `D_80091858` (I4 64x64, `objectlist.c` lists it) for 4096 bytes, twice what the desc reads. The code proves the format of the first 2048 bytes only, so the file stays guessed |
| `D_800917BC[7]` (0x14D-0x153) | 7 | 14,560 | a static array of `texturetables.c` that no code reads (`D_800917B8`, the word before it, is read by `uvwobble.c` and `levelsetupdinoarena.c`) |
| other | 780 | 1,819,652 | no `texturetables.c` word names them, so no table-driven bind can reach them (the particle, water, cutscene, blob shadow and trail binds all read their ids there); no link-time texture constant of the C names them (every `&D_xxx` id is decided); no display list of any bank loads them. Four are 1-byte files (0x40B, 0x40C, 0xBF6, 0xFB2) |
| ci-plain: unreferenced single-level files whose size fits a CI image and its palette (2560, 2080, 1536, 768, 2624, 1056, 4608 and 160 bytes; 379 ids, part of "other") | 220 | 478,912 | the structure test (below) abstains: another format or row length scores within 2 standard deviations (93), the best reading is not a single-level CI reading (51), another height or mip chain of the same row length scores within 1.5 (41), or the swap pattern is too weak (z < 7: 35). Sizes: 115 x 2560, 56 x 2080, 32 x 1536, 10 x 768, 3 x 2624, 3 x 1056, 1 x 160 |
| ci-plain, read from the structure but not counted | 159 | 389,088 | decided by the structure test (`structure`): 83 CI8 32x64, 34 CI8 64x32, 27 CI4 64x64, 8 CI8 32x32, 2 CI8 48x44, 2 CI8 64x64, 2 CI8 16x128, 1 CI8 16x64. Not guessed any more, but a structure reading counts as covered only with a never-loaded proof, which none has yet (badge "not proven") |

Unused-looking textures stay uncounted: their format is not proven by a use, and nothing proves yet that the game never loads them. A structure reading is never used as a prior for the guesses of other files (`sizePriors`).

## Particle sprite textures (bank 00)

`sprite_loadParticleTextures` (`src/game/Sprite/LevelSpriteSetup/levelspritesetup.c`) reads file
`rom_findPath(0, id)`. Its layout comes from `gParticleTexInfos[id]` (`src/game/Swarm/SwarmReset/swarmreset.c`,
69 `ParticleTexInfo` of 10 bytes `{flags, frameCount, frameSize, scaleX, scaleY, width, unk9}`). The file holds
`frameCount` frames of `frameSize` bytes (`levelsprites.c` sets `gSpriteTypeFrames[type*26 + k]` frameSize
apart). A frame is an RGBA16 w×h image and then an I4 w×h image (alpha). `sprite_drawBillboard` loads the frame
with `gDPLoadTextureBlock(RGBA16, w, (h*5+3)>>2)`, and tile 1 is I4 at `tmem = w*h/4`. The height follows from
the t extent `((frameSize / w) << 6) / 5`, so h = frameSize·2 / (5·w): 0xDC0 is 32x44, 0xA00 is 32x32,
0x500 is 16x32, 0xF00 is 48x32.

That load has a non-zero dxt, so the RDP swaps the odd *load* lines (2w bytes) while the sampler swaps the odd
*tile* rows. The decoder simulates both (`blockLoad`, then the interleaved tile read). The RGBA16 part comes out
linear, and the I4 part is unscrambled correctly. Row 0 is the bottom of the sprite: `tc (0,0)` is at the base
vertex. The view flips the image so it stands upright.

`gParticleTexInfos` is found by its shape: the offset where every bank-00 file is exactly
`frameSize * frameCount` bytes. On US the known address is checked first.

## HUD image panel ids (bank 1D)

`hud_drawImagePanel` (`src/game/Hud/HudOverlay/hudoverlay.c`) loads `rom_loadPathTo(&table, 1, 0x1D)` as a
`u16` array. Image `index` is texture `table[index]` when `index < size / 2`. Id 0 leaves
`gHudImagePanelSprite.texId` NULL, so nothing is drawn. US has 72 entries.

## Exports

- Texture: PNG of each frame, `_mipK.png` for each mip level, and `_palette.png` (a 1-pixel-high strip) for CI.
- Particle: one PNG per frame.
- HUD ids: JSON.
- **Export all** (topbar, Library category rows and the start panel) streams one zip with fflate's `Zip`.
  It contains `category/<asset id>.<ext>`, or a folder per asset when there are several files, plus
  `manifest.json`. Every asset goes in except verified 00/FF padding: the leftover pieces (bytes nothing
  explains yet) and the other `meta` pieces go in as raw `.bin`. For each asset it uses the first exporter of its format, or the raw unpacked `.bin` when
  the format has none. The stored `.rzip` originals can be added as an option. It writes through
  `showSaveFilePicker` when the browser has it, and otherwise collects a Blob.

## Open questions

- US bank-00 entries 40–45 are stored without rzip, but `sprite_freeTypeTextures` passes every particle file
  to `boot_decompress`. Are those resources never used, or does another path load them?
- `ParticleTexInfo.unk9` is 5 for the two 16-pixel-wide resources (7 and 63) and 0 elsewhere. It may be a
  `TextureDesc`-style fmt (5 = colour plus I4), but the code does not read it.
- Why are some mip chains cut short? 32x64 CI4 files stop at 2x4, but 64x32 CI4 files go down to 1x1.
- Conker's microcode commands `0x10`–`0x1F` (and the vertex-colour-like words after them) are only treated as
  "draw here". Their encoding is not decoded.
- 994 of the 1000 guessed textures on US (12.9% of the files) have no use that the decomp shows (see above; the other 6 are the cutscene part-set textures and the two misfits). The ones that sit in the
  HUD id range could be drawn by code that computes ids the decomp does not show as constants; the rest look
  like left-over art. A `tools/dyntrace` run that logs `texture_getAddress` ids per level would settle it.
- `dl-table` readings assume that the other writers of `Actor.swapTexture` (`actorexplode.c`, the multiplayer
  team colours, cutscene events) store texture-table indices, as `actor_bindSwapTextures` reads them. Porting
  those writers would turn these into `dl-runtime` evidence.
- The 2D sprite sites (`sprite2dtex.ts`) and `CODE_BINDS` copy image sizes, frames and bank-9 model numbers from
  the US C. The debug numbers of the `CODE_BINDS` models come from comparing files, not from debug code.
- The cutscene part-set binds (`D_80090214`) could become evidence: the cutscene timeline already decodes the
  events (`formats/cutscene/timeline.ts`, type 13), and `formats/anim/instance.ts` maps part sets to bank 9
  models (`partsets.c`). Reading each event's model with its segment 6 / 7 tile state would decide 4 textures.
- The tile of the last column of a 2D sprite with a border (`beam_showFadeSprite`) loads `w * h` texels while the
  render tile reads rows a whole word long; the files are stored at the rounded width, so the reading counts the
  whole file.
- 16 display-list block loads on US have a non-zero dxt that does not match the tile's line (for example dxt
  132, about 15.5 words, with a 4-word line). The RDP then swaps odd *load* lines that are not tile rows. The
  index reads such textures as linear, which may be wrong for them. `blockLoad` could simulate them.
- `ringeffect.c` loads `gEffectTextures[67]` as a CI4 mip chain (tiles 1-5) under an IA4 render tile at TMEM
  0xBC. That texture is already decided by its `TextureDesc`; the mixed tile setup is not modelled.
- ECTS particle files 17 and 18 hold 6 and 8 frames where `gParticleTexInfos` says 5. The decoder shows the extra
  frames but leaves them uncovered, since `sprite_setupParticleSlot` draws only `frameCount` of them (14080 bytes).
