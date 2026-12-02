# Code accounting (US)

Every byte of the CPU code in Conker's Bad Fur Day (US) is accounted for. It is either C that compiles to
byte-identical code, or hand-written assembly. No undecompiled asm remains: there are no `GLOBAL_ASM`
stubs, no inline asm, and no `asm` code segments. Two `GLOBAL_ASM` blocks remain in C files
(`codeflags.c`, `n_resample.c`). Each is a run of `nop`s that pads between objects, not code.

The hand-written assembly is 63,664 bytes (2.8% of the code), counted in 289 labelled pieces. A piece is
a `glabel`. 126 pieces are `jal` targets, and 139 are entry points: a `jal` target, an address stored in
data, or the target of a jump from another object. The other labels are inside routines. The rules are
computed on runs that start at an object start or an entry point, so a label alone cannot create a proof.
281 pieces have a proof by the rules below. The other 8 (592 bytes) are in a search tier: no
rule covers them, and they are accepted as hand-written because no compiler search reproduced them. That
is evidence, not a proof (see "Search tier").

To check it, build and run the checker. It exits non-zero if anything is left over, and writes the
per-function manifest to `tools/accounting.tsv`.

The other versions are checked the same way with `--version` (EU: `python3 tools/accounting.py
--version eu` after the EU build). There, an object of `conker/unmatched.eu.txt` is EU asm that is not
matched yet, not a problem, and the checker prints how many code bytes are shared C or hasm. The debug
list also names single functions (`--version debug`): a listed function is debug asm inside its C object's
C copy. A hand-written piece that a version shares is the same `.s` file with the same proof, its US one. A
version's own hand-written file (`src/<path>_<v>.s`) needs its own proof: a computed rule, or a row
`<v>:<function>` in `tools/hasm_proofs.tsv`. Only US has a committed manifest (CONTRIBUTING.md,
"Versions"). Section "EU" has EU's figures, its data and the command for each check, and section "Debug"
has debug's, with what remains on its list.

```
python3 tools/accounting.py
```

| Segment  | Code bytes | Matched C            | Hand-written asm, rule-proven | Hand-written asm, search tier | Nop padding |
|----------|-----------:|---------------------:|------------------------------:|------------------------------:|------------:|
| init     |    164,048 | 151,764 (92.51%)     | 12,208 (66 functions)         | 0                             | 76          |
| game     |  2,072,880 | 2,021,520 (97.52%)   | 50,704 (214 functions)         | 592 (8 functions)             | 64          |
| debugger |     14,064 | 13,904 (98.86%)      | 160 (1 function)              | 0                             | 0           |
| **all**  |  2,250,992 | 2,187,188 (97.17%)   | 63,072 (281 functions)        | 592 (8 functions)             | 140         |

Byte counts are each object's `.text` from the link map. A function is every `glabel` in a hand-written `.s` file (`tools/filter_auto_syms.py` keeps
splat's auto-symbol files from shadowing them) and every C function. Functions are cut at global symbols only, so a
jump-table label inside a function stays part of it. Bytes before an object's first symbol count as a
piece of their own.

### Committed sources

Every C and asm source of an object that the build links must be committed, and the committed text must be
the code. Three holes are closed here:

