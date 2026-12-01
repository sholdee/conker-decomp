# Conker decompilation — maintainer and agent runbook

## Current phase
All US code matches: every function is byte-matching C (IDO 5.3, mostly `-O2 -g3`) or hand-written
asm with a recorded proof (ACCOUNTING.md). No stubs remain. Readability work (names, types, layout)
goes on. The multi-version phase has started, EU first: the shared source builds the EU ROM too, and
EU's not-yet-matched objects are built from the EU ROM's asm (section "Versions"). The rules that
matter most:
- **Every change is byte-identical, in every version.** The gate is the ROM sha1 (inner
  `conker/build/conker.us.bin` = `842e3d34…`, outer `build/conker.us.z64` = `4cbadd3c…`; EU inner
  `conker/build/eu/conker.eu.bin` = `c3904f30…`, outer `build/conker.eu.z64` = `ee7bc665…`) plus
  `tools/accounting.py`. Locally `cw.py land`, `rename.py` and `mvfile.py` enforce it for every version
  that the tree has extracted; on GitHub the `Matching gate` workflow does, one job per version, and its
  `Matching gate result` job (the one required check) passes only if all of them pass.
- **Version differences are `#if VERSION ...`** on the one ordered macro of `include/version.h`, and
  `conker/unmatched.<v>.txt` lists what is not matched yet (CONTRIBUTING.md, "Versions").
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
cp <eu rom> baserom.eu.z64                               # sha1 ee7bc665…; then the EU commands of "Versions"
```

## Versions
One shared source tree builds every ROM. `make VERSION=<v>` selects the version (default `us`); the
other versions use their own directories, so all of them can be built side by side in one tree:

| Version | ROM (sha1) | Code split | Outputs |
|---------|------------|------------|---------|
| us | `baserom.us.z64` (`4cbadd3c…`) | `conker/conker.us.yaml`, all C and hasm | `assets/`, `conker/asm/`, `conker/build/`, `build/conker.us.z64` |
| eu | `baserom.eu.z64` (`ee7bc665…`) | `conker/conker.eu.yaml` and `conker/unmatched.eu.txt` | `assets/eu/`, `conker/asm/eu/`, `conker/build/eu/`, `build/conker.eu.z64` |
| debug | `baserom.debug.z64` (`3b99222e…`) | none yet: the segments are extracted and linked again | `assets/debug/`, `build/conker.debug.z64` |
| ects | `baserom.ects.z64` (`06597dc9…`) | none yet, as debug | `assets/ects/`, `build/conker.ects.z64` |

```
podman exec -w "$PWD" conker-tc bash -c 'make VERSION=eu extract && make -C conker VERSION=eu extract &&
  make -C conker VERSION=eu -j32 && make -C conker VERSION=eu replace && make VERSION=eu -j16'
podman exec -w "$PWD" conker-tc bash -c 'make VERSION=debug extract && make VERSION=debug -j16'   # or ects
```
- `conker/conker.eu.yaml` is EU's final split: the US objects at their EU addresses and in EU link order
  (`c`, `hasm`, `.data`, `.rodata`, `.bss`, as in the US yaml), plus what only EU has: `osDpSetStatus`
  (ultralib's `io/dpsetstat.c`, linked by EU only) and unnamed `rodata` entries. `tools/vermap.py eu` wrote it from the US build and the EU bin (it matches every
  section with relocations masked); later changes are made by hand, like the US yaml.
- `conker/unmatched.eu.txt` lists the objects whose shared source does not build EU's bytes yet.
  `tools/unmatched.py split eu` (run by `make -C conker VERSION=eu extract`) writes
  `conker/build/eu/split.yaml`, in which those objects are `asm`/`data`/`rodata`/`bss` from the EU ROM.
  To match an object for EU, make its source build EU's bytes too (`#if VERSION ...`), remove its line,
  run the EU extract again, and check both versions. The EU link refuses to run while the yaml, the list
  or `symbol_addrs.eu.txt` differ from what the last extract read (`build/eu/split.stamp`).
- `conker/symbol_addrs.eu.txt` gives each shared symbol its US name at its EU address. EU's own symbols
  are `func_eu_<addr>` and `D_eu_<addr>` until named (tools/RENAMING.md).
- `tools/accounting.py --version eu` checks the EU build and prints how much of it is shared C or hasm.
  EU asm is allowed only for the objects of `unmatched.eu.txt`, a listed object must not link its
  shared source, and its asm may hold only its own US functions and `func_eu_` code.
  Only US has a committed manifest; `tools/progress.py` adds a per-version summary to `progress.json`.
