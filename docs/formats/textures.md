# Textures

Decoders: `viewer/src/formats/texture/` (`texinfo.ts` builds the texture-info index from the evidence sources
`codetex.ts`, `hudtex.ts`, `sprite2dtex.ts` and `runtimetex.ts` and from the evidence modules of `evidence/`,
`decode.ts` turns bytes into images, `index.ts` holds the format modules), `viewer/src/n64/texels.ts` (N64
texel formats) and `viewer/src/n64/gbi.ts` (the display-list walk). Paths below are under `conker/`.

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
   `objectlist.c` list) names the 4096-byte tex 0xEBF. Two exceptions decide:
   - A **one-row** desc. A row is a run of texels, so a shorter file is the start of the row.
     `gEffectTextures[120]` is I8 256x1, loaded with `math_gfxLoadTextureFrame` by `charactertrail.c` and
     `ribbontrail.c`; its file tex 0xB39 holds 128 bytes, read as I8 128x1 (the load reads the rest of the row
     from past the file).
   - A file **shorter than one row** of the desc's image. All its texels are in row 0, whatever the row length,
     so the reading does not depend on the width. Tex 0x4B8 (one byte) is texel 0 of `gEffectTextures[32]`'s
     IA8 image: IA8 1x1 (stride 1). The load reads the rest of the image from past the file.

   The census decides 0xEBF (see "Load census": its desc is its only load path, and the bytes after frame 0
   are never read). A desc with `addr` 0 (`gEffectTextures[94]`) names no texture.
   The code-cited ids (`codetex.ts`) are textures the code names itself and loads with its own
   `gDPSetTextureImage` / `gDPSetTile` / `gDPLoadBlock` / `gDPSetTileSize` calls. They are the link-time
   constants (`texture_getAddress((s32)AssetSym_07FB, ...)`; `conker/assetsyms.us.txt` has `AssetSym_07FB = 0x7FB`), the
   `gHudSprite.texId = AssetSym_0891` sites drawn by `hud_drawSprite`, and the s32 id words read by code that sets
   the tile (`gHudDigitTextures`, `gBarTopEdgeTexId`, `gBarBottomEdgeTexId`, `D_80090298`). Examples: tex 0x7FB is
   RGBA16 48x32 (`hud_drawImagePanel`: line 12, tile 0xBC x 0x7C), 0xD14 is RGBA32 32x32 (`hud_drawTeamScores`),
   0xD16 and 0xD17 are CI4 64x64 with a 16-entry palette at +0x800 (`hud_loadIconSheet`), 0x7A4 and 0x7A5 are
   I4 128 wide (`screen_drawLetterbox`; the files hold the 16 rows that the 30-pixel bar samples). Those ids are
   US ids. The other versions number their pools differently, so `CODE_TEXTURE_IDS` maps each one to the
   byte-identical texture of that version. The map was made by comparing the ROMs, and a test checks it. A
   texture that a prototype changed has no entry there (debug: 0x85D-0x85F; ECTS: 16 of the ids). A prototype gets
   the code reading only where its own code draws the texture: `test/texture-evidence-census-proto.test.ts` finds the
   link-time constant (or the `.data` word that the drawing function reads) of every entry in that ROM's code, and
   the tile setup words after the US constant around it. ECTS has the bytes of US 0x7FB (ECTS 0x7F5) and 0x89C (ECTS
   0x848) but no such draw: no `hud_drawImagePanel` and no `hud_drawStartupScene` (`CODE_TEXTURES_NOT_DRAWN`), so those two
   readings would be weak there. ECTS code of its own draws `0x848 + ((gTotalTicks >> 2) & 7)` at 0x151CD598 with
   `G_IM_FMT_RGBA`, `G_IM_SIZ_32b`, a `G_LOADBLOCK` of 256 texels and a 16x16 tile: ECTS 0x848-0x84F are RGBA32
   16x16, kind `code` (`PROTO_CODE_TEXTURES`; the test checks the words).
   Ranked with them (all `code` evidence):
   - **HUD sprite grids** (`hudtex.ts`). `hud_drawSprite` draws a columns × rows grid of the sprite's w×h tiles
     from the first id on (a file over 0x1000 bytes holds several tiles; then the next id), with one dxt-0 block
     load per tile and a render tile of the sprite's format (`hud_setupSpriteTiles`). The ids come from
     `.data`: `gHudIcons` (`src/game/Text/TextQueue/textqueue.c`, `HudIcon {u8 width, height, scale, flags; u8
     *image}`: width × height tiles of `gHudSprite`, RGBA32 32x32, or 16x16 with flag 2; icon 25 adds a pulse
     frame 0-5), found by its shape (the longest run of at least 40 such records); the function statics of
     `hud_drawMenuOverlay` and `hud_drawModeMenuOverlay` (`gMenuStopImages[6]` 3x1, `gModeMenuPageImages[8]` 2x1 / 3x1 /
     2x2, `gModeMenuListImages[5]` and `+ 2`, 2x1), found after `gPlaceValues` = {1, 10, ..., 1000000} at +0x20, +0x3C and
     +0x60; and the `HudSprite` structs of `texturetables.c` with the grids their callers draw (`D_800917F8` 5x6,
     `gDemoScreenSprite` / `gDemoScreenPulseSprite` 5x2, `D_8009181C` / `D_80091828` 8x3, `D_800917EC` 2x1). ECTS draws neither the
     menu statics of the US layout (its tables have another layout; `hudfront.ts` reads the one draw its code makes)
     nor `D_800917EC`, so those give no reading there (`hudtex.ts` `HUD_US_MENU_LAYOUT`, `HUD_SPRITES_NOT_DRAWN`).
   - **2D screen sprites** (`sprite2dtex.ts`). `sprite_drawImage` cuts a width × height image into tiles of its
     `TextureDesc`'s size, **one texture id per tile**: tile (column i, row j) of frame f is `addr + f * cols *
     rows + i * rows + j`. The last column is narrower and the first row of each column shorter; such a tile is
     stored at its own size, rows a whole number of 8-byte words apart (`sprite_loadTexture`: line = (bytes per
     texel * w + 7) >> 3). Draw flag 1 (`Sprite2DParams.flags & 0x10`) steps by the desc size - 2 and loads
     tiles 2 texels larger. The sites (`fadesprite.c`, `modelbeam.c:beam_showFadeSprite`, `spriteroutines.c`) give
     the image sizes and frames; the descs are read from the ROM. Example: `D_800918DC` (IA8 64x64) drawn 88x88
     in 15 frames is 60 files of 64x24, 64x64, 24x24 and 24x64.
   - **Id tables** of `texturetables.c` read by code with its own tile setup (`CODE_TEXTURE_TABLES`):
     `gBlobShadowTextures[3]` (`blobshadow.c:shadow_drawBlob`, I8 64x64) and `gTrailTexIds[16]` (the motion trail
     textures, `gTrailTexture` RGBA32 16x64), and the four 4-word frame lists of `fontdraw.c:text_drawString`
   (cases 0xB2-0xB5: `gTextIconB2Texture`, `gTextIconB4Texture`, `gTextIconB3Texture`, `gTextIconB5Texture` say frameCount 3, but the code
   sets `frame = (gTextAnimClock >> 8) & 3`, so frames 0-3 are drawn; RGBA16 16x16). And `AssetSym_0A48`
   (`overlay.c:screen_drawOverlay`, IA8 64x64).
2. **Bank 1D ids** (see below), drawn through `gHudImagePanelSprite`, which is RGBA16 64x22 in stacked tiles. Not on
   ECTS: its code has no `hud_drawImagePanel` draw (`protocensus.ts` `drawsImagePanel`), so there bank 1D names no use.
3. **Skybox tiles.** `gSkyTextureSets` (`src/game/Env/Sky/sky.c`) is 7 sets of 5 first-tile ids (9 sets in ECTS,
   see "Load census of the prototypes"). Each face is
   a 6x12 grid of 64x32 tiles (`gSkyFaces` are 360x360, drawn as 60x30 quads). Each tile is CI8 (palette at
   +0x800) or CI4 (palette at +0x400), with an RGBA16 TLUT (other mode `0x08AC0F`). The size tells the two
   apart: 0xA00 bytes or 0x420 bytes. The table is found by its shape: pointers to the 20-byte arrays just
   before it, 7 of them or more (the largest count that has the shape). This also gives the VRAM base of `.data` for EU, debug and ECTS. `env_drawSkyFace` draws six
   more tiles in set 1, face 2, rows 4-6 of columns 2-3 once `gSkyReplaceTiles` is set: `&AssetSym_1673[col * 3 + row - 10]`.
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
     a Tediz holds. The cutscene table `gCutsceneAttachTexIds` is left out (`seqevents.c`: a part-set event sets
     `att->seg6Id` / `seg7Id` to `gCutsceneAttachTexIds[texture]`; the cutscene data, not the model, picks the attachment).
     That includes the stand-in an attachment with no hook id shows (the first cutscene choice): it is not
     evidence either. A test checks that no segment-bound evidence cites `gCutsceneAttachTexIds`;
   - levels: the per-level binds (`level.ts`), the tumbling prop, and per **object model**: its own `gTexAnims`
     row (`prop_animateTexture`: a frame on segment 4, its 16-colour palette on 5), and texture 0x2C1 / 0x1C0 on
     segment 4 with the last 0x200 bytes on 5 for the level models that run behaviour 37
     (`pendulum.c:prop_rampTextureScroll`), found in the level's spawn lists (banks 0x0B and 0x0C/2);
   - bank 9 models whose segments the HUD and text code bind (`CODE_BINDS`): the clock (0xBA, segments 1-4 =
     `AssetSym_11AD + digit`, `playeroverlay.c:hud_drawClock`), the cash model (0xA4, segments 6 and 7 = `AssetSym_0507` or
     `AssetSym_0508`, `hudoverlay.c:hud_drawModel`), the underwater surface (0xB9, `hud_updateWaterSurface` /
     `hud_drawWaterSurface`: segments 6 and 7 = `gHudWaterTexIdLow`, `gHudWaterTexIdMid` or `gHudWaterTexIdHigh`, segments 10 and 11 =
     `gHudWaterSecondTexIdLow` or `gHudWaterSecondTexIdHigh`, by intensity) and the cash amount effect (0xA5,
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
   Entries the model's display lists also load through segment 0 are left to those uses. **Padded rows:** a
   table width that does not fill whole 64-bit TMEM words is stored padded, so a tile whose row is the padded
   table width also fits. The 44x44 CI8 eye textures (0x514, 0x515, 0xA38 on US) are read with the model's
   CI8 48x44 tile (`line` 6, 48-byte rows; 48 x 44 + 0x200 = 2624 bytes, the palette at +2112); the last 4
   columns of each row are the padding. The same rule holds for segment-bound loads that carry a table size.
7. **Evidence modules** (`evidence/`). The seam is `evidence/types.ts`. The list is `EVIDENCE_MODULES` in
   `texinfo.ts`. The index runs each module after the sources above, before it resolves the readings. A module
   returns three things:
   - **Readings.** A reading gives the format, size and palette of a texture, with an evidence kind and a citation.
     A reading can have an unread tail (`tail`): it then covers the first `tail.at` bytes, and the proof says why
     no load of the game reads the rest.
   - **Load statuses** (optional). `loaded` means that a trace saw the game load the texture. `never-loaded`
     means that every path to a load is listed and excluded. `loaded-never-drawn` means that the game loads the
     texture and no draw reads it. Each status has its proof. A status alone decides no format.
   - **Doubts** (optional). A doubt is a known reason why a weak reading of a texture is ambiguous.

   Three modules port one more use by the game. Their readings have the kinds of the ranks above.

   **Named stragglers** (`evidence/named.ts`):
   - *Cutscene eye codes.* `seqevents.c` event 9 sets `Actor.eyeCode[u.eye.index] = value + 10`. Then
     `objectupdate.c:actor_bindSwapTextures` puts texture-table entry `eyeCode - 10` on segment 6 (eye 0) or
     7 (eye 1). The module reads that entry with the tile of the cutscene actor's model on that segment. It uses
     the table size and accepts padded rows. Kind `dl-runtime`. Index 2 (one US event) writes `blinkTimer`
     and binds nothing.
   - *Cutscene part sets.* Event 0xD actions 2 and 3 call `attach_find(obj, value + 1, 0)`. That call returns
     the newest attachment of the part set. `collision_createPartSet` adds the parts in order, and `attach_add`
     puts each one at the head of `gAttachments`. The event sets `seg6Id` or `seg7Id` of that attachment to
     `gCutsceneAttachTexIds[u.partSet.texture]`. The index is not bounded: 5 and 6 read `gAttachCashLowTexId` and `gAttachCashHighTexId`.
     `attach_draw` binds the id to segment 6 or 7 of that bank 9 model. `gPartSets` is found in `.data` by its
     shape (US 0x80086CC4). It is not found on debug and ECTS, so they get no part-set readings. The US picks
     are these. t/6/4/9 picks indices 0 and 3 for set 74 (model 0x2F). t/6/6/38 and t/6/20/4 pick indices 5
     and 6 for set 59. t/6/37/9 picks index 4 for set 172 (model 0x8D). This decides 0x1063 (CI8 32x32, t/9/47 segments 6 and 7) and
     0x1C0C (CI4 64x64, t/9/141 segment 6). Caveat: t/6/37/9 does not create set 172 itself. The actor must
     wear the set already for that bind. Kind `dl-runtime`.
   - *The swarm model pair.* `modelslots.c:swarm_loadModelPair(8)` (`swarm_spawnEffect` type 6) gives slot 9
     the `displayList` of slot 8. `swarm_callModelSecondDl` calls the second display list of slot 9. Then
     `swarmactor.c` draws the `displayList` of the slot. The second list of slot 9 (t/9/182 on US, slot + 0xAD)
     only loads 0xCDE (RGBA16, 2048 texels), sets the tile (64x32) and ends. The triangles of slot 8 draw it.
     Kind `dl`. A sweep of every bank finds no other list that ends with a load pending
     (`test/texture-evidence-named.test.ts`).
   - *Load statuses* (US and EU: the proofs are about the US code, and EU has the same readers, see "The census
     on EU"). `gCutsceneAttachTexIds[1, 2]`: only
     `seqevents.c` reads the table, and no part-set event of a cutscene file picks these entries.
     `partSetPicks` reads every event list. `D_800917BC[7]` (0x14D-0x153): the array is static in
     `texturetables.c`, no code reads it, and no `.data` word points into it. The `gTexAnims` frame lists
     `D_8009177C[15]` and `D_800917D8[3]` end before it and start after it. No model texture table and no
     segment-0 load names these ids. A dyntrace sweep (`tools/dyntrace/tex100-named.tsv`) sees none of them
     loaded.

   **HUD and front end** (`evidence/hudfront.ts`). A dyntrace sweep saw 51 distinct `hud_drawSprite` calls on
   US (`tools/dyntrace/hudfront-probes.tsv`). The runs were attract mode, the front end with scripted presses,
   the pause menu and M0-M12. Each call is a reading of kind `code` (`HUD_TRACE_DRAWS`, numbers only). All of
   them agree with the index, so they are a positive control. On ECTS, the `hud_drawModeMenuOverlay` of that
   ROM draws entry 6 of its page-image table (ECTS tex 0x81E) as a 3x1 grid of `gHudSprite` (RGBA32 32x32).
   That is kind `code` on ECTS. The same bytes are US and EU 0x829-0x82B and debug 0x846-0x848. No code
   draws them there, so the kind is `prototype` (below).

   **Load census** (`evidence/census.ts`, more below). It gives the load statuses of every US and EU texture. It
   has three readings (EU ids: 0xBCC, 0xBBA, 0xEC1). They are for textures whose every load path the census lists, where every path draws the
   texture with one tile:
   - Bank 1D entry 6 (US 0xBCA), kind `code`, with an **unread tail**. `hud_drawImagePanel` draws it with
     `gHudImagePanelSprite` (RGBA16 64x22, 1 x 2 tiles). The file is over 0x1000 bytes, so the two tiles come from
     it: rows 0-43. As the second tile of the entry before it (a failed load, below) it gives rows 0-21. The census
     finds no other source of the id, so no load reads bytes 5632-8063 of the 8064: the reading is RGBA16 64x44, and
     the rest is dead. Where the reachable set has another source of the id (debug 0xBED: a `.data` word or a
     G_SETTIMG of the supersets), the rows after 44 are only not counted (the unread-tail rule, below).
   - Tex 0xBB8, kind `code`, with an **unread tail**. Only the image panel reaches it: it is the id after bank 1D
     entries 41 and 46 (0xBB7). 0xBB7 is over 0x1000 bytes, so the second tile normally comes from 0xBB7 itself. But
     when the load of the first tile fails, `texture_getAddress` returns 0x80000000 and does not write `remaining`, so
     `hud_drawSprite` can step `texId` on. Then the second tile loads 0xBB8 and draws it as RGBA16 64x22 (rows
     0-21): one `G_LOADBLOCK` of 2816 bytes. The reading is RGBA16 64x22, and bytes 2816-5631 are dead.
   - Tex 0xEBF, kind `table`, with an **unread tail** (`Reading.tail`). Its only load path is `D_80091858` =
     {0xEBF, frameCount 1, I4 64x64}, and its only pointer is `gEffectAnimTextures[66]`. Every `TextureDesc`
     load goes through `spritedraw.c:sprite_setSharedTexture`. That function takes `addr` itself as the id
     when it is below 0x10000000, whatever the frame. Then `sprite_loadTexture` loads frame 0: one
     `G_LOADBLOCK` of 64 x 64 4-bit texels. So the first 2048 bytes are I4 64x64, and the game never reads
     bytes 2048-4095. The decode reports them as dead data (`Decoded.dead`), not as decoded. The view shows a
     "dead tail" badge. `SINGLE_ID_DESC_TAILS` lists the desc; the census checks that the desc's addr word is
     the only source of the id.
8. **Weak kinds** (`WEAK_KINDS` in `evidence/types.ts`). They are two ranks below every use by the game. They
   say how a file reads, not that the game reads it.
   - `same-bytes` and `prototype` (one rank). A byte-identical copy of the file is decided by a use. The copy is
     in this ROM (`same-bytes`) or in another version (`prototype`). `evidence/twins.ts` holds the table for
     US, and `hudfront.ts` holds the three files above. See "Twins".
   - `structure` (the lowest rank). This is a test on the bytes alone. Three tests exist. `evidence/sky4.ts`
     tests the tile overlaps and palettes of the sky set 4 blocks. `evidence/mipchain.ts` tests that the levels
     of a mip chain agree. `evidence/ciplain.ts` tests the odd-row word swap of a CI image. One more
     file, 0x47D, is read like 0x481 (`twins.ts`). The two share the palette and all but 2 texel bytes. Each
     test gives a reading only above margins that were calibrated on the textures the game describes.

The ranks are tried in order: tables and code, sky, display lists with segment-bound loads, texture-table
segments, twins and prototypes, structure. In the first rank that has candidates that fit, the reading with the
most uses wins. Some uses read a whole block as one tall image (32x43). Such a use counts for the mip reading that explains
the same bytes (32x32 + 16x16 + 8x8 + 4x4). If the use counts tie, the reading whose image is least noisy wins
(`roughness`, below). Either way, the entry is marked **conflicting evidence**. The view shows that as a badge,
and the decode warnings say what each reading had (US: 44 entries, mostly CI8 64x32 against 32x64 from
different models). Sometimes a candidate of a rank has the right format and width but the wrong height, and nothing in that
rank fits. Then the height comes from the file size, and a note says so. Examples are a tile size
that wraps, the leftover tile of a big image, or the letterbox edges above.

**The unread-tail rule.** A use reads only the rows that its load reads. When the height comes from the file size
and every use of that shape (format, width, row length) reads fewer rows than the file holds, the rows after them
are read by no use found (`TexIndexEntry.unreadRows`). They are not counted as decoded, and they are not dead data
either, because nothing proves that no load reads them; the view shows a "not counted" badge with the byte range.
Where a proof exists that every load path reads only a prefix (the census readings above, `Reading.tail`), the
prefix counts and the tail is identified dead data. On US and EU five readings have unread rows (4,256 bytes):
tex 0 (CI8 32x32, a load of rows 0-4), 0x475 and 0xDC5 (CI4 32x126, rows 0-63), 0xA81 (CI8 32x52, rows 0-31) and
0xAAD (RGBA32 32x22, rows 0-15), at the EU ids 0, 0x475, 0xA83, 0xAAF and 0xDC7. Debug has the same five, 0x1C94
(IA8 64x128, rows 0-63) and its bank 1D entry 6, 0xBED (10,784 bytes); ECTS the same five and 0xA3E (CI8 32x80,
rows 0-31; 5,792 bytes). `test/textures.test.ts` checks the totals.

**The counting rule for weak kinds.** Some textures are decided only by a weak kind. Such a texture is counted
as covered only with these two proofs (`texinfo.ts`, and `loadVerdict` in `evidence/types.ts`):

1. *The game never draws it.* A load status says `never-loaded` or `loaded-never-drawn`, with a proof.
   `loaded-never-drawn` agrees with `loaded` and says more, so it wins over `loaded`. A `never-loaded` status
   against a status that says the game loads the texture is a contradiction. Then nothing is proven, and the
   index records an issue. No texture has one. The rule needs this proof because a loaded texture can have a
   draw with a tile that the weak evidence does not know.
2. *The reading is unambiguous.* All weak readings that fit the file agree (a twin and the structure test, for
   example). The deciding rank has no conflict. No module has a doubt. `twins.ts` gives a doubt for the ten
   files whose byte-identical copies are read in two ways by one ROM.

With the two proofs, the entry holds the proof text (`TexIndexEntry.unused`) and the view shows "unused by the
game". Without them, the entry holds the reason (`uncounted`), the view shows a "not counted" badge, and
`decode()` reports no covered bytes. A reading that only a weak kind decides is never a prior for the guesses
of other files (`sizePriors`). That is true for counted and for uncounted readings: priors are readings that the
game describes. A load status is a proof about the code of one version. US has the census of the decomp and the
traces. EU gets the static US proofs, because its code is the US code relinked ("The census on EU"). The debug and
ECTS prototypes have a census of their own code ("Load census of the prototypes"). It proves few textures unused
yet, so on the prototypes most weak readings are shown and not counted.

**Coverage.** `covered` is the bytes the decode reads: texels, palette. Bytes that it does not read are padding only for zero fill. On US every described texture is read or zero padding to the last byte (22,071
bytes of mip-row padding).

**Guesses.** Some textures have no fitting evidence. On US this is 493 of 7760 textures. They hold
1,259,620 of the 16,305,205 unpacked texture bytes (7.7%). Before the evidence modules it was
1000 textures (14.1%). Before the segment-bound and code sources it was 1674 textures (26.1%). For a guess, the
index proposes readings that use every byte. First come up to six readings of described textures of the same
size. Then come common shapes: power-of-two widths and the multiples of 8 that the tiles of the game use, such
as 24, 40, 44, 48 and 96. `decode()` then picks the least noisy one: neighbour differences divided by the
spread of the image. A wrong width or format turns into noise.

The guesser is measured in `test/textures.test.ts`. The test guesses every fifth described non-sky texture on US
again, with the vote of that texture taken out of the priors. 723 of 840 (86.1%) come out exactly as the game
reads them, and 86.9% have the right format. One guess in seven is wrong, so guessed readings are **not
counted as covered**. The view shows them with a "guessed" badge and lists the other readings with their scores.

**Identified dead data** (the owner's decision of 2026-11-29). A texture counts as identified dead data when both of
these are true:

1. Its load statuses prove that the game never draws it (`loadVerdict(...).notDrawn`: a `never-loaded` or
   `loaded-never-drawn` status with a proof, and no contradiction).
2. Its reading is guessed, or read and not counted (`uncounted`): no evidence fixes its format.

The decoder then reports the whole file in `Decoded.dead`, and the coverage report gives those bytes the status
`dead`. Dead data counts as **identified, never as decoded**: the reading that the view shows stays a guess, and the
view gives the badge "dead data · format not proven". It is not padding: padding is filler or proven-unused bytes
whose content is known, and it counts as decoded. Use `dead` only under this rule: proven-unused bytes whose
content is known are padding, and a wider use of `dead` needs the maintainer's decision first. The same holds for
the **unread tail** of a file whose only load path reads a prefix of it (`Reading.tail`, `TexIndexEntry.unreadTail`:
the reading covers the prefix and counts as decoded, the decode reports the tail as dead, and the view shows a
"dead tail" badge). Rows that no use found reads, without such a proof, are in no list (the unread-tail rule above). A texture that the game loads, or may load, is never dead data because no use was found: it
needs a proof that no draw reads it. `test/deaddata.test.ts` checks both directions on every version. On US and on
EU, 486 textures (1,252,836 bytes) are dead data: 484 of the 493 guessed textures and 2 of the 3 that are read and
not counted. All 486 are proven never loaded. Three unread tails are dead too (7,296 bytes): 0xEBF after its
2,048 bytes, 0xBB8 after 2,816 and 0xBCA after 5,632 (EU 0xEC1, 0xBBA, 0xBCC). The other 10
(14,528 bytes) are the character texture-table entries: 5 are loaded, and 5 have no load status.

The table gives the deciding evidence for each version. The "weak" columns count the textures that only a twin,
a prototype or the structure of the file decides. Conflicting: entries whose deciding rank disagreed.

| version | display lists | segment-bound | texture-table segments | tables | code | sky | weak, counted | weak, not counted | guessed | conflicting | notes |
|---|---|---|---|---|---|---|---|---|---|---|---|
| US | 3117 | 218 | 34 | 427 | 448 | 2526 | 494 | 3 | 493 (484 dead) | 44 | load proofs from the decomp and the dyntrace sweep |
| EU | 3117 | 218 | 34 | 427 | 450 | 2526 | 494 | 3 | 493 (484 dead) | 44 | the US load proofs carried to the EU code ("The census on EU"); code +2: the two EU-only HUD icons (EU tex 0x8B2, 0x8B3) |
| debug | 3123 | 216 | 34 | 426 | 444 | 2526 | 14 | 378 | 647 (43 dead) | 44 | load proofs from its own code (few: the icon index and the menu table indices are not bounded yet). `CODE_BINDS` models one lower in bank 9. No `gPartSets` (no part-set readings). No twin table, so the weak readings are structure readings |
| ECTS | 3152 | 208 | 37 | 457 | 343 | 3240 | 11 | 316 | 663 (37 dead) | 47 | load proofs from its own code (few: the icon index and the menu table indices are not bounded yet). 9 sky sets. Banks mean other things, and all are scanned for display lists. No `gPartSets`. The cutscene eye codes (`named.ts`) read the ECTS cutscene files that explorer-3 decodes, so 11 texture-table segments are `dl-runtime`. No `hud_drawImagePanel`: bank 1D gives no reading (26 fewer `table` readings). Code readings only where its own code draws (0x7F5 is not one; 0x848-0x84F come from its own setup) |

"Dead" in the guessed column counts the guessed textures that the game provably never draws: identified dead
data. On US and EU, 2 of the 3 readings that are not counted are dead data too (486 in all). `npm run coverage`
gives these shares (texture bytes: of the unpacked bytes of the pool):

| version | texture bytes decoded | texture bytes dead | texture bytes identified | whole ROM identified | whole ROM decoded |
|---|---|---|---|---|---|
| US | 92.16% | 7.73% | 99.88% | 99.98% | 95.49% |
| EU | 92.16% | 7.73% | 99.88% | 99.98% | 95.49% |
| debug | 85.62% | 0.73% | 86.35% | 97.98% | 94.76% |
| ECTS | 87.47% | 0.53% | 88.00% | 97.92% | 83.54% |

On US and EU, 0.12% of the texture bytes (18,784 bytes: the 10 character texture-table entries, 14,528 bytes, and the
unread rows of five readings, 4,256 bytes) are neither decoded nor identified. The review of PR #77 moved these
shares: the unread tails of 0xBB8 and 0xBCA (5,248 bytes from decoded to dead) and the unread rows (US and EU
4,256 bytes, debug 10,784, ECTS 5,792 bytes no longer decoded); on the prototypes the menu table indices that their
code does not bound (debug 2 and ECTS 5 textures no longer proven never loaded, 3,456 and 11,776 bytes); on ECTS
the readings that no ECTS draw makes (bank 1D, 0x7F5, 0xB81: 157,568 bytes; 0x849-0x84F are now read from ECTS's
own code, 7,168 bytes). Before the census of the prototypes, debug had 85.46% decoded and ECTS 80.99%, both with no dead
data. The 0.22 points of debug are weak readings that count now (35,840 bytes). Of the 7.26 points of ECTS, 7.12
are its two more sky sets (720 textures, 1,413,056 bytes) and 0.14 are weak readings that count now (28,160
bytes). The prototype census proves little yet, because the icon index of `text_drawQueue` is not bounded in their
code ("Load census of the prototypes"). Before the evidence modules the decoded shares were 85.88%, 85.88%, 85.34%
and 80.83%.

**What is still guessed or not counted, and why.** On US, 493 textures are guessed (1,259,620 bytes). 3 more are
read but not counted (7,744 bytes). No use by the game fits any of them. "Never loaded" means that the load census
or `named.ts` proves it. All of them but the 10 character texture-table entries are identified dead data
(486 textures, 1,252,836 bytes). The groups:

| group | textures | bytes | why |
|---|---|---|---|
| CI-sized files (2560, 2080, 1536, 768, 2624, 1056, 4608 and 160 bytes) | 220 | 478,912 | Never loaded. The size fits a CI image and its palette, but the structure test abstains. For 93, another format or row length scores within 2. For 51, the best reading is not a single-level CI reading. For 41, another height or a mip chain scores within 1.5. For 35, the swap pattern is too weak (z < 7). 0x11AC is one of them (its only path was a negative clock). |
| files whose size fits a mip chain | 59 | 95,904 | Never loaded. The chain test abstains. "Mip chains as evidence" gives the counts for each reason. 0x11AB is one of them (as 0x11AC). |
| HUD and front-end id range (0x7E4-0x7E6, 0x820-0x821, 0x82C-0x82E, 0x875, 0x879-0x87A, 0x87D-0x87F, 0x883, 0x898-0x899, 0x8A9, 0x8AD, 0x8AF, 0x98A-0x9B1) | 60 | 224,256 | Never loaded. No `hud_drawSprite` call reaches the ids, and no HUD table of debug or ECTS names them. No test reads their format. They are dropped HUD art. |
| twins that are read in two ways (0x6CD-0x6CE, 0x6D3, 0x755, 0xA7F, 0xDDA-0xDDE) | 10 | 20,992 | Never loaded. A prototype ROM reads byte-identical copies in two ways, so `twins.ts` gives no reading and a doubt. The structure test reads 0x6D3, 0xDDE as CI8 64x32. With the doubt, that reading is shown and not counted (2 textures, 5,120 bytes). |
| character texture-table entries that no tile reads (0x3B0, 0x792, 0x7B5, 0xC1D, 0x1006, 0x1109, 0x11F7, 0x1E25, 0x1E34, 0x1E37) | 10 | 14,528 | Loaded or loadable, and no draw fits: see "Character texture-table entries" below. The structure test reads 0x7B5 as CI8 48x44. That reading is shown and not counted (2,624 bytes), because the game loads the file. These are the only US textures that are neither decoded nor identified. |
| cutscene part-set textures that no event picks, `gCutsceneAttachTexIds[1, 2]` (0x1065, 0x1064) | 2 | 3,072 | Never loaded (`named.ts`): only `seqevents.c` reads the table, and the cutscene files pick indices 0, 3, 4, 5 and 6. No test reads their format. |
| `D_800917BC[2]` (0x14F) | 1 | 2,080 | Never loaded (`named.ts`): no code reads the static array. The structure test reads the six other entries as CI4 64x64 and abstains on this one. |
| one-byte files (0x40B, 0x40C, 0xBF6, 0xFB2) | 4 | 4 | Never loaded. Each holds one zero byte, so there are no texels to decode. A possible class is `placeholder`: an empty pool slot. |
| other | 130 | 427,616 | Never loaded. No `texturetables.c` word, no link-time constant and no display list names them. Their sizes fit no structure test. |

The review of 2026-11-29 decided the other loadable textures of these groups. 0xBB8 and 0xEBF are decided by
the census ("Load census"), and 0x4B8 by its `TextureDesc` (the file is shorter than one row). 0x11AA-0x11AC
are never loaded (`gHudClockTime` is never negative). The structure test reads 0x11AA as CI8 32x64, so that file
now counts as covered, and 0x11AB and 0x11AC are dead data.

**Character texture-table entries.** `model_loadTextures` loads every entry of the texture table
(`gModelTextures[id]`) of a model that it loads. The dyntrace sweep saw 0x7B5 (MODEL_GIANT_FEMALE_BOX, t/1/30,
entry 7), 0x1109 (MODEL_TANK, t/1/40, entry 18), 0xC1D (entry 22 of the Conker tables t/1/0-4) and 0x1E37,
0x1E34 (entries 5 and 6 of the tables of the LOD models t/1/1-4) loaded. 0x3B0 and 0x792 (MODEL_QUEEN_BEE t/1/7,
entries 2-3, and MODEL_BEEHIVE_TURRET t/1/35, entries 13-14), 0x1006 (MODEL_MONK_GOBLIN t/1/49, entry 8), 0x1E25
and 0x11F7 (MODEL_EARTHWORM t/1/62, entries 3-4) were not seen, but their models can be loaded. Only
`actor_bindSwapTextures` puts an entry where a tile can read it (segments 6, 7, 10 and 11). Nothing else reads the
addresses of the table (the other readers of `gModelTextures` use the width and height, or free the textures).
What was found:

- No display list of the owning model loads the entry through segment 0. The models of the queen bee, the
  turret, the giant box and the earthworm sample none of the four segments. The other models sample them with
  tiles that the files do not fit: the tank's segments 6 and 7 are RGBA32 32x32 (4096 bytes; 0x1109 holds 1888),
  the monk goblin's are CI8 32x32 with the palette at +1024 (0x1006 holds 1024 bytes), and the Conker models'
  segments 6 and 7 are CI8 32x64 with the palette at +2048 (0xC1D holds 480 bytes, 0x1E34 and 0x1E37 1504).
  One tile has the shape of 0xC1D: t/1/1 samples segment 10 as 4-bit 16x32 with a mip chain (16x32 + 3 mips is
  480 bytes), with the TLUT on and the TLUT loaded from segment 10 + 0x400, which is past that file. But nothing
  puts entry 22 on segment 10 (below), so this is no use either.
- What binds which entry: `ModelDef.texture` (the eyes) and `swapTextureDefault` (the swap textures) name none of them.
  The expression records of models 1-4 select entry 22 (record 1) and entry 5 (records 24-29) for the eyes, but
  `face_getExpressionRecord` reads them only for an actor whose `forced_lod` picks that model, and then the
  segment 6 and 7 tiles above read them. No cutscene event 0x6F (`Actor.swapTexture`), no cutscene eye code
  (`named.ts`) and no script actor command 0x6E or 0x6F with constant arguments names them. The other writers of
  `swapTexture` (`actormotion.c`, `actorexplosion.c`, `spawn.c`, `frontend.c`) serve other models.
- The bind sweep (`tools/dyntrace/texbind.tsv`: L0-L68 with walk and with combat, M0-M12, attract) logged every
  distinct bind of `actor_bindSwapTextures`. No run bound any of the ten entries. The indices bound for the owners
  were: models 0-2 entries 14, 25-27, 29-31, 33 and 38; model 3 entries 14, 25-27 and 30; model 4 entries 1, 4,
  12, 14, 25 and 30; the giant box entries 0 and 5; the tank entries 0, 9 and 15. No run drew the queen bee, the
  turret, the monk goblin or the earthworm.

So no use pins their format, and they stay uncounted. They are also not dead data: the game loads them, and a
`loaded-never-drawn` proof would have to exclude every bind, including the segments that a later model without a
texture table, or an attachment whose `seg6Id` is 0, inherits from the actor.

What the evidence modules decided of the 1000, by group ("decided by" gives the deciding kind):

| group | textures | counted now | bytes counted | decided by |
|---|---|---|---|---|
| the sky set 4 blocks | 144 | 144 | 221,184 | structure 144 |
| twins | 167 | 157 | 321,024 | prototype 135, same-bytes 21, structure 1 |
| CI-sized files | 379 | 159 | 389,088 | structure 159 |
| mip chains | 84 | 25 | 45,920 | structure 25 |
| the HUD range | 63 | 3 | 12,288 | prototype 3 |
| named stragglers | 31 | 14 | 30,113 | table 2 (0x4B8; 0xEBF up to its unread tail), dl 1, dl-runtime 5, structure 6 |
| other | 132 | 2 | 13,696 | code 2 |

Together 504 of the 1000 are counted now (1,033,313 bytes; 2,048 more bytes of 0xEBF are identified dead data).

EU has the same groups with the same counts, at the EU ids (the US id, or the US id + 2 from 0x8B2 on). On debug
and ECTS the same files are guessed, or read and not counted (see the table of versions). Their own census proves a
few of them never loaded ("Load census of the prototypes").

### Load census (`evidence/census.ts`)

The census says for every US pool texture whether the game can load it (`TexIndexEntry.load`). The status is
`loaded` for the 4655 ids that the dyntrace sweep saw (`LOADED_US`, numbers only). The status is
`never-loaded` for the 971 ids that no call site can give. The other 2134 ids have no status: a call
site can give the id, and no run did. 990 textures have no use by the game that explains them. Of these,
971 are never loaded and 14 are loadable. For 9 of the loadable ones, `named.ts` proves that the game never
loads them. The other 5 are character texture-table entries: 0x3B0, 0x792, 0x1006, 0x11F7 and 0x1E25. Five
more are loaded: 0x7B5, 0xC1D, 0x1109, 0x1E34 and 0x1E37. `model_loadTextures` loads all ten from the texture
table of a character (see "Character texture-table entries" below).

*The static proof.* `texture_getAddress` is the only reader of the pool (`gTextureRomSizes`, `texture_getRomAddress`,
`gTextureAddrs`). `level_readTextureSizes` reads only the size headers. Only C code calls `texture_getAddress`:
no asm source names it, and no code takes a pointer to it. `CALL_SITES` lists the 34 calls (27 files and
`texture_resolveDl`). Their ids come from these sources:

- Display lists that are given to `texture_resolveDl`:
  - Files of banks 3 and 9: every 4-aligned segment-0 `G_SETTIMG`. This is a superset, because
    `attach_loadModelDl` walks from the display-list table, which can be 4 bytes off the lists.
  - Bank 1 models: the exact walk of each display-list part, up to `G_ENDDL`. `model_load` and
    `model_loadForActor` call `texture_resolveDl(gModelDlParts[id][i])`, and `ModelHeader.dlists` holds the part
    offsets. A 4-aligned scan also reads vertex data as commands. Its one hit of that kind is 0x1D7 in
    `t/1/129`.
  - Every model of the bank 4 level file: the exact walk from `ModelAsset.displayList` to `G_ENDDL`.
    `level_loadModels` walks models 0-3, and `level_spawnObjects` walks the others. The exact walk leaves out
    one aligned hit in vertex data (0x59 in `t/4/58`).
- Every s32 word of `texturetables.c`. The code reads those ids by name, through `TextureDesc.addr`, through
  frame lists and through pointer tables. The cutscene part-set index `gCutsceneAttachTexIds[texture]` is read for each
  event of bank 6.
- The link-time constants (`AssetSym_xxxx` and their arithmetic) and `gHudDigitTextures`. `hud_drawClock` loads
  `AssetSym_11AD + value % 10`. C's `%` keeps the sign of `value`, but `gHudClockTime` is never negative
  (`CLOCK_NOT_NEGATIVE`), so the nine ids below 0x11AD are not reached. The proof:
  - Two places write `gHudClockTime`, and no `.s` file names it. `misccmd.c:script_miscCommand` opcode 2 sets
    it to `a[0]`. `seqevents.c` event 0x81 of type 5 sets it to `u.cmd.unk6 * 30` (`unk6` is an `s16`).
  - The cutscene files have 18 such events. They give 0-16 and 270.
  - The script interpreter sends a command to handler class `(word >> 12) & 0xF`, and class 15 is
    `script_miscCommand`. Three script calls have a constant class-15 word and opcode 2. All are in task 163
    (War Boss Countdown). They send `bss[0]`. The task stores only 3600, 8100 and 30 there, and the result of
    the `countDown` builtin for a non-zero `bss[0]`. `countDown` (`scriptinterp.s:script_builtinCountDown`) returns 1
    when the count falls below 2 from 2 or more, and 0 from 1. So from 1 or more it never goes below 0. The
    task's BSS starts zeroed (`taskset.c:script_allocTaskBss`).
  - 22 calls have a variable command word and opcode 2, or a variable opcode (`CLOCK_VARIABLE_CALLS`). Each
    sends a non-negative constant `a[0]` (0x2000), or a word whose class is not 15: the cutscene ids 0x1005,
    0x100B, 0x100F and 0x101A, or 0x30FC-0x30FF in task 190 (its index variable stays 0..3).
  - The C callers of `script_command` pass classes 2, 3, 4 and 9, never 15: `0x2000` and `0x2000 | listpos`
    (`listpos` is a `u8`; `killrespawn.c`, `taskset.c`), 0x30E4-0x30E7 and 0x30F3-0x30FA (`fogflash.c`,
    `levelhookoutsidemolehole.c`, `levelhookubend.c`), `0x40xx` and `0x9000`.

  `test/texture-evidence-census.test.ts` decodes every task script and every cutscene again, and checks that the
  calls and the events are exactly the reviewed ones. So 0x11AA-0x11AC, whose only path was a negative clock,
  are never loaded. 0x11A4-0x11A9 have other paths (level models, a Conker texture, a blob shadow).
- `hud_drawSprite` draws: `texId` .. `texId` + tiles - 1 for each call (`hudTileIds`). The id grows by at most
  one per tile. The file sizes alone do not bound it more tightly: a load that fails (no heap) leaves `remaining`
  as the tile before left it, so the id can step on where the sizes say that the file goes on. The draws of the global `gHudSprite` are listed call
  by call (`hudSpriteCalls`). Every call sets `gHudSprite.texId` on its own path just before the draw, so no
  draw uses an id from another site. The calls are:
  - `AssetSym_0891` 3x1 and `AssetSym_07F6` 1x1 (`hud_drawSinglePlayerHud`).
  - `AssetSym_089C` 1x1 and `AssetSym_085D` 3x1 (`hud_drawStartupScene`).
  - `gMenuStopImages[stop]` 3x1 (`hud_drawMenuOverlay`).
  - `gModeMenuPageImages[page]` 2x2, 2x1 or 3x1, `AssetSym_088C` 3x1, `gModeMenuListImages[j]` and `gModeMenuListImages[j] + 2` 2x1 each,
    `AssetSym_089C + 2` 1x1 with frames 0 and 1, and `AssetSym_087B` 1x1 (`hud_drawModeMenuOverlay`).
  - `gHudIcons[icon]` with the grid of that icon (`text_drawQueue`). Icon 25 adds a pulse of 0-5.

  The `HudSprite` structs of
  `texturetables.c` follow, with the grids of their callers, and then bank 1D (1 x 2 tiles). Every
  `hud_drawSprite` call of the hudfront trace is one of these calls, with the same grid and frame. A test
  compares them.
- The `sprite_drawImage` tiles (`sprite2dtex.ts`), the 72 tiles of each sky face, and the `ObjTexture` tables of
  the bank 1 models.

One call is dead and gives no id: the sky preload of `collision_initMapBackground`
(`gSkyTextureSets[set][0] + i`, i < 360). It runs only inside `if (gExpansionPak != 0)`. `gExpansionPak` is a
`u8` of `expansionpak.c`. Only `heap_clearExpansionPak` writes it (`gExpansionPak = 0`, called from
`bootmain.c`). The nine other uses in the C read it, no `.s` file names it, and no code takes its address. The
360 ids are faces 0, 1, 3 and 4 of the set and the ids that follow (face 2 has lower ids). For sets 0, 1, 3 and
6 those ids are a face of another set. For set 4 they are the two sky set 4 blocks. For sets 2 and 5 they are
72 other textures after face 4. 43 of these 144 textures have no other path to a load.

The icon index stays inside `gHudIcons` (92 entries). `text_parseFormat` takes it from the argument after a `#`.
No game text (bank 1C, the context texts of bank 1A, the cutscene texts) holds a `#`, and a test makes sure of that. The `"#"` calls of the C
pass constants or bounded state: `gModeEntries[].nameText` + 1, `-gOptionDescriptors[]`, a setting value within
`gSettingMaxes`, `gMenuListCategory` + 0x42, `gRoster[i]` + 1, `gTeamColorIds` + 0x4C or 0x59, and
`gPauseConfirm`. All are within 1-92. `test/texture-evidence-census-eu-icons.test.ts` reads the same from the US code as
the control of its EU reading ("The census on EU"): it finds the 53 calls, and the 49 without a path condition
resolve to icons within 1-92, with the bounds above for the state they read. The stop index stays inside `gMenuStopImages` and `gModeMenuPageImages`:
`frontend.c` wraps `displayedStop` to the node count of the menu (6 or 8) and maps it through `D_800AB570`
(0-7 onto 0-7).

