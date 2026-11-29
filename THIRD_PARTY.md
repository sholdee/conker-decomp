# Third-party material and notices

The project's own code is released under the MIT licence in [LICENSE](LICENSE). That licence covers
only work its copyright holders can license. It does not cover the material listed below, which keeps
its own terms, and it grants no rights in Conker's Bad Fur Day itself. The game, its code and its data
are the property of their owners (Rare Ltd. / Microsoft). This repository contains no ROM image and no
extracted assets. The game code it reconstructs is published as C source and as assembly, as other
N64 decompilations publish theirs; you need your own copy of the game to build it.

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

No other part of ares was used. The viewer's audio module (`viewer/src/wasm/conker_audio.wasm`, a build
artefact) links this port with the game's own audio C from `conker/src`. It is built with wasi-sdk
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

## Nintendo SDK (libultra) material

| Path | Origin | Terms |
|------|--------|-------|
| `conker/lib/ultralib/` | Headers and private headers of ultralib, the decompiled libultra: <https://github.com/decompals/ultralib>, branch `main`, commit `e24c836796df4bf520ff8b11a5c9d2cea3a66cbd`, unmodified (only the headers that the build includes) | No licence. The headers carry Nintendo / Silicon Graphics copyright notices |
| `conker/src/libultra/` | libultra sources from the same ultralib commit (see `conker/ultralib.mk`; some changed to match 2.0G, see `conker/lib/ultralib/README.md`), and SDK library sources from mkst/conker | Several files carry Silicon Graphics / Nintendo "unpublished proprietary source code" notices, kept as found |
| `conker/include/2.0L/` | N64 SDK 2.0L headers, from mkst/conker (most are identical to ultralib's) | Nintendo / Silicon Graphics copyright notices |

Other public N64 decompilations publish the same material, but none of it is under this repository's
licence.

## Tools included in the repository

| Path | Origin | Licence | Notes |
|------|--------|---------|-------|
| IDO 5.3 (toolchain image) | Static recompilation of the IRIX IDO 5.3 C compiler: release v1.2 of <https://github.com/decompals/ido-static-recomp> (`ido-5.3-recomp-linux.tar.gz`, sha256 `ab5c7415…e506`) | ido-static-recomp has no licence. The recompiled programs are translations of SGI's proprietary IDO binaries | Not distributed in this repository. `tools/toolchain/Containerfile` downloads it |
| `gzip-rare` (toolchain image) | GNU gzip from <https://github.com/mkst/gzip> at commit `f6f21831c51dd3d13c98f536e836aa1b43a0b0b2`, configured with `--enable-rare-deflate` (restores pre-1.5 deflate output) | GPL-3.0-or-later. Copyright (C) 2018 Free Software Foundation, Inc.; Copyright (C) 1993 Jean-loup Gailly | Not distributed in this repository. `tools/toolchain/Containerfile` builds it from that source |
| mupen64plus (emulator image) | Release 2.6.0 bundle of <https://github.com/mupen64plus/mupen64plus-core> (`mupen64plus-bundle-linux64-2.6.0.tar.gz`, sha256 `37675357…3e3b`) | GPL-2.0-or-later | Not distributed in this repository. `tools/shifttest/Containerfile` downloads it for the emulator shift test, and `tools/dyntrace/Containerfile` for the trace harness |

## Git submodules (not vendored; fetched from upstream)

| Path | Upstream | Licence |
|------|----------|---------|
| `tools/n64splat` | <https://github.com/ethteck/splat> | MIT, Copyright (c) 2021 Ethan Roseman |
| `tools/asm-differ` | <https://github.com/simonlindholm/asm-differ> | Unlicense (public domain) |
| `tools/asm-processor` | <https://github.com/simonlindholm/asm-processor> | Unlicense (public domain) |
| `tools/mips_to_c` | <https://github.com/matt-kempster/m2c> (m2c) | GPL-3.0 |

