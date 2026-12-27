# Apple arm64 stack arguments

`port/tools/idorewrite.py` has rules for Apple arm64, R1 to R9 ([ADR 0021](../adr/0021-phase6-64bit-plan.md) has R1 to
R7). R9 is the rule of this page. There is no macOS build.

With R9, the caller and the definition agree on argument locations at all 14 calls
in the table below. The four pointer and pulse tests still pass.

## Results before R9

R4 and R5 produce the intended LLVM intermediate representation (IR) for Apple arm64.
Ten calls of particle functions still pass
some arguments at the wrong stack offsets after R4 and R5. The caller and the definition
disagree on the widths of small integers. These rules only handle pointer widening.

On Linux, Ubuntu Clang 18.1.3 compiled all 723 game files for `arm64-apple-macos11`
without an Apple SDK or system headers. The table of game functions contains 5,676
external definitions. The base address H is `0x100100000000`.

The table comes from [applecheck.py](../../tools/applecheck.py). Arguments start at 1.
Offsets count bytes from the stack pointer at the call. The last column gives the
two offsets for the first shifted argument. The four rows for `blood.c` test R4 and R5.

| Caller | Callee | Rewrite | Shifted arguments | First offset, caller / callee |
|---|---|---|---|---|
| areaemitter.c:428 | particle_spawnJitterParticle | R5 widens 5 in x4 | 14 to 18 | 8 / 6 |
| blood.c:1098 | particle_spawnSteamParticle | R5 widens 12 in x7 | None | Same |
| blood.c:1288 | particle_spawnSteamParticle | R5 widens 12 in x7 | None | Same |
| blood.c:1660 | spawn | R4 keeps 14 as i32 | None | Same |
| blood.c:1729 | particle_spawnSteamParticle | R5 widens 12 in x7 | None | Same |
| followeffects.c:796 | particle_spawnImpactMark | No widening | 11 to 12 | 4 / 1 |
| modelburst.c:338 | particle_newStyleParticle | No widening | 10 to 31 | 4 / 1 |
| scenery.c:39 | particle_newSpriteEmitter | No widening | 10 to 49 | 4 / 1 |
| seqevents.c:1333 | particle_newSpriteEmitter | No widening | 10 to 49 | 4 / 1 |
| sightbeam.c:619 | particle_spawnImpactMark | No widening | 11 to 12 | 4 / 1 |
| sightbeam.c:620 | particle_spawnImpactMark | No widening | 11 to 12 | 4 / 1 |
| sightbeam.c:1034 | particle_spawnImpactMark | No widening | 11 to 12 | 4 / 1 |
| smokeemitter.c:279 | particle_newSpriteEmitter | No widening | 10 to 49 | 4 / 1 |
| sprayobjects.c:362 | particle_newSpriteEmitter | No widening | 10 to 49 | 4 / 1 |

## What the rules do

R4 leaves one indirect stack argument at 32 bits. At `blood.c:1660`, `spawn` can call
`particle_spawnPulse` or `particle_spawnSoundPulse`. Both take arguments 12 to 14
at offsets 0, 1 and 4. Argument 14 stays `i32` at offset 4. Argument 9 goes in
register x6 as `i64` with value H + 255. Its low 32 bits still hold 255.

No direct call needs R4 to widen a stack argument on this target. A separate IR test
passes three 32-bit words on the stack. The middle one is -1 and the definition takes
a pointer there. Only that argument widens, to `0x1001ffffffff`. The resulting
offsets 0, 8 and 16 agree with the definition.

R5 counts four calls where a prototype says `i32` and the definition takes a pointer.
All four pass zero. The rewrite gives each an `i64` zero, so NULL stays NULL.

- In the three steam calls, four floats use separate registers. Argument 12
  (`ground` in `steam.c:122`) is the eighth integer or pointer argument. It goes in
  x7. Arguments 13 to 16 use offsets 0, 4, 8 and 12 on both sides. The definition
  reads a byte for argument 15, and the next word still starts at 12.
