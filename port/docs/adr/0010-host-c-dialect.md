---
status: accepted (2026-12-04)
---
# The game source compiles as gnu89, with switches that keep the N64's results, and no source edits

The host compilers build the game's C with `-std=gnu89 -fsigned-char -fno-strict-aliasing -nostdinc`. The result
switches are `-malign-double -msse2 -mfpmath=sse -ffp-contract=off -fno-math-errno -fwrapv`. Each C library function
that the game defines itself gets `-fno-builtin-NAME`. Clang also gets
`-Wno-error=incompatible-function-pointer-types -Wno-error=int-conversion`, and `-ffp-exception-behavior=maytrap` (note
of 2026-12-05 below). Each switch has a measured reason (`port/tools/census.py`):

- gnu89 keeps the source's K&R definitions and unprototyped declarations. Under gnu2x, `T f();` means `T f(void)`,
  and 26 more files fail with GCC and 34 more with Clang. Under gnu99 or gnu17, Clang makes calls to undeclared
  functions errors, and 12 more files fail.
- The two Clang switches. Clang 18 makes these diagnostics errors, even in gnu89. Without the first switch, 382
  sites fail, and without the second, 8 sites fail. With the switches, they are warnings that the limit counts, as GCC
  13 does by default.
- `-malign-double` aligns 8-byte members to 8 bytes, as the N64 does. Without it, i386 aligns them to 4, and 7
  struct-size checks fail. With it, all 7 pass. GCC documents the switch as binary-incompatible with code built without
  it. So a translation unit includes either game or SDK headers or host-library headers that hold 8-byte members, never
  both. The port's build gives the switch to each target that sees game structs (`port_game_abi` in
  `port/CMakeLists.txt`). No struct with an 8-byte member crosses from game code to the host libraries.
- `-msse2 -mfpmath=sse`. The default i386 maths is x87, which keeps extra precision. There,
  `(16777216.0f + 1.0f) - 16777216.0f` gives 1 with GCC and with Clang, at `-O0` and at `-O2`. The MIPS FPU gives 0, and
  so does SSE.
- `-ffp-contract=off`. The MIPS code rounds after each operation, so a fused multiply-add gives other results.
- `-fwrapv`. IDO adds with `addu`, so signed overflow wraps. Without the switch, GCC and Clang optimize on the
  assumption that overflow never happens.
- `-fno-math-errno`. The game never reads `errno`, and with this switch `sqrtf` is one instruction.
- `-fno-builtin-NAME`. The game or its libultra defines 14 such functions. The maths functions are `asinf`, `cosf`,
  `expf`, `logf`, `powf`, `sinf` and `tanf`. The others are `bcopy`, `bzero`, `memcpy`, `strchr`, `strlen`, `ldiv` and
  `lldiv`. The list is in `port/nobuiltin.txt`, which the census reads and the game's build will read. If the file does
  not match the functions that `conker/src` defines, the census fails. The compiler must call these routines and must
  not fold them, because the oracle compares their results. Other builtins stay on, so the `printf` format checks work.
  `sqrtf` stays a builtin: IDO compiles it as an intrinsic to one `sqrt.s` instruction, and SSE's `sqrtss` gives the
  same correctly rounded result. `port/tests/test_semantics.c` checks this on 200,000 inputs.
- `-ffp-exception-behavior=maytrap` (Clang only). By default, Clang can compute a float operation before the branch
  that guards it. The result is the same, but the operation can raise a float flag that the original does not raise. GCC
  13 needs no such switch for the C versions so far. With no barrier, the GCC Debug and Release builds pass every spec
  of the equivalence tool in its normal run (`port/ci.sh`).
- `-fsigned-char` is IDO's `-signed`. `-fno-strict-aliasing` keeps the type punning of the source correct.
  The source reads some objects through a pointer to another type. For example, `cosf` reads the bits of its `f32`
  argument as an `s32` (`conker/src/libultra/gu/cosf.c`). Without the switch, the compiler assumes that such a read
  never happens, and it can use an old value.

The trade-off: gnu89 is an old dialect, and new compilers accept less of it. GCC 14 already turns incompatible pointer
types and implicit declarations into errors (its `-fpermissive` undoes that), so the toolchain pins GCC 13 and Clang 18.

## Consequences

