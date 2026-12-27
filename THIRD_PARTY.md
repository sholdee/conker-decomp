# Third-party material and notices

The project's own code is released under the MIT licence in the file `LICENSE` of the repository
(`Sloprano64.txt` in a package of the PC port). That licence covers only work its copyright holders can license. It does not cover the material listed below, which keeps
its own terms, and it grants no rights in Conker's Bad Fur Day itself. The game, its code and its data
are the property of their owners (Rare Ltd. / Microsoft). This repository contains no ROM image and no
extracted assets. The game code it reconstructs is published as C source and as assembly, as other
N64 decompilations publish theirs; you need your own copy of the game to build it. The C files in
`port/src/asm/` are part of that reconstructed game code: they are C versions of the game's assembly
routines for the PC port.

The packages of the PC port hold a list of their own, `NOTICE.txt`, and the licence texts that it names.
In the repository these are `port/package/NOTICE.txt` (Windows), `port/package/linux/NOTICE.txt` (Linux),
`port/package/licenses/`, `port/package/linux/licenses/` and the `LICENSE` files in `port/rt64/` and
`port/front/`.

## Projects this repository derives from

### mkst/conker (Mark Street and contributors, 2020-2021)

This repository started as a fork of <https://github.com/mkst/conker>, which was published without
a licence. The ROM layout, the splat and compressed-section configuration (`*.yaml`, `config/`), the
original build system and Makefiles, the rarezip tools (`tools/rarezip.py`, `tools/rareunzip.py`,
`tools/splat_ext/`, `tools/compress_dir.py`, `tools/extract_compressed.py`), the first matched functions and headers, and the SDK headers under
`conker/include/2.0L/` come from that project. Its history is kept in this repository's git history.
Contributors there were Mark Street (mkst), ianwal, Mittenshugg and alf. Those parts remain the
copyright of their authors.

### DevOldSchool/conkers-bfd-decomp (MIT)

<https://github.com/DevOldSchool/conkers-bfd-decomp> is an independent decompilation of the same game.
This repository adopted from it, by address:

- the translation-unit boundaries of 39 game files (its game yaml; commit c8885774) and the split of
  the init motor code into two files (commit 8fc29318);
- struct, field, enum, function and local names and types, adopted during the 2026-11 cleanup and
  naming passes where they describe the same memory layout (for example the model-id enum in
  `conker/src/game/Effects/Blood/blood.c`).

It uses the following notice:

```
MIT License

Copyright (c) 2026 DevOldSchool

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

DevOldSchool's project is not a fork. Its own reused material (ultralib, Rare-modified library sources
from n64decomp/007, RSP sources) was not copied here. Only its configuration and names were used.

### ares (ISC)

<https://github.com/ares-emulator/ares> is a multi-system emulator. The RSP interpreter of the asset
viewer, `viewer/wasm/rsp/rsp.c` and `rsp.h`, is a C port of its N64 RSP (`ares/n64/rsp/` at commit
1875ec6ec4942e162b1ac84ed482dc8d960ed69f: `rsp.hpp`, `rsp.cpp`, `interpreter.cpp`, `interpreter-ipu.cpp`,
`interpreter-scc.cpp`, `interpreter-vpu.cpp`, `dma.cpp`, `io.cpp`). The two files carry this notice:

```
Copyright (c) 2004-2025 ares team, Near et al

