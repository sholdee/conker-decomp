# Code: MIPS and RSP

The code regions hold CPU code and data and the RSP microcodes. The viewer shows every byte of them
as a listing: instructions, data words, strings, zero fill and (for blobs whose meaning is not known)
hex rows. Decoder: `viewer/src/formats/code/`. Disassemblers: `viewer/src/n64/mips.ts` (VR4300),
`viewer/src/n64/rsp.ts` (RSP scalar and vector units) and `viewer/src/n64/overlay.ts` (microcode
overlay tables).

## Code assets
| asset | what | VRAM | source |
|---|---|---|---|
| `fixed/boot` | IPL3 boot code | `0xA4000040` (SP DMEM) | ROM header |
| `fixed/init` | init `.text` | `0x10001000` (TLB) in every version, plus its KSEG0 view at `0x80001000` | `conker.<ver>.yaml` `init` |
| `fixed/rspboot` | RSP boot code (0xD0 bytes) | IMEM `0x04001000`; CPU `0x80000000` + ROM offset | `audiomgr.c` `rspbootTextStart` |
| `fixed/audio_ucode` | audio microcode text (0x1930 bytes) | IMEM, placed by its overlay table | `audiomgr.c` `audio_handleFrame` |
| `fixed/init_data` | init `.data`/`.rodata` | `0x80000000` + ROM offset | `conker.us.yaml` `init_data` |
| `fixed/audio_ucode_data` | audio microcode data (0xB50 bytes, `D_8002C960` in US) | DMEM; CPU `0x80000000` + ROM offset | `audiomgr.c` `audio_handleFrame` |
| `fixed/ucode/*` | RSP microcode parts (22: 8 table entries and 3 unreferenced microcodes, text and data each) | IMEM / DMEM | `sequence.c` `gUcodeRomTable` |
| `game/code` | game `.text` (507 rzip pages; ECTS: uncompressed) | `0x15000000` | `bootmain.c` `boot_mainThread`, `pagefault.s` |
| `game/data` | game `.data`/`.rodata` | US `0x80082B20`, EU `0x80082EB0`, debug `0x8005B0F0`, ECTS `0x80068F90` | `conker.<ver>.yaml` `game_data` |
| `fixed/debugger` | debugger `.text` + `.data`/`.rodata` | `0x16000000` | `debugger_VRAM` |

The `game/code` and `game/data` assets unpack to the decompressed bytes (`Explorer.unpacked`), so the
hex view and the raw export show the code itself.

## Region boundaries in other versions
EU, debug and ECTS have no linker map. Their `init`, `init_data` and `ucode` regions come from ROM
evidence that follows the C:
- `boot_romEntry` (`src/init/Boot/EntryPoint/entrypoint.s`) clears `.bss` from `$t0` for `$t1` bytes.
  `$t0` is the end of `init_data` as a KSEG0 address, which is also `ucode_ROM_START`
  (`undefined_syms.us.txt`: `ucode_ROM_START = init_data_ROM_END`). The extractor decodes these
  instructions (`entryBss` in `space.ts`), and the tests check that each version's table agrees.
- `init_data` starts with rspboot (`rspbootTextStart = D_800290D0`, the start of `init_data`). The
  tests check that the first 0x1A00 bytes of `init_data` (rspboot and the audio microcode text) are
  the same in every version, and that the 0x13A60-byte microcode block is byte-identical too.

The table gives the whole init data block. It holds four assets: `fixed/rspboot`, `fixed/audio_ucode`,
`fixed/init_data` and `fixed/audio_ucode_data` (`bootRegions` in `core/versions.ts`).

| version | init | init data block | ucode |
|---|---|---|---|
| US | 0x1000–0x290D0 | 0x290D0–0x2D4B0 | 0x2D4B0–0x40F10 |
| EU | 0x1000–0x29400 | 0x29400–0x2D810 | 0x2D810–0x41270 |
| debug | 0x1000–0xA4E0 | 0xA4E0–0xD2B0 | 0xD2B0–0x20D10 |
| ECTS | 0x1000–0x9DB0 | 0x9DB0–0xCAF0 | 0xCAF0–0x20550 |

The init VRAM is `0x10001000` in every version (`initVram` in `versions.ts`, from the `init` segment
of each `conker.<ver>.yaml`). The ROMs agree: most `%hi`/`%lo` pairs in each init that point into init
itself use the `0x1000xxxx` view (the tests check this), and `boot_romEntry` jumps to the KSEG0 view
of its TLB setup before the TLB maps `0x10000000`.

