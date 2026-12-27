# The decompilation in detail

The [README](../README.md) has the short version and the build commands.

## Status

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../../../raw/progress/versions-dark.svg">
  <img alt="Progress by version: code matched, data in source, and whether the build is linked (figures in progress.json)" src="../../../raw/progress/versions-light.svg">
</picture>

Matched: C that compiles to the original bytes, or hand-written assembly with a recorded proof or compiler-search evidence ([ACCOUNTING.md](../ACCOUNTING.md)).
Violet marks a version that is still being decompiled (ECTS). The shift test
is run by hand (`tools/shifttest/shift_test.sh`), not in CI.

[ACCOUNTING.md](../ACCOUNTING.md) defines the figures, and [progress.json](../../../blob/progress/progress.json) has them.

- All the game's CPU code is matched, in US, in EU and in the debug prototype. Each function in the init,
  game and debugger segments is C that compiles to the original bytes, or hand-written assembly. EU and
  debug build from the same source: where their code differs, the C tests the version (`#if VERSION`).
- A small part of the code is hand-written assembly, as in other N64 games. Examples are the exception
  handler, the memory paging and some matrix maths. Most pieces have a recorded proof that the compiler
  did not produce them. For a few pieces, the evidence is compiler searches that found no match from
  natural C. [ACCOUNTING.md](../ACCOUNTING.md) gives the counts, the proofs and the evidence.
- The code and data can move, in US, in EU and in the debug prototype. Each reference uses a symbol, not a
  fixed address, and CI checks this for all three on every change
  (`tools/linkcheck.py --version us|eu|debug`). A separate test, `tools/shifttest/shift_test.sh`, adds
  code and boots the game in an emulator, for US, for EU (`--version eu`) and for debug
  (`--version debug`). A few fixed sizes remain.
  [CONTRIBUTING.md](../CONTRIBUTING.md) lists them, and the build stops with a message if a change goes past
  one.
- The data is in the source. Each file defines its own data, with real types. A few small pieces stay
  extracted, because the evidence does not show which file owns them. Assets and game text stay out of
  the repository, and the build extracts them from your ROM. The code's data holds some assets:
  microcode, fonts and the resource manifest, whose names are game text.
- Each function and global that other files use is declared once, in the header of its subsystem. Some
  C files still declare a few symbols themselves, for example data that the build extracts, or a
  declaration that IDO needs to give the original code.
- The files follow the pattern of Rare's own source paths, for example
  `src/game/Effects/PipeExplode/pipeexplode.c`. A few files have Rare's exact path, from path strings in
  the ROM and in prerelease builds. The other names are descriptive.