Permission to use, copy, modify, and/or distribute this software for any
purpose with or without fee is hereby granted, provided that the above
copyright notice and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
```

Three places of the PC port compute the mantissas of the RSP's divide table with the same formula as ares (and as
`rsp.c`), `((1 << 34) / (512 + bin) + 1) >> 8`, with 131071 for bin 0: `port/src/picture/geometry.c`,
`port/rt64/conker/rt64_conker_ucode.cpp` and `port/rt64/patches/02-triangles-and-depth.patch`. The test `port/tests/test_rt64_corners.py` copies it. The history
of the project does not say where the formula in the PC port came from. So the notice above also counts for it, and the
packages of the PC port hold it (`port/package/licenses/ares.txt`). As far as the project knows, it used no other part
of ares.

The viewer's audio module (`viewer/src/wasm/conker_audio.wasm`, a build artefact) links `rsp.c` with the game's own
audio C from `conker/src`. It is built with wasi-sdk
(<https://github.com/WebAssembly/wasi-sdk>, Apache-2.0 with LLVM exceptions), which is downloaded at
build time and is not part of this repository; no wasi-libc code is linked into the module.
The graphics microcode harness module (`viewer/src/wasm/conker_gfx.wasm`, built from `viewer/wasm/gfx/` and
the same `rsp.c`) links it too; it is a development tool and is not part of the deployed site.

## Other decompilations used as references

Rare's other N64 games use the same modified audio library (n_audio). The decompilations below were
compared with this game's audio code function by function, with their sources compiled by this
project's own IDO 5.3. No code was copied from them. What was taken:

- the SDK names of functions whose bytes match (for example `n_alCSPSetBank`, `alCSeqSetLoc`,
  `_bnkfPatchSound`, `_n_sndpVoiceHandler`, `_depth2Cents`, `initOsc`);
- the split of `conker/src/libultra/audio/` into translation units where Perfect Dark and Donkey Kong 64
  have the same functions in the same order (for example `bnkf.c` and `osc.c`, `n_cspsetbank.c` and
  `n_sndplayer.c`, `n_seqplayer.c`, `n_event.c`). The file names are the SDK's. `osc.c`, which the SDK
  does not have, is named after its functions (the SDK demo code's `initOsc`, `updateOsc`, `stopOsc`).

| Project | Licence |
|---------|---------|
| Perfect Dark, <https://github.com/n64decomp/perfect_dark> | MIT, Copyright (c) 2022 Ryan Dwyer (notice below) |
| Donkey Kong 64, <https://gitlab.com/dk64_decomp/dk64> | CC0 1.0 |
| Diddy Kong Racing, <https://github.com/DavidSM64/Diddy-Kong-Racing> | CC0 1.0 |
| Banjo-Kazooie, <https://github.com/n64decomp/banjo-kazooie> | CC0 1.0 |

Perfect Dark uses the following notice:

```
MIT License

Copyright (c) 2022 Ryan Dwyer

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Code adapted into the asset viewer (`viewer/`)

### magcius/noclip.website (MIT)

<https://github.com/magcius/noclip.website> is a viewer for the levels of many games. Its generic
Nintendo 64 code was used as the model for parts of the Conker Explorer renderer. No Conker-specific
code comes from it (it has none); every difference between Conker's microcode and stock F3DEX2 was
worked out from this repository's C and from the ROM (`docs/formats/displaylist.md`).

- `viewer/src/n64/combiner.ts`: the colour combiner input tables and cycle rules, the mapping from
  the RDP blender to blend factors and depth state, and the three-point texture filter, adapted from
  `src/Common/N64/RDP.ts` and `src/BanjoKazooie/render.ts` (`F3DEX_Program`).

That file names its source in its header comment. The licence notice:

> MIT License
>
> Copyright (c) 2018 Jasper St. Pierre
>
> Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
> associated documentation files (the "Software"), to deal in the Software without restriction,
> including without limitation the rights to use, copy, modify, merge, publish, distribute,
> sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is
> furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all copies or
> substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT
> NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
> NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
> DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT
> OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

### npm packages bundled into the site (MIT)