The game `.data` VRAM (`dataVram` in `versions.ts`) comes from `game_data` in `conker.<ver>.yaml`. The
tests check it for each version: a `%hi`/`%lo` pair in the game code builds the address of
`gUcodeRomTable` (found in `.data` by its shape), which `cutscene_loadMicrocodes` reads. For a version
with no `dataVram`, the extractor derives `init .bss end + 0xFE0 (gPageSlots) + 0x3E000 (D_80044B20)`,
as in `undefined_syms.us.txt`, and keeps it only when that exact check passes. (The derived address is
right for EU but 0xC0 too low for debug, so the yaml value is used.) ECTS stores code and data flat;
its `.text` ends after the last `jr $ra` (16-byte aligned), and its data has no VRAM: the yaml's ECTS
`game_data` address fails the check. The same `jr $ra` rule finds the end of the debugger `.text` in
versions without a map.

## Symbols (US)
`scripts/gen.ts` writes `src/gen/map.us.ts` from `conker/build/conker.us.map`: every input section
(object file, `.text`/`.data`/`.rodata`/`.bss`, VRAM, size) and every global symbol, plus the static
symbols that `conker/symbol_addrs.us.txt` names inside a mapped section (a GNU ld map lists only
globals). A symbol's size runs to the next symbol or the end of its input section. Object paths under
`src/` link to the decomp source on GitHub (function permalinks use `path:function`).

`gen.ts` fails when an object path under `src/` in the map does not exist in `conker/` (a map built
before source files moved), and warns when `conker/src` has files newer than the map.

EU, debug and ECTS have no map. `gen.ts` writes the names and addresses of `conker/symbol_addrs.<v>.txt`
(125, 7 and 52 symbols, mostly libultra in init) to `src/gen/syms.other.ts`; a symbol inside a code
range is a function. Other function starts are `jal` targets, region starts, and an `addiu $sp, $sp,
-N` that follows a `jr $ra` and its delay slot. They are named `func_XXXXXXXX`; referenced data is
`D_XXXXXXXX`.

## Analysis
- **Labels**: branch targets, and data words that point inside a function (jump tables).
- **`%hi`/`%lo` pairs** (`pairs.ts`): a `lui` and a later `addiu`/load/store on the same base
  register. IDO's indexed form `lui $at, %hi(sym); addu $at, $at, $tN; lw $x, %lo(sym)($at)` keeps the
  pair: an `addu` that adds another register to the high half's register does not end it. Tracking
  restarts at each function start and after an unconditional jump's delay slot; any other write to the
  register ends the pair. A pair is kept only when its address is in a known segment. In US game code,
  1,284 of 19,126 `lui`s of RAM addresses stay unpaired.
- **Asset links**: `gUcodeRomTable` links its 16 microcode parts, `gTextureRomSizes`
  (`levelmodels.c`) every non-empty pool texture, `gParticleTexInfos` (`swarmreset.c`; indexed by the
  id that `levelspritesetup.c` passes to `rom_findPath(&size, 2, 0, id)`) entry `i` to asset `[0, i]`,
  and `gRomFiles` (`bootmain.c`) every asset inside each entry's ROM range.
- **Cross-references**: calls, tail jumps to functions, `%hi`/`%lo` pairs and data words, from every
  code asset, indexed by target.
- **Data**: each symbol piece is shown as `.asciz` (a NUL-terminated printable run of 4+ characters,
  padded to a word), `.space` (zero runs of 16+ bytes), or `.word` (with the symbol name when the word
  points at one, otherwise a float or ASCII comment).

The test `test/mips.test.ts` compares the MIPS disassembler with spimdisasm's text in the decomp's
hand-written `.s` files (15,274 instructions); they agree except where spimdisasm writes COP0
registers as numbers.

## RSP microcode
### The microcode block (`fixed/ucode`)
`cutscene_loadMicrocodes` (`src/game/Cutscene/Sequence/sequence.c`) DMAs two microcodes for the
current graphics mode from `ucode_ROM_START + gUcodeRomTable[i]`:
```c
typedef struct { s32 textStart, textEnd, dataStart, dataEnd; } UcodeRomEntry;  // relative to ucode_ROM_START
static UcodeRomEntry gUcodeRomTable[8];  // 0-3: gUcodeText, 4-7: gAltUcodeText
```
The table is static, so other versions find it by shape (`findUcodeTable`, `core/ucode.ts`): eight
entries whose text ranges and data ranges each tile one span. It is the same in all four ROMs:
texts 0x4560–0xEC60, data 0x10460–0x13A60, each data part 0x6C0 bytes. The block splits into one
asset per part: `fixed/ucode/<i>.text`, `fixed/ucode/<i>.data` (`i` = table index).

