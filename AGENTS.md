# Conker decompilation — maintainer and agent runbook

## Current phase
All US code matches: every function is byte-matching C (IDO 5.3, mostly `-O2 -g3`) or hand-written
asm with a recorded proof (ACCOUNTING.md). No stubs remain. The work now is readability: names, types
and layout. The rules that matter most:
- **Every change is byte-identical.** The gate is the ROM sha1 (inner `conker/build/conker.us.bin` =
  `842e3d34…`, outer `build/conker.us.z64` = `4cbadd3c…`) plus `tools/accounting.py`. Locally
  `cw.py land`, `rename.py` and `mvfile.py` enforce it; on GitHub the `Matching gate` workflow does.
- **Code that exists only to match** gets a `matching:` comment at the site (CONTRIBUTING.md, "Code
  that exists only to match"). The device counts may only go down: `tools/devicecheck.py` and
  `tools/devices_max.txt` (CONTRIBUTING.md, "Matching devices").
- **A wrong name is worse than none.** Names follow the conventions and evidence order in
  `tools/RENAMING.md`. Without clear evidence, the address name stays.
- **Character and model names** need evidence that a reviewer can reproduce: a `tools/dyntrace` run,
  or a Conker Explorer view link to the model (`viewer/`). Put the rerun command and frame, or the view
  link, in the commit or the PR (`tools/RENAMING.md`, "Character and model names").

## Paths
The runbooks use these names. Commands run from the repository root unless they say otherwise.
- `$CONKER_REPO`: your clone of this repository. The tools find it from their own location, so you
  rarely need to set it.
- `$CONKER_WS`, default `~/conker-ws`: the workspace directory. `mw.py` and `cw.py` create their
  workspaces in it. The shell commands in the runbooks use the variable, so set it once:
  `export CONKER_WS=~/conker-ws`.
- `$CONKER_CONTAINER`, default `conker-tc`: the long-running toolchain container that the tools use.
- `$CONKER_RAM`: optional. A RAM directory for workspace `build/` trees, for example
  `/dev/shm/conker-build`. If it is not set, each workspace keeps its `build/` on disk inside the
  workspace. Set it for both `run.sh` and the tools; `$CONKER_RAM_MB` (default 10000) caps its size.
- `$CONKER_COAUTHOR`, default `Claude Opus 5.5 <noreply@anthropic.com>`: the `Co-Authored-By` trailer that
  `cw.py land`, `rename.py` and `mvfile.py` write. Set it to the model that made the change.

## Toolchain
Builds run in the podman container `conker-tc`, made from `tools/toolchain/Containerfile` (Ubuntu
24.04, MIPS binutils, pinned Python packages, IDO 5.3 from the ido-static-recomp release at
`/opt/ido/5.3`, gzip-rare built from source). CI uses the same image. It must be running:
```
podman start conker-tc   # or create it: tools/toolchain/run.sh
podman exec -d conker-tc python3 "$PWD/tools/toolchain/tcd.py" "$CONKER_WS/.tcd.sock"   # after a start
podman exec -w "$PWD" conker-tc bash -c 'make -C conker -j32 && make -C conker replace && make -j16'
```
`run.sh` mounts the repository, `$CONKER_WS` and (if it is set) `$CONKER_RAM` at the same paths
inside the container, so the same paths work on both sides. The tools send commands to the `tcd`
socket daemon when it is up, and fall back to `podman exec` (slow under load).
A clean build of the code bin is ~5 s; one file + relink + sha ~0.6 s.

`tools/shifttest/shift_test.sh` and `tools/dyntrace/dyntrace.sh` run their own containers. By default
they use the toolchain image `conker` that README.md builds (`TOOLCHAIN_IMAGE` overrides it). An image
built before IDO moved to `/opt/ido` fails: rebuild it with `--rebuild` on either script, or set
`TOOLCHAIN_IMAGE=conker-tc`.

## Workspaces
- Editing matched C (cleanup, naming, types): `tools/cw.py` (see `tools/CLEANUP.md`, `tools/SHARED.md`).
  `cw.py new FILE` or `--tree ITEM`, then `check` (names every function whose bytes moved) and `land`.
- Renaming symbols tree-wide: `tools/rename.py` (see `tools/RENAMING.md`). Moving files: `tools/mvfile.py`.
- Re-matching a function from asm: `tools/mw.py` (see `tools/MATCHING.md`). Rarely needed now, since
  no stubs remain. Replace the function's C body with a `#pragma GLOBAL_ASM` stub, then
  `mw.py new FUNC`, `check`, `land`.
Workspaces never touch the main tree, so any number can run in parallel; `land` is the only writer
and re-gates every merge.

## Evidence and test tools
- `tools/dyntrace/dyntrace.sh`: the runtime evidence harness. It boots a traced ROM in an emulator and
  records which functions run and the values that probes log (`tools/dyntrace/README.md`).
- `tools/boundaries.py` writes `docs/file-boundaries.tsv` and `docs/file-boundary-candidates.tsv`: the
  graded evidence for each file boundary. A layout change (split, merge, moved boundary) follows the
  evidence rules in ACCOUNTING.md, "File boundaries".
- `tools/shifttest/shift_test.sh --levels`: moves code and boots the game in attract mode and in
  levels, to test relocation (CONTRIBUTING.md, "Emulator shift test").
- Anti-tamper checks: six checks sum code (a build with moved code fails them) and one reads the ROM.
  `tools/dyntrace/levelpatch.py` switches them off in a test copy. Keep their comparisons and constants
  as they are, or it cannot find them (CONTRIBUTING.md, "Anti-tamper checks").

## Build features that make C matchable
- `tools/rodata_extern.py` (post-compile, in the Makefile): removes IDO's alignment padding at file
  boundaries where one original file is split into several project files, sets the o32 ABI flag, and
  makes the definitions of the game's private libultra copies weak. It can also retarget a C object's
  `.rodata` references to data that is still asm; today every C object owns its `.rodata`, so this is
  unused. Write literals naturally — `extern f32 D_...` is NOT codegen-equivalent.

## Fresh host
```
git submodule update --init
python3 tools/toolchain/patch_splat.py                  # splat marker-label patch (spimdisasm 1.42)
git config core.hooksPath tools/git-hooks
tools/toolchain/run.sh                                   # image + conker-tc container
cp <rom> baserom.us.z64                                  # sha1 4cbadd3c…
podman exec -w "$PWD" conker-tc bash -c 'make extract && make -C conker extract && make -C conker -j32 && make -C conker replace && make -j16'
mkdir -p conker/expected && cp -r conker/build conker/expected/   # golden objects for asm-differ
```

## Translation-unit splits (tools/split_tu.py)
IDO carries state across a file, so a function can be unmatchable only because it shares a file
with code that was really in another TU. Split only where the evidence shows a boundary (ACCOUNTING.md,
"File boundaries"). To split `src/game_X.c` at ROM offsets A, B…:
1. add `- [0xA, c, game_A]` (…) after the file's entry in `conker/conker.us.yaml`;
2. run splat in the container (`python3 ../tools/n64splat/split.py conker.us.yaml` from `conker/`;
   keep main's `undefined_*_auto.txt`) — it writes the new asm dirs and `conker.ld` (both gitignored);
3. `python3 tools/split_tu.py apply game_X A,B` — every new file keeps all top-level declarations,
   gets its own functions, and a prototype in place of each moved definition (what later callers saw);
4. delete `conker/build/conker.us.bin`, rebuild, and check the sha1 (a stale bin passes silently).
`split_tu.py transplant FUNC OLDFILE NEWFILE` moves an attempt written against the old layout.

## libultra from ultralib (conker/ultralib.mk)

libultra files whose SDK source is C are built from upstream ultralib (decompals/ultralib `main`;
commit and file kinds in `conker/lib/ultralib/README.md`), with `VERSION_G`.
`conker/lib/ultralib` holds upstream's headers, only those the build includes. Upstream has no 2.0G
code, so a source whose bytes differ becomes a **project-owned** file:
- Start from upstream main's text of the file. Derive every 2.0G change from the ROM's asm
  (`conker/asm` after splat, or disassemble the ROM range; `tools/mw.py` and asm-differ help).
  Project code that already matches the same 2.0G code may be reused (`osContInit2` and
  `__osPackRequestData2` in `src/game/Os/ContInit/continit.c`; `src/libultra/io/pfsisplug2.c`).
- Take no text from upstream ultralib's open 2.0G pull request (#106) or any copy of it: no paste,
  no diff-apply.
- Header comment: `Project-owned: upstream ultralib's <file> at e24c836796, changed to match the 2.0G
  code of the ROM: <what>.`
- A 2.0G macro or constant goes in that file (`#undef` the upstream one first). Upstream's headers stay
  as they are, and nothing shadows them on the include path.
A project edit on upstream's text that is not 2.0G code (io/siacs2, io/vimgr, os/sethwinterrupt) is
named in a header comment too. To port another segment:
1. Find the source: same stem under ultralib `src/` (watch for mislabeled yaml segments - check what
   the code does; e.g. 0x24400 was vigetcurrcontext, not pigettype). Test flags offline first:
   2.0G is `os/ io/` -O1, `libc/ gu/` -O3, `libc/ll.c` -O1 -mips3 -32; Rare rebuilt some files with the
   game's -O2 -g3 (io/vimgr). Compare the object's .text with the ROM range, relocations masked.
2. yaml: segment `asm` -> `c`; copy upstream main's file to `src/libultra/<stem>.c` (project-owned if
   its bytes differ, see above), and any header it includes that `conker/lib/ultralib` lacks, from the
   same commit; add the stem to `ultralib.mk` (it gets `ULTRA_CFLAGS` and the directory's -O level;
   per-file overrides follow in the Makefile). Run splat, then restore `undefined_*_auto.txt` (splat
   drops entries; they are gitignored).
3. Link: an ultralib name that our asm knows only by address gets a symbol (rename the label, or an
   alias of a linked symbol in `undefined_syms.us.txt`), never a fixed number: tools/linkcheck.py fails
   on pinned addresses. Globals the C
   defines in data sections are made weak by rodata_extern, so the asm's data wins.
4. The game's private copies (`*2` stems) call the init copy for everything, even within their own
   file: rodata_extern `--weak-text` (set per file) makes their definitions weak and their game entry
   names are address aliases. Game copies that call each other (gu/ortho, gu/mtxutil) instead get
   their definitions renamed onto the game names with per-file `-D` flags.
5. Gate: tools/verify_rom.sh (clean build). A stale object can hide a missing ultralib.mk entry.

## Hand-written asm (hasm segments, conker/src/*.s)
Functions proven hand-written live as committed `conker/src/<name>.s` files, from yaml `hasm` segments
(`hasm_in_src_path: True`). splat writes each file once and never overwrites it. The proof rule is
strict: a function becomes hasm only by a rule in ACCOUNTING.md ("Hand-written asm: proof rules"):
(a) the SDK's own `.s`, assembled by the full IDO 5.3 toolchain (`/opt/ido/5.3/cc`, with `as0`),
gives its bytes; (b) it has an instruction IDO 5.3 `-mips2` cannot emit; (c) a dataflow check shows it
reads a register that is neither an ABI input nor written first; or it has a pattern that occurs 0
times in the game's IDO-compiled C (an opcode-2 `j`, `cvt.w.s` with no `ctc1`, a non-16-aligned
object boundary and the others in its table). A new rule needs the same 0-occurrence check. Patterns that do
appear in compiled C are not proof: `ra` saved above the frame, a second sp allocation,
`addiu r,zero,0`. `tools/accounting.py` checks every function: rules computed from the instructions,
plus `tools/hasm_proofs.tsv` for rules a, c and the search tier.
Layout notes:
- The init and game code segments use `subalign: 4`: hasm splits put object boundaries on 4-byte addresses.
- ASFLAGS has `-no-pad-sections`.
- `tools/rodata_extern.py` trims IDO's 16-byte `.text` padding from C segments that end on a 4-byte boundary.
- A local `.L` label referenced across a split boundary is made global (`.globl`) in the file that
  defines it. Example: `taskexit.s` branches into `scriptinterp.s` at `.L150AE0AC`.