- `tools/linkcheck.py` checks US only: an address name is at its US address, not at its EU one. For EU the
  shift test is the relocation check: `tools/shifttest/shift_test.sh --version eu --levels` (CONTRIBUTING.md,
  "Emulator shift test"). Where the asm of a listed object reaches shared data as an address name
  (`D_eu_800E1024`, an element or a field of a shared array), `conker/undefined_syms.eu.txt` defines that
  name from the symbol, as the US C writes it, so that it moves; a name that is exactly a shared symbol goes
  into `symbol_addrs.eu.txt` instead. Delete an object's lines there when it leaves the list.
- EU's data and its accounting are in ACCOUNTING.md, "EU": the figures, what no object owns, and the command
  for each check.
- The land tools gate EU whenever `conker/conker.eu.bin` and `conker/conker.eu.ld` exist (after
  `make VERSION=eu extract` and `make -C conker VERSION=eu extract`). Without the EU ROM, they gate US
  only and print which version they skipped; CI gates every version.
- `cw.py check` builds EU in the workspace too and says `MISMATCH` if only EU changed.

## Matching an object for another version
How to take an object off `conker/unmatched.eu.txt` (CONTRIBUTING.md, "Versions", has the rules for `#if`).
The tree must have EU extracted (section "Versions"). Commands run from the repository root.

1. **Try the line first.** Some listed objects already build EU's bytes. Delete the line in a cw workspace
   and check (step 3). If it matches, land it with no source change.
