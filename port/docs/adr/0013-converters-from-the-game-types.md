---
status: accepted (2026-12-04)
---
# Byte-order converters come from the game's own C types

The port keeps game data in host byte order (little-endian). The ROM holds it big-endian. So each file that the game
reads must be converted once, after it is loaded and unpacked, before game code reads it.

The converters come from the debug information (DWARF) that the host compiler writes for the game's own C types. One
generic converter applies a struct's field layout to file bytes. Hand-written rules cover what the types do not
describe.

## How it works

1. `port/tools/gentypes.py unit` writes one translation unit that includes every game header (`structs.h`, `conker/*.h`,
   the audio library headers).
2. The build compiles that unit with the game's ABI switches and with `-g -fno-eliminate-unused-debug-types`. So its
   DWARF has every type, with the size and the field offsets that game code uses on the host. The unit is never linked.
3. `readelf --debug-dump=info` dumps the DWARF. `gentypes.py table` reads the dump and writes a C table: for each
   struct, a list of operations. An operation swaps a run of 2-, 4- or 8-byte scalars, or applies another struct's entry
   to a run of elements. Bytes need no operation.
4. `port/src/data/typeconv.c` walks the table: `port_convertType("LevelHeader", data, count)`.
5. A rule in `port/src/data/convert.c` or `port/src/data/convert_level.c` says which type each file holds, and where
   each part of a file starts and ends. The rule follows `docs/formats`.

The table is a build output. A change to a game header changes the table at the next build, with no change to the port.

## What the types do not describe

The generator flags a struct that it cannot describe, and the converter refuses that struct:

- a union whose members swap different bytes,
- a bit-field (a big-endian word puts its fields at other bits than the host does),
- a member of an incomplete type.

An array with no bound at the end of a struct gets a flag too. The converter covers the fixed part, and the rule gives
the count. The game's headers write most such arrays as `[1]` (`ModelAsset.vertices`, `u8 data[1]`). The generator
cannot tell these from a real one-element array, so the converter converts one element. The rule converts the rest, as
`port/src/data/convert_level.c` does for the vertices.

Of the 1008 struct types that the game headers declare (1032 names), the types describe 857. If a file holds one of the
other 151, that file needs a rule.

Some data has no C type that says its layout. The rules cover these:

- the ROM table entries (offset, info), which `rom_relocateTable` reads,
- variable-length layouts, for example a `ModelAsset` and its parts,
- raw byte arrays that hold words, for example the u16 task ids after a level's settings.

## Display lists

A display list command (`Gfx`) is kept as two host-order 32-bit words. Game code reads commands through `words.w0` and
`words.w1` in about 100 places, and these then work with no change. The original code reads the opcode as byte 0 of
the command, which is another byte on the host. Most of these reads use the macro `GFX_OPCODE` of
`conker/include/structs.h`. One port edit gives this macro a second form for the port, which reads the top byte of
`w0`. [Question 45](../questions.md#question-45) permits this. The code that reads the opcode in another way has port
edits of its own, for example in `levelobjects.c`, `materialscroll.c` and `modelload.c`. The debug code in `dlcheck.c`
has none. It reads byte 0 and `dma.cmd`, so it gets the wrong opcode in the port. No game code calls it.

## Views of host-order words in game code

When game code writes a value as a word and reads a part of it by position (a half or a byte of a union, or a cast), the
position names another part on a little-endian host. Each such view gets a counted port edit that reads the part that
the N64 reads: a layout with the parts in reverse order (`DlCommand`, `WorldObject.moveData`, `CmdArg`) or a read from
the word. The reverse also occurs: code that writes the parts by position and reads the word by value, with a shift or a
mask. The tank's `taskint[0]` is the first such site: `tank.c` stores the gun yaw and pitch as two `s16` halves, and
`camera_easeYawBehind` reads `taskint[0] >> 16`. Its edit reads half `[0]`.

## Data that the matching build takes from the ROM

The matching build links some data from the ROM image: the data files of the extract. The port loads this data from the
user's ROM at start-up and converts it by its declared type.

`port/tools/romdata.py` finds each object at build time in the matching tree's committed files, with no hand list. It
reads no file that git ignores, so the build needs no ROM and no extract. The split (`conker.us.yaml`) gives the section
and the ROM offset: the object must be in a subsegment that the matching build takes from the ROM as it is (`data` or
`rodata`). `symbol_addrs.us.txt` or the name (`D_8009E470`) gives its N64 address. The `extern` declarations of the game
source give its type. A complete declared type gives its size. Otherwise the size is the extent: the bytes up to the
next address that the committed files know (a symbol, a `D_` name of the game source, a label of a hand-written `.s`
file), or up to the end of the subsegment. A hand-written `.s` file under `conker/src` gives its labels' values as text,
so it gives the address, the size and the section. Where the extract exists, the test `romdata_table_extract` compares
the table with the extract's (`port/tests/romdata_table_check.py`). In the US build every field is equal, except the
size of 91 strings: the extract counts their characters, and the extent also counts the zero bytes up to the next
object. The N64 has those bytes there too. `port/tools/genstubs.py` links each such symbol at its N64 address, inside
the RAM that the platform maps (ADR 0012). `port/src/data/romdata.c` copies the bytes and converts them where the N64
gets them. The one object of `init_data` comes from the ROM at start-up, as the N64's boot copies that segment. The 299
objects of `game_data` come from the packed segment that `boot_entry` reads, after its cold-reset clear, where the N64
unpacks it.

A pointer in this data keeps its N64 value. It stays valid when it points into another loaded object, or into the RAM
that the port keeps at N64 addresses. The loader logs every other pointer. In the US build, 300 objects load: 179 `u16`
arrays, 116 strings, 2 `u8` arrays and 3 four-byte values. None of their declared types holds a pointer.

Eighteen data symbols stay trap stubs (twenty before `D_1A33F0` and `D_1A34E0` got their ROM offsets in
`port/src/data/layout.ld`). `genstubs.py` writes each one with its reason to `romdata.txt`:

- 12 variables of the SDK (`__osContPifRam`, `__osViCurr` and others), which the platform layer must define,
- 4 symbols with no data label (linker or ROM symbols such as `D_89470`, and `dbgx`),
- `D_16003CE0`, at an address outside the RAM,
- `__libm_qnan_f`, hand-written data with no ROM offset, and `effect_drawQuadFx`, code whose address the game takes.

## Alternatives

| Option | What | Why not |
| --- | --- | --- |
| A (chosen) | Generate the layouts from the DWARF of the game's types, and write rules only for what the types do not describe | |
| B | A hand-written converter for each format | Each converter copies the field layout of a struct that the game headers already declare. When a header changes, the converter does not change with it, and nothing finds the difference. There are more than 800 struct types. |
| C | Keep the data big-endian, and swap at each read | Every read of a field in game code needs a port edit. That is thousands of edits. |

Option A keeps one source for each layout: the game's own header. A rule says only where a type starts and how many
there are. The rules are short, and a test (`port/tests/test_typeconv.c`) checks the generated layouts against the
offsets in the header comments.

## Consequences

- The build needs `readelf` (binutils). It is in the port toolchain.
- A type that the game reads from a file, and that the types cannot describe, needs a rule. If a rule asks for such a
  type, the converter stops the program.
- A pointer in a file is swapped as a 4-byte word. The game or the loader relocates it, as on the N64.
