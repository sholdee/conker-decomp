# Conker's Bad Fur Day decompilation

![code matched (US)](../../raw/progress/badge-matched.svg)
![fully linked (US)](../../raw/progress/badge-linked.svg)
[![Share of the whole US ROM that Conker Explorer identifies: assets, code, boot and padding](../../raw/progress/badge-explorer.svg)](https://sholdee.github.io/conker-decomp/)

![functions named (US)](../../raw/progress/badge-named.svg)
![struct fields named (US)](../../raw/progress/badge-fields.svg)
![data symbols named (US)](../../raw/progress/badge-datasyms.svg)

A decompilation of the CPU code of *Conker's Bad Fur Day* (Nintendo 64). The build reproduces the US and
EU ROMs and the October 2000 debug prototype byte for byte from one shared source tree, and it is fully
linked: code and data can move. The ECTS demo (August 2000) also builds byte-identical, from the same source
and the ROM assembly of what is not matched yet; its decompilation is in progress. The assets are copied from your ROM, not decompiled; [Conker Explorer](https://sholdee.github.io/conker-decomp/)
views them and exports them as PNG, glTF, WAV, MIDI, SF2 and JSON.

You need your own copy of the game to build it. This repository contains no ROM, no game assets and no
game text.

## Conker Explorer

[Conker Explorer](https://sholdee.github.io/conker-decomp/) views and extracts the game's assets in your
browser: models with their animations, levels, cutscenes, textures, sounds, music through the game's own
synth, voice, text, scripts and the code listing. It exports PNG, glTF, WAV, MIDI, SF2 and JSON. You
drop in your own ROM (US, EU, or the debug and ECTS prototypes), and it never leaves the browser.
[viewer/README.md](viewer/README.md) explains how to run and develop it, and
[docs/formats/](docs/formats/) has the format specs.

## The PC port

[port/README.md](port/README.md) describes a native port of the US version for Linux and Windows. It compiles
the decompiled C for a computer, with host code in place of the N64 hardware. The page explains how to build
the port from source and how to play it with your own ROM. The port does not change the ROM build.

## Status

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../../raw/progress/versions-dark.svg">
  <img alt="Progress by version: code matched, data in source, and whether the build is linked (figures in progress.json)" src="../../raw/progress/versions-light.svg">
</picture>

Matched: C that compiles to the original bytes, or hand-written assembly with a recorded proof or compiler-search evidence ([ACCOUNTING.md](ACCOUNTING.md)).
Violet marks a version that is still being decompiled (ECTS). The shift test
is run by hand (`tools/shifttest/shift_test.sh`), not in CI.

[ACCOUNTING.md](ACCOUNTING.md) defines the figures, and [progress.json](../../blob/progress/progress.json) has them.

- All the game's CPU code is matched, in US, in EU and in the debug prototype. Each function in the init,
  game and debugger segments is C that compiles to the original bytes, or hand-written assembly. EU and
  debug build from the same source: where their code differs, the C tests the version (`#if VERSION`).
- A small part of the code is hand-written assembly, as in other N64 games. Examples are the exception
  handler, the memory paging and some matrix maths. Most pieces have a recorded proof that the compiler
  did not produce them. For a few pieces, the evidence is compiler searches that found no match from
  natural C. [ACCOUNTING.md](ACCOUNTING.md) gives the counts, the proofs and the evidence.
- The code and data can move, in US, in EU and in the debug prototype. Each reference uses a symbol, not a
  fixed address, and CI checks this for all three on every change
  (`tools/linkcheck.py --version us|eu|debug`). A separate test, `tools/shifttest/shift_test.sh`, adds
  code and boots the game in an emulator, for US, for EU (`--version eu`) and for debug
  (`--version debug`). A few fixed sizes remain.
  [CONTRIBUTING.md](CONTRIBUTING.md) lists them, and the build stops with a message if a change goes past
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
- Naming is the main open work. The badges at the top, and the top line of the code map below, show how many functions,
  struct fields and data symbols have a name. The others keep names made from their address or offset
  (`func_XXXXXXXX`, `D_XXXXXXXX`, `unk1C`), because no evidence shows yet what they do.
  [tools/RENAMING.md](tools/RENAMING.md) gives the rules. For a model name, a Conker Explorer view link
  to the model is accepted as evidence. Other open work is the six data-only C files that
  still have address names (`conker/src/*.c`), code that exists only to match (see the `matching:` rule in CONTRIBUTING.md), and the assembly pieces that rest only on
  search evidence. [CONTRIBUTING.md](CONTRIBUTING.md) explains how to help.
- The ECTS demo builds byte-identical too. Much of its code and most of its data are still the ROM's
  assembly (`conker/unmatched.ects.txt`), and its build is not fully linked yet. The debug prototype went
  through the same steps: its list (`conker/unmatched.debug.txt`) is empty, its build is linked, and its
  shift test passes.

### US code map

<details>
<summary>Show the map of the US code by source file</summary>

![The US code by source file](../../raw/progress/treemap.svg)

The map shows the US code: every source file, sized by its code. Green is C and blue is hand-written
assembly. CI redraws the table, the map and the badges after each merge to `master` (`tools/progress.py`).

</details>

## Building

You need:

- An x86-64 Linux host, or a Linux VM. The toolchain image installs the x86-64 Linux build of the IDO
  compiler.
- [Podman](https://podman.io/) or Docker. [tools/toolchain/Containerfile](tools/toolchain/Containerfile)
  defines the toolchain image. It has Ubuntu 24.04, MIPS binutils and pinned Python packages
  (`tools/toolchain/constraints.txt`). It also has the IDO 5.3 compiler from a pinned ido-static-recomp
  release, and a gzip with Rare's compression behaviour, built from source.
- A US ROM of the game in big-endian `.z64` format, with sha1 `4cbadd3c4e0729dec46af64ad018050eada4f47a`.

```sh
git clone --recursive https://github.com/sholdee/conker-decomp.git
cd conker-decomp
cp /path/to/your/rom.z64 baserom.us.z64
sha1sum baserom.us.z64          # must print 4cbadd3c4e0729dec46af64ad018050eada4f47a

podman build -t conker -f tools/toolchain/Containerfile .
podman run --rm --userns=keep-id --security-opt label=disable -v "$PWD":/conker -w /conker conker \
  bash -c 'python3 tools/toolchain/patch_splat.py && make extract && make -C conker extract &&
           make -C conker -j"$(nproc)" && make -C conker replace && make -j"$(nproc)"'
```

With Docker, use `docker build` with the same arguments. For `docker run`, pass
`--user "$(id -u):$(id -g)"` in place of `--userns=keep-id --security-opt label=disable`.

What the steps do:

| Step | Result |
|------|--------|
| `tools/toolchain/patch_splat.py` | Patches the splat submodule. It is idempotent. Run it again after each `git submodule update` |
| `make extract` | Checks the ROM's sha1, splits the ROM into `assets/`, decompresses the game code segment and joins the code segments into `conker/conker.us.bin` |
| `make -C conker extract` | Checks `conker/conker.us.bin` and splits it with splat into `conker/asm/` (the extracted data, and the assembly the build includes) |
| `make -C conker` | Compiles the C (IDO 5.3 via asm-processor), assembles the `.s` files and data, links, and checks `conker/build/conker.us.bin` |
| `make -C conker replace` | Recompresses the game segment and puts the rebuilt code back into the ROM layout |
| `make` | Links the ROM and checks it |

A successful build ends with:

```
build/conker.us.bin: OK      # conker/build/conker.us.bin, sha1 842e3d348e3c8ae0039e2ab367ad492f9b5266d8
build/conker.us.z64: OK      # the rebuilt ROM, sha1 4cbadd3c4e0729dec46af64ad018050eada4f47a
```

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
| `conker/src/*.c` | Six data-only files. No evidence shows yet which file defines their data, so they keep address names |
| `conker/include/conker/<subsystem>.h` | One header for each subsystem: the declarations of its functions and globals |
| `conker/include/` | Shared types and macros (`structs.h`, `effects.h`, `macros.h`) and the SDK 2.0L headers, with small libc headers (`libc/`) and assembler macros (`macro.inc`) |
| `conker/conker.us.yaml` | The splat configuration of the code segments. `conker.us.yaml` at the top splits the ROM |
| `conker/conker.<v>.yaml`, `conker/unmatched.<v>.txt` | The same for EU and debug, and the list of what each still takes from its ROM's assembly (EU and debug: nothing) |
| `docs/file-boundaries.tsv`, `docs/file-boundary-candidates.tsv` | The evidence for each file boundary, and the split and merge candidates (see [ACCOUNTING.md](ACCOUNTING.md), "File boundaries") |
| `tools/` | Build tools, checks (`accounting.py`, `linkcheck.py`, `warncheck.py`) and contributor tooling |

The ROM itself is laid out as a header, boot code, init code and data, RSP microcode, font glyphs, the
game code (rzip-compressed, except in ECTS), the debugger and the assets:
[docs/formats/containers.md](docs/formats/containers.md#rom-layout) gives the offsets for all four versions.

## How it was made

Most of the matching, naming and cleanup was done by fleets of AI agents (Claude), directed and
reviewed by the maintainer. They followed the runbooks in [AGENTS.md](AGENTS.md) and `tools/*.md`.
Each agent worked in its own workspace (`tools/mw.py`, `tools/cw.py`). Before a change landed, the
whole ROM had to build byte-identically.

The project relies on mechanical checks rather than on the agents' word. CI rebuilds the ROM on every
change, and its checks run from the trusted base branch:
- Every function is compiled C or hand-written assembly with a recorded proof (or, for a few pieces,
  search evidence).
- No address is pinned, and no pointer or address is written as a number, in data or in code.
- The committed accounting manifest agrees with the build.
- The number of compiler warnings does not rise.

Independent AI audits tried to defeat these checks and to disprove the claims in this README. Each round
found ways past the checks, and each was closed. The checks are strong evidence, not a proof: if you
find a way past one, please open an issue.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). It gives the checks that every change must pass, and the rules
for names, types and data. It also explains why no assets or game text go into the repository.

## Licence

The project's own code is released under the [MIT licence](LICENSE). Material from other projects keeps
its own terms. [THIRD_PARTY.md](THIRD_PARTY.md) lists it with the required notices, including the
original mkst/conker code, the Nintendo SDK headers and sources, and the bundled tools. *Conker's Bad
Fur Day* is the property of its owners, and this project is not affiliated with them.

## Credits

This repository grew from [mkst/conker](https://github.com/mkst/conker) by Mark Street and
contributors, which worked out the ROM layout, the compressed sections and the build, and matched the
first functions.

It also builds on other work. Licences and details are in [THIRD_PARTY.md](THIRD_PARTY.md).
- Other decompilations: [DevOldSchool/conkers-bfd-decomp](https://github.com/DevOldSchool/conkers-bfd-decomp)
  (an independent decompilation of this game: early file boundaries and some names), and Rare's other N64
  games, which share the modified audio library: [Perfect Dark](https://github.com/n64decomp/perfect_dark),
  [Donkey Kong 64](https://gitlab.com/dk64_decomp/dk64),
  [Diddy Kong Racing](https://github.com/DavidSM64/Diddy-Kong-Racing) and
  [Banjo-Kazooie](https://github.com/n64decomp/banjo-kazooie) (SDK names of audio functions and the file split of `src/libultra/audio/`).
- Libraries and tools: [ultralib](https://github.com/decompals/ultralib),
  [splat](https://github.com/ethteck/splat), [spimdisasm](https://github.com/Decompollaborate/spimdisasm),
  [asm-processor](https://github.com/simonlindholm/asm-processor),
  [asm-differ](https://github.com/simonlindholm/asm-differ), [m2c](https://github.com/matt-kempster/m2c),
  [decomp-permuter](https://github.com/simonlindholm/decomp-permuter),
  [ido-static-recomp](https://github.com/decompals/ido-static-recomp), [gzip](https://github.com/mkst/gzip)
  (patched for pre-1.5 compression output) and [mupen64plus](https://github.com/mupen64plus) (the
  emulator for the shift test and the trace harness).
