---
status: accepted (2026-12-08)
---
# Clang builds count for the replay gates

Amended on 2026-12-14 (the 64-bit build, [ADR 0021](0021-phase6-64bit-plan.md)): the 64-bit GCC
builds only compile and meet the warning limit, because that rewrite exists only for Clang. The rewrite is the
zero-extension of answer 2 of ADR 0021. The unit tests that run game code stay on the 32-bit GCC builds, and
GCC runs no 64-bit replay.

C does not fix the order in which a call evaluates its arguments. IDO 5.3, the compiler of the matching N64 build,
evaluates them left to right. Clang does the same for the Linux, macOS and MinGW Windows targets. GCC evaluates
them right to left in Debug and Release, and no option changes that. Clang for the Microsoft target (clang-cl)
also evaluates right to left.

A scan of the game found 141 lines in 57 files where the result depends on this order.
138 of them pass several random-number calls in one
argument list, so in a GCC build the random values go to other places. Clang agrees with IDO at 132 of the 141. The
other 9 have the form `x |= A | B`, where IDO evaluates the right operand first. One site, `afterimage.c:435`, made
GCC pass a stale LOD index, and GCC Debug crashed.

The fix that keeps every compiler was measured as too costly. A byte-identical rewrite of the decompilation kept the
IDO build matching at only 3 of 22 sampled random sites. The rest
needs over a hundred counted port edits in effect code.

## Decision

- Clang compiles the game for every replay gate on every platform: the attract checks, the route checks, the
  chapter-select sweep and the campaign replays. On Windows the target is MinGW (`x86_64-w64-windows-gnu`), not the
  Microsoft target.
- The three sites with no random call (`afterimage.c:435`, `quadeffect.c:265`, `tune.c:1251`) get byte-identical
  rewrites in the decompilation.
- The 9 `x |= A | B` sites get one macro, `PARTICLE_RANDOM_FLIPS()`. The decompilation defines it once, and it
  compiles byte-identical in IDO. The port redefines it once to give IDO's order ("Redefined accessors").
- A CI check reads the argument order at the scanned sites in the machine code of the Clang builds. A Clang update
  that changes the order then fails CI.
- GCC stays in `port/ci.sh`: the GCC builds compile, meet the warning limit and run the unit tests with sanitizers.
  A GCC build of the game is allowed, and CMake prints that its random effects differ from the reference. A replay
  difference that only GCC shows is reported, and it does not stop a gate.

## Consequences

- The "Platforms" decision changes: GCC and Clang still build in every CI run, but only the Clang builds count for
  the replay gates. The gates that named "all four builds" now name both Clang builds, Debug and Release.
- Until the implementation lands, the four-build checks continue. A difference that only GCC shows, such as the
  Windy strict replay at state 14,981 (GCC) against 16,770 (Clang), is expected.
- A Windows build needs a MinGW-style Clang toolchain.