- A `hasm` yaml entry whose `.s` file is missing is not an error for splat: it writes the ROM's asm into
  `src/` during the build, and that file passes every other check. So the gate gives the checker
  `--committed LISTING`, the output of `git ls-tree -r -z --full-tree HEAD -- conker/src conker/include`,
  written on the host before the build and mounted read-only (`.github/workflows/gate.yml`). The checker
  fails if a `src/` file of a linked object (its `.c`, a shared `.s`, or a version's own `_<v>.s`), or
  `include/macro.inc`, is not in that listing, or if its contents are not the committed blob.
- A committed `.s` can still take its bytes from somewhere else than its text: `.incbin "conker.debug.bin",
  0x2510D0, 0xA0` or an `.include` of splat's output matches the ROM, `.word 0x27BDFFE8` assembles to the same
  bytes as `addiu $sp, $sp, -0x18`, and `nop` with `.reloc .-4, R_MIPS_32, w` links any word. So every statement
  of a linked `src/*.s` (shared or `_<v>.s`) must be one of the forms of a small grammar (`grammar_problems`
  in `tools/accounting.py`), and anything else is an error:
  - a label (`name:`, `.Lname:`) or `glabel`/`dlabel`/`jlabel name`;
  - an instruction from a fixed list of mnemonics (the ones the committed files use), in `.text`, with plain
    operands: registers, numbers, symbols and labels, `%hi(sym)`/`%lo(sym)` (optionally `sym + n`), `n($reg)`,
    `%lo(sym)($reg)`, and `(n >> n)`/`(n & n)`;
  - exactly `.include "macro.inc"`, `.set noat`, `.set noreorder`, `.set gp=64`, `.section .text, "ax"`,
    `.section .rodata`, `.section .data` or `.section .bss`, and `.globl name` of a label that the file defines;
  - in `.rodata`, `.data` and `.bss`: `.word` (numbers or symbols, as in jump tables), `.half`, `.short`, `.byte`,
    `.float` (decimals), `.space n` and `.balign n`, with no fill values and no expressions.

  So there is no `.incbin`, `.reloc`, `.pushsection`/`.popsection`/`.previous`, symbol assignment (`x = ...`,
  `.set x, ...`), `.type`, `.ident`, macro, conditional, or data in `.text`. The scan reads comments and strings
  as the assembler does: `/* */` and `#` comments are removed, a backslash in a string escapes the next
  character, a string that does not end on its line is an error, and a `'` or a backslash outside a string is
  an error (a character constant such as `'#` hides the rest of its line from a scan but not from the
  assembler). `include/macro.inc` must have exactly the statements of `MACRO_INC_STATEMENTS` (its address
  constants and the label macros). `as` looks for `macro.inc` in the current directory (`conker/`) before
  `include/`, so a `conker/macro.inc` is an error. This scan runs without `--committed` as well.
- Real data that the ROM has in `.text` needs a line in `tools/textdata_allow.tsv`: the file, a start label, an
  end label, the directives (`.float`, `.asciz`, `.space`), the address and size of the data in each version,
  and the reason. Between the two labels there may be only those directives, with no other label, instruction
  or section change, and the end label must follow. `.asciz` strings hold printable ASCII and `\n` only. After
  the build, the bytes that the region's directives write must be the linked ELF's bytes at the version's
  address and size, inside the `.text` of the file's object: the labels are local and could move, but the
  region can only hold the pinned data. A line that the file does not use is an error. The lines today are the quarter-sine
  table `gQuarterSineTable` (`.float`) and three printf format strings in `triboxface.s`, and one format string
  at the end of `triboxpointintri.s` (`.asciz`, `.space`). Their code, once `.word` lines that spimdisasm wrote
  for odd single-precision registers, is instructions. CI reads the allow list next to the trusted checker, so a
  pull request cannot widen it for its own run.

The landing tools (`mw.py land`, `cw.py land`) run the checker before they commit, so they do not pass
`--committed`. The gate runs the base branch's workflow and checker, so a change to these checks applies to
pull requests from the run after it merges (the asm grammar and its allow list: from the first gate run
after the pull request that added them). `tools/test_accounting.py` tests these checks (no build needed).
To run the committed-source check by hand after a commit:

```
git ls-tree -r -z --full-tree HEAD -- conker/src conker/include > /tmp/src.tree
python3 tools/accounting.py --committed /tmp/src.tree          # or --version eu|debug --base <master's conker/>
python3 tools/test_accounting.py
```

## Hand-written asm: proof rules

Hand-written functions are committed as `conker/src/*.s` (yaml `hasm` segments). A function is listed as
hand-written only with a proof or with the search-tier evidence, which `tools/accounting.tsv` records in
its `proof` column.

Rules marked * are computed from the instructions by `tools/accounting.py`, on runs: a run starts at an
entry point, where the code changes kind, or at a 16-aligned object start after a finished routine. The
counts below are the pieces whose run meets each rule. Each one was checked against
the 5,761 functions IDO 5.3 compiles in this game, and none of them shows the pattern. The other rules come
from `tools/hasm_proofs.tsv`.

| Rule | Meaning | Functions |
|------|---------|----------:|
| a    | Source-identical: the SDK's own `.s` (ultralib), assembled by IDO 5.3 (`cc`, with as0 and as1), gives the same bytes | 16 |
| b*   | An instruction IDO 5.3 `-mips2` cannot emit: cop0, TLB, cache, sync, syscall, 64-bit `d*`, `ld`/`sd`, trapping `add`/`addi`/`sub`, or the kernel registers `$k0`/`$k1` | 174 |
| c    | Dataflow: reads a register that is not an ABI input and was not written first | 45 |
| d*   | An opcode-2 `j`, or a branch that leaves the function (IDO uses `b` and never tail-calls) | 195 |
| e*   | `cvt.w.s`/`cvt.w.d` with no `ctc1` in the function (IDO always sets the rounding mode) | 75 |
| f*   | Frame layout: a store below `$sp`, or `ra` saved in the argument area or without allocating a frame | 31 |
| g*   | No return: execution falls into the next function | 4 |
| h*   | An odd FPR as a single-precision arithmetic operand, or `jal` without saving `ra` | 154 |
| i*   | 6 or more `mul.s`, every one followed by a `nop` (compiled C reaches at most 67%) | 2 |
| k*   | Same object as a proven function, which it meets at a non-16-aligned address (IDO pads every C object's `.text` to 16 bytes at both ends: all 758 C objects with code) | 7 |
| s    | Search tier (below) | 8 |
| p    | Code patched after the compiler (debug only, `tools/hasm_proofs.tsv`): a `nop` right after a `lui`, or a constant load (`addiu r, $zero, n`) that is written again before any read in straight-line code. Neither occurs in the C that IDO 5.3 compiles in this game (5,761 US and EU, 5,655 debug and 2,394 ECTS functions) | 1 (debug) |

**Rule b and `-mips3`.** The 64-bit part of rule b is proof only for `-mips2` objects. With `-mips3`,
IDO 5.3 emits `ld`, `sd` and `d*` instructions for `long long` code (`libultra/ll.c` is built that way).
Ten functions have no evidence other than 64-bit instructions: `math_mtxIdentity`, `math_mtxScale`,
`math_mtxTranslate`, `anim_copyRootMtx`, `math_random`, `math_randomFloat`, `math_seedRandom`,
`script_builtinFixMul`, `script_builtinFixDiv` and, in debug only, `func_debug_150A6CD0`
(`src/debug_150A6CD0.s`). Each one was compiled from several C variants with `-mips3` at `-O1`, `-O2`, `-O3`
and with `-g3`, and none of them matched. Eight of the ten show code that IDO does
not produce:

- Dead stores (`math_mtxScale`, `math_mtxTranslate`, `math_seedRandom`).
- A `dmult` and a variable shift where IDO uses `dmultu` and a constant shift (`script_builtinFixMul`).
- A 64-bit return in `$v0` alone, and `ddiv` with no divide checks (`script_builtinFixMul`, `script_builtinFixDiv`).
- An empty loop delay slot together with no stack frame (`anim_copyRootMtx`, `func_debug_150A6CD0`, which also
  reuses its registers in place; -O1 keeps a frame and spills, -O2 and above unroll the loop).

`math_random` and `math_randomFloat` share one object with `math_seedRandom` (they meet at addresses
that are not 16-aligned, as rule k describes). The weakest case is `math_mtxIdentity`. IDO 5.3
`-mips3 -O2` compiles a C version (eight `u64` stores of 0, four `s16` stores of 1, one statement on each
line) to the same 14 instructions in the same order. The only difference is the register that holds the
constant 1: IDO uses `$v0`, the ROM has `$t0`. (IDO's assembler orders stores that come from one source
line in its own way. That is why an earlier variant, with the four `s16` stores on one line, also had them
in reverse order.) `-O1` with a `register` local gives `$t0`, but then the function has a stack frame.
1,760 more source variants and a 690,000-step permuter run did not give `$t0` without a frame. The
function shares its register use and its first 13 instructions with `math_mtxScale` and
`math_mtxTranslate`.

A function can meet several rules. GCC is ruled out as the source of the rule-proven code: GCC's `move`
assembles to `addu rd,rs,zero`, which appears 9 times in all compiled C and never in these functions.

### History of the proof rules

- 2026-11-24: the first audit converted 94 functions to hand-written asm by rules a to c. Rules d and e
  were added the same day: neither pattern occurs in the 5,746 functions that were matched C then. A
  second pass converted 17 more functions by them, and `func_150ADAF0`.
- 2026-11-25: a third pass added the rules that are now part of b (`syscall`), f, g, h, i and k, each
  found 0 times in compiled C.
- 2026-12-01: rule p for the debug ROM's `func_1000390C` (`src/init/Boot/HardwareCheck/hardwarecheck_debug.s`),
  whose compiled code was patched after the compiler: the census ran on `objdump -z` output (two adjacent `nop`s are
  no proof: IDO emits them 155 times, before `mult`/`div` after `mflo`). The census was run again on 2026-12-02 on
  the C functions of all four builds, with 0 occurrences of either pattern. The ECTS ROM has an earlier state of the
  same patch (`func_ects_1000361C`: both loads of the first id test are still there, and constant loads stand where
  its two branches were), so the patch was made again for each build and is not a damaged ROM.
- Rule a includes `bzero` and `__osSetFpcCsr`: their ultralib source, assembled by the full IDO 5.3
  toolchain in the image (`/opt/ido/5.3/cc -O1`, with `as0`), gives the same bytes.

### Search tier (8 functions, 592 bytes)

These meet none of the rules above. The project owner accepted them as hand-written on this evidence:

1. No compiler reproduces them from natural C. Sweeps of IDO 5.3, IDO 7.1 and KMC GCC 2.7.2 (the N64 SDK
   GCC) covered about 10,000 source and flag combinations, with 0 natural matches.
2. Their assembly, written as an `.s` file, assembles byte-for-byte with IDO's assembler.
3. They sit inside hand-written asm blocks.

Two exact C matches exist. Both are forced, and neither is evidence that the code was written in C:

- guMtxIdentF and the scale/translate pair match KMC GCC only with pinned FP registers and a contrived
  statement order.
- math_mtxScaleF matches IDO 5.3 with the game's own flags (`-O2 -g3`), but only from a source with three
  devices. It declares the three float arguments as `s32`, although every caller passes floats under the
  `f32` prototype in its header. It puts the first 15 stores in a block that has a dummy local. It
  returns from inside `while (1)` after the last store. The function stays asm: C with the real argument
  types does not match.

**Why this tier is evidence and not proof.** A review on 2026-11-26 tried to find a rule for these
functions, in the way the computed rules above were found. Every candidate rule failed on IDO's own output.
The test set was every C file of the game compiled with 21 flag sets (120,533 compiled functions), and more
than a million generated functions.

- *Instruction order.* IDO's assembler (`as1`) reorders the instructions of each block. With `-g3` it
  handles every lexical block that has a declaration as a block of its own (72,000 of 72,000 generated
  single-block functions agree with this model), and source line numbers decide the order of instructions
  that are otherwise free to move. So C with one statement in each block keeps its statement order. "The
  assembler cannot produce this order" is true only for code that is one block. With blocks, the assembler
  reproduces the bytes of math_dot3 and math_length3 from their own instructions, also with
  `-mips2 -r4300_mul`.
- *Registers.* IDO does write `$t0`-`$t5` without `$t6`-`$t9`. Two of the game's own functions do it with
  other flags: `cutscene_setAnchor` at `-O2` without `-g3` writes only `$t2` (the assembler deletes its sign
  extensions, and their temporaries with them), and `math_closestPointOnLine` at `-O3` keeps its fifth
  argument in `$t0`. IDO does move a float argument from `$a1`-`$a3` into `$f8` or `$f10`. It does keep a
  value in `$f4`-`$f10` from one statement to the next.
- *Delay slots.* With `-g3`, IDO fills the `jr ra` delay slot when the `return` is inside `while (1)`.

The table gives what remains specific to each function.

| Function | Bytes | What it is, and why it is asm |
|----------|------:|-------------------------------|
| guMtxIdentF        | 80 | A second, custom copy of guMtxIdentF; the SDK's C one is separately at 0x151EFE00. It sits in hasm block D2450–D7980, one function per 16-byte unit, in SDK `mgu` order. One `$f4` holds 1.0 for all four stores. IDO's closest code (`-O2 -g3`) holds it in `$f0` and has a `nop` after the `mtc1`; 3,510 signature and constant variants never held it in `$f4` |
| math_mtxScaleF     | 80 | guScaleF-like. Its hasm neighbours use `sd $zero`. IDO reproduces it only from the forced source described above |
| math_mtxTranslateF | 80 | guTranslateF-like. It follows the hasm math_mtxTranslate. The same `$f4` and `mtc1` evidence as guMtxIdentF |
| math_transformPoint | 160 | guMtxXFMF-like. Proven-asm math_transformPointW calls it with a hand-set `ra`, and math_storeTransformW then reads the `$f0/$f2/$f4` values it leaves behind. Its first two rows are, instruction for instruction, the 11-instruction row of math_storeTransformW with other offsets and another result register |
| math_cross3        | 80 | Cross product. Every `mul.s` alternates with another instruction. As one block, IDO's assembler changes the ROM's instruction order at all 54 settings, and no order in a sample of 74,683 (of 18,655,520) gives it |
| math_dot3          | 48 | Dot product accumulating in place in `$f0`. As one block, none of the 19,200 orders of its instructions gives this schedule in IDO's assembler (54 settings) |
| math_length3       | 48 | Vector length. As one block, IDO's assembler gives this schedule only with `-mips1 -r4300_mul`, and with `-mips1` the compiler does not emit `sqrt.s` (0 in 40,178 compiled functions; it calls `sqrtf`) |
| script_builtinFrameSteps | 16 | IDO `-O1` gives these 4 instructions but in `$t6`. This one uses `$t2`, like its asm neighbours in game_DAFA0 |

The sweep scripts and raw results are not part of the repository; the text above describes what was tried.
"54 settings" means `-mips1`, `-mips2` or `-mips3`, with `-O1`, `-O2` or `-O3`, with and without `-r4300_mul`,
for three source styles: a plain `.s` file, and the compiler's own output style with one source line for each
instruction or one line for all.

## File boundaries

A byte match does not show that our source files have Rare's boundaries. `tools/boundaries.py` grades
the evidence for each boundary between two objects in the code segments. It only reports. It does not
change the layout. It writes two tables, which hold addresses, names and grades only:

- `docs/file-boundaries.tsv`: one row for each boundary. The columns are the US address where the right
  object starts, the left and right objects, the grade, the evidence kinds and a note.
- `docs/file-boundary-candidates.tsv`: places where the evidence says that one of our files was two
  files (split), or that two of our files were one file (merge), with the conditions that hold.

Where an older build proves a split but no US evidence pins its US address, the owner's rule picks the
address (the code between the candidates decides if it points one way, otherwise the lower address). The
tool's `CHOSEN` table then adds "US address chosen, not proven" to that row's note (quadtree | mapsettings,
0x15002F40; probe | lookatmtx, 0x15047390, where the debug `.rodata` pins the split and the code is flush in
every build).

The tool uses these facts:

- IDO pads the code of each C object to 16 bytes. It puts no padding between the functions of one
  object. So zero words after a return, between two C functions, show a file boundary. A function that
  starts on an address that is not 16-aligned, directly after the previous function, is in the same
  object. A function on a 16-aligned address with no zero words before it shows nothing.
- These rules are for compiled C only. A hand-written `.s` file can hold `.align` or `.balign`, data words
  and nops. So zero words next to hand-written asm are not a proof.
- The `.data` and `.rodata` of one C object are each one block, in link order. Each block starts on a
  16-aligned address. This is not true for hand-written asm, whose data is 4-aligned, or for `.bss`.
  Also, the linker script places the code and data sections with `SUBALIGN(4)` (8 in the debugger), so our layout decides where a block
  starts. The tool uses only the `.data` and `.rodata` of two C objects.
- One object is compiled once, with one set of flags. C and hand-written asm are never one object.
- Two older builds have almost the same link order: the ECTS build (August 2000) and the debug build
  (October 2000). The padding in them is evidence too. But a file can change between builds.

| Evidence | Meaning |
|----------|---------|
| `padding-us` | Zero words after the return of the last function of the left object, before the first function of the right object, in US |
| `padding-eu` | Zero words between the same two functions in EU, which builds the same objects: the functions are next to each other at their EU addresses (`conker/symbol_addrs.eu.txt`, and EU's own functions from `conker/asm/eu/`), in `conker/conker.eu.bin`. A boundary that is 16-aligned in US can show its padding only in EU |
| `padding-ects`, `padding-debug` | In that build, the partners of the functions next to the boundary are in two objects: there is padding between them. The build has them in the US order, with no other paired function between them |
| `data-edge` | Two C objects: the block of the right object directly follows the block of the left object, in `.data` or `.rodata`. It starts on a 16-aligned address |
| `flags-change` | The two objects have different `-O` or `-mips` flags in `conker/Makefile`, or one is C and the other hand-written asm. If the asm function next to the boundary has only search evidence (ACCOUNTING.md, "Search tier"), this is not a proof |
| `rare-name` | Functions of the two objects use two different source file paths (the path strings of the debug tunables) |

The grades:

- **proven**: between two C objects, `padding-us` or `padding-eu`, or `padding-ects` or `padding-debug` that is pinned
  and that the other old build does not contradict. Also `flags-change`, and `rare-name` that is pinned.
  Pinned means that the paired functions are the two functions next to the boundary. US joins (starts
  that are not 16-aligned) can also tie them to those functions. If the evidence is not pinned, the
  boundary can be one function away.
- **likely**: other evidence. Padding between two hand-written asm objects is only likely. `data-edge`
  alone is weak, because a block can start on a 16-aligned address by chance.
- **unproven**: no evidence. Sometimes the US code shows that the two sides are one object: the right
  object starts on an address that is not 16-aligned. Such a boundary is also unproven. The note gives
  the evidence against the boundary.

In the candidates table, `order_agrees` says that the old build has the two functions in the US order,
with no other paired function between them. `us_16_aligned` says whether the US address is 16-aligned.
A split needs this, because IDO starts each object on a 16-aligned address. `other_old_build` says what
the other old build shows: it agrees, it contradicts, or it is silent. `us_code` says what the US code
shows at the address: padding, a join or neither (flush). Splits come only from C objects. A C data block
that starts on an address that is not 16-aligned gives a merge candidate. But if the code proves two
objects there, the note says "data split suspect" instead: then our data split is the likely error. A
candidate is not a decision. Read the code before you change the layout.

To make the tables again, you need `conker/conker.us.bin` (from `make -C conker extract`). For
`padding-eu`, you need `conker/conker.eu.bin` and `conker/asm/eu/` (`make VERSION=eu extract` and
`make -C conker VERSION=eu extract`). For the evidence of the old builds, you also need the two prerelease ROMs and the files that pair their functions
with the US functions. They stay outside the repository.

```
python3 tools/boundaries.py --ects <ECTS ROM> --ects-pairs <ects_pairs.json> \
    --debug <debug ROM> --debug-pairs <function_pairs.tsv> --debug-functions <debug_functions.tsv>
```

If a build is missing, the tool says which evidence it cannot check, and the header of each table names
the missing build. The same inputs always give the same tables.

## EU

EU is done when it meets the US standard: its code is shared C or proven hand-written asm, its data is in
source to the US level, these checks pass, and the shift test passes. The figures below are those of the tree
when this section was written. `tools/accounting.py --version eu` prints the code figures, and
`tools/progress.py OUT` writes both into `OUT/progress.json` (`versions.eu`).

| | US | EU |
|---|---:|---:|
| Code bytes | 2,250,992 | 2,253,840 |
| Shared C or hand-written asm | 2,250,852 (all but 140 bytes of nop padding) | 2,253,700 (all but 140 bytes of nop padding) |
| EU asm: the objects of `conker/unmatched.eu.txt` (none left) | - | 0 |
| Data in source | 518,136 (99.78%) | 518,392 (99.78%) |
| Data of the objects of `unmatched.eu.txt` (EU asm) | - | 0 |
| Data that no object owns | 1,168 | 1,168 |
| Assets and padding (not counted) | 17,968 | 17,968 |
| Shift test (`--levels`: attract mode and levels 4 and 28, init and game code moved) | PASS | PASS |

The code bytes of this table include the 140 bytes of nop padding between objects (the per-segment totals of
`accounting.py`). `tools/progress.py` and the summary line of `accounting.py --version <v>` leave the padding
out in every version, as the US figures in `progress.json` always have: US 2,250,852 and EU 2,253,700 code
bytes, both 100% shared C or hand-written asm. For another version, the padding of a shared C object is its
pad rows in the US manifest; a listed object's padding is that ROM's asm and counts as asm.

Data is counted as `tools/progress.py` counts it for US: the `.data`, `.rodata` and `.bss` slices of the
`init_data`, `game_data` and `debugger` segments of the yaml. A slice of a shared object is in source; a
slice of a listed object, or an unnamed entry, is asm. The percentage leaves out the assets and the padding
(`ASSET_DATA` and `PADDING_DATA` in `tools/progress.py`, with EU's positions).
The objdiff progress report that CI publishes for decomp.fun and bytematch.dev uses the same rule:
`tools/objdiff_config.py` gives the extracted assets and padding no unit, so its `total_data` is the data in
source plus the data that no object owns (US 519,304 bytes, 518,136 matched; EU 519,560, 518,392 matched), as in
`progress.json`. A section that a version's link discards (EU: the 0x10 `.bss` of `n_synthesizer.c.o`) is not counted.

EU's yaml has the US yaml's data entries in the same order, except that EU adds `.rodata` for screeninit and animplayback and has no n_synthesizer `.bss` (all three are named shared entries). Every unnamed EU entry is the
twin of an unnamed US entry with the same bytes: the six assets, the two padding pieces (the ROM fill
before the spawn tables has other stale bytes), and the six pieces that no object owns in US either
(`.bss` 0x400 at 0x80035870, `.rodata` 0x10 at 0x22DB50 and 0x10 at 0x22E190, `.bss` 0x10 at
0x800D9E50, 0x40 at 0x800D9E80 and 0x20 at 0x800E0E10). So no EU data belongs to a shared object
and still sits in an unnamed entry. The schedinit unit's `.bss` is 0x40 bytes longer in EU (0xA80, at
0x8003B548): its EU layout puts `gSchedInterruptMsgs` after `gSchedThread` and 0x80 bytes that no code
reads (0x80 such bytes also follow `gIdleThread`, `gAudioThread` and `gPreNmiThread`, but not `gMainThread`
or the US `gSchedThread`; the debug build has them after its scheduler thread too), and leaves 0x140 bytes for the pre-NMI stack below `gPreNmiQueue`. The 8 bytes
after it, at 0x8003BFC8, are padding, as in US.

Six pieces have no known owner, so they stay extracted. Five of them are unreferenced in every built version
(US, EU, debug), including as a neighbour's array tail: likely dead data; owner unknown; the ECTS split may
show it. No code refers to any of the six by symbol or by address. Except for one table, every access to the
symbols before and after a gap stays inside that symbol: the indices are constant or bounded, and no memset,
bcopy, bzero or DMA length runs into the gap.

The exception is `gTimerUnitWraps`, just before the `"%d\n"` piece. Its index is a 4-bit field set from a
script argument, with no bound in the code. Indices 10 to 15 would reach the piece, so the piece could be the
table's tail, and timercmd is a candidate owner. The task scripts of US, EU, debug and ECTS each start 8
timers, all with units 1 to 4, so no script reads past the table. This piece is likely dead data, possibly an
unused tail of `gTimerUnitWraps`.

Each piece has several candidate owners, and the bytes match the same way for each of them: the objects on both
sides of the gap, the objects between them in link order that have no section of that kind, and an object with
data only. IDO can put an array after a few scalars at the next 16-byte boundary, so the object just before a
gap is not ruled out.

| Piece (US) | Size | Before | After | Accesses of the neighbours |
|---|---:|---|---|---|
| `.bss` 0x80035510 | 0x400 | xprintf `D_80035500` (s16) | pimgr `D_80035910` (piThread) | `D_80035500 = 0` only; the thread as a whole |
| `.rodata` 0x22CFF0, `"%d\n"` | 0x10 | timercmd `gTimerUnitWraps[6]` | bonemtxstate `.data` | `[unit]`, not bounded in the code; indices 10 to 15 would reach the gap. The task scripts of all four ROMs use units 1 to 4 |
| `.rodata` 0x22D630, zeros | 0x10 | delayedburst `gLineEmitterStarted` (u8) | launcher `gLauncherBone` (u8) | byte loads and stores |
| `.bss` 0x800D9A30 | 0x10 | emissionsource `gEmissionSourceZones[2]` | boneburst `gHauntedHouseHiddenZone` | `[0]`, `[1]`, `[random & 1]` |
| `.bss` 0x800D9A60 | 0x40 | castbeam `gLastBeamDir` (Vec3f) | areaspray `gSprayAreas[3]` | fields; `[0]` to `[2]` |
| `.bss` 0x800E09E0 | 0x20 | bonefollower `gAnchorSets[20]` | rumble `gRumbleSuppressed` (debug: steam) | `[anchorSet]`; every template (US, EU, debug) and ownerspark use sets 0 to 19 |

The debug build has the same gaps with the same sizes, with two differences in the neighbours. Debug's
boneburst has no `.bss` (`gHauntedHouseHiddenZone` has only US users), so the gap after emissionsource is
followed by castbeam itself. This is chosen, not proven: no code reads those 0x10 bytes, so they could also be an
unused boneburst `.bss`. Debug's rumble has no `.bss`, so the gap after bonefollower ends at steam.

`conker/unmatched.eu.txt` is empty: follower, seqevents and scheduler were the last objects, and their data is
in source with them. EU's data is 256 bytes longer than the US data, and all of it is in source.

How to run each check for EU (after the EU build of AGENTS.md, "Versions"):

| Check | EU command |
|---|---|
| ROM sha1s | `sha1sum conker/build/eu/conker.eu.bin build/conker.eu.z64` (`c3904f30…`, `ee7bc665…`) |
| Code accounting | `python3 tools/accounting.py --version eu --base <master's conker/>` |
| Data and code figures | `python3 tools/progress.py OUT`, then `versions.eu` in `OUT/progress.json` |
| IDO warnings | `python3 tools/warncheck.py eu.log tools/warnings_max.eu.txt --us-log us.log` (inner build logs) |
| Shared objects stay shared | `python3 tools/listcheck.py <master's conker/> conker` |
| Matching devices, asset ids | `tools/devicecheck.py` and `tools/assetids.py --check` cover all versions at once |
| Relocation | `python3 tools/linkcheck.py conker --version eu` and `tools/shifttest/shift_test.sh --version eu --levels` |

## Debug

The debug ROM is the October 2000 prototype (`baserom.debug.z64`, sha1 `3b99222e…`). Debug is done when it
meets the same standard as US and EU: every code byte is shared C or proven hand-written asm, its data is in
source as far as US data is, the checks below pass, and the shift test passes. The figures below are those of
origin/master `b5836db87` (2026-12-01). `tools/accounting.py --version debug` prints the code figures, and
`tools/progress.py OUT` writes the code and data figures to `OUT/progress.json` (`versions.debug`).

### The rule today

`conker/unmatched.debug.txt` is the work that remains. Each line is one of three things, and the build takes
it from the debug ROM's asm:
- a whole object;
- one function of a shared C object (`OBJECT:FUNCTION`);
- the data of an object (`OBJECT:.data`).

`tools/accounting.py --version debug` passes when every function is one of these:
- shared C;
- hand-written asm with a proof;
- debug asm of a line of the list.

So a line of the list is work still to do, not an error. `tools/listcheck.py` fails a change that adds a line to the
list, so no new code or data can go onto it. (A whole-object line may become function and `.data` lines of the
same object.)

| | US | Debug |
|---|---:|---:|
| Code bytes (without nop padding) | 2,250,852 | 2,227,024 |
| Shared C or hand-written asm | 2,250,852 (100%) | 1,962,308 (88.11%) |
| Debug asm: 138 listed functions | - | 251,576 |
| Debug asm: 11 listed whole objects | - | 13,140 |
| Data (`.data`, `.rodata`, `.bss` slices of the yaml) | 537,272 | 552,208 |
| Data in source | 518,136 | 140,776 |
| Data of the 135 `OBJECT:.data` lines and the 2 listed objects with data | - | 388,048 |
| Assets and padding (not counted) | 17,968 | 17,924 |
| Data that no object owns (the six pieces of section "EU") | 1,168 | 1,168 |
| Debug-only data that no object owns (the three pieces below) | - | 48 |
| Unnamed data slices that no object has yet (below) | 0 | 14,024 |
| Shift test (`--levels`: attract mode and levels 4 and 28; init and game code moved, in debug the debugger code too) | PASS | PASS |

`tools/progress.py` on master does not set the debug assets and padding aside yet. It counts them as asm, so its
debug data figure is 25.49%. Draft pull request #240 adds the debug rows; the figure is then 26.35%.

### The page-fault handler

The debug game code is 0x20BE40 bytes. That is more than the 0x1FC000 bytes that the US handler pages in, but
the debug handler has its own limit, 0x214000 bytes (532 pages of 4 KB):

- `boot_loadGamePage` (`src/init/Boot/Paging/pagefault_debug.s`, 0x1000497C to 0x1000498C) takes
  only a faulting address from 0x15000000 up to 0x15000000 + 0x214000 (`lui $t1, 0x21`, `ori $t1, $t1, 0x4000`,
  `addu $t1, $t1, $fp`, `slt`, `beqz`). The US handler has 0x1FC000 there.
- The setup code (`pagesetup_debug.s`, 0x10004828) stores the page count 0x214. US stores 0x1FC.
- `boot_clearPageSlots` clears 0x10A0 bytes of `gPageSlots`: 532 slots of 8 bytes. `gAudioHeapMemory`
  (0x8001D0F0) starts right after the table. `mainloop.c` ages `TLB_SLOT_COUNT` slots, which is 532 in debug.

A link `ASSERT` in `conker/undefined_syms.debug.txt` holds the debug game code to 0x214000 bytes. The debug code
leaves 0x81C0 bytes (33,216) of room.

### What stays outside the source

As in US, assets and game text stay extracted from the ROM (`tools/PERFILE.md`, rule 5). The debug ROM has the
same six asset pieces as US, with the same bytes, at its own positions. It also has the same 8 bytes of padding.
The manifest is shorter.

| Piece | Debug position | Size | US |
|---|---|---:|---|
| rspboot and audio microcode text | 0xA4E0 | 0x1A00 | same bytes |
| crash screen font | 0xC048 | 0x168 | same bytes |
| audio microcode data | 0xC760 | 0xB50 | same bytes |
| font texture | 0x21AFC0 | 0x1000 | same bytes |
| resource manifest lists and names (game text) | 0x23553C | 0xC44 | 0xC60 in US. The first 4 bytes of the debug slice are zero, so its start is likely 0x235540 (cutscenecmd's `.rodata` is 0x30 bytes in US) |
| debugger font | 0x253950 | 0x300 | same bytes |
| padding after the anchoremitter `.rodata` | 0x23F1F8 | 0x8 | same bytes |

A scan of the printable runs in the data of every listed object (`conker/conker.debug.bin`) finds one
piece of player-visible text that US does not have in its data: the legal text of the front end
(`frontend` `.rodata`, 0x242C88 to 0x242E00: "For mature audiences only", the Dolby and Miles Sound System
notices). When the `frontend:.data` line comes off the list, that text stays extracted, as an unnamed slice
with a debug row in `ASSET_DATA` (`tools/progress.py`). Any other game text found in a `.data` line is
handled the same way. The other strings are format strings (`lap %d/%d`, which the US source already has),
debug labels, source file paths and effect names.

Open question for the owner: crashscreen's `.rodata` (0x46D0 bytes, about 900 strings) holds the debugger's
lists of task names as identifiers (`D_TASKS_POO_BOSS`). PERFILE.md rule 5 counts "the tables of task, level,
character and item names" as game text. The debug owner rules allow developer identifiers and debug labels.
Which rule applies to these lists decides whether they go into C or stay extracted.

Section "EU" describes the six data pieces that no object owns. The debug positions are `.bss` 0x80015370
(0x400), `.rodata` 0x21EBE0 (`"%d\n"`, 0x10), `.rodata` 0x21F190 (0x10), and `.bss` 0x800B4680 (0x10),
0x800B46A0 (0x40) and 0x800C13C0 (0x20).

Three more debug pieces have no US twin and no reference (owner decision, 2026-12-02: unreferenced debug-only
bytes stay extracted and are documented here). No instruction of the linked debug build reaches them (every
`lui` with an `addiu`, `ori`, load or store on the same register, also through an `addu` index), and no aligned
word of the debug binary points into them:

<!-- generated: tools/accounting_doc.py debug-pieces -->
| Piece (debug) | Size | Before | After | Bytes |
|---|---:|---|---|---|
| `.rodata` 0x236750 | 0x10 | quadinview | mtxrotaterpy | `ffffffff 07c007c0 ffffffff 07c007c0` |
| `.bss` 0x800ADE00 | 0x10 | misccmd | taskcmd | - |
| `.bss` 0x800B4590 | 0x10 | game_data_800D9920 | materialscroll | - |
<!-- end generated: debug-pieces -->

The last one is the 16 bytes by which debug's block of `game_data_800D9920` is longer than US's (0x40, US 0x30).
The four variables of that block are at their US offsets, and the debug yaml gives the block its US size, so the
C builds it. The extra bytes are a slice of their own after it.

These unnamed slices of `conker.debug.yaml` have no line in the list. The last column names the object whose
code reaches each one; each becomes a slice of that object:

`tools/accounting_doc.py` writes this table, the table of debug pieces above and their two totals in the summary
table from the debug yaml (sizes, neighbours) and `tools/debug_slices.tsv` (which table each unnamed slice is in,
and the last column). Do not edit them by hand. A change that gives a slice its object removes the slice's row from
`tools/debug_slices.tsv` and runs the script; after a merge, run it again. The gate's US job runs the base branch's
script with `--check`.

<!-- generated: tools/accounting_doc.py debug-slices -->
| Slice | Size | Before | After | Owner (by its references) |
|---|---:|---|---|---|
| `.data` 0xBFB0 | 0x84 | allocator | exceptasm | exceptasm's `.data` (`__osException`'s ring, read by `debugger_drawRegisters`) |
| `.data` 0x21AB30 | 0x10 | taskmenu | dlcheck | debug_1503FD50 (`func_debug_1503FD50`, `func_debug_1503FE0C`) |
| `.rodata` 0x21DB00 | 0x10C0 | taskset | timercmd | cmdtables: its C does not build debug's data yet (`gTaskManifest` is longer in US) |
| `.rodata` 0x21F1F0 | 0x10 | flaglights | bonebeamparticle | raybeam: `particle_stopObjEffect` copies it as a local's initial value |
| `.rodata` 0x21F2C0 | 0x230 | segmentemitter | tune | 0x10 debug_151074B0 `.data`, 0x220 audiomgr `.data` (`audio_*`) |
| `.rodata` 0x227140 | 0x1820 | hudoverlay | random | texturetables: its C does not build debug's asset ids yet |
| `.rodata` 0x234D50 | 0x30 | rotatearoundy | playeroverlay | scheduler: `sched_threadMain` (`"CPU LOCKUP"` and its jump table) |
| `.rodata` 0x2396CC | 0x14 | clock | soundpan | debug_151074B0: `func_debug_151074E8` reads its floats |
| `.rodata` 0x23AA70 | 0x3B0 | modelparticle | blood | particlemodelids: debug's model ids differ |
| `.bss` 0x8000D2B0 | 0x60 | - | bootmain | bootmain (with the split of the debug entry stub) |
| `.bss` 0x80097E50 | 0x670 | spawntable | codetree_debug | schedinit's thread half (its queue half is at 0x800AD128) |
| `.bss` 0x800985B0 | 0x50 | views | playerlight | views: `view_initLayouts`, `view_setupView` |
<!-- end generated: debug-slices -->

The shift test on `b5836db87` (`--version debug --levels`, variants base, init, game and debugger, emulator modes 0
and 2) passes. The base ROM matches the debug ROM. The pad files are the first C files that the list does not name:
`xldtob` (init, 152 function symbols move), `levelmusic` (game, 5,702 move) and `debuggerprintf` (debugger,
1,068 move). Every attract-mode and level run has all its screenshots and ends in its level. The test moves
code; it does not move the addresses of the game data. The 16 bytes of padding stay inside the last 4 KB page
of the game code (0x20BE50 is below 0x20C000), so the test does not exercise the page count of the handler.

### Nothing left over

The rule for debug becomes the US rule: nothing is left over. Draft pull request #240 holds the change. It
leaves draft only when the list is empty. Then `tools/accounting.py` fails for US, EU and debug in each of these
cases:
- a line in `conker/unmatched.<v>.txt`;
- an unnamed data slice of the yaml that `tools/progress.py` does not pin as an asset, as padding, or as a piece
  that no object owns (`UNOWNED_DATA`), or whose size is not the pinned size;
- a pinned position with no slice.

US and EU pass this check today. The order:
1. The closeout agents take every line off the list. Each function becomes natural C, C with an accepted
   device, or hand-written asm with a proof. Each `.data` line becomes C data, and any game text in it stays
   extracted.
2. The owner of the yaml gives each of the 15 slices above its object, or the evidence that no object owns it.
3. Pull request #240 merges after an independent review. The gate runs the base branch's checker, so the rule
   applies from the first gate run after the merge.
4. Then this section gets its final figures, and the shift test runs again.

### Checks

How to run each check for debug (after the debug build of AGENTS.md, "Versions"):

| Check | Debug command |
|---|---|
| ROM sha1s | `sha1sum conker/build/debug/conker.debug.bin build/conker.debug.z64` |
| Code accounting | `python3 tools/accounting.py --version debug --base <master's conker/>` |
| Data and code figures | `python3 tools/progress.py OUT`, then `versions.debug` in `OUT/progress.json` |
| IDO warnings | `python3 tools/warncheck.py debug.log tools/warnings_max.debug.txt --us-log us.log` (inner build logs) |
| Shared objects stay shared, the list only gets shorter | `python3 tools/listcheck.py <master's conker/> conker` |
| Listed functions hold no debug-only code | `python3 tools/listcheck.py --bodies conker` |
| Matching devices, asset ids | `tools/devicecheck.py` and `tools/assetids.py --check` cover all versions at once |
| Relocation | `python3 tools/linkcheck.py conker --version debug` and `tools/shifttest/shift_test.sh --version debug --levels` |

## Other ROM contents (not CPU code)

| ROM range | Contents | Status |
|-----------|----------|--------|
| 0x0–0x40 | Cartridge header | Data |
| 0x40–0x1000 | IPL3 boot code (Nintendo, CIC-specific; run by the PIF, not part of the game) | Binary, byte-identical |
| 0x2D4B0–0x42450 | RSP microcode: Nintendo F3DEX 2.08 family (F3DEX, F3DEXBS, F3DEXBG, F3DEXBGBS, each with a .NoN variant; "Yoshitaka Yasumoto 1999 Nintendo") and their data | Binary. The RSP vector-unit ISA has no C compiler |
| init/game/debugger `.data`, `.rodata`, `.bss` | Game data | Defined in C, or in the hand-written `.s` file that owns it. Assets and a few pieces whose owner is not known stay extracted from the ROM (`conker/asm/data`) |
| 0x1A37E0 onward | Compressed assets | Binary |

The ranges are those of the US ROM (sha1 `4cbadd3c…`). The EU and debug ROMs have the same kinds of contents
at their own positions; sections "EU" and "Debug" give their data.
