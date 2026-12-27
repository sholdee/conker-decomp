---
status: accepted (2026-12-14, amended 2026-12-16)
---
# The plan of the 64-bit build (phase 6): test A-wide first

ADR 0005 made the first build a 32-bit program and left the 64-bit technique to a measured pilot. The research for the
64-bit build compared four candidates and proposed that pilot. In A-wide, game memory stays in the low 4 GB at its N64
address, and typed pointer fields become 8 bytes. In A-slots, typed pointer fields stay 4 bytes. B is base plus offset.
C is native 64-bit pointers everywhere. The pilot has two steps. Step 0 is a set of checks with no game run. Step 1 is
the boot pilot.

On 2026-12-14 all 10 recommendations of the research were accepted. Note of 2026-12-25: the 64-bit build exists. Linux
and Windows use A-wide, and `conker-play` is a 64-bit program. There is no macOS build.

## Decision

The 10 answers, in the wording of the research:

1. The 64-bit pilot tests A-wide first. Game memory stays at 0x80000000 in the low 4 GB, address words keep
   their 32-bit values, typed pointer fields become 8 bytes, and file structs get 32-bit slots.
2. The Clang builds zero-extend each signed 32-bit to pointer conversion with an IR rewrite in
   `idorewrite.py`, with no game edit, and with its count checked like `port/idoconv.txt`.
3. The 64-bit GCC builds only compile and meet the warning limit, because that rewrite exists only for
   Clang. The unit tests that run game code then stay on the 32-bit GCC builds, and GCC runs no 64-bit replay.
   This changes the GCC role of ADR 0019 (GCC builds compile, meet the warning limit and run the unit tests).
