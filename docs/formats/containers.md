# Containers

## ROM layout
Every ROM has the same top-level parts in the same order. Only the offsets differ. The values are in
`viewer/src/core/versions.ts`. `viewer/test/versions.test.ts` checks each one against the ROM bytes, as
described in [Finding the layout of each version](#finding-the-layout-of-each-version).

| part | US | EU | debug (Oct 2000) | ECTS (Aug 2000) |
|---|---|---|---|---|
| header, IPL3 boot code | 0x0–0x1000 | same | same | same |
| init code (VRAM 0x10001000) | 0x1000–0x290D0 | 0x1000–0x29400 | 0x1000–0xA4E0 | 0x1000–0x9DB0 |
| init data (VRAM 0x80000000 + ROM offset) | 0x290D0–0x2D4B0 | 0x29400–0x2D810 | 0xA4E0–0xD2B0 | 0x9DB0–0xCAF0 |
| init .bss size (not in ROM) | 0x16690 | 0x166C0 | 0xEDA0 | 0xB4A0 |
| RSP microcode (`ucode_ROM_START`, 0x13A60 bytes) | 0x2D4B0–0x40F10 | 0x2D810–0x41270 | 0xD2B0–0x20D10 | 0xCAF0–0x20550 |
| font glyphs (`font_ROM_START`) | 0x40F10–0x42450 | 0x41270–0x427B0 | 0x20D10–0x22240 | 0x20550–0x21A30 |
| game code block | 0x42450–0x19EA88 (rzip) | 0x427B0–0x19EDE8 (rzip) | 0x22240–0x189840 (rzip) | 0x21A30–0x23DA50 (uncompressed) |
| game code size | 0x1FA130 (507 pages) | 0x1FA920 (507 pages) | 0x20BE40 (524 pages) | 0x1EE0F0 |
| game `.data` VRAM, size | 0x80082B20, 0x2E2A0 | 0x80082EB0, 0x2E320 | 0x8005B0F0, 0x2F420 | 0x80068F90, 0x2DF30 |
| debugger segment (VRAM 0x16000000) | 0x19EA88–0x1A37E0 | 0x19EDE8–0x1A3B40 | 0x189840–0x199BA0 | 0x23DA50–0x246E10 |
| texture pool (`compressed_ROM_START`) | 0x1A37E0–0xAB1941 | 0x1A3B40–0xAB223E | 0x199BA0–0xABBCFD | 0x246E10–0xB802DF |
| pool padding (zero) | 0xAB1941–0xAB1950 | 0xAB223E–0xAB2240 | 0xABBCFD–0xABBD00 | 0xB802DF–0xB802E0 |
| root table (`assets_offsets_table_ROM_START`) | 0xAB1950, 30 banks | 0xAB2240, 30 banks | 0xABBD00, 31 banks | 0xB802E0, 32 banks |
| end of the last table file | 0x3F8B800 | 0x3F8C740 | 0x3FB73C8 | 0x3939AE8 |
| zero padding to a 16-byte boundary | none | none | 8 bytes | 8 bytes |
| 0xFF fill up to the end (64 MB) | from 0x3F8B800 | from 0x3F8C740 | from 0x3FB73D0 | from 0x3939AF0 |

The RSP microcode area is byte-identical in all four ROMs, and so is `gUcodeRomTable`. The font has 95
glyph records (94 in ECTS), followed by 5 to 13 zero bytes.

### Finding the layout of each version
The yaml files (`conker.<ver>.yaml`, `conker/conker.<ver>.yaml`, `game.<ver>.rzip.yaml`) gave the first
guesses. The ROM bytes decided. Each step below is a test in `viewer/test/versions.test.ts`.
1. **End of init data.** `boot_romEntry` (`init/Boot/EntryPoint/entrypoint.s`) starts with `lui/addiu $t0`
   = `gIdleThreadStack`, the first `.bss` symbol, which follows init data. The four ROMs give 0x8002D4B0,
   0x8002D810, 0x8000D2B0 and 0x8000CAF0. The RSP microcode starts at the same offset
   (`ucode_ROM_START = init_data_ROM_END` in `undefined_syms.us.txt`).
2. **Init code / init data split.** In all four ROMs, init data starts with the same 0xD0 bytes of RSP boot
   code, right after the `jr $ra` of the last init function. `gRomFiles` (`bootmain.c`) is at init data +
   0x1A00 in all four, and holds `{game code start, debugger start}`.
3. **Microcode and font.** In each `.data`, `gUcodeRomTable` (`sequence.c`) is found by its first row. Its
   largest offset is 0x13A60 in all four, so the font starts at `ucode_ROM_START + 0x13A60`.
   `gFontRomRanges` (`fontload.c`) holds `{font start, game code start}` in each `.data`. The font's glyph
   records (`text_loadFont`) end there, apart from the zero tail.
4. **`.data` VRAM.** For the rzip versions, `boot_mainThread` (`bootmain.c`) loads the game code start,
   the `.data` destination (`gLevelAssetLists` = `game_data_VRAM`) and the debugger start with `lui/addiu`
   pairs. In every version, more than 5000 `lui` pairs in the game code point into `[dataVram,
   dataVram + size)`, and none points into the 4 KB below it.
5. **Debugger and texture pool.** The debugger ends where the texture pool starts. The pool ends at the
   sum of `gTextureRomSizes` (see below). The root table starts at the next 16-byte boundary.
6. **End of the ROM.** After the last table file, debug and ECTS have 8 zero bytes up to a 16-byte
   boundary. Then all four ROMs are filled with 0xFF.

### ECTS game code
The ECTS prototype stores the game code and its `.data` uncompressed, with no page table. Its
`boot_mainThread` calls
`rom_read(0x21A30 + (0x151EE0F0 - 0x15000000), 0x80068F90, 0x80096EC0 - 0x80068F90, 1)`:
- code: ROM 0x21A30–0x20FB20, VRAM 0x15000000–0x151EE0F0. The page-fault handler DMAs a page from
  `0x21A30 + page * 0x1000`. Of the 15351 `jal` instructions to 0x15xxxxxx, 93% land on a function start
  with this base. Only 1% do with 0x26040, the start that `conker.ects.yaml` gave before it was fixed.
- `.data`: ROM 0x20FB20–0x23DA50, VRAM 0x80068F90. The code references `gUcodeRomTable`, `gFontRomRanges`
  and `gTextureRomSizes` at these addresses as often as the US code references the US tables.

`gRomFiles` in ECTS is `{0x21A30, 0x23DA50}`, so 0x21A30–0x26040 is game code too: `conker.ects.yaml` starts
`game.ects` there. The inner `conker/conker.ects.yaml` gives `.data` at VRAM 0x8018C0E0. That value is wrong.

## ROM header (`fixed/header`, format `romheader`)
The standard 64-byte N64 cartridge header. The decoder is `viewer/src/formats/rom/index.ts`; it covers every byte, the
two reserved runs as padding. The IPL3 boot code (`fixed/boot`, 0x40-0x1000) is the same in all four ROMs, so the
offsets below hold for each.

| offset | size | field | US | read by |
|---|---|---|---|---|
| 0x00 | 4 | PI domain 1 timing: latency [7:0], pulse width [15:8], page size [19:16], release [21:20] (`PI_BSD_DOM1_*_REG`, `include/2.0L/PR/rcp.h`) | 0x80371240: 0x40, 0x12, 7, 3 | the console's boot ROM |
| 0x04 | 4 | clock rate | 0x0000000F | `__osInitialize_common` (`src/libultra/os/initialize.c`): `clock &= ~0xF`, 0 keeps `OS_CLOCK_RATE` |
| 0x08 | 4 | entry point | 0x80001000 | IPL3: `lw $t1, 0x8($t3)` at ROM 0x558 (masked to 0x1FFFFFFF, the PI DMA destination of the first 1 MiB after the boot code) and `jr $t1` at 0x7CC: `boot_romEntry` |
| 0x0C | 4 | libultra release, written by the ROM tool | 0x00001447: 2.0G | nothing (the libultra of the ROM is the 2.0G code, `src/libultra/io/controller.c`) |
| 0x10 | 4 | CRC1 | 0x30C7AC50 | IPL3 0x778: `lw $t0, 0x10($t3)`, hangs (`bal` to itself) on a mismatch |
| 0x14 | 4 | CRC2 | 0x7704072D | IPL3 0x784 |
| 0x18 | 8 | reserved | 0 (debug: 0x6F23013A 0x2FC9CB36) | nothing |
| 0x20 | 20 | title, ASCII, space-filled | `CONKER BFD` (debug `CONKER BFD DEBUG`, ECTS `CBFD ECTS`) | nothing |
| 0x34 | 7 | reserved | 0 | nothing |
| 0x3B | 4 | game code: media `N` (cartridge), id `FU`, region `E` (EU `P`) | `NFUE` | nothing |
| 0x3F | 1 | ROM revision | 0 | nothing |

The CRCs are the CIC-NUS-6105 checksum of ROM 0x1000-0x101000, which mixes in the boot code at 0x750
(`tools/n64crc.py`). The decoder computes them in TypeScript and checks them against the header; `viewer/test/rom.test.ts`
also runs `tools/n64crc.py --check` and compares. All four ROMs match.

The reserved words count as padding because nothing reads them. IPL3 reads only words 0x08, 0x10 and 0x14 of the
header (its `lui $tX, 0xB000` loads), and `osInitialize` word 0x04. In the init code, the game code and the debugger segment of
each ROM, no `lui 0xB000` or `lui 0x1000` is followed within 8 instructions by a load at 0x18 or 0x1C from it, and the
only `addiu $a0, $zero, 0x18` (or `0x1C`) next to a `jal` are an exception-handler event number in the init code and a
game function argument, in the same places in all four ROMs. The 8 bytes at 0x18 in the debug ROM are not zero; what
wrote them is not known.

## rzip
A rzip is a big-endian `u32` unpacked size followed by a raw DEFLATE stream, with no zlib or gzip
wrapper. Bit 31 of the size is masked off. It is inflated by `boot_decompress`
(`init/Boot/Inflate/*.s`) and called from `rom_loadInto`/`rom_loadAlloc`
(`game/Rom/RomTable/romtable.c`). `rom_loadInto` traps when the output size differs from the header.
DEFLATE streams end on a 1-byte boundary, and stored sizes are rounded up to even
(`(size + 1) & ~1`).

## Game code block (`boot_mainThread`, `init/Boot/BootMain/bootmain.c`)
| offset | contents |
|---|---|
| +0 | `u32` offset of the compressed `.data` blob, relative to the block |
| +4 | `u32` page offsets, each XOR `0x8039CCCA` and relative to the block, terminated by 0. Page *i* is `[off[i], off[i+1])` |
| pages | 507 rzips, one 4 KB page of game code each (VRAM `0x15000000 + i*0x1000`, paged in on TLB miss by `pagefault.s`) |
| data | one rzip of the game's `.data` (US: `game_data_VRAM` `0x80082B20`, 0x2E2A0 bytes) |

The page table (`game/header`, format `pagetable`) is the first word and the offsets. `boot_mainThread` reads word 0 with
a 16-byte `rom_read` and the offsets with a `rom_read` of `(blockCount + 2) * 4` bytes rounded up to 16, where
`blockCount` comes from the linker (507 US/EU, 524 debug). It XORs and relocates `blockCount + 1` entries: one per page and
the end of the last page. The zero word after them is in the DMA but nothing reads it, so the decoder counts it as
padding (the extractor uses it to find the end of the table). The view lists each page with its VRAM, stored word,
offset, ROM address, stored and unpacked size (the rzip size word; 0x1000, the last page less), and links each page to the
code view at its VRAM (`#/a/game/code?at=<vram>`).

The space reserved after the last page starts with a stale word (US: `80060013`; EU: 2 bytes; debug:
none) and is then zero. The ECTS prototype stores its game code uncompressed (see
[ECTS game code](#ects-game-code)).

## Texture pool (`texture_getRomAddress`, `game/Texture/TextureLoad/textureload.c`)
The pool holds `NUM_TEXTURES` rzips packed back to back from `compressed_ROM_START`, with no table in
ROM. The stored sizes are `const u16 gTextureRomSizes[]` in `.data`, and texture *N* starts at the
pool start plus the sum of the earlier sizes. A size of 0 means no texture.

| version | pool | NUM_TEXTURES | non-empty | gTextureRomSizes |
|---|---|---|---|---|
| US | 0x1A37E0–0xAB1941 | 7762 | 7760 | `.data`+0xF200 (0x80091D20) |
| EU | 0x1A3B40–0xAB223E | 7764 | 7762 | `.data`+0xF220 (0x800920D0) |
| debug | 0x199BA0–0xABBCFD | 7810 | 7808 | `.data`+0xFF10 (0x8006B000) |
| ECTS | 0x246E10–0xB802DF | 8429 | 8427 | `.data`+0x10510 (0x800794A0) |

The extractor checks that the array at the recorded address sums to the pool length. Without a recorded
address, it searches `.data` for `count` u16s whose sum is exactly the pool length. The test checks that
this search finds the recorded address in every version.

The EU pool is the US pool with two files inserted at index 0x8B2 (the images of two EU-only HUD icons): US texture
N is byte-identical to EU texture N below 0x8B2 and to EU texture N + 2 from 0x8B2 on, for all 7760 US files
(`EU_POOL_INSERT` in `viewer/src/formats/texture/evidence/census.ts`, checked by
`viewer/test/texture-evidence-census-eu.test.ts`).

## Pairing the US and EU code (`viewer/src/core/codemap.ts`)
The EU game code is the US code relinked, with some changes (PAL frame rates, an EU settings screen). The tests that
carry a US code proof to EU pair the two builds (`viewer/test/codepair.ts`): each US function of the linker map is
found in the EU code by its instruction words with the relocated fields masked (jal targets, lui immediates, the low
halves of addresses and link-time constants), and the instructions of the two copies are paired. Of the 6101 US
functions of the init and game code, 4969 occur exactly once, 958 short ones repeat and take the address of their
neighbours, and 174 differ (a longest common subsequence pairs them). The pairs give the EU address of each US
`%hi/%lo` address. [textures.md](textures.md#the-census-on-eu) uses this for the texture load census.

## Tables in the `.data` of other versions (`viewer/src/core/signature.ts`)
Each version moves the `.data` tables, and the prototypes change some records. `findTable(hay, needle,
{stride})` looks for a US table in the `.data` of another version. It tries an exact match first. Then it
scores every aligned offset by the number of whole records (`stride` bytes each) that are equal to the
US records. It accepts the best offset when at least 75% of the records match and no other offset comes
within 25% of the records.

The browser has only one ROM, so the addresses that the search finds are recorded in `versions.ts`
`symbols`. `test/versions.test.ts` repeats each search on every local ROM. No table bytes are stored in
the repository. `Explorer.dataSymbol(sym)` gives the offset in `ex.game.data`.

Every `.data` symbol that a decoder reads (`SYMBOLS` in `scripts/gen.ts`, US addresses from the linker map) has an
address in each version, or a reason why it has none. "exact" and "n of m" are `findTable` results with the US bytes
as the needle; "shape" is the decoder's own search, which the test runs with no address given.

| symbol | US | EU | debug | ECTS | how the others were found |
|---|---|---|---|---|---|
| `gTextureRomSizes` | 0x80091D20 | 0x800920D0 | 0x8006B000 | 0x800794A0 | the only u16 run that sums to the pool (see "Texture pool" above) |
| `gParticleTexInfos` (`swarmreset.c`, 69 × 0xA) | 0x80095CE0 | 0x80096090 | 0x8006EF60 | 0x8007D8D0 | exact; ECTS 67 of 69 records |
| `gFixedFontTexture` (fixed font, 0x1000) | 0x80084930 | 0x80084CC0 | 0x8005CFC0 | 0x8006AB00 | exact, and the charset shape search agrees |
| `gTextIconA8Texture` (first text icon TextureDesc) | 0x800915DC | 0x8009198C | 0x8006A5CC | 0x80078B58 | shape (the linked TextureDesc chain; ECTS has its own, [proto.md](proto.md)) |
| `gScriptStartHandlers` | 0x80088420 | 0x800887C0 | 0x80060AD0 | 0x8006E8E0 | code shape: the four lui/addiu pairs of the dispatcher `script_callStartHandler` (`scriptinterp.s`; `findHandlerDispatcher` in `manifest.ts`). The task records end at the tables in US and EU, 8 zero bytes before them in debug, and 0x124 bytes before them in ECTS |
| `gLevelAssetList4` … `D_80090324` (`texturetables.c`) | 0x80090150 | 0x80090500 | 0x80069140 | runs | the unit's US words aligned with the version's (below) |
| `gCosTable` (65 f32) | 0x8009A220 | 0x8009A5E0 | 0x800734C0 | 0x800815E0 | exact |
| `gTintPresets`, `…Steps`, `…Amps`, `…Targets` | 0x800A2CD0, CE8, CEC, D04 | 0x800A30A0, 0B8, 0BC, 0D4 | 0x8007BF30, F48, F4C, F64 | 0x800897F0, 808, 80C, 824 | exact |
| `gRandomState` (8 bytes) | 0x800885B0 | 0x80088950 | 0x80060C60 | 0x8006EA70 | exact |
| `gSkyTextureSets` | 0x800891BC | 0x8008955C | 0x800623BC | 0x8006FD54 | shape (seven pointers to the five-id arrays before them; ECTS has nine) |
| `gLevelAssetLists` | 0x80082B20 | 0x80082EB0 | 0x8005B0F0 | none | shape, at the start of `.data`; the ECTS `LevelHeader` has no assetList |
| `gGroupedObjectDefaults` (12-byte records) | 0x800A26C0 | 0x800A2A90 | 0x8007B930 | 0x800892F0 | exact; debug 112, ECTS 102 of 114 records. Debug has 113 records, ECTS 104 (`datatables.ts`) |
| `gUcodeRomTable` (sequence.c) | `.data`+0x1558 | +0x1558 | +0x1618 | +0x12B8 | its first row |
| `gFontRomRanges` (static, not in the map) | `.data`+0x460 | +0x460 | +0x460 | +0x400 | `{font start, game code start}` |

A shape search alone can be wrong by a record: on debug it puts `gGroupedObjectDefaults` at 0x8007B924, where the
zero word before the table passes as a record, so every index would be off by one. The `findTable` match (112 records
equal at their own index) fixes the address; the decoders read the recorded one.

**`texturetables.c`.** The runtime reads texture ids from this data-only unit by their US addresses
(`src/runtime/tables.ts` `textureWord`). To check a version's layout, `test/versions.test.ts` maps each US pool id to
the id of the byte-identical pool texture of the version (where both are unique), and compares the unit's words.
EU and debug have the US layout: from the recorded `gLevelAssetList4` every one of the 622 (EU) and 592 (debug) translatable
ids matches, and `findTextureTables` finds the same start by its shape. ECTS has another layout: a global alignment of
the 1544 US words with ECTS `.data` 0x80077300–0x80079400 gives runs of words with a constant offset. `versions.ts`
`textureTables` keeps the 36 runs with no mismatching id and at least one matching id per 16 words: 848 US words, 493
matching ids. The unit's first 0x9C bytes (`gLevelAssetList4` to `D_800901F0`) and most of its TextureDescs (US +0x9B4 to
+0x1378) have no run, so those words have no ECTS value (the runtime then uses its labelled defaults). The
`texturetables.c` symbols in the runs are recorded for ECTS.

ECTS symbols with no address, and why:
- `gLevelAssetList4`, `gLevelAssetList1`, `gLevelAssetList2`, `gLevelAssetList3` (the first 0x9C bytes): the lists of `gLevelAssetLists`
  (`levelmodels.c`). The ECTS `LevelHeader` has no `assetList`, so ECTS has no `gLevelAssetLists` either. Only the
  texture id base is taken from `gLevelAssetList4`; for ECTS the runs give every word directly.
- `gAttachCashLowTexId`, `gAttachCashHighTexId` (the cash textures of `attach_applyOwnerEffects`, case 0x8D): the ECTS unit goes from the
  US word at +0xD4 straight to the one at +0xE0, and the ECTS game code has no `player_getStat(0, 6) < 100` test
  (`li $a1, 6` before `slti $at, $v0, 0x64` and two lui/lw loads, which US and debug have). So the model 0x8D slot
  keeps its labelled default on ECTS.
- The TextureDescs at US +0x9B4 to +0x1378 (changed in ECTS): the slots that read them keep their defaults.

## Functions in the code of other versions (`viewer/src/core/codesig.ts`)
Only the US code has a decomp. The other versions hold mostly the same C, compiled by the same compiler, at other
addresses. Two compilations of one function differ only in what the linker fills in: the target of a `jal`, the two
halves of an address (`lui` and the `%lo` of an `addiu`, a load or a store), and stack offsets when a local changed
size. `maskCode()` zeroes those bits. `locateCode()` finds where a run of US instructions lies in another version:
each window of 6 masked instructions votes for a displacement. `alignCode()` is the longest common subsequence of
the masked words of two ranges. `matchFunction()` does both for one function and says how many of its instructions
have an equal one in the other version; when all have, the two are the same C. A changed function still lines up
around its changes, so a call site or a constant of the US function has a known counterpart.

Over the game code, 4663 of the 5529 US functions line up with debug (2667 with every instruction equal) and 4020
with ECTS (1811 with every instruction equal).

`linkConstants()` lists the link-time absolute symbols the code names: every `%hi`/`%lo` pair whose high half is
`lui rX, 0`. The game's texture ids are such symbols. `callSites()` and `addressRefs()` list the calls of a function
and the pairs that build an address.

The first user is the load census of the prototypes ([textures.md](textures.md), "Load census of the prototypes").
The addresses it finds are recorded in `formats/texture/evidence/protocensus.ts`, and
`test/texture-evidence-census-proto.test.ts` repeats each search on the local ROMs.

## Asset table tree (`game/Rom/RomTable/romtable.c`, `include/conker/rom.h`)
A table is an array of `RomTableEntry {s32 offset; s32 info;}`:
- `offset` is relative to the table's own start.
- `info` bits 0–27 hold the size (0 = missing; an `offset` of -1 also means missing).
- bits 28–30 hold the compression (1 = rzip).
- bit 31 marks the last entry (used only by `rom_relocateTable` on tables in RAM).

A table's first offset divided by 8 gives its entry count. `rom_findPath(&size, depth, i0, i1, …)`
starts at the root table (`assets_offsets_table_ROM_START`; US 0xAB1950) and adds each entry's offset
in turn.

Nothing in an entry says whether it points to another table or to a file. That depends on how many
indices the loader passes. The extractor pins the depth per retail bank (`BANK_DEPTH` in
`viewer/src/core/romtable.ts`; `bankDepths(version)` re-keys it by the bank indices of one ROM). The
tests check that the pinned depths match a structural walk on all four ROMs. Some files are tables
themselves, holding offsets relative to the file (`rom_loadPathTable` → `rom_relocateTable`). Only in
one bank does this make the structural walk go deeper: the ECTS cutscene files are uncompressed tables
of the cutscene's parts. In the other ROMs the cutscene files are compressed.

| bank | levels | meaning |
|---|---|---|
| 00 | 1 | particle sprite textures |
| 01 | 1 | character models (`enum CharacterType`) |
| 02 | 2 | character animation frames [type][clip] |
| 03 | 1 | level object models |
| 04 | 1 | level geometry (`enum LevelId`) |
| 05 | 1 | collision quadtrees (two per level) |
| 06 | 2 | cutscenes [level][cutscene] |
| 07 | 1 | save data layout |
| 08 | 2 | task tables |
| 09 | 1 | attachment, particle and HUD models |
| 0A | 2 | object animation frames |
| 0B | 1 | level object spawns |
| 0C | 2 | per-level placement data |
| 0D | 1 | sky data |
| 0E | 1 | spawn records |
| 0F | 1 | model animation tables |
| 10 | 1 | level spawn tables |
| 11 | 1 | model definitions |
| 12 | 1 | spawn table data |
| 13 | 3 | vertex morphs |
| 14 | 1 | script task nodes |
| 15 | 2 | level settings |
| 16 | 1 | voice (MP3 streams) |
| 17 | 1 | audio banks |
| 18 | 1 | HUD water-stage shapes |
| 19 | 1 | path graphs |
| 1A | 3 | context text [lang][…] |
| 1B | 1 | camera shake tables |
| 1C | 2 | menu and credits strings [lang] |
| 1D | 0 | HUD image panel texture ids (a file directly under the root) |

The table above uses the retail bank numbers. The debug and ECTS ROMs number most banks differently.
See the bank map below.

## Bank map (`versions.ts` `banks`)
The debug ROM has one bank that the retail ROMs do not have, and ECTS has two. The other banks are the
retail banks, in the retail order:

| retail bank | US, EU | debug | ECTS |
|---|---|---|---|
| (prototype bank `before00`) | — | — | 00 |
| 00–17 | 00–17 | 00–17 | 01–18 |
| (prototype bank `after17`) | — | 18 | 19 |
| 18–1D | 18–1D | 19–1E | 1A–1F |

How the map was found (`test/versions.test.ts`, "bank map by content"):
- **Content.** For every bank of EU, debug and ECTS, the test unpacks each file and looks for
  byte-identical files in the US ROM. When a bank has a file in common with US, it has the most files in
  common with its mapped retail bank. This is true for 28 EU banks, 25 debug banks and 22 ECTS banks.
  Examples: ECTS 01 has the same 56 particle textures as US 00. Debug 13 and ECTS 14 have the same 69
  vertex morph files as US 13. Debug 19 and ECTS 1A have the same water-stage shape file as US 18.
- **Structure,** for the banks with no identical file. These are EU 04 and 1D; debug 04, 07, 12, 17
  and 1E; and ECTS 05, 08, 09, 0E, 13, 18, 1E and 1F. The test asserts this list, so a change to it
  fails. For each of these banks it also asserts these facts against the US bank:
  - level geometry (retail 04: EU 04, debug 04, ECTS 05): 69 entries, every level that US has is
    present, and the first file starts with the same header word. The EU files have the same sizes as
    the US files, but different bytes.
  - save data layout (retail 07: debug 07, ECTS 08): one entry, one 0x45-byte file.
  - task tables (retail 08: ECTS 09): 5 entries; only the first is a table, of 9 files.
  - sky data (retail 0D: ECTS 0E): every file is 0x168 bytes (9 files in ECTS, 7 in US).
  - spawn table data (retail 12: debug 12, ECTS 13): files at the same 17 indices as US, all of one
    size (0x60 in US and debug, 0x50 in ECTS). 15 debug files and 11 ECTS files start with the same 8
    bytes as the US file. The others are all zero in one of the two ROMs.
  - audio banks (retail 17: debug 17, ECTS 18): 5 and 4 entries instead of 7, and the first three
    files start with the same 8 bytes as the US ones.
  - menu and credits strings (retail 1C: ECTS 1E): 5 language entries. All 5 are tables in ECTS; US
    fills only the first. The first file starts with the same 16 bytes.
  - HUD image panel ids (retail 1D: the last bank of every ROM): a 0x90-byte file directly under the
    root.
- **Prototype banks.** `after17` (debug 18, ECTS 19) holds the same 6 compressed files (0xE10 or 0xBC0
  bytes unpacked) in both ROMs. No retail file is equal to any of them. `before00` (ECTS 00) holds 71
  compressed files of 0x80 bytes. No US C loads either bank, but the US C still has the record and the replay
  code of `after17`: each file is an array of `struct DemoInput {s8 x; s8 y; u16 time; u16 buttons}` that
  `os_playDemoInput` (`src/game/Os/EepromWrite/eepromwrite.c`) replays into controller 1 during the attract demo
  (`gFrontEndState` 2); retail dropped the bank and kept the code. `before00` holds view settings (fovX, fovY and
  two more floats per screen layout; layout from ROM evidence, meaning inferred). Both are in [proto.md](proto.md).
- **Enums.** The banks indexed by `enum CharacterType` and `enum LevelId` use the same indices in every
  version. ECTS has 182 character entries instead of 187. In its model definitions (retail bank 11), 104
  files are identical to US files, all at the same index, including indices 172–181. So the ECTS indices
  are the first 182 US types. Every version has 69 level entries. An equal count does not prove an equal
  order, so the test ("identical files in the LevelId and CharacterType banks sit at the same index")
  also compares the first index below the bank (the enum value) of every file that is identical to a US
  file. It covers the level banks 04, 05, 06, 0B, 0C, 0E, 10, 15 and 19 and the character banks 01, 02
  ([type][clip]: only the type is compared), 0F (indexed by `model_getAnimGroupLeader(id)`), 11 and 12:

  | version | level banks: same index / other index | character banks: same / other |
  |---|---|---|
  | EU | 1,228 / 0 | 5,701 / 0 |
  | debug | 602 / 16 | 5,454 / 2 |
  | ECTS | 266 / 51 | 3,629 / 37 |

  Most "other index" files are identical to several US files, for example empty-looking records that
  many levels share, so they say nothing about the order. The test lists the remaining files, which are
  identical to exactly one US file at another index:
  - debug bank 15, `[level][1]` for levels 34, 43, 45, 48, 51, 52, 56 and 63. These files are 2 bytes.
    Each one is 2 less than the US value at the same level, and so equals the US value of another level.
    ECTS bank 16 (retail 15) levels 33 and 34 are the same kind of 2-byte file.
  - debug bank 0C, `[44][4]` (0x138 bytes), equal to US `[19][4]`; ECTS bank 11 (retail 10) entry 33
    (0x50 bytes), equal to US entry 52. These are small files, and two levels can share one.
  - ECTS bank 03 (retail 02), character 22, clips 66–73: 8 animation clips that US has only under
    character 0.
  - retail bank 0F, debug entries 61 and 104 and ECTS entries 118 and 163. The bank is indexed by the
    animation group leader, and these may be characters whose group changed. This is not verified.

Format modules match an asset by `asset.bank` (the retail bank number, or `'before00'`/`'after17'`), not
by `asset.path[0]`. `Explorer.bank(key)` gives the index of a bank in the loaded ROM.
`Explorer.retailNode([key, …])` and `Explorer.retailAsset([key, …])` walk a path that starts with a
retail bank number, which is the number that `rom_findPath` gets in the decomp's C.

## Asset ids
An id depends only on the structure of the ROM, so a new decoder or a corrected bank map never changes it:
- `t/<path>`: a table file, by the indices that the `rom_findPath` of this ROM walks. The first index is
  the bank index in this ROM. For example, `t/1/5` is a character model in US, EU and debug, and `t/2/5`
  is the same character model in ECTS. `asset.bank` gives the retail meaning.
- `tex/<n>`: texture *n* of the pool, the index that the game passes to `texture_getRomAddress`.
- `fixed/<id>`: `header`, `boot`, `init`, `init_data`, `ucode`, `font`, `debugger`, `pool-pad`, `end-pad`
  (debug and ECTS only) and `end-fill`.
- `game/<part>`: `header`, `table-pad`, `code`, `code-leftover` (US and EU only), `code-pad`, `data` and
  `data-pad` for the rzip versions. ECTS has only `code` and `data`, both uncompressed.

## Verified versions
`versions.ts` `verified` is true for a version when all of these hold (the UI shows "work in progress" otherwise):
1. Every format module claims its assets by `asset.bank` and walks retail paths, so it runs on the version.
2. Every format test (`viewer/test/<format>.test.ts`) decodes every asset of its formats on that ROM with no error,
   with the coverage it pins (100%, or a listed set of short assets, each with its reason) and no warning it does not
   list. A layout that differs in the version is decoded as the version has it ([proto.md](proto.md)), not skipped.
3. Every `.data` address the decoders read is recorded in `versions.ts` (or the table above says why there is none),
   and `test/versions.test.ts` finds it again from the US bytes or by the decoder's own search.
4. `test/versions.test.ts` ("a verified version"): the Explorer indexes the ROM with no issue, nothing is left with
   the `raw` format (the ROM header and the game code page table have their own formats), and the
   coverage of the whole ROM has 0 errors and 0 unknown bytes.

All four versions are verified. "Checked" is not "understood": some prototype fields are inferred or unknown
([proto.md](proto.md), "Open questions"), and every version keeps the US-level gaps (guessed texture readings,
unreferenced vertices, and bytes that are proven unused and counted as padding: clip frame tails, the `after17` records
the replay never reads, the ECTS particle frames no level loads). Known
ECTS gaps that do not stop a decoder: the `.data` words above with no address, and the 61 ECTS bank 09 models with
no US id ([anim.md](anim.md), "Versions"), which get no game-logic runtime.

## Container-level coverage
With no format decoders, every byte of all four ROMs belongs to an asset, a table, code or checked
fill. `test/versions.test.ts` checks this ("has 0 unknown bytes at the container level").