*The sweep.* `tools/dyntrace/texload.tsv` probes `texture_getAddress` (`u200`: index, caller) and the call inside
`texture_resolveDl` (`u201`: index, the caller of `texture_resolveDl`). These are the runs (`--out` outside the
repository):

```sh
P=tools/dyntrace/texload.tsv
for c in "0..11" "12..23" "24..35" "36..47" "48..59" "60..68"; do   # chunks of 12 levels, each through heavy.sh
  viewer/scripts/heavy.sh tools/dyntrace/dyntrace.sh --probes $P --input walk --frames 4600 --out OUT/walk L<n>...
  viewer/scripts/heavy.sh tools/dyntrace/dyntrace.sh --probes $P --input combat --frames 4600 --out OUT/combat L<n>...
  viewer/scripts/heavy.sh tools/dyntrace/dyntrace.sh --probes $P --input walk --frames 4600 --out OUT/spawn1 L<n>s1...
  viewer/scripts/heavy.sh tools/dyntrace/dyntrace.sh --probes $P --input walk --frames 4600 --out OUT/spawn2 L<n>s2...
done
viewer/scripts/heavy.sh tools/dyntrace/dyntrace.sh --probes $P --input mpfight --frames 6000 --out OUT/mp M0 ... M12
viewer/scripts/heavy.sh tools/dyntrace/dyntrace.sh --probes $P --input mpfight --frames 26000 --out OUT/mplong M0 ... M12
viewer/scripts/heavy.sh tools/dyntrace/dyntrace.sh --probes $P --frames 30000 --out OUT/attract attract
```

