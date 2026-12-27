# Sloprano 64 and the Conker's Bad Fur Day decompilation

This repository holds two things that belong together:

- **Sloprano 64**, a native PC port of *Conker's Bad Fur Day* for Windows and Linux.
- **The matching decompilation** that it is built from: C source that compiles to the original N64 game, byte for byte.

You need your own copy of the game for both. This repository contains no ROM, no game assets and no game text.

## Play Sloprano 64

**[Website](https://sloprano64.com)** · **[Download](https://github.com/sholdee/conker-decomp/releases/latest)** · **[How to play](port/docs/playing.md)** · **[Controls](port/docs/controls.md)**

Download the `.exe` for Windows or the AppImage for Linux, start it, and choose your US ROM (`.z64`).

> **NVIDIA graphics cards:** version 1.1.3 runs only in N64 mode on them. RT64 stops with the message "RT64 Vulkan setup",
> because this version needs a Vulkan extension that NVIDIA drivers do not have. A new driver does not help. We are
> working on a fix, and test versions will be on the [releases page](https://github.com/sholdee/conker-decomp/releases).

- High resolutions, widescreen and high frame rates with [RT64](https://github.com/rt64/rt64)
- Free camera and modern aiming, with the right stick or the mouse
- All seven multiplayer modes in split screen
- RT64 and `.htc` texture packs
- N64 mode with the original low-resolution picture

The port compiles the decompiled C for a computer, with new code in place of the N64 hardware. It is not an emulator.
We replayed a whole playthrough and compared the game's values at every step with the original game running on a
reference emulator. [How we test](port/docs/testing.md) explains the method and its limits.

To build the port from source, see [port/README.md](port/README.md).

## The decompilation

![code matched (US)](../../raw/progress/badge-matched.svg)
![fully linked (US)](../../raw/progress/badge-linked.svg)
![functions named (US)](../../raw/progress/badge-named.svg)
![struct fields named (US)](../../raw/progress/badge-fields.svg)
![data symbols named (US)](../../raw/progress/badge-datasyms.svg)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../../raw/progress/versions-dark.svg">
  <img alt="Progress by version: code matched, data in source, and whether the build is linked (figures in progress.json)" src="../../raw/progress/versions-light.svg">
</picture>

- The US and EU versions and the October 2000 debug prototype are complete. All their CPU code is matched: it is C that
  compiles to the original bytes, or hand-written assembly.
- The code and data of these three can move, so you can change the game and build it again.
- The ECTS demo (August 2000) also builds byte for byte, but much of it is still assembly from the ROM.
- The main open work is names: some functions, fields and data still have a name made from their address.

[docs/decompilation.md](docs/decompilation.md) has the details, the code map and the folder layout.
[ACCOUNTING.md](ACCOUNTING.md) defines the figures and gives the evidence.

## Building

These steps build the N64 ROM. You need:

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

A successful build ends with:

```
build/conker.us.bin: OK      # conker/build/conker.us.bin, sha1 842e3d348e3c8ae0039e2ab367ad492f9b5266d8
build/conker.us.z64: OK      # the rebuilt ROM, sha1 4cbadd3c4e0729dec46af64ad018050eada4f47a
```

[docs/decompilation.md](docs/decompilation.md#build-steps) explains each step. The EU, debug and ECTS ROMs build the same
way, with `VERSION=<v>` and their own ROM. [AGENTS.md](AGENTS.md), "Versions", gives the commands.

## Conker Explorer

[![Share of the whole US ROM that Conker Explorer identifies: assets, code, boot and padding](../../raw/progress/badge-explorer.svg)](https://sholdee.github.io/conker-decomp/)

[Conker Explorer](https://sholdee.github.io/conker-decomp/) shows the game's models, levels, cutscenes, textures, sounds,
music and scripts in your browser, and exports them as PNG, glTF, WAV, MIDI, SF2 and JSON. You drop in your own ROM, and
it never leaves the browser. [viewer/README.md](viewer/README.md) explains how to run it yourself, and
[docs/formats/](docs/formats/) describes the file formats.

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
- The port draws with [RT64](https://github.com/rt64/rt64) and uses [SDL 2](https://www.libsdl.org/).
