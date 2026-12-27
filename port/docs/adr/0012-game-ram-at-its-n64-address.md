---
status: accepted (2026-12-04)
---
# The N64 RAM is mapped at its N64 address

The platform maps 8 MB at 0x80000000, the KSEG0 address of the N64's RAM. The game's own globals stay host globals. The
matching build gets a few symbols from its linker script, for example `gPageSlots`, `gAudioHeapMemory` and `D_800E9D10`.
`port/src/data/layout.ld` gives them their US addresses. So the heap arena, the fixed buffers of `memorylayout.c`
(0x803F5000 and others) and the low-memory boot words (0x80000300) are where the game expects them. The ROM is mapped
read-only at 0xB0000000 (KSEG1 cartridge space), so `IO_READ` of a ROM address works. The PI registers page at
0xA4600000 reads as zero.

We measured three options on the boot path, up to `game_loadLevel`. The count is the port edits to the game source that
the memory model causes:

| Option | What | Edits |
| --- | --- | ---: |
| A-lite (chosen) | RAM at 0x80000000, and globals stay host globals | 2 |
| A-full | also link the game's `.bss` and `.data` at their N64 addresses (`-Tbss`, `-Tdata`) | 1, but fragile |
| B | RAM is a host allocation anywhere | 4 or more |

The boot path has four port edits in all. Two come from the memory model, and the table counts only those. `heap_free`
reads a tag through byte 0 of a word. That is a byte-order edit, and every option needs it. `light_reset` clears 56
bytes of a 48-byte struct, which on the N64 also clears the next variable. That is a layout edit. A-full would avoid it,
because there the game's data keeps its N64 layout. More edits of this kind will come with A-lite.

A-lite needs two edits. `boot_entry` clears the BSS as one range up to `gPageSlots`, and the host's BSS is not that
range. `boot_entry` also loads the game segment's `.data` from the ROM, which the host links instead.

A-full puts the host's own `.bss` (stdio, copy relocations) inside the range that `boot_entry` clears. That breaks the C
library at random.

B also needs edits for the clear of 0x80400000 and for each fixed address of `memorylayout.c`. Later it needs edits for
each `| 0x80000000` and each range test of an address (`romtable.c` uses `| 0x80000000` as a tag).

The mapping uses `MAP_FIXED_NOREPLACE`. If something else is already there, the program stops. It works under the
address sanitizer in a 32-bit program. The oracle's mailbox words (0x80400200 and up) are in the mapped range.

64-bit. A fixed mapping below 4 GB also works in a 64-bit process. It is the "game memory below 4 GB" technique of ADR
0005. A pointer that the game keeps in a `u32` stays valid when the 64-bit build widens it with a zero extension. A
KSEG0 address does not stay valid through an `s32`: on x86-64, `(void *)(s32)0x80001234` sign-extends to
0xFFFFFFFF80001234, which is in the kernel half of the address space. The 64-bit build must zero-extend each such value,
or keep the mapping below 0x80000000. The host globals of a 64-bit build are not below 4 GB. The 64-bit build must link
the game's data low (`-Wl,-Ttext-segment` or a linker script). Or it must move the globals that the game stores in
32-bit words into the mapped range. That is a decision for the 64-bit work, not for now.

## Where the host globals live (amended 2026-12-04)

Some game code tells a segment address from a KSEG0 address by its top bits. For example, `texture_resolveDl` tests
`(dram & 0xFF000000) < 0x06000000` and `dram & 0x0F000000`, and `level_rebaseDlNormals` tests `addr < 0x80000000`. On
the N64, a global has an address from 0x80000400 up, so its top byte is 0x80. A host global that `-no-pie` links at
0x08xxxxxx looks like segment 8 to that code.

So the program links its read-only data, its data and its BSS from 0x80800000 (`-Wl,-Trodata-segment=0x80800000`), just
above the 8 MB of RAM. Their addresses then have the top byte 0x80 and the segment bits 0, as on the N64. The code stays
at 0x0804A000, because no address test that we found reads a function address. The data of a Debug build with the
sanitizers is about 2 MB, so it ends below 0x80A00000. The oracle's recording buffers (48 MB) are host allocations, not
program data.