The menu runs boot the same ROM without the warp and with button holds, because `dyntrace.sh` passes `--input`
only to level and match scenarios. `texload.tsv` lists the holds. Eight front-end runs go through every stop of
the two menus, into the multiplayer, options and chapters pages, and into a match. Two runs open the pause menu
(L4 and L28).

The sweep saw 4655 ids loaded. The first runs (walk, combat, the short matches and attract) saw 4152. The menu runs, the
long matches and the runs from spawn points 1 and 2 added 503: 387 sky tiles and 116 textures of the HUD, of models and
of sprites. A use by the game decides every one of the 503. Every id that the sweep saw is in the listed set
(`test/texture-evidence-census.test.ts`). Every texture that a use by the game decides is in that set too. No run loaded a
texture that has a `never-loaded` status. The test levels L3, L9, L17, L21, L31 and L62 stall at the warp, and L22
stops the emulator. The other levels ran to the end. No call came from `collision_initMapBackground`.

### The census on EU

EU (PAL retail) runs the US code, relinked. `test/texture-evidence-census-eu.test.ts` shows it, with the US and EU
ROMs and the linker map (`src/gen/map.us.ts`). `src/core/codemap.ts` and `test/codepair.ts` pair the two builds:

- **Functions.** Every US function of the map (init and game code, 6101) is found in the EU code by its masked
  words: jal targets, lui immediates and the low halves of addresses are masked, `li` constants, `slti` bounds,
  registers and branch offsets are not. 4969 match exactly once. The others take the address their neighbours give
  (958 short functions whose words repeat) or the range between them (174 changed ones), and a longest common
  subsequence pairs their instructions. The pairs give an address map: the EU address that each US `%hi/%lo`
  address becomes. It is unambiguous for every table the census reads.