The rest of the block, text 0x0–0x4560 and data 0xEC60–0x10460, is not loaded by any C found so far.
It holds three more microcodes, A, B and C (`splitUnref` in `core/ucode.ts`): the data span is three
0x800-byte DMEM images, each with an overlay table at DMEM 0, and the table gives the length of each
text. The texts follow each other, each starting 16-byte aligned: A 0x0–0x1720 (0x1718 bytes of text),
B 0x1720–0x2E30, C 0x2E30–0x4560. They are the assets `fixed/ucode/{A,B,C}.{text,data}`. When the
layout does not hold, the spans stay `unref.text` and `unref.data`.

The graphics microcodes' data holds an F3DEX2 2.08 fifo ID string each (visible in the hex rows):
`F3DEX.NoN`, `F3DEXBS.NoN`, `F3DEX`, `F3DEXBS` (entries 0-3) and `F3DEXBG.NoN`, `F3DEXBGBS.No`,
`F3DEXBG`, `F3DEXBGBS` (entries 4-7). What they do, and how they were run, is in
[gfx-ucode.md](gfx-ucode.md).

### Overlay tables
A microcode text is larger than IMEM (0xF80 bytes from IMEM 0x080). Its data (the DMEM image) holds
`{u32 textOffset; u16 sizeMinus1; u16 imemAddress;}` entries for the pieces it loads on demand, as in
Nintendo's microcodes. `findOverlayTable` takes the longest run of such entries whose pieces follow
each other, then adds any entry elsewhere in the data that starts where the chain ends. The start of
the text, when no entry covers it, runs at IMEM 0x080 (rspboot loads it there).

| microcode | text pieces (offset → IMEM) |
|---|---|
| graphics 0–7 | 0x0 → 0x1080 (0xF80), 0xF80 → 0x1000, 0x1018 → 0x1000, 0x1188 → 0x12D8 (microcode 0: two entries at DMEM 0x500, the third at 0x6A8) |
| audio (`init_data`) | 0x0 → 0x1080 (0xF70), 0xF70 → 0x1238 (table at DMEM 0x0 of `D_8002C960`) |
| unreferenced A, B, C | 0x1718, 0x1710 and 0x1730 bytes, each with a 0x800-byte data part whose table starts at DMEM 0x0 |

Microcode 1's text ends with 8 zero bytes after its last piece, and `A.text` ends with the 8-byte
alignment gap before B. Both are shown as hex and labelled zero padding only after the bytes are
checked to be zero (otherwise "meaning not known").

### The audio microcode (the init data block)
`audio_handleFrame` (`src/init/Audio/AudioMgr/audiomgr.c`) builds the audio task:
`ucode_boot = rspbootTextStart` (0xD0 bytes, `rspbootTextEnd`), `ucode = rspbootTextStart + 0xD0`,
`ucode_data = D_8002C960`, `ucode_data_size = SP_UCODE_DATA_SIZE` (0x800). The microcode block ends at
`D_800290D0 + 0x1A00` (`D_1002AAD0`), so the audio text is 0x1930 bytes, which its overlay table
confirms. `D_8002C960` is the last 0xB50 bytes of the block; the task DMAs only its first 0x800. These
three parts are their own assets, and the audio microcode view (`formats/audio-ucode`) shows their listing.

## Coverage
Code assets keep the `code` byte status in the coverage meter. `Decoded.covered` lists the bytes that
the listing interprets: MIPS instructions, RSP text, the RSP overlay tables, and the `.data`/`.rodata`
bytes inside the extent of a linker-map symbol (US only; a symbol's extent runs to the next symbol or
the end of its input section). Not covered, but shown as word or hex rows: `.data` bytes before the
first symbol of their input section (about 29 KB of the US game `.data`), all `.data` of the versions
without a map, RSP data, `D_8002C960` (the audio microcode data) apart from its overlay table, and
blobs with no known meaning. The tests check that every listing has exactly one row for each byte of
its asset.

US, covered/total bytes: `fixed/init` 164,048/164,048; `fixed/init_data` 12,872/17,376; `game/code`
2,072,880/2,072,880; `game/data` 159,724/189,088; `fixed/debugger` 17,720/19,800; all code and
microcode assets 2,492,076/2,547,704.

## Open questions
- What loads microcodes A, B and C (text 0x1718/0x1710/0x1730 bytes)? No C in the
  decomp references `ucode_ROM_START` below `gUcodeRomTable`'s offsets.
- The meaning of `D_8002C960` bytes 0x800–0xB50 (not part of the audio task's DMA).
- The ECTS game `.data` VRAM and the code/data split of its flat game block (`conker.ects.yaml`
  gives `game_data` at `0x8018C0E0`, but no `%hi`/`%lo` pair reaches `gUcodeRomTable` there).