We searched the game source for tests of an address's top bits. Eight sites in game code test the address of data:

| Site | Test | Host global from 0x80800000 |
| --- | --- | --- |
| `textureload.c` `texture_resolveDl` (2) | top byte below 6, segment bits | same result as on the N64 |
| `modelload.c`, `objectlist.c` | segment bits are 0 | same result |
| `levelobjects.c` `level_rebaseDlNormals` | below 0x80000000 | same result |
| `quadtree.c` (2) | above 0x80000000 | same result |
| `adpcmload.c` | `K0_TO_PHYS(book) > 0x800000` | differs, but only if the ADPCM book is a host global. The banks load into the heap, at N64 addresses. |

Fifteen more sites are in the debugger (`crashscreen.c`, `debuggercont.c`, `memmap.c`, `dlcheck.c`). They accept an
address only up to 0x80800000, so they reject a host global. The debugger is not on the paths that the oracle compares.
The oracle's own guard (`port/tools/genstate.py`) accepts the program's data range too.

## The mapped ROM holds each part in the form of its type (2026-12-04)

The ROM at 0xB0000000 is the file, with the parts whose format the converters know turned into host byte order in place
(ADR 0013). A host load of a word that no converter turned gives the word with its bytes reversed. A comparison with the
reference found two effects: a cartridge check doubled the quad tree buffer, and `rom_copyUncached` swapped the halves
of each word on one of its paths.

### How game code and the SDK reach the mapped ROM

We searched the game source (not `src/libultra`, which the platform replaces, `port/replaced.tsv`) for `IO_READ`,
`PHYS_TO_K1`, `osRomBase` (`D_80000308`) and constants 0xB0xxxxxx.

| Access | Where | What it needs |
| --- | --- | --- |
| `IO_READ` of one word, used as a value | `collision_allocQuadTree`: the boot code word at 0xD24 | the N64's value |
| `osPiReadIo`, `osPiRawReadIo`, used as a value | the cartridge checks of `mapsettings.c` (0xA5C), `sprayobjects.c` (0x340) and `zonestate.c` (0x454) | the N64's value. The platform's `pi.c` reads it with `port_romWord`, which already gives it |
| `IO_READ` as a copy into RAM | `rom_copyUncached`: every `rom_read` of less than 200 bytes on the main thread (`level_readTextureSizes` and others), and the animation frames of `actormotion.c` and `objectupdate.c` | the file's bytes in RAM, as a DMA gives them |
| PI DMA of 16 bytes, two words used as values | the cartridge check in `save_updatePauseMenu` (0xF80) | the N64's values. The DMA copies the boot code, which is in host form |
| Other PI DMA | `osPiStartDma`, `osPiRawStartDma` (`port_romCopy`) | the file's bytes, with the converted parts in host form |
| Other loads of a 0xB... address by game code: words, halfwords, bytes | none found | - |
| The platform's own reads | `convert.c`, `romdata.c`, `port_romFindRzip` read the image as bytes | the file's bytes |

`rom_copyUncached` reads each ROM word with `IO_READ` and stores it to RAM. On the aligned path it stores the word as a
`u32`, and the last half through the union (`data.half[0]`). On the path for an address with bit 1 set, it stores the
first half through the union (`data.half[1]`), then in its loop the halves of each word by value (`data.word >> 16` at
+2, `data.word & 0xFFFF` at +4), then the last half through the union (`data.half[0]`). On the N64, both kinds of half
are the same, because the CPU is big-endian.

### The forms that we measured

