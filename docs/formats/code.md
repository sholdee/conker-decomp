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
| `fixed/init` | init `.text` | US/EU `0x10001000` (TLB); debug/ECTS `0x80001000` (assumed) | `conker.us.yaml` `init` |
| `fixed/init_data` | audio microcode, init `.data`/`.rodata` | `0x80000000` + ROM offset | `conker.us.yaml` `init_data` |
| `fixed/ucode/*` | RSP microcode parts | IMEM / DMEM | `sequence.c` `gUcodeRomTable` |
| `game/code` | game `.text` (507 rzip pages) | `0x15000000` | `bootmain.c` `boot_mainThread`, `pagefault.s` |
| `game/data` | game `.data`/`.rodata` | US `0x80082B20`; derived for EU/debug | linker map, `undefined_syms.us.txt` |
| `fixed/debugger` | debugger `.text` + `.data`/`.rodata` | `0x16000000` | `debugger_VRAM` |
| `game` (ECTS) | game code and data, stored flat | `0x15000000` (code) | `unpackGameCode` |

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

| version | init | init_data | ucode |
|---|---|---|---|
| US | 0x1000–0x290D0 | 0x290D0–0x2D4B0 | 0x2D4B0–0x40F10 |
| EU | 0x1000–0x29400 | 0x29400–0x2D810 | 0x2D810–0x41270 |
| debug | 0x1000–0xA4E0 | 0xA4E0–0xD2B0 | 0xD2B0–0x20D10 |
| ECTS | 0x1000–0x9DB0 | 0x9DB0–0xCAF0 | 0xCAF0–0x20550 |

The game `.data` VRAM of EU and debug is derived from the same `.bss` numbers:
`game_data_VRAM = init .bss end + 0xFE0 (gPageSlots) + 0x3E000 (D_80044B20)`, as in
`undefined_syms.us.txt`. The extractor accepts the address only when more than 30% of the game code's
`%hi`/`%lo` references land in it (US 41%, EU 42%, debug 41%). For ECTS the check fails (19%), so its
data has no VRAM. ECTS `.text` ends after the last `jr $ra` (16-byte aligned); the same rule finds the
end of the debugger `.text` in versions without a map.

## Symbols (US)
`scripts/gen.ts` writes `src/gen/map.us.ts` from `conker/build/conker.us.map`: every input section
(object file, `.text`/`.data`/`.rodata`/`.bss`, VRAM, size) and every global symbol, plus the static
symbols that `conker/symbol_addrs.us.txt` names inside a mapped section (a GNU ld map lists only
globals). A symbol's size runs to the next symbol or the end of its input section. Object paths under
`src/` link to the decomp source on GitHub (function permalinks use `path:function`).

Without a map, function starts are `jal` targets, region starts, and an `addiu $sp, $sp, -N` that
follows a `jr $ra` and its delay slot. They are named `func_XXXXXXXX`; referenced data is `D_XXXXXXXX`.

## Analysis
- **Labels**: branch targets, and data words that point inside a function (jump tables).
- **`%hi`/`%lo` pairs**: a `lui` and a later `addiu`/load/store on the same base register. Tracking
  restarts at each function start and after an unconditional jump's delay slot; any other write to the
  register ends the pair. A pair is kept only when its address is in a known segment.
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
asset per part: `fixed/ucode/<i>.text`, `fixed/ucode/<i>.data` (`i` = table index), plus
`unref.text` (0x0–0x4560) and `unref.data` (0xEC60–0x10460), which no C found so far loads.

The graphics microcodes' data holds the string `RSP Gfx ucode F3DEX.NoN fifo 2.08 Yoshitaka Yasumoto
1999 Nintendo.` (visible in the hex rows).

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
| unreferenced A, B, C | 0x1718, 0x1710 and 0x1730 bytes, each with a 0x800-byte data part in `unref.data` whose table starts at DMEM 0x0 |

Microcode 1's text ends with 8 zero bytes after its last piece. A 16-byte alignment gap separates
unreferenced microcodes A and B. Both are shown as hex.

### The audio microcode (`init_data`)
`audio_handleFrame` (`src/init/Audio/AudioMgr/audiomgr.c`) builds the audio task:
`ucode_boot = rspbootTextStart` (0xD0 bytes, `rspbootTextEnd`), `ucode = rspbootTextStart + 0xD0`,
`ucode_data = D_8002C960`, `ucode_data_size = SP_UCODE_DATA_SIZE` (0x800). The microcode block ends at
`D_800290D0 + 0x1A00` (`D_1002AAD0`), so the audio text is 0x1930 bytes, which its overlay table
confirms. `D_8002C960` is the last 0xB50 bytes of `init_data`; the task DMAs only its first 0x800.

## Coverage
Code assets keep the `code` byte status in the coverage meter. `Decoded.covered` lists the bytes that
the listing interprets: instructions (MIPS and RSP), and `.data` with a linker map (US). Microcode data
and blobs with no known meaning are shown as hex rows but are not covered. The tests check that every
listing has exactly one row for each byte of its asset.

## Open questions
- What loads `unref.text`/`unref.data` (three microcodes, text 0x1718/0x1710/0x1730 bytes)? No C in the
  decomp references `ucode_ROM_START` below `gUcodeRomTable`'s offsets.
- The meaning of `D_8002C960` bytes 0x800–0xB50 (not part of the audio task's DMA).
- The init VRAM of the debug and ECTS prototypes (shown as `0x80001000`, the header's entry point).
- The ECTS game `.data` VRAM.
