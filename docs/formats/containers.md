# Containers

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

The space reserved after the last page starts with a stale word (US: `80060013`) and is then zero.
The ECTS prototype stores its game code uncompressed.

## Texture pool (`texture_getRomAddress`, `game/Texture/TextureLoad/textureload.c`)
The pool holds `NUM_TEXTURES` rzips packed back to back from `compressed_ROM_START`, with no table in
ROM. The stored sizes are `const u16 gTextureRomSizes[]` in `.data`, and texture *N* starts at the
pool start plus the sum of the earlier sizes. A size of 0 means no texture.

| version | pool | NUM_TEXTURES | non-empty | gTextureRomSizes |
|---|---|---|---|---|
| US | 0x1A37E0–0xAB1941 | 7762 | 7760 | `.data`+0xF200 (0x80091D20) |
| EU | 0x1A3B40–0xAB223E | 7764 | 7762 | `.data`+0xF220 |
| debug | 0x199BA0–0xABBCFD | 7810 | 7808 | `.data`+0xFF10 |
| ECTS | 0x246E10–0xB802DF | 8429 | (not checked) | found by signature |

For versions without a known address, the extractor finds the array by searching for `count` u16s
whose sum is exactly the pool length.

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
indices the loader passes. The extractor pins the depth per bank (`BANK_DEPTH` in
`viewer/src/core/romtable.ts`), and the tests check that the pinned depths match a structural walk on
US and EU. Some files are tables themselves, holding offsets relative to the file
(`rom_loadPathTable` → `rom_relocateTable`).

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

The debug prototype adds bank 1D (31 banks in total). ECTS has 32 banks, and their meanings differ;
both are still to be mapped.
