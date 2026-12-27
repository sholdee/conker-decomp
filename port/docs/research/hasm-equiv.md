# The equivalence tool for hand-written routines

The original game has 87 US source files of hand-written MIPS assembly. The port replaces their routines with C
([ADR 0008](../adr/0008-assembly-stays-in-the-matching-tree.md)). The equivalence tool runs an original routine and
its C version with the same input, and compares the results bit for bit.

This page tells you how to run the tool, how to add a routine, and what you must know before you change a C version.
The comments in `port/src/asm/*.c` and `port/tools/equiv/specs/*.py` give more detail for each routine.

"The original" means the original MIPS code in the tool's own interpreter. "The reference" means the original game on
the emulator mupen64plus 2.6.0. No result on this page comes from a physical console. The tool is project code. No
code in it comes from an emulator or from another project.

Some terms that this page uses:

- A spec is the description of one routine for the tool: its arguments, its memory and its test cases.
- A trap is a CPU exception that stops the normal flow of the program.
- A denormal is a float that is nearer to 0 than the smallest normal float, 2^-126.
- A delay slot is the instruction after a MIPS branch. It runs before the branch takes effect.
- FCR31 is the control and flag register of the N64's float unit. MXCSR is the same kind of register on x86.
- FTZ and DAZ are two MXCSR bits. FTZ changes a denormal result to 0, and DAZ reads a denormal operand as 0.
- FS is the FCR31 bit that changes a denormal result to 0.

## Run the tool

Build the C side, then run the harness. Without a spec name, the harness runs every spec.

```sh
port/toolchain/run.sh bash -c 'cmake -S port -B port/build/eq -G Ninja && cmake --build port/build/eq --target equiv_runner'
port/toolchain/run.sh python3 port/tools/equiv/harness.py port/build/eq/equiv_runner [SPEC...] --expect port/tools/equiv/expected.tsv
```

`SPEC` is the name of a routine, or the name of a spec file without `.py`.