A compiler update changes what compiles, so it is a change of its own, with a new census and new limits in
`port/warnings_max.txt`. The limit file records the census flags, so a change to them is a change of its own too.

The switches do not accept an array of an incomplete struct type. The upstream tree fixed the four header lines that
stopped 346 game files. Now 668 of 671 game files compile with both compilers. Two of the 3 that fail have this error,
in a C file (`levelsprites.c` and `tune.c`). The fix belongs to the matching tree, not to the port.
The game's build now compiles all three, with options in `port/gamebuild.tsv`. The census
still counts them as failed.

Open items for later phases:
- A float-to-integer conversion of an out-of-range value differs. MIPS gives 0x7FFFFFFF or traps (by the FPU's
  settings), and x86 gives 0x80000000.
- Note of 2026-12-09. The conversion to an unsigned type is settled for the Clang builds. IDO converts with its own
  sequence (round toward zero, all ones for a valid negative result, a second conversion of x - 2^31 for an invalid
  one), so a value of -2 or less gives another result on x86. In the Clang builds `port/tools/idorewrite.py` turns each
  `fptoui` of a game object into a call of `port_idoF2U` or `port_idoD2U` (`port/src/platform/idoconv.c`), with no game
  edit, and `port/tools/idoconvcheck.py` checks the count (`port/idoconv.txt`). The GCC builds keep the host's
  conversion. Still open: the signed conversion out of range (the item above), and whether an N64 traps on an
  out-of-range `cvt.w` in IDO's unsigned sequence; the helpers follow the sequence as written there.
- The N64 runs with denormal results flushed to zero, and with the invalid-operation trap on. `bootmain.c:67` sets FS in
  the FPU's control register. `initialize.c:21` sets 0x01000800 (FS and the invalid-operation enable), and
  `createthread.c:20` gives each thread the same two bits. SSE keeps denormals. So the platform layer must set the
  host's flush-to-zero and denormals-are-zero modes (MXCSR FTZ and DAZ) before game code runs. It must also decide what
  an invalid operation does on the host. This is for the platform phase.
- Note of 2026-12-04 (`port/docs/research/hasm-equiv.md`). The item above is wrong about
  denormals-are-zero. FS changes only results. The VR4300 traps on a denormal operand of an arithmetic or
  conversion instruction, whatever FS says (user's manual U10504EJ7V0UM00, section 8.2.7 and table 8-2). It traps on
  a MIPS quiet NaN operand too. So DAZ does not give the N64's outcome. It hides a trap. Flush-to-zero of results
  agrees with FS in round to nearest, at the 2^-126 boundary too.
- Note of 2026-12-11. By default the port sets neither FTZ nor DAZ. It keeps
  denormals, as the reference does. The build option `PORT_FLUSH_DENORMALS` gives the flush of the two items above
  (ADR 0002).
- Note of 2026-12-05. The measurements are in `port/docs/research/hasm-equiv.md`, section "Clang with maytrap". Clang
  builds compile all game and port C with `-ffp-exception-behavior=maytrap`. A later step can unmask the host's float
  exceptions, so that the port traps where the N64 traps. Then a float operation that Clang computes before its guard
  can trap on the host only, anywhere in game C. With the option, Clang does not do this. `port/CMakeLists.txt` sets it
  next to the other switches of this record, for every target: the game, the port, the equivalence runner and the tests.
  The census uses it too, and its counts do not change. The empty `asm` barriers `rayAfter` and `rayKeep` in
  `collisionasm.c` (now `port/src/asm/rayworld.c`) and the two Clang Release rows of `port/tools/equiv/expected.tsv` are
  removed. `strict` was measured and is not needed.
- Note of 2026-12-05 (`port/docs/research/hasm-equiv.md`). GCC also moves a float operation. GCC 13 at -O2 moved two
  sums of `collision_castRayWorld` past a test, onto the path that uses them. The original does them before the test. So
  on the other path the host did not raise the invalid flag that the N64 traps on. An empty `asm volatile` with the
  value as input (`keepFloat`, now in `port/src/asm/shared.h`) keeps such an operation in its place. The text above that
  says GCC 13 needs no such switch is true only of the switch: GCC still needs a keep at each such place.
- Bit-fields are allocated from the low bit on x86 and from the high bit on MIPS. This matters where code reads a
  bit-field and its word through a union.
- `long double` is 12 bytes on i386 and 8 bytes with IDO (`xprintf.c`).