- **The pool.** EU inserts two files at 0x8B2 (`EU_POOL_INSERT`): EU tex 0x8B2 and 0x8B3, the images of the EU-only
  HUD icons `gHudIcons[93]` and `[92]` (RGBA32 16x16). Every one of the 7760 US files is byte-identical to the EU file
  at the same id below 0x8B2 and at id + 2 from 0x8B2 on. EU `NUM_TEXTURES` is 0x1E54.
- **The call sites.** For `texture_getAddress`, `texture_resolveDl`, `texture_getRomAddress`, `hud_drawSprite`,
  `hud_drawImagePanel`, `sprite_loadTexture`, `sprite_loadDescFrame`, `sprite_drawImage`,
  `particle_bindSegmentTexture` and `text_parseFormat`, the EU code has the same calls, function by function, and no
  `.data` word or code pair builds their address in either build.
- **The paths.** Each function of the load paths (the callers of those functions, and every function that reads one
  of the census's tables: `gTextureRomSizes`, `gExpansionPak`, `gCutsceneAttachTexIds`, `gHudSprite`, `gHudDigitTextures`,
  `gSkyTextureSets`, `gHudImagePanelSprite`, `gUvWobbleTexId` and `D_800917BC[7]`, `gPlaceValues` with the HUD menu
  statics after it, `gHudIcons`) is the US function relinked: every difference is a call to the EU copy of the
  callee, the EU address of the same data, or a texture id moved past the insert. The exceptions are the six
  functions of `EU_CODE_CHANGES`, below. Each table is read on EU from the address the EU code builds, by the same
  functions as on US.