- At `areaemitter.c:428`, R5 handles the velocity pointer in x4. The later stack
  mismatch starts at argument 14. This call needs a separate fix.

## Where the offsets differ

Apple arm64 packs fixed stack arguments by size and alignment. A byte at the start
of a 32-bit word still reads its low byte. The next argument can start inside that
word if the definition expects two consecutive bytes.

- `groundcluster.c:444` takes arguments 12 to 18 at 0, 4, 6, 8, 12, 16 and 20.
  The prototype in `areaemitter.c:395` gives 0, 4, 8, 12, 16, 20 and 24.
  The callee reads `extraSize` at 12, where the caller puts `fadeRate`. The caller
  puts 8, the intended `extraSize`, at 16.
- The two prototypes in `conker/include/conker/particle.h:2083,2088` use mostly
  32-bit arguments. Clang uses the narrow types of the old-style definitions in
  `styleparticle.c:93,264`. In both functions argument 9 starts at 0 and argument
  10 starts at 1 in the definition. The caller puts argument 10 at 4. The final
  `list` starts at 88 versus 36 for the style particle and 160 versus 56 for the emitter.
- The prototypes in `followeffects.c:785` and `sightbeam.c:564` give offsets 0, 4
  and 8 for arguments 10 to 12. The definition in `emissionsource.c:536` gives
  0, 1 and 4. It reads `owner` from the second byte of the first word and
  `list` from the caller's `owner` slot.

## The fix

Keep R4 and R5. For these four direct callees on Apple arm64, use the parameter
types of the definition at the call. Truncate the affected 32-bit arguments to
8 or 16 bits and preserve the definition's `signext` or `zeroext` attributes.
The original definition table records widths but drops those attributes.
Limit the rewrite to fixed arguments at known direct
calls. Leave indirect calls, variadic arguments and other targets alone.

## R9 results

In `--high-pointers` mode, the rewrite uses the IR target triple to select Apple arm64. The definition
table now records each parameter's extension. R9 truncates 232 arguments at the
ten calls, both in registers and on the stack.

| Callee | Calls | Arguments per call | Total |
|---|---:|---:|---:|
| particle_spawnJitterParticle | 1 | 8 | 8 |
| particle_spawnImpactMark | 4 | 8 | 32 |
| particle_newStyleParticle | 1 | 24 | 24 |
| particle_newSpriteEmitter | 4 | 42 | 168 |

Clang 18.1.3 compiled all 723 files for Apple arm64 on Linux. The scan found
zero shifted arguments. R5 still widens four null pointers. R4 still keeps the
indirect pulse argument at 32 bits. The direct pointer control also passed.

`applecheck.py` compares the total with `window_r9_narrow_arguments` in
[`tests/apple-counts.txt`](../../tests/apple-counts.txt). The Linux window
build uses x86-64, so `idoconvcheck.py` requires zero R9 changes there.

## Repeat on Linux

From the repository root, use the port toolchain with a 64-bit Clang Release
configuration. If the build directory already contains its compile commands,
only the second command is necessary.

```sh
port/toolchain/run.sh cmake -S port -B port/build/cmake-clang-release64 -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_BUILD_TYPE=Release -DPORT_64BIT=ON
port/toolchain/run.sh python3 port/tools/applecheck.py port/build/cmake-clang-release64 --offsets
```

The tool keeps `-nostdinc`, drops x86 flags and omits the three forced layout
headers with Linux section names. It uses the Apple IR to build the definition
table, runs the existing high rewrite and compiles the result at `-O3`.
For each distinct signature under test, Clang compiles small IR functions that
each return one argument. The register move or stack load gives the location.
The tool compares these locations independently of the rewrite's register count.

The scan covers direct calls with more than eight fixed scalar arguments and a
known game definition, plus the pulse call above. It skips variadic calls.
The scan tests the pointer conversions above and the input, width and extension
of each R9 truncation. It does not link the game or run it on a Mac. Exit status
0 requires all expected sites, the rule tests and zero shifted arguments.
Use `--offsets` to see every location for each row.
