# Textures

Decoders: `viewer/src/formats/texture/` (`texinfo.ts` builds the texture-info index, `decode.ts` turns bytes
into images, `index.ts` holds the format modules), `viewer/src/n64/texels.ts` (N64 texel formats) and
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

**TMEM interleave.** Every pool texture is loaded with `G_LOADBLOCK` and `dxt = 0`: in display lists
(`F3000000 07xxx000`), in `sprite_loadTexture`, in `hud_drawSprite` and in `env_drawSkybox`. With `dxt = 0`
the RDP copies DRAM to TMEM unchanged. The texture sampler swaps the 32-bit words of every odd row (the 64-bit
words for 32-bit texels). So the files are stored with their odd rows already swapped, and the decoder undoes
that. The decoded mip levels match their base image, which confirms the layout and the padding.

**TextureDesc fmt 5** (`include/structs.h`): an RGBA16 w×h image followed by an I4 w×h image (I4 rows padded
to 8 bytes). `sprite_loadTexture` loads both in one block and sets tile `tile + 1` to `G_IM_FMT_I, G_IM_SIZ_4b`
at `tmem + w*h/4`. The view shows colour from the RGBA16 image and alpha from the I4 image (the particle
combiner `0,0,0,TEXEL0, 0,0,0,TEXEL1`).

## The texture-info index (`texinfo.ts`)

The index collects candidate readings from evidence, strongest first. A candidate counts only when it uses
every byte of the file, with a mip chain when one is needed.

1. **`.data` structs** that name a texture by asset id (`addr < 0x10000000`). These are `TextureDesc`
   `{addr, frameCount, pad5, width, height, fmt, siz}`, `Texture` `{addr, width, height, fmt, siz, frames}`
   and `HudSprite` `{texId, pad4, width, height, fmt, siz}`, in `src/game/Texture/TextureTables/texturetables.c`
   and elsewhere. They are found by scanning `.data` at 4-byte alignment. Because of the exact-size rule,
   chance matches are rare. A `TextureDesc` whose `addr` points into `.data` names a list of `frameCount`
   frame ids. A `HudSprite` texture over 0x1000 bytes holds several w×h tiles stacked (`hud_drawSprite`
   streams them).
2. **Bank 1D ids** (see below), drawn through `gHudImagePanelSprite`, which is RGBA16 64x22 in stacked tiles.
3. **Skybox tiles.** `gSkyTextureSets` (`src/game/Env/Sky/sky.c`) is 7 sets of 5 first-tile ids. Each face is
   a 6x12 grid of 64x32 tiles (`gSkyFaces` are 360x360, drawn as 60x30 quads). Each tile is CI8 (palette at
   +0x800) or CI4 (palette at +0x400), with an RGBA16 TLUT (other mode `0x08AC0F`). The size tells the two
   apart: 0xA00 bytes or 0x420 bytes. The table is found by its shape: 7 pointers to the seven 20-byte arrays
   just before it. This also gives the VRAM base of `.data` for EU, debug and ECTS.
4. **Display lists** in banks 01, 03, 04, 06, 09, 10 and 11 (all banks on ECTS), and the static `Gfx` lists in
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

When a candidate has the right format and width but the wrong height, the height comes from the file size,
and a note says so. Examples are a tile size that wraps, or the leftover tile of a big image.

**Guesses.** Some textures have no fitting evidence. On US this is 1709 of 7760 (the rest: 3116 from display
lists, 415 from tables, 2520 sky tiles). For these, the index proposes readings that use every byte: first the
readings of described textures of the same size, then common shapes. `decode()` then picks the least noisy
one: neighbour differences divided by the image's spread. A wrong width or format turns into noise. On US, guesses cover
4,367,749 of the 16,305,205 unpacked texture bytes (26.8%). Coverage counts these bytes as decoded,
because the chosen reading interprets each one, but treat them as provisional. Each guess carries a warning, and the view lists the other readings with their scores. On a sample checked by eye, the
picks look right, and their mip levels match their base images.

| version | display lists | tables | sky | guessed | notes |
|---|---|---|---|---|---|
| US | 3116 | 415 | 2520 | 1709 | |
| EU | 3116 | 415 | 2520 | 1711 | |
| debug | 3122 | 372 | 2520 | 1794 | bank 1D is not a flat id list here |
| ECTS | 3151 | 233 | 2520 | 2523 | banks mean other things; all are scanned for display lists |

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
  `manifest.json`. For each asset it uses the first exporter of its format, or the raw unpacked `.bin` when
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
- The guessed textures (22% on US) have no use that this scan finds. Some may be animation frames selected by
  code (texture animation, `texture_addBinding` segments), and some may be unused. Following
  `game/Prop/TextureAnim` and the code's literal `texture_getAddress` ids would describe more of them.
- The debug ROM's bank 1D and the ECTS bank meanings are not mapped.