- **The constants.** All 53 link-time constants of the US code (`AssetSym_07FB` and the others, below 0x8000) are in the
  same EU functions, moved past the insert (`conker/assetsyms.eu.txt`): `AssetSym_0D0F` is 0xD11 on EU, `AssetSym_11AD` is 0x11AF, `AssetSym_07FB` stays 0x7FB.
- **gExpansionPak.** The EU variable (0x800383E0) has the same readers, one store (`sb $zero`, in
  `heap_clearExpansionPak`), and no `.data` word holds its address.
- **Icons, read from the EU code.** Some functions with `'#'` calls are recompiled on EU (`save_drawOptionMenu` has
  598 instructions that the pairing does not explain, `save_updateSettingsAndCodesPage` 418), so the US bounds are not
  carried by function. `test/texture-evidence-census-eu-icons.test.ts` reads every icon from the EU instructions
  (`test/iconargs.ts`): it finds every `'#'` call (the %hi/%lo pairs of a `"#"` string, and the low halves whose lui
  is in another block), follows the control flow of the function over every path, and evaluates the icon argument
  as an interval: constants, comparisons plus a constant, sums. The same reading of the US code is the control: its
  53 calls (the 53 of the C) give icons within the 92 US records, apart from four whose icon depends on a path
  condition (the option menu's two, the team colour and the overlay's slot), which the US census reads from the C. On
  EU the calls are the US ones, function by function, plus six in `save_updateSettingsAndCodesPage` (an EU settings
  screen) with the constant icons 0x1A, 0x3B, 0x3C, 0x3E, 0x5D and 0x5E; 48 of the 59 give a constant (or a
  comparison plus a constant). A second reading starts from the calls, not from the strings (`printCalls`, the
  reading that the prototypes use): it lists every call of `text_print` and `text_printAt` (122 on US, 128 on EU) and
  resolves the format register. It finds the same 53 and 59 `'#'` calls, with the same icons. The format of every
  other call is a constant string without a `#` (40 calls) or is not a constant (29 calls: a word load or a buffer
  on the stack). The others read state, each bounded in the test:
  - `gPauseConfirm` + 0x1F and 0x1E - `gPauseConfirm`: its EU stores are `sb $zero` and `sb (1 - gPauseConfirm)`, it
    starts as 0, and no `.data` word holds its address, so it is 0 or 1.
  - The option menu: the label icon `-gOptionDescriptors[descOff]` and the value icon `value - kind`. The EU walk is
    read from the EU instructions (pinned in the test): 28 options, kinds 0x79-0x7F (0x79 is new on EU) advance
    `descOff` by 2 through a jump table, other negative kinds by 2, other kinds by `gSettingMaxes[k] + 2`. Walked over
    the EU tables (`gOptionDescriptors` at 0x800ABA2C, `gSettingMins` and `gSettingMaxes` at 0x80090210 and 0x8009022C),
    the icons are the labels 6 and 53-65 and the values 16-21 and 62, all within the 94 records. The tables are never
    stored to. The value of a setting is taken within its `gSettingMins`..`gSettingMaxes` range, as on US (below).
  - `gTeamColorIds[i]` + (`< 4` ? 0x59 : 0x4C) on the team page (pinned) and + 0x4C on the results screen, with a team
    colour of the `gTeamSetups` records (-1 to 9); `gRoster[i]` + 1 behind a `bltz` on it (0 to 3);
    `gMenuListCategory` + 0x42 (0 to 8); `gModeEntries[].nameText` (+ 1; 22 to 47); and the overlay's slot + 1. The
    functions that write this state (every function that names it, the same in both builds) are the US functions
    relinked: their EU code changes are explained one by one (`unexplainedDiffs` in `test/codepair.ts`: the address of
    `gMenuPendingPage`, which the new EU byte of `hud_drawMenuOverlay` makes ambiguous in the address map; PAL frame
    counts; the time limit of `save_setupMatch`, minutes x 3000 frames instead of 3600; the store that clears the new
    EU byte), and `gModeEntries` and `gTeamSetups` are the US bytes.
- **The stop index.** The EU `save_initMenu` is recompiled (its settings copy covers 28 bytes, not 23), so the test
  reads its stop map from the EU code: `displayedStop = D_800AB570[displayedStop]` when the menu is 1, from the EU
  table at 0x800AB950, which is the US table (0-7 onto 0-7). The other writers of the byte (`func_151DE85C`,
  `save_updateMenuCamera`) are the US functions with no change, and the functions with a byte store at offset 0x2C are
  the same in both builds.
- **The settings, read from the EU code.** The value icon of the option menu is `gSettings[k]` minus the kind, and
  the census takes `gSettings[k]` within `gSettingMins[k]`..`gSettingMaxes[k]`. On EU four settings have a value icon:
  9, 20, 21 and 25. The test finds every store to `gSettings` in the EU code (`test/statewriters.ts`: the stores
  through each pointer that a `%hi`/`%lo` pair makes into the 28 bytes; no `.data` word holds such an address). Nine
  functions store to it. The two recompiled ones are read and pinned:
  - `save_validateSettings` (EU 0x151DDF6C) is one loop over all 28 entries, four per round. An entry below its
    minimum or above its maximum gets its default, and every default is inside its range. So after it every entry
    is in range. Its loads, comparisons and stores are pinned, and its branches are shown by a run of the EU code
    (`test/mipsrun.ts`) for every byte value in every entry and for 300 mixed records.
  - The EU settings screen (`save_updateSettingsAndCodesPage`) stores to `gSettings[23]`, `[24]`, `[26]` and `[27]`
    only, each by its own address. None of them has a value icon.

  No store with a fixed offset goes to settings 9, 20, 21 or 25. The stores that can reach them are in five
  functions: the copies of `save_resetSettings` and `save_initMenu`, `save_readSettings` (both of its copies run on
  to the call of `save_validateSettings`), `save_validateSettings`, and the option menu itself.
- **What is not checked on EU.** The option menu's own stores to the selected setting (its steps, EU
  0x151E44C8-0x151E4698) are not read: the census relies on the clamp of the same function, which the test pins,
  and on the value that the fade shows being the selected setting's value from before the step. The source of the
  28-byte copy of `save_initMenu` is not pinned. The list of stores covers the stores by name and through a
  pointer that the pass follows from a pair inside the 28 bytes. It does not cover a store through a pointer of
  another object. Other objects lie next to the settings: arrays from 0x800E1030, just past them, and objects at
  0x800E1000 to 0x800E100F. An indexed store into one of them whose index leaves the object can reach the settings.
  With a margin of 0x10 bytes the pass finds indexed stores of that kind in six more functions (the test pins the
  list); their indices are not read. Two places where a pointer into the settings leaves a function are not
  explained either: the return of `save_updateSettingsAndCodesPage` (0x151DFD04) and a call in
  `save_checkMatchOver` (0x151E6288, the pointer in `$a2`). The test pins both. The bounds of the carried state above (`gRoster` 0 to 3,
  `gMenuListCategory` 0 to 8, the mode index, the slot counter, `currentStop`) come from the US C, through functions
  that are the US code relinked.
- **The clock.** `gHudClockTime` has the same three writers and readers (`script_miscCommand`,
  `cutscene_handleEvent1`, `hud_drawClock`), and the 21 C callers of `script_command` are the US functions
  relinked, except `effect_levelHook12`, whose camera mode masks after a `script_query` differ (its two
  `script_command(0, 0x4044, ...)` calls, class 4, are unchanged). The EU task scripts make the same command calls
  at the same offsets as on US (the EU files differ in PAL counts and zone ids; task 163 stores 3000, 6750 and 25 in
  `bss[0]` where US stores 3600, 8100 and 30), and the EU cutscenes give the same 18 clock values. So
  `CLOCK_NOT_NEGATIVE` holds on EU, and EU 0x11AC-0x11AE are never loaded (`test/texture-evidence-census.test.ts`
  runs the script and cutscene scan on both ROMs).

The EU code differences on the load paths (`EU_CODE_CHANGES`; the test counts the instructions that differ):

| function | what changed | effect on the path |
|---|---|---|
| `texture_getAddress` | the two `NUM_TEXTURES` bounds, 0x1E52 to 0x1E54 | the bound moves with the inserted files |
| `hud_drawClock` | divides the clock time by 25 frames a second, not 30 (PAL) | the same `AssetSym_11AD + value % 10` (0x11AF on EU) |
| `hud_drawRadar` | one alignment `nop` less | none |
| `hud_drawStartupScene` | PAL frame counts (240, 300, 540, 600 become 200, 250, 450, 500), one branch reordered | the same four `hud_drawSprite` calls with `AssetSym_089C` and `AssetSym_085D` |
| `hud_drawMenuOverlay` | one more test: on menu 0, stop 1, a new EU byte (0x800902A8) skips the stop image | fewer draws; the same calls and the same `gMenuStopImages` |
| `cutscene_handleEvent1` | PAL time conversions, another order of the event switch | the two `gCutsceneAttachTexIds[u.partSet.texture]` loads, the 12 instructions before each and the 8 after it are unchanged |

So the census reads each EU source from the EU ROM: the EU display lists, the EU unit words, the EU cutscene
files, the code constants moved past the insert, the EU HUD tables (`gHudDigitTextures` just before
`gPlaceValues`), the EU sky sets and bank 1D. The census's own readings (`solePathReadings`: the id after a bank 1D
entry, the single-id desc tail) are made on EU the same way, at the EU ids. No trace ran on EU, so EU has no `loaded` statuses. The test also
checks the result: the EU never-loaded set (980 ids, with `named.ts` and `sky4.ts`) is the US set moved past the
insert, and the counted weak readings, the uncounted ones, the guesses and the dead data are the same in number.
`twins.ts` and `mipchain.ts` read the EU files with the moved ids. A US twin is an EU twin (the EU game decides its
EU copy with the same reading and kind: `test/texture-evidence-twins.test.ts`).