The Conker Explorer build (`viewer/dist`, deployed to GitHub Pages) bundles three packages, each under
the MIT licence: three (<https://github.com/mrdoob/three.js>, including its `examples/jsm` modules),
preact (<https://github.com/preactjs/preact>) and fflate (<https://github.com/101arrowz/fflate>). The
build writes their licence texts to `dist/licenses.md` (Vite's `build.license`). Development tools
(Vite, TypeScript, Vitest, Playwright) are not part of the site.

## The PC port (`port/`)

### Material in the repository

| Path | Origin | Licence |
|------|--------|---------|
| `port/rt64/patches/`, `port/rt64/rt64-windows.patch`, `port/rt64/conker/` | Changes of RT64, <https://github.com/rt64/rt64>, commit `d9817c68ffd7`. The build downloads RT64 and applies them | MIT, `port/rt64/LICENSE.rt64` |
| `port/rt64/plume-stencil.patch`, parts of `port/rt64/patches/` | Changes of plume, <https://github.com/renderbag/plume>, commit `d890ac899e50` | MIT, `port/rt64/LICENSE.plume` |
| `port/package/release/sdl2-no-xvnc.patch` | A change of SDL 2.32.10, <https://github.com/libsdl-org/SDL>. The patch quotes the key table that it removes | zlib licence, `port/rt64/LICENSE.SDL2` |
| `port/package/linux/runtime-source/` | A change of the AppImage type 2 runtime, <https://github.com/AppImage/type2-runtime>, tag `20251108`, and build steps after the ones of that tag | MIT, `port/package/linux/licenses/appimage-runtime.txt` |
| `port/include/PR/ultratypes.h`, `port/include/xstdio.h` | The project's versions of two N64 SDK headers, with the names and the structure of the originals | See "Nintendo SDK (libultra) material" |
| `port/launcher/start/src/unicode_tables.inc` | Tables made from the Unicode Character Database 15.0.0, through the `unicodedata` module of Python 3.12.3 | Unicode licence, `port/package/licenses/Unicode.txt` |
| `port/textures/names.txt` | Checksums of the game's textures and names for them. `port/tools/texnames/texnames.py` made the table from the output of RT64's `texture_hasher`, a separate program with GPL code. No code of that program is here. One name was seen in a texture pack | Data of this project |

`port/src/audio/audiomp3.c` decodes the game's MP3 speech. It was written from the disassembled audio
microcode of the game, which came from the ROM of the user, and it was compared with a run of the original
microcode.

### Programs and libraries that the build downloads

The repository does not hold these parts. The packages hold the ones that the first table names, and their
`NOTICE.txt` gives the exact versions.

| Part of a package | Licence |
|-------------------|---------|
| RT64, <https://github.com/rt64/rt64>, with the changes above | MIT |
| plume, <https://github.com/renderbag/plume>, with the changes above | MIT |
| volk | MIT |
| Vulkan Memory Allocator | MIT |
| re-spirv | MIT |
| Dear ImGui, <https://github.com/ocornut/imgui>, in two versions | MIT |
| The font ProggyClean by Tristan Grimmer, from Dear ImGui | MIT |
| ImPlot | MIT |
| Im3d | MIT |
| Native File Dialog Extended | zlib License |
| hlsl++ | MIT |
| ddspp | MIT |
| stb | MIT or public domain |
| xxHash | BSD 2-clause |
| JSON for Modern C++ | MIT |
| utf8conv by Giovanni Dicanio | MIT |
| The formula of the RSP's divide table, the same as in ares, <https://github.com/ares-emulator/ares> | ISC |
| The function `decomposeMatrix` in RT64, adapted from GLM, <https://github.com/g-truc/glm> | MIT |
| Vulkan-Headers of Khronos | Apache 2.0 or MIT. Used under MIT |
| SDL 2.32.10, <https://github.com/libsdl-org/SDL> | zlib License |
| yuv2rgb by Adrien Descamps, in SDL | BSD 3-clause |
| The parts of SDL for X11 and Wayland (Linux): `src/video/x11/edid-parse.c`, `src/events/imKStoUCS.c` and code from 16 protocol files | MIT, and HPND-sell-variant for one protocol file |
| Small functions of the header files of PipeWire 0.3.48, in SDL (Linux) | MIT |
| Character tables made from the Unicode Character Database 15.0.0 | Unicode License |
| mingw-w64 runtime, from llvm-mingw 20240619 (Windows) | ZPL 2.1, BSD and similar permissive licenses, and public domain parts |
| LLVM's runtime libraries, from llvm-mingw 20240619 (Windows) | Apache 2.0 with LLVM exceptions, and older parts under NCSA or MIT |
| AppImage type 2 runtime `20251108` (Linux) | MIT |
| libfuse 3.15.0, <https://github.com/libfuse/libfuse>, in that runtime, with a patch of the AppImage project | GNU Lesser General Public License, version 2.1 |
| squashfuse 0.5.2, <https://github.com/vasi/squashfuse>, in that runtime | BSD 2-clause |
| zlib from Alpine Linux 3.21, in that runtime | zlib License |
| mimalloc 2.1.7 from Alpine Linux 3.21, in that runtime | MIT |
| musl 1.2.5 from Alpine Linux 3.21, in that runtime | MIT |
| Start code and helper functions of GCC 14.2, in that runtime | GPL 3 with the GCC Runtime Library Exception |

The archive `Sloprano64-...-runtime-source.tar` of each AppImage has the complete source of libfuse. The GCC Runtime
Library Exception allows the code of GCC in a program under any licence.

Some of RT64's shaders hold code from other places: a three-point texture filter from a post in the forum
emutalk.net, for which RT64 names no licence, and code from Shadertoy. The port does not use that code: it leaves
these shaders out of the build or uses its own functions (`port/rt64/patches/19-own-shaders.patch`).

| Build tool, not in a package | Licence |
|------------------------------|---------|
| DirectX Shader Compiler (DXC) 1.8.2403.2, <https://github.com/microsoft/DirectXShaderCompiler> | LLVM / NCSA, `port/rt64/LICENSE.dxc` |
| llvm-mingw 20240619, <https://github.com/mstorsjo/llvm-mingw> | See its own licence files. Only the runtime libraries above go into a package |
| For the Linux release: GCC, Ninja and Python from Ubuntu 22.04, Clang 18 from <https://apt.llvm.org> and CMake 3.28.3 from Kitware | Their own licences |
| For the development builds and the tests: GCC, Clang, CMake, Ninja, Python, Wine and Valgrind from Ubuntu 24.04 | Their own licences |
| For the AppImage runtime: the tools of Alpine Linux 3.21 | Their own licences |

### The reference emulator

The tests of the port compare it with the original game, which runs on a reference emulator. No package holds a
part of that emulator. The images of these tools must stay on the computer that built them: they join GPL code
with code under other terms.

- The core is mupen64plus 2.6.0 (GPL-2.0-or-later). `port/oracle/audio-observer/`, `port/oracle/av-observer/` and
  `port/oracle/stale-observer/` hold code of this project that is compiled into the core. Their `prepare` scripts
  quote single lines of the core, to find the places for it. `port/oracle/movie_input.c` and
  `port/tools/hasmtrace/` use the core's public interface.
- The RSP is cxd4, <https://github.com/mupen64plus/mupen64plus-rsp-cxd4> (CC0-1.0).
- The RDP is angrylion-rdp-plus, <https://github.com/ata4/angrylion-rdp-plus>. Its core has the old MAME licence,
  which allows no commercial use, and its plugin code is GPL-2.0-or-later.

`tools/fidelity` uses the same three programs for the asset viewer.

### Read, not copied

The project read these sources to learn how the console or a menu works. It took no implementation code from them.
Where the port uses a rule from one of them, a comment in the code cites the place. The `prepare` scripts of the
reference emulator quote single lines of the sources that they change.

| Source | Licence | Read for |
|--------|---------|----------|
| paraLLEl-RDP, <https://github.com/Themaister/parallel-rdp>, commit `1cecd042b2619bc505c12bfdc713808386f2b54d` | MIT | Rules of the RDP in `port/src/picture/`. The comments give the lines of this commit |
| nemu64-test, <https://github.com/thelemmy/nemu64-test> | MIT | The expected results of a division by zero (`port/src/asm/shared.h`) |
| Ship of Harkinian, only its menu code `SohGui`, <https://github.com/HarbourMasters/Shipwright> | None found for this code | The design of the settings menu |

Some comments also cite the manual of the N64's CPU (VR4300) and the page "PIF-NUS" of the wiki <https://n64brew.dev>.

The early research for the port also read parts of the source of emulators and plugins under the GPL, for example
GLideN64, Glide64mk2, Rice, mupen64plus-rsp-hle and AziAudio, and of recompiled ports of this game. That research
asked which parts of the N64 a port must handle. As far as the project knows, no implementation code from them
is in this repository.

## Nintendo SDK (libultra) material

| Path | Origin | Terms |
|------|--------|-------|
| `conker/lib/ultralib/` | Headers and private headers of ultralib, the decompiled libultra: <https://github.com/decompals/ultralib>, branch `main`, commit `e24c836796df4bf520ff8b11a5c9d2cea3a66cbd`, unmodified (only the headers that the build includes) | No licence. The headers carry Nintendo / Silicon Graphics copyright notices |
| `conker/src/libultra/` | libultra sources from the same ultralib commit (see `conker/ultralib.mk`; some changed to match 2.0G, see `conker/lib/ultralib/README.md`), and SDK library sources from mkst/conker | Several files carry Silicon Graphics / Nintendo "unpublished proprietary source code" notices, kept as found |
| `conker/include/2.0L/` | N64 SDK 2.0L headers, from mkst/conker (most are identical to ultralib's) | Nintendo / Silicon Graphics copyright notices |
| `port/include/PR/ultratypes.h`, `port/include/xstdio.h` | Versions of two SDK headers for the PC port, with changed types | As the originals: no licence |

Other public N64 decompilations publish the same material, but none of it is under this repository's
licence.

The PC port has its own versions of the SDK calls that the game uses. `cont.c`, `os.c`, `pi.c`, `sp.c` and `vi.c` in
`port/src/platform/` were written from the libultra manual pages, which are part of the documentation of the N64 SDK
(Nintendo / Silicon Graphics). The comments of these files name the pages. The repository does not hold them.

## Tools included in the repository

| Path | Origin | Licence | Notes |
|------|--------|---------|-------|
| IDO 5.3 (toolchain image) | Static recompilation of the IRIX IDO 5.3 C compiler: release v1.2 of <https://github.com/decompals/ido-static-recomp> (`ido-5.3-recomp-linux.tar.gz`, sha256 `ab5c7415…e506`) | ido-static-recomp has no licence. The recompiled programs are translations of SGI's proprietary IDO binaries | Not distributed in this repository. `tools/toolchain/Containerfile` downloads it |
| `gzip-rare` (toolchain image) | GNU gzip from <https://github.com/mkst/gzip> at commit `f6f21831c51dd3d13c98f536e836aa1b43a0b0b2`, configured with `--enable-rare-deflate` (restores pre-1.5 deflate output) | GPL-3.0-or-later. Copyright (C) 2018 Free Software Foundation, Inc.; Copyright (C) 1993 Jean-loup Gailly | Not distributed in this repository. `tools/toolchain/Containerfile` builds it from that source |
| mupen64plus (emulator image) | Release 2.6.0 bundle of <https://github.com/mupen64plus/mupen64plus-core> (`mupen64plus-bundle-linux64-2.6.0.tar.gz`, sha256 `37675357…3e3b`) | GPL-2.0-or-later | Not distributed in this repository. `tools/shifttest/Containerfile` downloads it for the emulator shift test, and `tools/dyntrace/Containerfile` for the trace harness. The tests of the PC port use it too (above) |

## Git submodules (not vendored; fetched from upstream)

| Path | Upstream | Licence |
|------|----------|---------|
| `tools/n64splat` | <https://github.com/ethteck/splat> | MIT, Copyright (c) 2021 Ethan Roseman |
| `tools/asm-differ` | <https://github.com/simonlindholm/asm-differ> | Unlicense (public domain) |
| `tools/asm-processor` | <https://github.com/simonlindholm/asm-processor> | Unlicense (public domain) |
| `tools/mips_to_c` | <https://github.com/matt-kempster/m2c> (m2c) | GPL-3.0 |

