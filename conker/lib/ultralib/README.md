# ultralib headers

Headers (`include/`) and private headers (`src/gu/`, `src/libc/`) of ultralib, the decompilation of
libultra: https://github.com/decompals/ultralib, branch `main`, commit
`e24c836796df4bf520ff8b11a5c9d2cea3a66cbd`. They come from no other project. The files are upstream's,
unmodified, in upstream's layout. Only the headers that the objects of `../../ultralib.mk` include are
here (checked with the preprocessor's dependency output, `-M`, for every object). When a newly ported
file needs another header, add it from the same commit.

The libultra sources listed in `../../ultralib.mk` (under `../../src/libultra/`) are compiled with
`ULTRA_CFLAGS` (see the Makefile): ultralib's own defines and include paths, `BUILD_VERSION=VERSION_G`,
os/ and io/ at -O1, libc/ and gu/ at -O3. Upstream has no 2.0G code paths. Each source is one of the
kinds below. A file that is not upstream's unchanged text names its kind in its header comment.

- Upstream's file at the same commit, unchanged: 54 files (`io/dpsetstat` is linked by EU only; `io/aigetlen` and
  `io/viblack2`, the game segment's unused copy of `osViBlack`, by debug only).
- Upstream's text with a project edit: `io/siacs2` and `io/vimgr` (needed to match),
  `os/sethwinterrupt` (keeps the IDO warning limit).
- Project-owned: upstream's text, changed to match the ROM's 2.0G code. Every 2.0G change comes from
  the ROM's asm, and a 2.0G macro or constant is defined in the file itself (upstream's headers have
  only the later forms). There are 16:
  - `gu/mtxutil` (FIX32TOF)
  - `io/contramread`, `io/contramread2`, `io/contramwrite`, `io/contramwrite2`
  - `io/contreaddata`, `io/contreaddata2`, `io/controller`
  - `io/pfsinit`, `io/pfsinit2` (with a 2.0G `__osPfsGetStatus`), `io/pfsisplug`
  - `io/epirawdma` (the 2.0G PI sync), `io/leodiskinit`, `io/vi`, `os/destroythread`
  - `io/leointerrupt` (the 2.0G LEO error codes and PI wait)

Some stems use another name than their upstream file: `gu/sinf_init` is `src/gu/sinf.c`, `os/piacs` is
`src/io/piacs.c`, and each `*2` stem is the game's private copy of the file without the `2`.