### Load census of the prototypes (`evidence/protocensus.ts`)

The debug (October 2000) and ECTS (August 2000) prototypes have no decomp, and dyntrace runs only the US build. So
their census is read from their own code. `core/codesig.ts` finds a US function in a prototype and lines the two
up instruction by instruction ([containers.md](containers.md), "Functions in the code of other versions"). Where a
prototype function is not the US function, its instructions were read. `test/texture-evidence-census-proto.test.ts`
derives every table of `protocensus.ts` again from the local ROMs.

*The calls.* In each prototype, `texture_getAddress` is the only caller of `texture_getRomAddress`, and the size
table `gTextureRomSizes` is named by the same four `%hi`/`%lo` pairs as on US (two in `texture_getRomAddress`, one
in `texture_getAddress`, one in `level_readTextureSizes`). So `texture_getAddress` is the only reader of the pool. The test lists every `jal` to `texture_getAddress` and to `texture_resolveDl` in the game
code. No other code region (the init code, the debugger segment) calls either function. No `%hi`/`%lo` pair builds
the address of either, and no data word holds it, so there is no call through a pointer.

| | US | debug | ECTS |
|---|---|---|---|
| `texture_getAddress` | 0x1510D0EC | 0x151138E4 | 0x150FF4D4 |
| its call sites | 64 | 54 | 50 |
| `texture_resolveDl` | 0x1510CE60 | 0x15113660 | 0x150FF250 |
| its call sites | 10 | 10 | 10 |
| bound of the index (`NUM_TEXTURES`) | 0x1E52 | 0x1E82 | 0x20ED |
| `lui rX, 0` pairs in the game code (link-time ids) | 53 | 36 | 28 |
| `hud_drawSprite` call sites | 23 | 22 | 18 |

Every debug call site is the counterpart of a US call site. The debug build lacks the ten menu preloads of
`hud_drawSinglePlayerHud` and the `AssetSym_085D` draw, and has no call that US lacks: no debug menu and no part of the
debugger loads a texture. ECTS has the same kinds of call. It lacks the `gLevelAssetLists` load, the
`hud_drawImagePanel` draws and the six sky replacement tiles. It has three loads that US lacks: two `.data` words
(0x80077674, 0x80077678), a `.data` table indexed by `gLevelTexFrame` (0x8007762C), and one HUD image of 8 frames
(`0x848 + ((gTotalTicks >> 2) & 7)`).

*The ids.* An id that reaches one of the calls comes from one of four kinds of source. `protocensus.ts` gives the
kind of every call site.

- **K, a link-time constant.** The C names a texture as `AssetSym_0D0F`, a symbol of the linker
  (declared in `include/assetids.h`; `conker/assetsyms.<v>.txt` gives its value in each version). The compiler builds the address of a symbol in two halves, and the high half of a
  small symbol is `lui rX, 0`. A plain number gets one `addiu`. So `linkConstants()` lists every such symbol the
  code names, wherever the code sends it. On US it finds 53 pairs with 45 values: the ids of `CONST_IDS` and
  `HUD_SPRITE_CONST_CALLS`, and six that the C only compares (`AssetSym_1647` ...). The prototypes have 36 and 28 pairs.
  The init code and the debugger have none below the texture count. Each constant is recorded with the offsets its code adds: the icon
  sheet (+0, +1), the clock digits (`+ value % 10`, -9 to 9 as on US), the debug sky replacement tiles (+0 to +5),
  one `+ 1`, and the ECTS image of 8 frames.
- **D, a word of `.data`.** The set holds every 4-aligned word of the game `.data`, of the init data and of the
  debugger segment. That is far more than the id tables. It makes the proof independent of which table a site
  reads, of a struct that other code fills from a table (an attachment's `seg6Id`, the HUD water stage, a
  `Texture`), and of an index that leaves its table but stays in `.data`.
- **F, bytes of a ROM file.** `texture_resolveDl` is the same code as on US: it resolves a `G_SETTIMG` whose
  address has top byte 0. The set holds every 4-aligned word pair that would be one, in every file of every bank
  and in the data regions. It also holds the `ObjTexture` ids of the bank 1 models and the ids of bank 1D (two
  tiles each).
- **C, a computed id.** The 72 tiles of each sky face, the sky preload (below), the tiles of each `hud_drawSprite`
  call, the tiles of each `sprite_drawImage` image, and the offsets of the constants above.
  - `hud_drawSprite`: `gHudSprite` is named by 12 `%hi`/`%lo` pairs in each prototype, in the counterparts of
    the US functions that write it (`text_drawQueue`, `hud_drawSinglePlayerHud`, `hud_drawStartupScene`,
    `hud_drawMenuOverlay`, `hud_drawModeMenuOverlay`). Every call site has its grid in `hudSites`. The debug menu
    tables have the US layout, but its two menu functions are not the US code (148 of 152 and 658 of 661 instructions
    match), and the ECTS tables differ (`gMenuStopImages` is indexed by the stop plus a second byte). The indices
    are signed bytes (`lb` of `displayedStop` and of the page byte; ECTS adds a second `lb`) or a loop counter, and
    their code does not bound them (`menuTableRefs`; the test checks every reference to the three table bases). So
    every word that an index of -256 to 255 reaches from each table base counts, as long as it is in `.data`, with
    the word + 0 to + 5 (the word or the word + 2, at most 4 tiles; `MENU_INDEX_RANGE`). That costs debug 2 and ECTS
    5 never-loaded textures (debug 0x1C3C and 0x1C50). One `gHudIcons` record gets the pulse of 0 to 5: `text_drawQueue` compares
    the record with one address, record 25 in every version.
  - `text_drawQueue` draws `gHudIcons[node->icon - 1]` as width x height tiles. `node->icon` is a u8 (`lbu` of
    offset 0x9 in both prototypes; the test checks it), and `text_parseFormat` takes it from the argument after a
    `#` of the format. The US census bounds those arguments from the C. In the prototypes every `#` call is found
    and most arguments are bounded, but not all (see "The `#` calls" below). One call that can pass any byte reaches
    every record, so the set still holds every record a u8 reaches: records 0 to 254 (`protoIconIndexMax`), which
    read the `.data` after the table (92 records on debug, 51 on ECTS) as records. Some of those "records" have
    large grids from id 0 (debug record 195 is 63 x 93 tiles from id 0), so they reach most ids.
  - `sprite_drawImage`: the functions that create the 2D sprites are the same instructions as on US (the image
    sizes are plain immediates, so they are equal too), and both prototypes create a sprite at the same 5 and 11
    call sites. The `TextureDesc` addresses are the ones those functions build.

*The sky preload.* `collision_initMapBackground` loads `gSkyTextureSets[set][0] + i` inside
`if (gExpansionPak)`. The count is 360 on US and debug and 300 on ECTS.
- debug: the flag is at 0x80017EE0. One init function (0x100038F0) holds every store: it stores 1 when `osMemSize`
  is 8 MB and 0 otherwise, then clears the flag when it is not 0, and returns. Every other reference is a load.
  So the preload never runs, as on US.
- ECTS: the init function (0x100036B0) stores 1 when `osMemSize` is 8 MB and nothing clears it. The ECTS build
  uses the Expansion Pak, so the preload runs and its 300 ids per set are loadable.

*Sky tables.* Both prototypes have five faces of 360 x 360 in 60 x 30 tiles (the sixth US record is not there),
so a face has 72 tiles in every version. ECTS has 9 sky sets where the other versions have 7: nine pointers to
nine five-id arrays lie at 0x8006FD54, and the word after them is no pointer. The shape search of the index
looked for seven and took only part of the table. It now takes the largest count that has the shape, so the 720
tiles of the two more sets are read as sky tiles (`findSkySets`, and `datatables.ts` for the level view).

*The `#` calls.* `test/texture-evidence-census-proto-icons.test.ts` reads the icon arguments from each prototype's
own code and derives the tables `hashCalls` and `variableFormats` of `protocensus.ts` again. The reading
(`test/iconargs.ts`, `printCalls`) starts from the calls. `text_parseFormat` has two callers, `text_printAt` and
`text_print` (the US instructions in both prototypes). No pair builds the address of one of the three, no data word
holds it, and neither the init code nor the debugger calls one. For every call of the two, the reading follows the
format register back over every path of the function. A constant format is parsed as the game parses it, and the
argument word of each `#` is evaluated as an interval: constants, comparisons, sums, and loads that a proof bounds.
A prototype has no linker map, so the function ranges come from its code (`functionStarts`: `jal` targets and
returns). The same reading on US finds the 53 calls of the C (the control, in the EU test).

| | debug | ECTS |
|---|---|---|
| `text_parseFormat`, `text_printAt`, `text_print` | 0x1504365C, 0x15043524, 0x150435CC | 0x1503EFCC, 0x1503EE94, 0x1503EF3C |
| calls of `text_printAt` and `text_print` | 133 | 77 |
| ... constant format without a `#` | 60 | 33 |
| ... constant format `"#"` (one `#`, the first argument word) | 52 | 33 |
| ... format that is not a constant | 21 | 11 |
| `#` calls with a constant, or a comparison plus a constant | 41 (largest icon 88) | 26 (largest icon 51) |
| `#` calls that read `gPauseConfirm` (0 or 1) | 2 | 2 |
| `#` calls that read a roster byte behind its sign branch (icon 1 to 4) | 2 | 2 |
| `#` call with the slot counter + 1 (icon 1 to 4) | 1 | 1 |
| `#` call with a setting of the option menu minus its kind byte (icon 15 to 22, from a cold boot) | 0 | 1 |
| `#` calls that are not bounded yet | 6 | 1 |
| `gHudIcons` records | 92 | 51 |

ECTS has 23 strings that start with `#define`. Each is an argument word of a call to one function (0x15130EA8),
which stores its argument registers and returns its fifth argument word: seven instructions, no call. Debug has no
such string.

`gPauseConfirm` is bounded from the code: `test/statewriters.ts` finds every store to it (two, in one function),
and their values are 0 and `1 - gPauseConfirm` on debug, 1 and `1 - gPauseConfirm` on ECTS. It starts as 0, and no
`.data` word holds its address. Every bounded icon is inside the table.

The roster (`gRoster`, 16 signed bytes; debug 0x80068E40, ECTS 0x800771DC) holds -2 to 3. The test reads every
store that the code makes through a pointer into it (25 on debug, 24 on ECTS) and evaluates what each stores, with
the loads of roster bytes taken as -2 to 3: -2, -1, 0, another roster byte, or a loop counter. The two loop
counters are below 4 by the test of their loop (`slti $at, r, 4` and a branch; `test/iconargs.ts` checks that the
side that the counter takes at 4 or more cannot come back to the store). Five calls or returns on debug and four
on ECTS leave a register that can hold a pointer into the roster: at each call the callee writes the register
before it reads it, and nothing reads `$v0` after the return (`unexplainedEscapes`). The roster starts as 0 and
fifteen times -1, and no `.data` word holds an address in it. The two `#` calls of each ROM load a roster byte and
branch on its sign; only the path with a byte that is not negative reaches the call, so the icon is 1 to 4.

The slot counter of `hud_drawModeMenuOverlay` starts at 0, and the loop goes on while the counter + 1 differs from
the slot count, a byte of the frame that the function stores as 2 or 4 before the loop. So the icon, the
counter + 1, is 1 to 4.