4. If the x86-64 address sanitizer cannot share the low 4 GB, the 32-bit Clang Debug build keeps its sanitizer check
   during this phase. The 64-bit Clang Debug build then runs without the address sanitizer. It also changes the rule
   that Clang Debug keeps the address sanitizer on, so that a new site stops by name
   ([question 77](../questions.md#question-77)). Later the 32-bit builds stop. From then until version 1, no build has
   the address sanitizer. A sanitizer runtime with another shadow address can change that. That is a later decision.
5. The 32-bit builds stay in the checks until the 64-bit build passes the whole suite.
6. The static initializers that hold addresses (82 objects in 26 files) become port edits, one site for
   each contiguous group. The limit then rises in a change of its own, sized after step 1.
7. The pilot handles the boot path's file structs with counted port edits (a 32-bit slot in place of each
   typed pointer field). The pilot then reports that count before the conversion starts. This is not ADR 0005's
   "second struct set", which is a separate file-layout copy of each struct, converted at load. Slots keep one
   struct set and change the field type in place.
8. If check 4 fails on a Mac, the port uses base plus offset on macOS only, and A-wide on Linux. Windows is
   unmeasured, and its representation is decided later. Amended on 2026-12-16 (sections "Check 4"
   and "macOS layout"): macOS uses a fixed 4 GB-aligned base, with the game's data moved into the window on the
   Mac only. Base plus offset is the fallback.
9. The `long` lines of `gbi.h` (about 4 sites) and of the libc files become port edits in place. The other
   way is an overlay copy of `gbi.h`, which raises `overlay_replaces` above its limit of 1.
10. One port edit leaves the size checks of `structsizes.c` out of the port builds. The N64 builds keep
    them. In the port, step 0's table of 32-bit and 64-bit struct sizes and `port/tests/test_game_abi.c` record
    the host layouts instead.

## Check 4 (2026-12-14, decision of 2026-12-16)

On 2026-12-14 check 4 of step 0 ran on macOS 26.7.3 for arm64 (Apple clang 21).
Check 4 failed:

- A fixed map at 0x80000000 fails with "Cannot allocate memory". The default `__PAGEZERO` is 4 GB, and it covers
  the low 4 GB.
- A build with `-pagezero_size 0x4000` is killed at start (SIGKILL).

On 2026-12-16 answer 8 changed. The consequences:

- Linux keeps A-wide.
- For macOS, a test of a 4 GB-aligned layout comes first. A base address is a multiple of 4 GB, and game
  memory starts at the base plus its N64 address. For example, with the base 0x100000000, RAM starts at
  0x180000000. The low 32 bits of each game pointer then stay the N64 address. The int-to-pointer rewrite of
  answer 2 adds the base, in place of the zero-extension. The later Mac results showed that this low base is not
  free on macOS (section "macOS layout").
- Base plus offset (B) stays the fallback for macOS.
- Windows was not measured on that date. Later, the Windows build got the same low addresses as Linux.

## macOS layout (2026-12-16)

The 4 GB-aligned layout had a test on Linux and a check on macOS. On Linux, a scratch build with every fixed range at
0x100100000000 plus its address replayed three recordings (w3, b1 and brt) exactly. Three checks ran on macOS 26.7.3 for
arm64 (Apple clang 21):

1. The fixed ranges map in full at a base of 1 TB and at 0x100100000000, with ASLR on and off. The lower bases tested
   (4, 8, 16 and 64 GB) are not safe. At 4 GB the dyld shared cache takes part of the window. At 8, 16 and 64 GB
   reserved regions or other mappings do. The program image cannot be placed. The linker ignores `-image_base` and
   `-no_pie`, and the image lands near 0x100000000 with a random slide. So the image is never in the window.
2. `mach_vm_remap` gives the image's data, zeroed data and constant
   pages a second address in the window. A write through one address shows through the other. A function address
   read through the window calls correctly. The window was free at all 8 tested bases in 20 of 20 runs, before
   and after Metal held about 3 GB of GPU memory.
3. This run used a base of 1 TB (0x10000000000), so a pointer with the base on top reads 0x10080123450. Apple arm64
   packs stack arguments by their size. Two cases fail, as predicted. In the first, a 64-bit value goes on the stack to
   a callee that takes an int. In the second, a 32-bit value goes on the stack to a callee that takes a pointer. Two
   cases work. In both, the callee takes a pointer and gets a 64-bit value with the base on top. One value goes in a
   register, and one goes on the stack. A third case passes a 32-bit value in a register to a callee that takes a
   pointer. The callee read 0x80123450, not 0x10080123450, because the top half of the register is whatever it held
   before. The run gives this case no verdict, and its count of 2 wrong cases leaves it out. So a 32-bit value in a
   register is not a valid pointer in this layout either.

Results 2 and 3 meet the conditions of the layout: the remap works, the window stays free after Metal starts, and the
stack-argument rule holds. The decision:

- macOS uses a fixed base H that is a multiple of 4 GB. H is 0x100100000000. The game's data, zeroed data
  and constants move into the window, on the Mac only. A remap is tried first, and a copy is the fallback.
- Code stays in the image. Function addresses stay image addresses.
- Game code and port code reach the game's globals at their window address.
- Linux keeps A-wide and its linker placement.
- Base plus offset stays the fallback. If the fixed window is ever taken, a base chosen at run time is the next step.

The rewrite needs rules for this layout beyond answer 2. They are R1 to R7, for the Mac mode of the rewrite only. Linux
A-wide never uses them. Each rule lands with its own tests. The rules:

- R1. An integer-to-pointer conversion in game code gives H plus the low 32 bits. Zero stays NULL.
- R2. A table of the definitions gives each callee's parameters. Where the callee takes a pointer, a 32-bit
  argument goes as 64 bits with H on top. Zero stays zero.
- R3. A pointer result of an indirect call that points into the image keeps its full 64 bits.
- R4. If the callee is known to take a pointer, its stack argument is widened. No other stack argument is widened.
- R5. The 3 calls of `particle_spawnSteamParticle` in `blood.c` pass a 32-bit value at argument 12, where the definition
  takes a pointer. The table of R2 shows the pointer, so the rewrite widens them. All 3 calls pass zero there, so the
  callee still gets NULL. On arm64 argument 12 goes in a register, not on the stack. The widening is still needed,
  because of the register case of check 3.
- R6 and R7. Each game global reference goes to its window address, and the game globals go into the game's
  sections. Neither is measured yet.

The Mac layout also needs edits of the game source. An edit of a kind that exists counts in `phase6_edits`, with the
phase 6 marker and an existing question. The 3 union writes in `dynamicsound.c` are the union pun of
[question 52](../questions.md#question-52). Another edit skips four anti-tamper code-sum loops. It is the code-sum kind
of ADR 0008 and counts in `port_edits`. It changes the 32-bit .text of these four functions. Behavior stays the same,
because the port already ignores each sum. The four loops use 32-bit addresses in two ways:

- `attachedburst.c:192-195` reads code through a full-width pointer. Only its end address and its loop test use
  the low 32 bits.
- `contacteffects.c:40-45`, `impactring.c:80-84` and `movehitburst.c:38-40` keep the address and the end in
  32-bit integers. Each read converts the integer back to a pointer. Under R1 that pointer is H plus the low
  32 bits, in the window and not in the code.

A start-up table fixes the pointer slots in the game data. Its size was not measured on the date of this decision.

A Linux test mode comes first. It builds the Linux program with the Mac layout. The image is outside the window. The
game data moves into the window by a copy or by a second shared mapping. The redirects and the rewrite rules are the
same as on the Mac. It cannot test Apple's stack packing, `mach_vm_remap` itself or 16 KB pages. Those need a Mac. The
CMake variable `PORT_WINDOW_H` builds this test mode ([how the build works](../building.md)).

## Consequences

- ADR 0019 gets a dated line for answer 3.
- ADR 0005 does not change. The pilot still selects the technique, and A-wide is the first candidate that it tests.
- Answers 6, 7, 9 and 10 add port edits. For answer 6, the limit rises in a change of its own, sized after step 1.