2. **Compare the object.** Build the shared C for EU and disassemble it next to EU's ROM asm of the object:
   ```
   o=game/Screen/Fade/fade        # the object's yaml name
   mkdir -p conker/build/eu/src/$(dirname $o)
   podman exec -w "$PWD/conker" conker-tc make VERSION=eu build/eu/src/$o.c.o
   dis() { podman exec -w "$PWD/conker" conker-tc mips-linux-gnu-objdump -dr --no-show-raw-insn -j .text "$1" |
           sed -E 's/^ *[0-9a-f]+:\s+//; s/\.L(eu_)?[0-9A-F]+/.L/g'; }
   dis build/eu/src/$o.c.o > /tmp/shared.txt; dis build/eu/asm/eu/$o.s.o > /tmp/rom.txt
   diff /tmp/shared.txt /tmp/rom.txt
   ```
   The object's data is in `conker/asm/eu/data/$o.{data,rodata,bss}.s`; compare its sizes with the US yaml
   entries (the next entry's start or vram).
3. **Change the source and check both versions.** `python3 tools/cw.py new src/$o.c` (if other agents use
   cw too, set `CONKER_WS` to a directory of your own; without a `.tcd.sock` there, the tools use
   `podman exec`). In the workspace, edit the C file and delete the object's line from
   `conker/unmatched.eu.txt`. `cw.py check` runs the EU extract again (the list is a splat input), builds
   US and EU, and on an EU mismatch names the EU functions whose bytes differ, those of your object first.
   `cw.py land NAME -m "EU: match <object>"` lands it with the gate of every version.
4. **Before the pull request**, run the CI checks on a clean build: the US and EU code bins and ROMs,
   `make VERSION=debug` and `VERSION=ects`, `tools/accounting.py`, `tools/accounting.py --version eu --base
   <master's conker/>`, `tools/warncheck.py` for both limits, `tools/devicecheck.py` and
   `tools/listcheck.py <master's conker/> conker`. Log each inner build (`make -C conker` and `make -C conker
   VERSION=eu`) to its own file. US: `warncheck.py us.log tools/warnings_max.txt conker`. EU: `warncheck.py
   eu.log tools/warnings_max.eu.txt --us-log us.log`, which counts only the warnings that US does not have.

Reading the differences:
- **Labels are not differences.** EU asm names an address `D_eu_<addr>` where the US object has `sym + n`
  (`D_eu_800CCA0C` is `movement_obj[0].mv`), so `lw v1,0(v1)` with `R:D_eu_...` equals `lw v1,796(v1)` with
  `R:movement_obj`. Look the address up in `conker/build/eu/conker.eu.map`. Branch offsets after an inserted
  instruction move too.
- **Seen in EU so far:** PAL timing (frame counts 5/6 of US: 60 to 50, 15 to 12, 180 to 150, 300 to 250; samples
  per frame 367 to 441; seconds times 50, not 60); a zone id that moved; an asset id that moved (2 higher
  from `ASSET_08B2` on: write it with its `ASSET_` name, section "Asset ids"); an array that grew (two more
  textures: `gTexUseCounts[ASSET_COUNT]` is 7764 in EU); a struct field of another type (`StreamVoice.em_first` is a byte); extra
  conditions; another anti-tamper sum; a float constant that went to `.rodata` (275.0f needs lui/ori).

Pitfalls:
- A file that tests `VERSION` includes `version.h` itself. Without it `VERSION == VERSION_EU` is `0 == 0`,
  true in every version (warncheck fails it).
- `conker/symbol_addrs.eu.txt` is `tools/vermap.py`'s map, and a few addresses are wrong where a layout
  differs (`func_151B5E8C` was 8 bytes early; the texture `.bss` after `gTexUseCounts`). Correct them in the
  same change: the asm of the other listed objects then uses the names.
- New lines in a `-O2 -g3` function move its line numbers: check US as well (cw does).
- An EU addition can change IDO's register choice in code that did not change, mostly where the US form
  rests on a matching device (`actor_updateFollower`). Add a device only as CONTRIBUTING.md, "Versions",
  "Residue devices" allows; otherwise leave the object listed and write down the residue.
- EU-only `.rodata` can be an unnamed `rodata` entry of `conker/conker.eu.yaml`; the object owns it when
  the entry becomes the object's `.rodata` entry.
- `.s` files are not preprocessed. Where a hand-written number is a link-time value, use the symbol
  (`init_data_BSS_SIZE` in `entrypoint.s`) and guard a lui/ori pair with a link `ASSERT`.
- `make VERSION=eu build/eu/src/<obj>.c.o` needs its directory first; splat never deletes old files in
  `conker/asm/eu/`.

Permuter results (any matching work, not only versions):
- decomp-permuter is not part of the repository. `.gitignore` lists `tools/decomp-permuter/`, so clone it
  there or use a local copy. Run it only on a function whose structure already matches, with only
  register or order residue left.
- **Clean up every improvement.** Permuter output is rarely natural C. Start from its best result and work
  back toward natural C. Keep the change that moved the codegen (a statement order, a temp that stands for
  real logic, a type), drop the noise, and check after each step. If the cleaned form still matches and
  reads as natural C, land it (CONTRIBUTING.md, "Code that exists only to match"). Otherwise land
  nothing and leave the C as it was.
- **Save every improvement**, matched or not, outside the repository, because permuter output is the
  kind of code that the tree removes. Use `$CONKER_WS/permuter-results/<object>/<function>/`: the best
  output, its score against the starting score, and the cleanup attempts with their results. A later pass
  starts from there, not from a new run. Never commit permuter output or the results folder. Name the
  folder in the pull request. Where a device stays, its
  `matching:` comment can say what the permuter found, for example "permuter 340 -> 40 with a reordered
  temp, not natural, see permuter-results/<object>/<function>".

## Asset ids (tools/assetids.py)
`conker/include/assetids.h` names every file of the texture pool in ROM order: `enum AssetId`
(`ASSET_<US number>`, `ASSET_COUNT`) and, for the ids that code loads as a symbol address, `extern u8
AssetSym_<US number>[]` (CONTRIBUTING.md, "Versions"; names: tools/RENAMING.md, "Asset ids").
`tools/assetids.py` (stdlib Python, no ROM) writes it and `conker/assetsyms.<v>.txt`, the symbols'
values in each version with a code split (a linker script that `conker/Makefile` passes with `-T`):
```
python3 tools/assetids.py           # write the header and conker/assetsyms.<v>.txt
python3 tools/assetids.py --check   # fail if a committed file is not what the inputs give
```
Its inputs are `config/compressed.<v>.yaml` and `config/assetids.txt` (its header has the line forms):
- `empty`: the pool's empty slots (0x6E7, 0x6E8: size 0 in `gTextureRomSizes`), which the yaml lists have
  no line for.
- `insert`, `drop`, `changed`: each other version with a code split, relative to the US list. The script
  checks that the aligned files have the same sizes in both yaml lists. EU has one insert: two files
  before US file 0x8B2. A file that only some versions have goes under an `#if` on the ordered
  `VERSION`. Debug and ECTS have no lines yet (their code has no split), so the header stops their
  builds with `#error`: their pools differ from the US one (7808 and 8427 files in their yaml lists,
  7760 in US). Add their lines when their code is split, as the script's docstring says, and check the
  values against that version's `gTextureRomSizes` and code.
- `symbol`: the ids in symbol form. Add one when code loads it with `lui`/`addiu`; `--check` fails on one
  that the code of `conker/src` does not use (a mention in a comment or a string is not a use).
- `name`: descriptive names (none yet).

Run the script after a change to its inputs and commit its outputs with them. The gate's US job runs the
base branch's script with `--check` on the change. A change to the script itself usually changes its
outputs, so the base branch's script fails on them. In that case, if the change modifies
`tools/assetids.py` (its copy differs from the one at the merge base of the pull request, not from
the base branch's newest commit), the gate runs the change's own script with `--check` in the sandboxed toolchain
container (no network, no secrets), and passes if that succeeds. It then prints a notice, also in the
job summary, that the generator changed, so the reviewer reads the script's diff. Keep a change to the generator in a pull
request with its regenerated outputs and nothing that depends on them.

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