| Access | A: the file, typed parts in host form (before) | A + the boot code as words (chosen) | B: every word as its N64 value, DMA turns it back | C: the halves of each word swapped |
| --- | --- | --- | --- | --- |
| `IO_READ` at 0xD24 | wrong (bytes reversed) | right | right | wrong |
| `osPiReadIo` | right | right | right | right |
| `rom_copyUncached`, aligned path | right | right | wrong: each word reversed in RAM | wrong |
| `rom_copyUncached`, bit 1: union halves | right | right | wrong | wrong |
| `rom_copyUncached`, bit 1: halves by value | wrong (halves swapped) | wrong | wrong (each half's bytes reversed) | right |
| PI DMA, platform reads | right | right | right only with a swap in every copy and every platform read, and a second form for the converted parts | the same as B |

No form of the image is right for both kinds of half. A union half reads the word in memory by position, so it needs the
file's order. A half by value reads the number, so it needs the halves swapped. The game's stores into RAM are host
stores, so a form that gives the N64's number (B) puts host-order words or halves into RAM, where the unpacker and the
converters expect the file's bytes (`level_readTextureSizes` reads the size bytes one by one). B also makes the aligned
path wrong for every small read, and it needs every platform read of the image changed.

### The choice

- The image stays the file, with each known part in the form of its type (A). The boot code (IPL3, ROM 0x40 up to
  0x1000) is now one of those parts: `port_convertBootCode` turns it into host-order words. It is MIPS code, which the
  CPU reads only as words, and five cartridge checks read it. Four of them read one word from the ROM. The fifth is in
  `save_updatePauseMenu`: it copies 16 bytes from ROM 0xF80 into RAM by DMA and compares the first two words with
  constants. The host-order words pass this comparison. The bytes of the file do not pass it. The `IO_READ` of 0xD24
  gives 0x98CCE31A, and the quad tree buffer is 30000 bytes, as on the N64. No port edit.
- `rom_copyUncached` gets one port edit: under `NATIVE_PORT`, its loop takes the halves through the union,
  `data.half[0]` and `data.half[1]`. These are the halves that the shifts give on the N64. With it, the function is an
  exact copy of the image's bytes on the host, on both paths, whatever the form of the part.

Rejected:
- B and C (the table).
- A platform `rom_copyUncached` in place of the game's. `rom_read` calls it in the same file, so a linker wrap does not
  see that call. Making the game's definition weak depends on how the compiler binds a call inside one file. And it
  changes game code with no counted site, which the rule of port edits is there to show.
- `rom_copyUncached` replaced as a whole file (`replaced.tsv`). The file is Rare's `rom_read`, not an SDK copy.
- A byte-identical cleanup in the decompilation. IDO makes `lhu` from the union where the original has `sra` and a
  reloaded `lw` (the build's disassembly of `rom_copyUncached`), so the union form does not match.

No other decision changes. The ROM is still converted at load by type (ADR 0005), and the port edit follows the rule of
port edits, with a raise of the limit in its own change.

### The 0x470 of the heap

The port's heap starts at 0x800E9D10, and so does the US game's (`D_800E9D10 = game_data_BSS_END + 0x10`,
`conker/undefined_syms.us.txt`, in the matching build). A later change gave the reference build the US layout, so the
rest of this section describes the reference before that change. The reference build of the oracle (ADR 0011) was not
laid out as the US game. Its hooks make the init code 0x460 bytes longer, so its init data, its `.bss`, `gPageSlots` and
its heap start are 0x470 bytes later (16-byte alignment). Its heap end, 0x803F5000, is the same. So the reference's
front blocks are 0x470 higher, its blocks from the end (`fromEnd`) are at the same addresses, and its free gap between
them is 0x470 smaller. Both are right for their builds. `port/tools/valuecheck.py` now compares a heap address by its
place in its own side's arena (a field of kind `heap`, and the new `heap` line of the heap's own bookkeeping).

Measured on the reference dump at logic frame 0 (the first one, after the level load), before and after this change:

| Line | Before | After |
| --- | ---: | ---: |
| Texture sizes, `gTextureSizes` (7760) | 3896 equal | 7760 equal |
| Bank 0x09, the player marker's display list (122 fields) | 116 | 119 |
| The heap: bounds and the headers of the port's 78 blocks (317 fields) | 131 | 209 |

The 3 fields left in bank 0x09 are `G_VTX` addresses: with a local test of a host-order `IS_RELOCATABLE` (not part of
this change), the line is 122 of 122. The heap differs in the order of the first level blocks. The cause is the
reference build: the 0x470 is not a multiple of 64, and `heap_alloc` has a 64-byte alignment class. So the reference's
alignment gaps are other gaps, and first fit chooses other free blocks. The comparison by place in the heap cannot undo
that. In a test build of the reference with a heap start equal to the US start modulo 64, the heap line gave 263 of 317,
and blocks 1 to 44 agree. The reference build must keep the US heap start.