The option menu of ECTS (0x151C88F0) lines up with no US function, so the test reads it by running it:
`test/mipsrun.ts` is a small interpreter that runs a block of a build's code on a chosen state. It stops at an
instruction that it does not know, at a load of a byte that is not `.data` and that the test did not set, and at a
read of a register that nothing set (every register but `$zero` starts unknown). The option menu runs start with
`$sp`, the option mask in `$fp`, and `$f16` = 0.0: every write of `$f16` in the function is `mtc1 $zero, $f16`, and
the one in the option loop (0x151C8FE0, after its print call) is skipped on the path of an option that is not
enabled. A call is not followed: it makes the caller-saved registers unknown, and nothing more (see "What is not
checked on the prototypes").
- One loop walks the 22 options. For each it loads a kind byte from a descriptor table (0x800912E8). For a kind below
  -1 it prints the icon `gSettings[i] - kind`. The walk, run on the ECTS code, gives three such options: settings 9,
  20 and 21, with the kinds -19, -17 and -16. Nothing stores to the tables that the walk reads.
- The same loop then clamps each of the 22 settings to its range (the minimums at 0x80077204, the maximums at
  0x8007721C), whatever the option mask is.
- After the loop, when the list does not scroll, the buttons step the setting under the cursor by one, and the
  setting under the new cursor wraps. When two buttons are down in one frame (a step and a cursor move), the stepped
  setting keeps a value one outside its range until the next call clamps it. The print of the next call comes before
  that clamp. So a setting is in its range plus or minus one when the loop reads it, and no more: the run of every
  cursor from 0 to 21, every combination of the four buttons, both layouts, scrolling or not, from five patterns of
  settings (7,040 runs) shows it. The cursor stays 0 to 21: it is a `.data` byte that starts as 0, its other store
  stores 0, and the end of the option menu, run with every mask of its two callers, stores a cursor of 0 to 21
  from a cursor of 0 to 21. A larger cursor would read past the 22 settings (0x151C92D4), and the run stops there.
- The other stores to the settings store values inside the range: `save_resetSettings` and `save_initMenu` copy the
  defaults, `save_validateSettings` gives a setting outside its range its default (run for every byte value), and
  `save_readSettings` ends with it. The stores with a fixed offset (two functions) reach none of the three settings.
  One pointer into the settings is left in `$a3` at a call; the callee names `$a3` nowhere.
- No function that the option menu's calls can reach calls the option menu, so nothing steps a setting between
  the clamp and the steps of one call.
- The settings are `.bss`. A cold boot clears them, so they are 0 until the first copy of the defaults, and 0 is
  inside the range plus or minus one of the three settings (the test checks it). A warm boot keeps them (below).
- The icons are 18 to 22 (setting 9), 16 to 19 (setting 20) and 15 to 17 (setting 21): 15 to 22 (cold boot).

Not bounded yet (`iconOpen` in `protocensus.ts`; [open-questions.md](open-questions.md), T6):
- The mode name (both): `lh` of a record of the mode table, or the name + 1. The records are those of the stop that
  the page shows: the first record and the count come from `displayedStop`, a signed byte of the menu state. The type
  alone bounds nothing: with any signed byte the index leaves the table. On ECTS the stores to the stop bytes are
  listed and the camera function is read, but the invariant is not proven (T6 has what it needs).
- The option menu of debug: the label and the value icon.
- Debug only: `gMenuListCategory + 0x42`, and `gTeamColorIds[i] + 0x4C` or `+ 0x59` (two calls).
- The formats that are not constants. Each is a word load (an entry of a text pointer table, a text box line, the
  text entry buffer) or a buffer on the stack. A format with a `#` takes an argument word that its caller did not
  pass. That each of these strings holds no `#` is not shown from the prototype's code. The test records what is
  known about the menu text files, which the pointer tables point into:
  - debug: no menu text file of any language holds a 0x23 byte.
  - ECTS: the files of language 0 hold none. Files 0 and 2 of languages 1 to 4 are packed twice in this ROM. The
    game unpacks once, so it reads packed bytes as strings, and 0x23 bytes are among them (4 in each file 0, 1 in
    each file 2). The loader (0x151CB938) takes the language from `gSettings[10]`, whose range is 0 to 4 and whose
    default is 0. The saved record does not set it: the ECTS `save_readSettings` fills all the settings with -1
    again on every path and then calls `save_validateSettings`. So the formats are free of `#` only while no store
    of the game sets `gSettings[10]`. The only stores that can are the option menu's steps of the setting under
    its cursor, and the cursor rests on an option of the mask. One caller passes the mask 0x300200 or 0x308200.
    The other passes a word of the table at 0x800913EC, picked by byte 4 of the mode record of the mode index
    (offset 0x42 of the menu state). No mask has bit 10 for a mode index from -6 to 14 (the table has the records
    0 to 12), and the masks of -7 and 15 have it. The mode index is not bounded: it needs the same invariant of the
    menu state as the mode name.

*The check on the enumeration.* No trace exists for a prototype. The control is the index itself: every texture
that a display list, a table, code or the sky decides must be in the reachable set. The check uses the set with the
icon records of the table only, because the records past the table reach so much that they would hide a missed
source. On debug all 6769 are, and on ECTS all 7437. (Before the review, ECTS 0x7F5 was outside: its `code` reading
was the US `hud_drawImagePanel` constant `AssetSym_07FB`, carried to ECTS by its bytes. The ECTS code has no such constant
and no such draw, so it no longer gets that reading: `CODE_TEXTURES_NOT_DRAWN`.)

*What it costs and what it proves.* The D and F sets are supersets. On US the same two supersets would drop 116
of the 968 never-loaded textures (measured before the clock proof added three), nearly all with ids below 0x440, where ids look like small numbers. On debug 3
of the 144 files of the sky set 4 blocks would be lost that way (0x1500, 0x1506 and 0x1580 are also the value of a
`.data` word). The icon records past the table cost far more: with the table's records only, debug would have 826
never-loaded textures and ECTS 564; the records past it make 769 and 516 of them loadable.

| | debug | ECTS |
|---|---|---|
| textures | 7808 | 8427 |
| loadable (in the reachable set) | 7751 | 8379 |
| never loaded | 57 | 48 |
| textures that no use by the game explains | 1039 | 990 |
| of these: never loaded | 57 (5.5%; 155,984 of 2,387,172 bytes) | 48 (4.8%; 134,288 of 2,510,218 bytes) |
| ... read by a weak kind and counted now | 14 | 11 |
| ... guessed, now identified dead data | 43 | 37 |
| of these: loadable, so not proven | 982 | 942 |
| ... of them read by a weak kind, not counted | 378 | 316 |

With the icon index bounded to the table, the same rows would be 826 (79.5%), 351, 475, 213 and 41 on debug, and
564 (57.0%), 148, 416, 426 and 179 on ECTS. ECTS has a second limit: the 144 files of the two sky blocks of its
set 6 are loaded by the sky preload, and no face draws them, but that is not proven for ECTS: a proof needs every
reader of `gTextureAddrs` in the ECTS code ([open-questions.md](open-questions.md), T3).

*What is not checked on the prototypes.* A table index that leaves `.data` (the D set covers an index that stays
in it). The icon index of `text_drawQueue`: six `#` arguments of debug and one of ECTS, and the formats that are
not constants, are not bounded from the prototype code (above), so the set counts every record a u8 index reaches.
The bounds that read state (the roster, the settings of the ECTS option menu) are invariants of the stores that the
code makes by name or through a followed pointer, and they take each function to run to its end. They do not cover
a store through a pointer of another object, or state that a warm boot keeps: the init code clears the game's `.bss`
on a cold boot only, so after the reset button the settings keep their last values, also from the middle of a
function. The `.data` state (the roster, `gPauseConfirm`) is loaded again at every boot.
The roster bound takes an indexed load or store through a pointer into the roster to stay inside its 16 bytes: the
loops that copy roster bytes are not read for that.
The runs of the ECTS option menu (`test/mipsrun.ts`) do not follow a call. A call makes the registers that the callee
may change unknown (a later read of one stops the run), and it is taken to write no memory that the run reads later.
That is not shown: in the sweep of the steps, 0x150FBBD4 is called from 0x151C92B8 3,300 times. The registers that a
run starts with are chosen by the test (`$sp`, the option mask, and `$f16` = 0.0 from the function's own
`mtc1 $zero, $f16`); every other register starts unknown, so a run that ends read no register that the test did
not set.
The indices of the three HUD menu image
tables: not bounded from the prototype code either, so the set counts the word + 0 to + 5 of every word that an
index of -256 to 255 reaches from each table base (above); an index beyond that, or one that leaves `.data`, is not
covered. What a bound needs is in
[open-questions.md](open-questions.md). The 16-bit ids of the two structs that the
code fills from tables (`att->seg6Id` and `seg7Id`, the HUD water stage): the stores to offsets 0x18 and 0x1A
that load a `.data` word are the counterparts of the US ones (`gCutsceneAttachTexIds`, `gAttachCashLowTexId`, `gAttachCycleTexIds`,
`D_800902D0`, `gAttachToggleTexIds`, `gBeamFrameTexIds`); the others store positions, colours and sizes of other structs. The HUD
water stage ids are the low halves (`lhu`) of `.data` words whose high halves are 0, in `hud_updateWaterSurface`
(debug 0x15090A2C-0x15090AC4, ECTS 0x1508D0CC-0x1508D164), as on US. The clock: the prototypes keep the nine
ids below their `AssetSym_11AD` reachable (`value % 10` from -9 to 9). The US proof that `gHudClockTime` is never negative
reads the US and EU scripts and code, and it was not made for the prototypes.

### Twins (`evidence/twins.ts`)

Some pool files are byte-identical to a texture that the US game, or a prototype ROM, loads with a known tile.
Such a file is read like that twin. The prototypes still have the level and model files that bind these
copies. The US build does not have them. The committed table holds numbers only. A row has the US id, and the ROM and id of the twin. It has the kind
and citation of the deciding evidence of the twin, in the bank numbering of that ROM. It has the format, size
and mips. `test/texture-evidence-twins.test.ts` computes every pair again
from the four ROMs, with hashes kept in memory. Without one of the ROMs, the test is skipped.

US has 21 `same-bytes` rows: the US twin is read by 11 display lists, 6 segment-bound loads and 4 tables. US
has 135 `prototype` rows: 127 ECTS display lists, 3 ECTS segment-bound loads, 3 ECTS `TextureDesc` frame lists
and 2 debug display lists. Some ids are left out and get a doubt (`TWINS_DROPPED`), because their twins
disagree or the uses of one twin disagree. They are 0x6CD, 0x6CE, 0x6D3, 0x755 and 0xA7F (ECTS) and
0xDDA-0xDDE (debug and ECTS). For the last five, 2 display lists read CI8 32x64 and 1 reads 64x32. One near
twin, 0x47D, has the palette of 0x481 and all but 2 of its texel bytes. It is read as CI8 32x64 only because
the interleave test agrees (kind `structure`).

### Sky set 4 blocks (`evidence/sky4.ts`)

`gSkyTextureSets[4]` has 144 ids between its faces where the other sets have 72. A 72-file block follows face 0
and another follows face 1. On US they are 0x14C3-0x150A and 0x1553-0x159A, 1536 bytes each. Every version has
the same layout (in ECTS it is set 6 of 9). The blocks are read as CI8 32x32 (TMEM-interleaved, RGBA16 palette at 0x400), from three
tests:

- *Palette.* In all 144 files the texels use exactly the palette entries that are not zero.
- *Palette entry type.* Every non-zero entry has bit 0 set. That is the RGBA16 alpha bit, as in every CI8 sky
  face of US, EU and debug. As IA16 the entries give about a hundred different odd alphas, most of them
  translucent. RGBA16 is also the TLUT type that `env_drawSkybox` sets.
- *Tile overlap.* The tiles are 30x30 with a 2-texel overlap, in the layout of the faces (index = col * 12 +
  row). Columns 30-31 repeat columns 0-1 of the next column of tiles, and rows 30-31 repeat rows 0-1 of the
  next row. 99.9% of the overlap texels match. On every left-right seam, only CI8 32x32 is better than every
  other reading by at least 4 RGB units and 9 times. The 35 decided faces of each ROM are the controls. On
  them, that rule never picks a wrong reading (0 of 2100 seams per ROM) and picks the right one on 728 US
  seams. Top-bottom seams cannot tell readings apart, because every row-major width keeps the same row bytes.
  They are not used.

On debug the sky preload never runs either, but the census of that version does not prove the blocks unused yet:
the `gHudIcons` records that a u8 icon index reaches past the table reach their ids ("Load census of the
prototypes"). With the index bounded to the table, 141 of the 144 would count (3 ids are also the value of a
`.data` word). On ECTS the sky preload runs and loads them. On both they are shown and not counted. Two proofs say
that US and EU never load the blocks. The first is from this module. `env_drawSkyFace` loads only
`[face] + 0..71`. The preload of `collision_initMapBackground` and the release of `env_setSky` run only with
`gExpansionPak`, which is only cleared. A dyntrace run on the six set-4 levels
(`viewer/scripts/sky4-trace/probes.tsv`) saw `gExpansionPak` 0 and no `texture_getAddress` of these ids. The
second proof is from the census: no call site gives the ids. EU has the same code (the census on EU), and no trace
ran on EU. With a preload that runs, the game loads the files, and still no face draws them.

### Mip chains as evidence (`evidence/mipchain.ts`)

A file that holds a mip chain tests its own reading. Each stored level is the 2x2 box average of the level
above. The average is taken in colour (through the palette for CI) and then quantized. This was measured on
every decided chain of the four ROMs. The mean error per channel is 0.26 of 255 for RGBA32, 0.36 for I8, 3.7
for CI8, 6.1 for CI4 and 3.9 for RGBA16. A point sample fits worse (RGBA32 10, I8 12.8, CI8 7.6). Under a wrong
format, size, row layout or palette type, the smaller levels become unrelated bytes.

The module scores every chain reading that fills the file exactly. The score is the summed |box(level k-1) -
level k|, divided by the same sum expected for unrelated texels. It is about 1 for unrelated bytes and far below
1 for a true chain. The module decides in two steps:

1. The texel layout (texel size, width, height, chain length, odd-row swap). The best ratio must be at most
   0.45, and every reading with another layout must score at least 2 times worse.
2. The meaning of a texel. For CI the other palette type must score at least 1.5 times worse. For RGBA16 the
   IA16 reading must score at least 1.5 times worse. 4-bit and 8-bit I/IA chains are never decided: ECTS tex
   1649, a proven IA4 chain, scores 5.8 times better read as I4.

It abstains on flat images, and on files whose smaller levels hold fewer than 64 texels. The table gives
the controls. They are identical on US, EU and debug (ECTS in brackets). "Wrong" means a decision that differs
from the reading of the game.

| controls | count | correct | abstain | wrong |
|---|---|---|---|---|
| decided chains | 410 [427] | 246 [245] | 164 [171] | 0 |
| decided textures that are not chains | 6350 [6314] | 0 | all | 0 |
| decided CI chains stored again as RGBA16 (US) | 395 | 214 | 181 | 0 |
| ... as I8 (US) | 395 | 0 (I/IA is never decided) | 395 | 0 |
| ... as IA16 (US) | 395 | 220 | 175 | 0 |
| ... with an IA16 palette (US) | 395 | 250 | 145 | 0 |

Before the thresholds, a wrong reading scores best on 8 of the 410 decided chains. Five are wrong layouts (CI4
read as I4 with more levels) and three are wrong meanings. The rule abstains on all 8. The largest lead of a
wrong layout is 1.35, so the threshold 2 leaves a factor 1.48. The largest lead of a wrong meaning is 1.08, so
1.5 leaves 1.39. `test/texture-evidence-mipchain.test.ts` runs these controls (except the I8 and IA16 copies)
and derives the accepted readings again from the ROM. The control counts are those of the review, before the
other modules decided more textures.

On US, 84 guessed textures had a size that fits a base image plus a chain (`PACKAGE_US` in the test). The
module reads 25 of them. The others abstain. 6 have too few texels (the 120-byte and 88-byte files).
11 fit no chain reading (best ratio above 0.45). 38 have a second texel layout within 2x. 4 have a second
meaning (palette type) within 1.5x.

### Structure readings of CI images (`evidence/ciplain.ts`)

Some files that no use explains still show their row length. A dxt = 0 `G_LOADBLOCK` copies the file to TMEM
unchanged. The RDP reads odd TMEM rows with the two 32-bit halves of each 64-bit word swapped. For 32-bit
texels it swaps the 64-bit halves of each 128 bits. So the pool stores the odd rows swapped. The pattern of swapped
words repeats every 2 x stride bytes, from row 0 of each mip level. The palette after the texels goes through
`G_LOADTLUT`, which swaps nothing. The test has three steps:

1. Read the file in a format: CI8 or CI4 against its own palette, RGBA16, IA16, IA8, I8, IA4, I4 or RGBA32. For
   each 64-bit word, compare two joins of its texels with their neighbours: as stored, and with the halves
   swapped. The measure is the colour difference at the join inside the word and at the join with the word
   before it.
2. Score every reading that uses the whole file. A reading is a format, a width whose rows fill whole 64-bit
   words, a height and 1 to 11 mip levels (300-450 readings per size). Each reading predicts which words are
   swapped. Its score `z` is the agreement of those predictions with the measured preferences, in standard
   deviations.
3. Give a reading only with all four of these conditions. The best reading is a single-level CI reading with
   z >= 7. It is at least 2 above the best reading of another format or row length. It is at least 1.5 above
   the best other reading of the same format and row length (another height or a mip chain). The palette
   region, read as more rows, does not continue the pattern (z < 3).

`test/texture-evidence-ciplain.test.ts` runs the calibration on every local ROM. The controls are the textures
that the game itself describes: tables, code, sky, display lists and segment-bound loads, not conflicting, up
to 8 KB. The counts are those of the review:

| version | controls | read by the test | misread |
|---|---|---|---|
| US | 6716 | 1441 | 0 |
| EU | 6718 | 1441 | 0 |
| debug | 6719 | 1440 | 0 |
| ECTS | 6683 | 1902 | 0 |

The versions share most files, so they are not independent samples. Every non-CI control abstains (on US:
RGBA32 613, RGBA16 192, I8 130, IA8 129, I4 64, IA16 12, IA4 11, RGBA16+I4 12). Every mip chain abstains (CI8
238, CI4 157). The rule has room on two sides. The nearest misreading over other formats was at a margin of 1
(z >= 6: one CI4 32x64 + 4 mips read as CI8 16x64). The nearest misreadings inside the family were at a margin
of 0.5: mip chains read as one taller image, such as CI8 32x32 + 6 mips as 32x44. The palette test removes
nothing from the controls at these margins. The palettes of correctly read CI controls score at most 2.8, so
the test is a guard. The twins were held out. 157 of them have a twin whose own proof is not conflicting. The
test reads 65 of these, and all 65 agree. The first guess of the index agrees for only 112 of all 166.

Conflicting entries are not controls. The test reads 8 of the 44 on US, and it always picks one of the two
display-list readings. For 3 of them (0x5EB, 0x6D6, 0x1152) it picks CI8 64x32 where the vote picked 32x64.
The debug files behind the twins 0xDDA-0xDDE are entries of the same kind. Their twin reading is the 32x64 of
the vote, and the test reads 0xDDE as 64x32. That is why those twins have a doubt.

The test gives a reading for some textures that no use decides: 233 on US, 234 on EU, 245 on debug and 310 on ECTS. These counts leave out the sky set 4 blocks, where the test agrees with `sky4.ts` on 92 of the 144 files. On US the readings are 159 files of the CI-sized group and 65 twins, which all agree with the reading of the twin. The others are 6 files of `D_800917BC[7]` (CI4 64x64), 0x7B5 and the 2 dropped twins. The CI-sized group has runs of ids (0x0F1C-0x0F33, 0x0D23-0x0D2B, 0x1215-0x121B, 0x1054-0x105A). In them every file has its own palette, and neighbours share only 0-11% of their texel bytes (one pair 39%). So they are separate images, not frames. Within each run, all files that the test reads get the same reading. The test adds about 1 s per ROM to the index build.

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

Which files the game loads: only the ids of a level's particle slot list. `sprite_initParticleSlots` loads bank 0C
`[level][10]` (15 `ParticleResource {u16 id; u16 flags}`) into `gParticleSlotResources`, and
`sprite_loadParticleTextures` passes `gParticleSlotResources[i].id` to `rom_findPath(2, 0, id)` for each id that is not
0xFF. The US C has no other read of bank 00. Over all levels (`viewer/scripts/triage/particle-slots.ts`), US, EU and
debug pick the same 26 ids (0, 1, 3, 4, 12, 14-16, 18, 19, 26-28, 30-36, 38, 50, 51, 54, 65, 67); ECTS picks 19 of
them. The other 43 files (on US) are never loaded. Among them are the six files stored without rzip (US 40-45), so
`sprite_freeTypeTextures` never passes an unpacked file to `boot_decompress`. The decoder still shows every file. The
frames that are drawn are `frameCount` (one fewer with flag 0x10), except that `sprite_scatterParticles87`, `…8` and
`…33` replace the slot's count (87, 8 and 33), and their anim callbacks then clamp the phase (`sprite_animFadeOffset`
to frame 6, `sprite_animHoldFrame3` to frame 5, `sprite_animHop` to frame 4).