| Option | What it does |
|---|---|
| `--count N` | Makes N times the generated cases |
| `--jobs N` | Uses N worker processes. The default is one for each CPU |
| `--flush` | Uses the VR4300 rule for denormals (see [the float rules](#the-vr4300s-floating-point-rules)) |
| `--expect FILE` | Reads the differences that are allowed |
| `--build NAME` | Names the compiler and the build type, for the rows of `expected.tsv` that need it |
| `--save FILE`, `--cases FILE` | Writes the cases to a file, or runs the cases of a file |

`port/ci.sh` runs these CTest tests in each build that has the runner. The Windows builds do not have it. Only the
32-bit Release builds of GCC and Clang have `equiv_deep`.

| Test | What it runs |
|---|---|
| `equiv` | Every spec |
| `equiv_flush` | Every spec with `--flush` |
| `equiv_replay` | Six spec files with `--save`, then the saved cases with `--cases` |
| `equiv_jobs` | Four spec files with `--jobs 1`, `--jobs 3` and one worker for each CPU. The outputs must be the same |
| `equiv_deep` | More cases for the specs that a change can affect ([below](#fixed-cases-and-the-deep-run)) |

The tests of the interpreter and of the harness need no build and no ROM. They are `test_equiv_mips.py`,
`test_equiv_image.py`, `test_equiv_harness.py` and `test_equiv_deep.py` in `port/tests`.

## The parts of the tool

| File | What it does |
|---|---|
| `port/tools/equiv/image.py` | Reads the words of the original routines |
| `port/tools/equiv/mips.py` | Decodes and runs the MIPS instructions |
| `port/tools/equiv/fpu.py` | Does the float arithmetic with exact integers |
| `port/tools/equiv/callees.py` | Has the models of the C functions that a routine calls |
| `port/tools/equiv/harness.py` | Runs both sides, compares them and measures the coverage |
| `port/tools/equiv/specs/*.py` | Has the specs |
| `port/tools/equiv/expected.tsv` | Lists the differences that each spec can show, with the reason |
| `port/tools/equiv/deep.py` | Chooses the specs of the deep run |
| `port/tests/equiv_runner.c` | Calls the C versions |
| `port/tests/equiv_layout.h` | Converts structs with pointers for the 64-bit build |

### The original words

The `.s` files hold each instruction as a comment with its ROM address, its RAM address and its word. The tool reads
these words, so it needs no ROM and no [matching build](../../GLOSSARY.md#matching-build). The files have 15,387 US
instruction words and 1,460 bytes of data. `port/tests/test_equiv_image.py` tests the first number.

If `conker/build/conker.us.elf` exists, the tool reads the same addresses from that file. The variable
`CONKER_EQUIV_SOURCE=s` makes it use the `.s` files. The test `test_equal_to_the_elf` compares both sources, and skips
without the ELF file.

### The interpreter

The interpreter has 64-bit registers, `HI` and `LO`, big-endian memory, delay slots and the likely branches. A case
stops with an error after 2,000,000 steps. These rules are stricter than a real CPU, because they find a spec that
misses an input:

- A read of a register that nobody set is an error. The same is true for a byte of memory.
- After a write of a single float, the high word of that float register is not set.
- `mtc1` from an unset register is not an error. Only a later use of the float register is an error.
- `lwl` and `lwr` can load an unset register only as a pair. Up to three other instructions can stand between them.

The float unit runs with FR=1. In this mode it has 32 registers of 64 bits, and an odd register can hold a double. The
game sets this mode in `bootmain.c` and in `createthread.c`.

A division by 0 stops a case. If a spec sets `div0_reported`, `div` by 0 gives a result ([rule](#division-by-zero)).
`divu` and `ddiv` by 0 always stop the case.

The routines on the path of the attract mode that need C use 101 kinds of instruction. `port/tests/test_equiv_mips.py`
has the list, and makes sure that each kind has a test. The attract mode is the demo that the game shows when nobody
presses a button.

### The C side

`equiv_runner` maps the N64 RAM window at 0x80000000 ([ADR 0012](../adr/0012-game-ram-at-its-n64-address.md)). It
changes each memory region to host byte order. It sets the rounding mode of the case, and FTZ and DAZ as the port
does. Then it calls the C version, and prints the results and the MXCSR flags. In the 64-bit build it also expands the
pointers in structs, and packs them again after the call.

## What the tool compares

The tool compares the return value, each output region, the float flags and the trap. It also makes sure of these
conditions:

- The registers `s0` to `s8`, `gp`, `sp` and `$f20` to `$f31` return with their old values.
- The routine writes only to its output regions, its scratch regions and its own stack.
- Each instruction of the routine runs in at least one case. A spec can name exceptions, with a reason.

A difference has one of these classes:

| Class | Meaning |
|---|---|
| `value` | The return value or an output byte differs |
| `flags` | Only the float flags differ |
| `trap` | The original traps on a result and the C goes on, or only the C raises the invalid flag |
| `operand` | The original traps on a NaN operand, or with `--flush` on a denormal operand. The C goes on |
| `overflow` | The original traps on a signed 32-bit overflow. The C goes on |

If the original traps on an invalid operation and the C raises the invalid flag, the two sides agree. The same is true
for a conversion that is out of range. If the C raises invalid and also gives another value, the case counts in
`value` and in `trap`. If the original traps, the tool compares only the trap, and not the outputs, the flags or the
registers.

The result of a spec is `PASS`, `KNOWN` or `FAIL`. `KNOWN` means that `expected.tsv` allows each class that occurred.
Each row of that file gives a spec, its classes and the reason. A row can apply to one build only, or to one mode only
(`flush` or `default`).

## How a case is made

A `Spec` in `port/tools/equiv/specs/` has a generator. The generator yields `Case` objects.

- `args` are the arguments. The tool puts them where the MIPS calling convention (o32) puts them.
- `regions` are the blocks of memory. A `Region` has its bytes in N64 order, and an address or the name of a global.
- The `layout` of a region gives the size of its elements, for example `w1,b*`. The runner needs it for the byte
  order.
- `inp`, `out` and `scratch` tell if a region is input, output or scratch memory. The tool compares the outputs.
- `fcr31` is the float control word. The default is the value of the game, 0x01000800.

The random generator starts from the name of the spec, and two specs use a fixed number. Thus each run makes the same
cases. A change to the order of the random calls in a generator changes every later case.

These options of a spec are for special routines:

| Option | Use |
|---|---|
| `cover` | The routines whose instructions must run, if there are more than one |
| `cover_end` | The address where a routine of `cover` ends, if it is not at the next entry |
| `unreachable` | Instructions that no input can reach |
| `known_missed` | Instructions that the cases do not reach |
| `setup` | Original routines that run before the case |
| `callees` | The models of C functions |
| `entry_regs` | The values of other registers at the call |
| `entry` | Another name for the same routine, if one routine needs two specs |
| `div0_reported` | A result for `div` by 0 |

## How to add a routine

1. Write the C version in `port/src/asm/NAME.c`. `NAME.s` is the file of the original.
2. Compare the order of the float operations with the original, instruction by instruction.
3. Find each register that the routine reads before it writes it. An example is a register that a callee leaves.
4. If the original does an operation whose result a path does not use, keep it with `keepFloat` or `keepInt`.
5. Write the spec in `port/tools/equiv/specs/NAME.py`. Put it into the list `SPECS`.
6. Add an adapter to the table `gAdapters` in `port/tests/equiv_runner.c`.
7. If the routine calls a C function, add a model in `callees.py` and a fake in `equiv_runner.c`.
8. If a struct of the routine holds pointers, add its layout to `port/tests/equiv_layout.h`.
9. Run the spec with `--count 20` in GCC Release and in Clang Release.
10. If a difference is correct, add a row with its reason to `expected.tsv`.
11. Change the C version in small ways, one at a time, and run the spec again.

Step 11 shows if the spec can find an error. Try another operator, another constant and another order of a sum. If a
change does not fail, find out why. Either the two forms are equal for every input, or the spec needs another case.

CMake finds a new file in `port/src/asm` by itself.

## The VR4300's floating-point rules

The VR4300 is the CPU of the N64. The source of these rules is the manual by NEC: *VR4300, VR4305, VR4310 64-Bit
Microprocessor User's Manual*, document U10504EJ7V0UM00, 7th edition, August 2000. The PDF is not in the repository.

| Subject | Rule | Place in the manual |
|---|---|---|
| Denormal operand | Arithmetic and conversions trap (E). FS and the enable bits do not change this | 8.2.7, page 243, and table 8-2, page 239 |
| Quiet NaN operand | Arithmetic and conversions trap (E) | 8.2.7, page 243 |
| `abs.s` and `neg.s` | They count as arithmetic | Pages 559 and 598 |
| Moves, loads and stores | They do not trap | 8.2.7 |
| Denormal result | If FS is set and the underflow and inexact traps are off, it becomes 0 in round to nearest and round to zero. Otherwise it traps (E) | 7.2.3, page 213, table 7-2, and 8.2.6, page 242 |
| Denormal result, directed modes | A positive result becomes 2^-126 if the mode rounds up. A negative one becomes -2^-126 if the mode rounds down | Table 7-2 |
| Tiny result | The CPU tests for it after the rounding | 8.2.6, page 242 |
| NaN bits | A NaN with the top fraction bit set is a signaling NaN. The default quiet NaN is 0x7FBFFFFF | 7.3, page 215 |
| Conversion out of range | It traps | Table 8-2, and page 579 |
| Signaling NaN operand | Arithmetic and conversions trap (V) | Table 8-2 |
| Compare | A denormal does not trap, and a signaling NaN traps (V). `c.lt.s` and the other conditions with the top bit set trap (V) on each NaN | Table 8-2, and page 565 |

E is the exception "unimplemented operation". It has no enable bit. The FCR31 of the game is 0x01000800: round to
nearest, FS on, and only the invalid exception (V) enabled. These inputs therefore trap in the game:

- a denormal or a NaN as the operand of an arithmetic or conversion instruction
- 0/0, infinity minus infinity, 0 times infinity, and infinity divided by infinity
- a NaN in a compare such as `c.lt.s`
- the square root of a negative number
- a conversion out of the 32-bit range

The other exceptions only set their flags. For example, 1/0 gives infinity with the flag Z.

The meaning of a NaN's top bit is the other way round on x86. A quiet NaN of the N64 is a signaling NaN on x86.

The reference does not follow the rule for denormals. It uses a denormal operand as it is, and it keeps a denormal
result, whatever FS says. The port does the same by default ([Question 86](../questions.md#question-86)). So the tool
also uses this rule by default. NaN operands trap in both modes. `--flush` selects the VR4300 rule, and sets FTZ and
DAZ on the C side. It is the test for the build option `PORT_FLUSH_DENORMALS`.

### Division by zero

A MIPS `div` by 0 does not trap. The manual does not define the result. A division by 0 in C stops the program, so the
C versions use `divN64` of `port/src/asm/shared.h`:

- The quotient is -1 if the dividend is 0 or more, and 1 if it is negative.
- The remainder is the dividend. `divN64` does not return it. `remN64` in `port/src/asm/scriptinterp.c` does.

The source of these values is the test ROM `nemu64-test` (github.com/thelemmy/nemu64-test, MIT license), file
`src/tests/arithmetic/div.rs`. We took only its expected values, and no code. Its text does not say that each case ran
on a console. The reference gives the same quotient for a dividend of 0. That is the only case that the probe
`port/tools/hasmtrace/divprobe.py` found in the attract mode.

### Findings

The numbers are fixed, because code comments use them.

1. The original traps on a NaN operand, and with `--flush` also on a denormal operand. The C goes on. Each float
   routine that shows this has the class `operand`.
2. `math_distance2D` and `math_distance3D` use `add` and `sub`, which trap on an overflow. The C wraps. See
   [the distance routines](#the-distance-routines).
3. In round to nearest, FTZ and FS give the same result at the limit 2^-126.
4. In the directed rounding modes, FTZ and FS give different results. FS can give 2^-126 where FTZ gives 0. The
   difference exists only with `--flush`. The game uses round to nearest.
5. The flags of FCR31 and MXCSR agree where the original does not trap. A flag that differs is thus an error in the
   order or the number of the operations.
6. A 32-bit C function that returns a float returns it through the x87 stack. This changes a signaling NaN of x86 to a
   quiet NaN. For example, 0x7FBFFFFF becomes 0x7FFFFFFF. Do not pass the bits of a NaN through such a function.
7. The original and the C differ for input that the game never gives. Examples are a negative size for `bcopy`, and a
   corrupt compressed stream. The specs leave these inputs out.
8. Clang can add a float operation that the original does not do. See [Clang with maytrap](#clang-with-maytrap).

## Clang with maytrap

Clang can compute a float operation before the branch that guards it. The result is the same, but the operation can
raise a flag that the original does not raise. The Clang builds therefore use `-ffp-exception-behavior=maytrap` for
all C code of the game and of the port. `port/CMakeLists.txt` sets the option.

These measurements with Clang 18 Release are the reason for the option:

| Option | Result | Code size of the program |
|---|---|---|
| None | `math_triBoxOverlap` and `math_cross3` failed the normal run. `collision_castRayWorld` failed with `--count 20` | |
| `maytrap` | Every spec passed, also with `--count 10` | 0.71% more |
| `strict` | Every spec passed with `--count 10`, with the same results as `maytrap` | 0.97% more |

GCC has the opposite problem. GCC 13 Release moved two sums of `collision_castRayWorld` behind a test, onto the only
path that uses them. On the other path, the original traps on the sum of opposite infinities, and the C raised no
invalid flag. `maytrap` does not promise to prevent this in Clang either. `keepFloat` and `keepInt` in
`port/src/asm/shared.h` keep such an operation. Each is an empty `asm` statement with the value as its input.

Do not remove a `keepFloat` or a `keepInt` because no test fails without it. The compilers of today can keep an
operation by chance.

## Fixed cases and the deep run

The normal run has from 4 to 20,000 cases for a spec. Many specs have 400 or 1,500. Some compiler effects show in
fewer cases than that. Two mechanisms find them.

Fixed cases are exact copies of cases that once failed. The specs `rayworld.py` and `cull.py` have a list `FIXED`. A
row gives the number of the case in a run with `--count 20`, and the state of the random generator before it. The spec
makes these cases after its generated cases. If you change the generator of such a spec, the fixed cases change too.
Then the spec stops with an error, and you must make new rows.

To make a row, you need these values:

- `n`, the number of the case in the run with `--count 20`, from 0
- the count of 32-bit words that the random generator gave before case n
- the arguments that the spec compares to make sure that it is the same case

Measure the count of words. Do not calculate it, because `choice()` can take more words than one. Put a counter into
the generator: `random()` takes 2 words, and `getrandbits(k)` takes k/32 words, rounded up. The comment above `FIXED`
in each spec tells which arguments the row holds.

The deep run is `harness.py --count 20`. `port/ci.sh` runs it in the 32-bit Release builds of GCC and Clang as the
test `equiv_deep`. `port/tools/equiv/deep.py` chooses the specs. It compares the working tree with the base commit:

- A change to a spec file chooses its specs. A spec file that imports it counts too.
- A change to a C version chooses its specs. The files of the functions that it calls count too.
- A change to a file that every spec uses chooses every spec.

The files that every spec uses are the tool outside `specs/`, `port/tests/equiv_runner.c`, `port/CMakeLists.txt`, and
the headers of `port/` and `conker/`. The headers in `port/front/` and `port/launcher/` do not count.

If the change has no such file, the test does not exist. `port/ci.sh --equiv-deep-all` runs the deep run for every
spec. Use it for a change to the compiler or to its options. If the deep run finds a new failure, repair the C version
and add the case to `FIXED`.

## One C file for each .s file

Each original file `NAME.s` has its C version in `port/src/asm/NAME.c`. So a change to one routine runs the deep run
of few specs. Code that several routines share is in `port/src/asm/shared.c` and `shared.h`. These files have the C
for several `.s` files:

- `port/src/platform/mathasm.c` has the matrix and vector routines.
- `port/src/platform/libc.c` has `bzero` and `bcopy`.
- `port/src/data/inflate.c` has the decoder for compressed files.
- `bonematrices.c` also has the routines of `bonemtxeval.s` and one of `bonemtxstate.s`.
- `scriptinterp.c` also has `script_exitTask` of `taskexit.s`.
- `triboxoverlap.c` also has `math_triCubeOverlap` of `tricube.s`.

## The cost of the tests

On a computer with 32 CPUs, `equiv` takes about 13 seconds in a Release build. The deep run of every spec takes about
3 minutes. If `equiv` takes more than about a minute there, look for the cause.

The input of the runner is one line of text for each case, with the memory as hexadecimal digits. `fromHex` in
`port/tests/equiv_runner.c` reads the digits itself. Do not use `sscanf` for this. At each call, `sscanf` measures the
length of the rest of the line. The cost then grows with the square of the size of a region.

A line can have at most 1 MiB, and a region at most 512 KiB. The runner takes 128 regions and 16 argument words for
each case. It ignores more without a message.

`harness.py` cuts the cases of a spec into chunks of at most 500 cases or 4 MiB. Worker processes run the chunks, and
the main process joins the results in the order of the cases. So the output does not depend on `--jobs`. If a worker
dies, the run stops with "a worker process died". The generator of one spec runs in one process, so the slowest
generator sets the lower limit of the time.

## Captured inputs

A case file has one JSON object on each line: `{"routine": NAME, "case": {"args", "regions", "fcr31", "note"}}`.
`--save` writes this form and `--cases` reads it. With `--cases`, the tool does not require full coverage.

The tool cannot capture the inputs of a routine from the running game. The generated cases are the only source. If you
add such a capture, its files are game data. Keep them in `build/`, and never commit them.

## Which routines run: the call trace and the census

The tools in `port/tools/hasmtrace` find the hand-written routines that the game uses. They need the US ROM, the
matching build with its ELF file, and the containers that the header of `hasmtrace.sh` names.

```sh
port/tools/hasmtrace/hasmtrace.sh            # which routines run in the attract mode (about 4 minutes)
port/tools/hasmtrace/hasmtrace.sh --set c    # which C callers of the routines run (about 20 minutes)
python3 port/tools/hasmtrace/analyze.py      # path.tsv, path.md, isa.tsv and totals.json
python3 port/tools/hasmtrace/hasm_census.py  # census.tsv, indirect.tsv, order.tsv and census-totals.json
```

The outputs go to `build/hasmtrace`, which Git ignores. The scripts do this work:

- `entries.py` finds the entries. An entry is a label that a `jal` calls, or whose address the code loads.
- `hasmtrace.py` runs the attract mode with a breakpoint on each entry, and counts the calls and the callers.
- `analyze.py` adds the routines that the code can reach by a call, and lists the instructions of each routine.
- `hasm_census.py` gives each entry a class and tells if it has a C version and a spec.

The classes of the census are `hardware`, `attract`, `static`, `debug`, `dead`, `data` and `unresolved`. `static`
means that code can reach the routine, but the attract mode did not. The states are `E` (C version and spec), `C` (C
version only), `wip` (from `--wip`) and `-` (none).

The census found these routines without a complete C version:

| Routine | State |
|---|---|
| `gfx_copyDlCulled` (`culldl.s`) | No C version. The build uses a stub that stops the program |
| `boot_initInflateFixedTables` | The C version does nothing, because `inflate.c` has its own tables |
| `libc_fillBytes`, `math_mtxScale` | Nothing calls them |
| `debugger_readTlb` | Only the debugger of the original uses it |

The hardware routines need no C version. The port replaces them with code of the host. `boot_debugTrap` and
`debug_fatalTrap` are stops with a message.

### The probes

A probe is a script such as `divprobe.py`. It sets breakpoints in the reference, and measures registers that a routine
reads across code of other functions. Its docstring gives the command. The sections below name the probe of each
routine. If you change what a C version assumes about its caller, run the probe again.

The image `conker-emu-hasmtrace` has the emulator core with its debugger. It is a measuring tool only. Nothing of it
is in the repository or in the port. These limits apply to the trace and to the probes:

- Breakpoints work only in an interpreter of the emulator, so the tools use mode 1. The
  [oracle](../../GLOSSARY.md#oracle) uses mode 2. The two modes count time differently, so frame numbers can differ.
- The attract mode has no input. A person who plays can reach more routines and more paths.
- A call through a register shows only the targets that ran.
- The emulator option `RandomizeInterrupt` must be off, and the save folder must be empty. Then each run is the same.
- `xvfb-run` must not be the first process of the container, because it then waits forever.

## Known limits of the specs

- `floor.w.s` has no spec of its own in `fop.py`, because SSE2 has no single instruction for it.
- `boot_decompress` has no case with the 2-byte header 0x1172.
- The sections below name the paths that the cases of a routine do not reach.

## Integer and memory routines

### bzero and bcopy

A negative size is outside the contract. The original `bcopy` then traps or runs on, and the C returns at once.

### The distance routines

`math_distance3D` traps in these cases, and the C wraps:

- An argument is -2^31.
- `max + (min >> 2) + ((mid * 11) >> 5)` is more than 2^31 - 1, with the sorted absolute values `max`, `mid` and
  `min`. The product wraps to 32 bits.

`math_distance2D` traps if a difference of two inputs is out of the 32-bit range or is -2^31. It also traps if the sum
of the two absolute differences is more than 2^31 - 1.

### colourfb_toGreyscale

The routine sets red and blue of each pixel to its green. It changes 16 bytes in each step.

- It always does the first step, also if start is at or past end.
- The last step can pass end by up to 15 bytes.
- The loop compares the addresses as signed 32-bit numbers.
- The C reads 16-bit pixels as 64-bit words. This breaks the type rules of C, so the routine must stay in a file of
  its own. The builds must not use link-time optimization.

A start that is not on an 8-byte boundary traps in the original. The spec does not have this case.

## Matrix and vector routines

These routines are in `port/src/platform/mathasm.c`, with the spec `mathasm.py`.

- `math_mtxTranslate` truncates the products with 65536. It does not round them.
- `math_mtxRotScaleF` keeps values in caller-saved registers across the calls of `math_cos` and `math_sin`. Those two
  routines do not write these registers. In C this needs no code.
- `math_mtxFToLInPlace` has the same count test in the original and in the C. A count of 0 or less is outside the
  contract, because the loop then runs up to 2^32 times. No caller gives such a count.
- `math_sin` returns early for a NaN or a denormal. `math_cos` does not, so it can trap.
- `math_triBoxOverlap` and its helpers are in `port/src/asm/triboxoverlap.c`. They have the spec `tribox.py`.

## Ground queries

These sections apply to `collision_gatherGroundTris`, `collision_gatherPropGroundTris` and
`collision_gatherActorGroundTris`. The three routines share one triangle test, `groundTestTri` in
`port/src/asm/shared.c`.

- `div` at 0x150A3EE4 can have a divisor of 0, if two edges have the same x at the query's z. The quotient can reach
  the height, so the C must use `divN64`.
- The candidate list has 40 entries. If it is full, each new candidate replaces the last entry.
- `collision_gatherGroundTris` stores an owner for each candidate. The walk of the quad tree stores 0. The scan of all
  triangles, before the tree is built (`gMeshBuilt` 0), stores the caller's `$gp`. The reference had 0 in `$gp` at
  each call, so the C stores 0 in both.
- The owner of a prop triangle is the index of the object. The owner of an actor triangle is the slot of the actor.
- The prop query skips an object with no vertex block.
- The actor query skips the current actor, an actor of type 0, and one without the bit 0x4000 in `noshove`. It also
  skips an actor with no `hit_vtx_array` or no `hit_box_array`.
- The `sub` and `add` instructions cannot overflow for addresses and offsets of the game. The C adds as `u32`.

`collision_findPropsInBox` writes two lists. List A has 40 entries, and a longer list A runs on into list B. The C has
one array for both, `gPortSurfSets`. A write past its 48 entries stops the program by name.

## collision_getTriHeightAt

The C version is in `port/src/asm/groundquery.c`. The routine gives the height of one triangle at the point (x, z).

- On success it writes the height to `*y` and returns the pointer `y`, not 1. On each other path it returns 0.
- It converts x and z to integers before the first test. The C keeps both with `keepInt`.
- If one of the first two doublewords of `tri` is 0, it returns 0.
- The last division is by 0 for a triangle whose vertices have one z. The C uses `divN64`.
- An x near -2^31 or 2^31 overflows a `sub`, and the original traps (class `overflow`).

The routine takes the triangle from `tri`, or from three vertices if `tri` is NULL. The probe `heightprobe.py`
measured 2,400 frames of the attract mode. Each of the 1,093 calls passed `tri`. No division was by 0. The registers
`$s5` to `$s7` and `$fp`, which the routine keeps in float registers, returned with their old values.

## C callees, and collision_transformPropTris

The interpreter runs only the words of the `.s` files. If a routine calls a C function, the spec needs a model of that
function. `port/tools/equiv/callees.py` has the models.

- Write a model from the C code of the function in `conker/src`, not from the C version that you test.
- The case gives the results of the calls in order, as a script in memory at 0x807E0000.
- Each call adds a record to a log at 0x807E1000: the number of the function, `$a0` to `$a3` and the result.
- `equiv_runner.c` has fakes of the same functions. They read the same script and write the same log.
- The tool compares the logs, so it compares the arguments and the order of the calls.
- After a model returns, the caller-saved registers are not set. If the routine reads one, the case stops with an
  error.
- The attributes `keeps` and `fkeeps` of a model name the registers that the real function does not change.

`port/tests/test_equiv_mips.py` tests these rules (class `CalleeTest`).

`collision_transformPropTris` is in `port/src/asm/proptris.c`. It calls `allocate_memory` and `heap_free`. These
inputs are outside its contract, and the spec does not have them:

- a count below 0
- an object with 0 vertices or 0 triangles, because the loops then run past the end
- a `gDrawBufferIndex` above 1
- NULL from `allocate_memory` with `temporary` not 0

An infinite scale or offset traps. An infinite angle does not, because `math_sin` and `math_cos` return 0 for it.

## collision_castRayWorld

The C version is `port/src/asm/rayworld.c`. It includes `collision_testRayMapTri` as a static function.

- The routine tests the register `$a3` after its call of `collision_selectMap`. That function does not change `$a3`,
  so the register holds the bits of dx. The C tests the bits of dx. A dx of -0.0 is thus not 0. The probe `a3probe.py`
  measured 1,004 calls and agrees.
- A byte below 0x80 in a list of triangles is a step from the index before it. The first index of the original comes
  from `$t3`, which another function leaves. The C starts at 0. This is correct because `collision_writeLeafTris`
  starts each list with a full index. The spec makes no list that starts with a step.
- For a hit on an object with `outSurface` set and `outTri` NULL, the original reads the material through an old
  `$gp`. No caller does this. The C stops by name, and the spec has no such case.
- `hy` and `hz` have a `keepFloat`, because the original computes them before the bounds tests.
- `hx - x` is in the delay slot of the last bounds test. The C computes it before that test.

## collision_resolveMapWalls

The C version is `port/src/asm/wallcollide.c`. The routine moves an actor to a target, and pushes the actor out of the
walls on the way.

The original keeps four code addresses in its frame and jumps through them. `collision_findLedge` stores other
addresses and uses the same body.

| Frame slot | `collision_resolveMapWalls` | `collision_findLedge` | In C |
|---|---|---|---|
| 0x1D0 | `D_150AB4A8` | `D_150AB40C` | The set-up of the test box |
| 0x1D4 | `func_150AB644` | `D_150AB60C` | `wallNext` |
| 0x1D8 | `D_150AB988` | `func_150AC480` | `wallTestTri`, and `ledgeTestTri` in `collision_findLedge` |
| 0x1DC | `D_150AC2AC` | `D_150AC9B0` | The end of the routine |

### Reads across code that the routine does not own

The probe `wallprobe.py` measured these reads in the attract mode, and agrees with the code.

- `$f12` and `$f14` after `actor_computeSize`. That function does not write `$f12` to `$f15`.
- `$v0` after `collision_findPropsBelow`, which the headers declare as `void`. The C calls `collision_findPropsInBox`
  itself and uses its result.
- `$f23` to `$f31` across `math_triCubeOverlap`. That routine does not write them.
- `$gp` and `$s6` of the caller in two delay slots. The results are not used.
- The frame word 0x64, the index before the current one. The original loads it at each byte of a list (0x150AB7C4),
  also before its first write. The data makes this safe: `collision_writeLeafTris` starts each list with a full index.
  On map 2 the routine sets the word first.
- The frame word 0x144, on map 2 with `arg4` 0 and an object other than 0. The original stores an old value from the
  stack to the `touching_char` of a local probe. The C stores `sWallSlot144`. No caller reads the field.

### What the cases do not reach

- a node edge of the quad tree that is equal to an edge of the test box
- a normal with two equal largest components
- a prop whose top is at -10000
- exact arithmetic up to the division that `sWallKeep` keeps, with `flag16C` or `gWallProbeIsCamera` set

`sWallKeep` holds a result that the routine does not use. It keeps the flags of that division.

## collision_findLedge

The routine shares the walk of `collision_resolveMapWalls`, so test both after a change to `wallcollide.c`. It tests
only triangles whose material has every bit of 0x0E000000 set. The walk of map 3 does not test the material, but the
only caller gives maps 0 to 2.

- The original compares an old `$f15` for the first edge and then drops the result. The C does not have this read. It
  can affect only the float flags. No reference run with a ledge measured it.
- The clamp at 0x150AC890 is not reachable. The tests before it keep the value under the square root above 0.

## collision_updateActorHitMesh

The C version is `port/src/asm/actorhitmesh.c`. The routine builds the collision triangles of an actor while another
actor is near.

- It scans the actor slots 0 to 24, not all 26.
- If one of the three allocations fails, it frees all three buffers. This includes a buffer from an earlier call.
- In a directed rounding mode, a tiny sum or square can become 2^-126. `addSingle` in `shared.c` and `squareSingle`
  give this result under FTZ. The spec tests the four rounding modes.
- The heap aligns the vertex runs to 4 bytes only. In the 64-bit build, read them through `HeapVtxRun`.

## collision_findPropsBelow

The C version is in `port/src/asm/cylinderinview.c`, and the spec is in `view.py`. The routine calls
`collision_findPropsInBox(x, z, groups, 0, x, z, -10000, y)`. The C is `void`, as the headers declare it. The original
leaves the result in `$v0`, and only `collision_resolveMapWalls` reads it.

## View and display list routines

### view_testCylinderInView

The result is the depth as an integer, or 1 if that is 0, or 0 if the cylinder is outside the view. Two operations are
in a delay slot, so the original does them on a path that returns 0 too. The C keeps both: `depth + radius` with
`keepFloat`, and the conversion of the depth with `keepInt`.

### view_getQuadViewDepth

The C version is `port/src/asm/quadinview.c`.

- The two depth planes use the width. The four side planes use the width and the height times the float with the bits
  0x3F3504F3.
- Both the horizontal and the vertical test use the depth plus the scaled width as their limit.
- The routine returns 0 for a quad outside the view. A visible quad can also give 0, if its depth rounds to 0.
- Three sums and the last conversion are in delay slots. The C keeps them.

### effect_drawQuadFx

The C version is `port/src/asm/quadfxdraw.c`. The routine draws one textured rectangle that faces the camera.

- It compares the texture address with a cache of 16 bits. The C uses the original address of 18 texture tables for
  this (`textureKey`), because the host has them at another address.
- It reads one bit of memory behind the camera globals for each player. The C reads the same bit from the object that
  the original has at that place (`viewHidden`).
- Without a combine flag, the key of the combine mode comes from the y of the last vertex.
- It does all twelve conversions before it writes the first vertex.

## gfx_copyLevelDlCulled

The C version is `port/src/asm/cullleveldl.c`, and the spec is `cull.py`. The routine copies the display list of the
level for one view. It leaves out the faces that the view cannot see. It first walks the zone tree and marks the
visible faces.

- A list of faces starts from the caller's `$gp`. The reference had 0 there at each call, and each list starts with a
  full index. The C starts at 0.
- `$f1` and `$f4` hold two sync commands as doublewords. This needs FR=1.
- A tile number above 7 goes past its part of the table in the frame. If it goes past the whole table, it reaches the
  saved registers of the original, and the C stops by name. The cases use tiles 0 to 7.
- The face flags are 0 or 1 only.
- `gCullFarZ` is used only in a compare that does not trap on a quiet NaN. The C reads its bits first (`farQuietNaN`),
  because the same bits are a signaling NaN on x86.
- With an empty flag table, the original never stops. The spec gives tables of 8 bytes or more.

The probe is `cullprobe.py`. The cases have no corner that is one rounding step from a side plane. They also do not
show if the C stops its corner test early, as the original does.

## func_150183D0 and zone_buildCodeTree

The C version is `port/src/asm/codetree.c`. The routines build a tree that decodes a bit stream, and the start of each
zone's row in that stream. `collision_applyCameraZoneVisibility` in `propboxquery.c` reads both.

The start of row 0 is the offset -1 and the bit 0. The reader loads the offset without its sign. The original
therefore reads row 0 from memory 64 KiB further on, and hides random parts of the level. The C has two answers:

- In normal play it reads the real row. Offset 0 and bit 8 give the same start.
- In a [strict replay](../../GLOSSARY.md#strict-software-replay) (`port_replayActive()`) it stops by name, because the
  bytes of the original are not known.

`port/tests/test_equivalents.c` and `port/tests/water_zone.c` test this. A negative start bit in another row is
outside the contract.

## anim_buildBoneMatrices

The C version is `port/src/asm/bonematrices.c`, and the spec is `anim.py`. The routine builds one float matrix for
each bone of a model. It decodes one or two animation frames from a bit stream, blends them, and multiplies each
matrix by the matrix of the parent bone. A handler can change a bone after that.

- The animation header and the frame data are ROM bytes. The C reads them as big-endian bytes.
- The bone records are in host order.
- The original saves its registers around a handler call, and the compiled code of the five handlers reads no argument
  register and no temporary register.
- A write can go past its record into the next one in the work area. The routine writes the next record later. Keep
  the order of the writes, and keep the three arrays together in `sAnimWork`.

The probe `animprobe.py` measured 18,975 calls in the attract mode. Two paths never ran, and the spec names them as
unreachable. One is the `jr` path at 0x150A997C, for a handler with the flag 0. The other is the path at 0x150A9538,
which keeps the parent matrix in registers.

Frame data can be missing. `actor_loadAnimFrames` skips a channel with a frame size of 0 or with no ROM address. The
pointer `frameBuf[i]` then keeps the address of an earlier call. The original loads 8 bytes from it, and uses none of
them. `frameBits` counts the bits that the decode takes. With 0 bits, the C does not load the data. If such a channel
takes bits, `checkFrameData` stops the program by name ([Question 52](../questions.md#question-52)). The tests
`framecheck_channel0` and `framecheck_channel1` expect this stop. The probe `bonesprobe.py` found only decodes of 0
bits for the skipped channels.

## script_runTask

The C version is `port/src/asm/scriptinterp.c`. It also has `script_exitTask`, `script_callStartHandler` and the
builtins. The routine runs the script of a task (`docs/formats/script.md`).

The original reads two registers that an earlier part of the code left. The C has the same values:

- Mode 5 as operand 1 loads no value. `$t2` is still 6.
- Mode 2 as operand 3 does not read its halfword. `$t4` is still 5, so the address is the data address plus 5.

Other rules:

- `script_exitTask` leaves the interpreter from a handler. The C uses `setjmp` and `longjmp`.
- `gScriptSavedSp` holds a host address in the port, so the tool does not compare it.
- A nested run overwrites `gScriptSavedSp` and does not restore it. If a later `script_exitTask` uses a dead frame,
  the C stops by name.
- `script_callStartHandler` and `script_builtinRandom` keep the return address in `$s7` and do not restore it. The
  tool can compare them only inside `script_runTask`. Four other builtins also have specs of their own.
- `add`, `sub`, `neg` and `enter` trap on an overflow in the original. The C wraps (class `overflow`).
- `div` by 0 uses `divN64`. For `divu` and `ddiv` by 0 (builtins 7 and 12), the C makes an assumption. The tool cannot
  test it.
- The script stack holds addresses. So the runner puts the variables of `scriptinterp.s` at their N64 addresses.

The probe `scriptprobe.py` measured 1,985 calls in the attract mode. It found no nested run, no division, no overflow,
no `script_exitTask`, and neither of the two old registers.

## shadow_projectLevelFaces

The C version is `port/src/asm/shadowfaces.c`. It also has `shadow_projectPropFaces`, which has a spec of its own in
the same file. The routine projects the marked faces of the level into the view of a light, and writes the faces that
the light can see.

- The original loads the word at the end of the bitmap before it tests for the end. The C tests first.
- It writes a face before it compares `out` with `end`. The face that reaches `end` is thus written, but the routine
  returns the address before it. The compare is signed.
- The sign of x is the sign bit before the scale. The sign of y is the sign bit after the scale. So -0.0 counts as
  negative, and `x < 0.0f` is not the same.
- A near or far plane goes only into a compare that does not trap on a quiet NaN. On x86, the same bits are a
  signaling NaN (class `trap`). Only this input gives the class.

The probe is `shadowprobe.py`. No face reached `end` in the attract mode, and x was never -0.0.

## The wave routines of wavevertices.s

The C version is `port/src/asm/wavevertices.c`. Five routines move the vertices of a waving surface: modes 0 and 1
with and without a weight for each vertex, and mode 2 with a weight.

- The weighted routines test `0 < weight`. A weight of 0 or a negative weight gives the height 0. A NaN traps in the
  original.
- In the weighted modes 1 and 2, the phase and the weight advance only after a vertex with a weight above 0. In the
  weighted mode 0 they advance after each vertex. The C has the index `next` for this.
- Mode 2 converts a product and does not use it. The C keeps the conversion with `keepInt`.
- The C adds the height as `u32` and stores the low halfword. The original traps on an overflow. The values of the
  game are far below that limit.
- With a count of 0, the original runs until its pointer wraps. The C does nothing. The game never gives 0.

No code of the US game uses the weighted modes 1 and 2. With `--flush`, a positive denormal weight gives the class
`operand`.

## effect_drawStarField

The C version is `port/src/asm/starfield.c`. The routine draws the 8,000 stars of `gSkyData` as small rectangles.

- A star with a depth of 203.0 or less is not drawn.
- The original always makes both compares of a bound test, because the second one is in a delay slot. The C uses `|`,
  not `||`. GCC still makes two branches of it. This changes only the flags for a NaN as the width or height.
- The original adds the centre of the view once before the loop. The C keeps both sums with `keepFloat`.
- The commands use 64-bit adds. A carry or a sign can go from the low word into the high word.
- The original writes through the uncached address `gfx | 0x20000000`. The port has no such address, so the C leaves
  the bit out.
- The original loads part of one star after the last one and does not use it. The C does not.

A width or height that is a quiet NaN of the N64 gives the class `trap`. In a GCC build, a signaling NaN of the
N64 gives it too, if the point is below 0. A denormal width or height gives `value` with `--flush` only. The separate
spec `effect_drawStarField.denormal` has these cases, so that `value` stays an error for all other cases.

## mp3_getBits

The C version is `port/src/asm/mp3huffman.c`. It has the bit reader of the MP3 decoder and its Huffman decoders,
`mp3_decodeBigValues` and `mp3_decodeCount1`.

- The stream is big-endian bytes, and the C reads four of them at a time.
- `mp3_getBits` with n = 0 returns the whole shifted word, not 0. The shift count is `(32 - n)` modulo 32.
- `mp3_decodeCount1` first stores its four sign bits as one byte at `sign[0]`. Then it stores the first sign over it.
- The table offsets are words in host order. The lookup file and the trees are bytes.
- A bit position near 2^31 overflows an `add`. In `mp3_decodeBigValues`, a `linbits` of 31 or 32 can do the same
  (class `overflow`). The game uses at most 13.

The probe `mp3probe.py` measured 15,230 calls in the attract mode. n was 1 to 12. The first 64 results were the same
in the port.

## mp3_imdctLong

The C versions are `port/src/asm/mp3imdctlong.c` and `mp3imdctshort.c`. Both routines turn frequency values into sound
samples and add the overlap of the block before.

- Keep the order of the float operations. The arrays `xr`, `out`, the overlap and the window must not overlap.
- Both routines write their first sums back to `xr`. So `xr` is an output too.
- For an odd `sb`, the original negates a value before its product. The C does the same.
- `-buf - overlap` is not the same as `-(buf + overlap)`. The two differ for +0.0 and -0.0.

The probe `mp3probe.py` found no NaN, no infinity and no denormal in the inputs of the attract mode. It gives
checksums of the first 16 calls, and the port gave the same ones.

## boot_decompress and the work area

The C version is `port/src/data/inflate.c`. It replaces `boot_decompress` and the inflate routines that it calls.
Inflate is the decoder of the compression format of zlib.

The work area of the decoder is an output, not scratch memory. The game uses the same memory at 0x803FE000 for
`gShadowFaceFlags`, and the shadow code reads what the decoder left there. The C therefore builds its code tables in
the work area in the same form as `huftbuild.s`. Without this, the port draws shadows that the original does not draw.
The spec compares 0x3000 bytes of the work area.

The cases leave these streams out:

- An incomplete code with unused symbols. The original then reads old words of its stack, and the C cannot know them.
- Corrupt streams, except the block type 3. With one wrong bit in a header, the original can run on, read before its
  output or decode a stream that the C rejects. A test of 30 such streams gave 11 of the first two kinds and 2 of the
  last.

The list `KNOWN_MISSED` in the spec names 22 instructions that no case reaches. Most of them are checks for corrupt
streams. No case needs a table with three levels.