- Naming is the main open work. The badges in the [README](../README.md#the-decompilation), and the top line of the code
  map below, show how many functions, struct fields and data symbols have a name. The others keep names made from their address or offset
  (`func_XXXXXXXX`, `D_XXXXXXXX`, `unk1C`), because no evidence shows yet what they do.
  [tools/RENAMING.md](../tools/RENAMING.md) gives the rules. For a model name, a Conker Explorer view link
  to the model is accepted as evidence. Other open work is the eight C files that
  still have address names (`conker/src/*.c`: five with only data, and three that only the debug prototype has), code that exists only to match (see the `matching:` rule in CONTRIBUTING.md), and the assembly pieces that rest only on
  search evidence. [CONTRIBUTING.md](../CONTRIBUTING.md) explains how to help.
- The ECTS demo builds byte-identical too. Much of its code and most of its data are still the ROM's
  assembly (`conker/unmatched.ects.txt`), and its build is not fully linked yet. The debug prototype went
  through the same steps: its list (`conker/unmatched.debug.txt`) is empty, its build is linked, and its
  shift test passes.

### US code map

<details>
<summary>Show the map of the US code by source file</summary>

![The US code by source file](../../../raw/progress/treemap.svg)

The map shows the US code: every source file, sized by its code. Green is C and blue is hand-written
assembly. CI redraws the table, the map and the badges after each merge to `master` (`tools/progress.py`).

</details>

## Build steps

What the steps do:

| Step | Result |
|------|--------|
| `tools/toolchain/patch_splat.py` | Patches the splat submodule. It is idempotent. Run it again after each `git submodule update` |
| `make extract` | Checks the ROM's sha1, splits the ROM into `assets/`, decompresses the game code segment and joins the code segments into `conker/conker.us.bin` |
| `make -C conker extract` | Checks `conker/conker.us.bin` and splits it with splat into `conker/asm/` (the extracted data, and the assembly the build includes) |
| `make -C conker` | Compiles the C (IDO 5.3 via asm-processor), assembles the `.s` files and data, links, and checks `conker/build/conker.us.bin` |
| `make -C conker replace` | Recompresses the game segment and puts the rebuilt code back into the ROM layout |
| `make` | Links the ROM and checks it |

The EU, debug and ECTS ROMs build the same way, with `VERSION=<v>` and their own ROM. AGENTS.md,
"Versions", gives the commands and the sha1s.

`git status` does not show changes inside `tools/n64splat`, because `.gitmodules` sets
`ignore = dirty` for it. In the submodule itself, `git status` shows the files that `patch_splat.py`
changes, and `src/splat/segtypes/n64/i1.py` even in a fresh clone. The pinned upstream commit stores
`i1.py` with CRLF line endings, but its `.gitattributes` asks for LF, so Git reports a change. The
content is the same.

After you edit a source file, run the last three steps again (`make -C conker`, `make -C conker replace`,
`make`). Everything the build writes (`assets/`, `rzip/`, `build/`, `conker/asm/`, `conker/build/`) is
gitignored and must never be committed.

## Layout

| Path | Contents |
|------|----------|
| `conker/src/game/<Area>/<Name>/` | The game segment: C files and hand-written `.s` files, in Rare's layout |
| `conker/src/init/<Area>/<Name>/` | The init segment (boot, audio, OS and controller code) |
| `conker/src/debugger/` | The debugger segment |
| `conker/src/libultra/` | libultra (SDK) files, some built from [ultralib](https://github.com/decompals/ultralib) source |
| `conker/src/checks/` | Struct size checks (`structsizes.c`), compiled but not linked |
| `conker/src/*.c` | Eight files that keep address names. `game_*.c`: five data-only files, because no evidence shows yet which file defines their data. `debug_*.c`: three files with functions that only the debug prototype has |
| `conker/include/conker/<subsystem>.h` | One header for each subsystem: the declarations of its functions and globals |
| `conker/include/` | Shared types and macros (`structs.h`, `effects.h`, `macros.h`) and the SDK 2.0L headers, with small libc headers (`libc/`) and assembler macros (`macro.inc`) |
| `conker/conker.us.yaml` | The splat configuration of the code segments. `conker.us.yaml` at the top splits the ROM |
| `conker/conker.<v>.yaml`, `conker/unmatched.<v>.txt` | The same for EU and debug, and the list of what each still takes from its ROM's assembly (EU and debug: nothing) |
| `docs/file-boundaries.tsv`, `docs/file-boundary-candidates.tsv` | The evidence for each file boundary, and the split and merge candidates (see [ACCOUNTING.md](../ACCOUNTING.md), "File boundaries") |
| `tools/` | Build tools, checks (`accounting.py`, `linkcheck.py`, `warncheck.py`) and contributor tooling |

The ROM itself is laid out as a header, boot code, init code and data, RSP microcode, font glyphs, the
game code (rzip-compressed, except in ECTS), the debugger and the assets:
[docs/formats/containers.md](formats/containers.md#rom-layout) gives the offsets for all four versions.

## Checks

CI rebuilds the ROMs on every change, and its checks run from the trusted base branch:

- In the US and EU versions and the debug prototype, every function is compiled C or hand-written assembly with a recorded
  proof (or, for a few pieces, search evidence). The ECTS demo still takes code and data from its ROM's assembly: what its
  list (`conker/unmatched.ects.txt`) names, and the ranges of data that `conker/conker.ects.yaml` holds without a name.
- In the same three, no address is pinned, and no pointer or address is written as a number, in data or in code. This check
  does not run for the ECTS demo, because its build is not fully linked yet.
- The committed accounting manifest agrees with the build.
- The number of compiler warnings does not rise.

The checks are strong evidence, not a proof. If you find a way past one, please open an issue.