### ECTS files 17 and 18

The ECTS files 17 and 18 hold 6 and 8 frames of 3520 bytes. The ECTS `gParticleTexInfos` (0x8007D8D0) gives 5 for
both. Its other 67 records equal the US records, and the US records for 17 and 18 give 6 and 8, so the files were
updated before the table. The 4 extra frames (14,080 bytes) are counted as padding (proven-unused bytes whose content
is known: the decoder reads them as frames), for these reasons:

- **No ECTS level names either file.** No ECTS slot list (bank 0D `[level][10]`) has id 17 or 18. The decoder
  checks this for each file (`particleIdsInUse`). Frames past `frameCount` in a file that a level uses would stay
  uncovered with a warning. In US and debug, id 18 is used only by level 65, and 17 by no level.
- **The ECTS code reads bank 00 the same way.** The ECTS `sprite_initParticleSlots` (0x150098A0) calls
  `rom_loadPathInto(gParticleSlotResources = 0x800A5980, 0x3C, 3, 0x0D, level, 10)`. Bank 0x0D is the ECTS number of
  retail 0C. `gParticleSlotResources` has the same 4 references as in US: the bzero, the load, the read in
  `sprite_loadParticleTextures` and the read in `sprite_buildLevelParticles`. Nothing else writes it.
- **There is only one ECTS reader of the ECTS particle bank (01).** A scan of every call of the root-path walkers
  (`rom_findPath`, `rom_loadPath`, `rom_loadPathTable`, `rom_loadPathTo`, `rom_loadPathInto`, `rom_getPathSize`)
  found one call with bank 1: `rom_findPath(&size, 2, 1, id)` at 0x150099B0 in `sprite_loadParticleTextures`.
  Five calls take the bank from data. One passes 0 (`before00`). Three read a 198-record path table at 0x80070A80,
  and every one of its paths starts with bank 10 (retail 09). The last one is the `effect_newDynModel` load, whose
  bank is `DynModelDesc.assetTable` and which reads a `ModelAsset`.
- **The table has the same readers.** The ECTS code reads its `gParticleTexInfos` at the same 6 places as US:
  `sprite_loadParticleTextures`, `sprite_setupParticleSlot`, `sprite_addLevelParticle`, `sprite_animJitterHeight`
  and twice in `sprite_buildLevelSprites`. `gSpriteTypeFrameCounts` also has the same 8 references as in US.

## HUD image panel ids (bank 1D)

`hud_drawImagePanel` (`src/game/Hud/HudOverlay/hudoverlay.c`) loads `rom_loadPathTo(&table, 1, 0x1D)` as a
`u16` array. Image `index` is texture `table[index]` when `index < size / 2`. Id 0 leaves
`gHudImagePanelSprite.texId` NULL, so nothing is drawn. US has 72 entries. The ECTS code has no `hud_drawImagePanel`
draw, so on ECTS the ids of bank 1D give no texture reading.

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

See [open-questions.md](open-questions.md#textures).
