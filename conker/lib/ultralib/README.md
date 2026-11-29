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

- Upstream's file at the same commit, unchanged: 51 files.
- Upstream's text with a project edit: `io/siacs2` and `io/vimgr` (needed to match),
  `os/sethwinterrupt` (keeps the IDO warning limit).
- Project-owned: upstream's text, changed to match the ROM's 2.0G code. Every 2.0G change comes from
  the ROM's asm, and a 2.0G macro or constant is defined in the file itself (upstream's headers have
  only the later forms): `gu/mtxutil` (FIX32TOF).
- Pending: still the text of upstream PR #106, to be rewritten as project-owned files. There are 15:
  - `io/contramread`, `io/contramread2`, `io/contramwrite`, `io/contramwrite2`
  - `io/contreaddata`, `io/contreaddata2`, `io/controller`
  - `io/epirawdma`, `io/leodiskinit`, `io/leointerrupt`
  - `io/pfsinit`, `io/pfsinit2`, `io/pfsisplug`
  - `io/vi`, `os/destroythread`

  `io/epirawdma` and `io/leointerrupt` define the 2.0G macros that upstream's `PRinternal/piint.h` lacks.
