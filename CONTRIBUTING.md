# Contributing

This project rebuilds the US ROM of *Conker's Bad Fur Day* byte for byte from C and a small amount of
hand-written assembly, each piece with a proof or, for a few, search evidence. It also rebuilds the EU,
debug and ECTS ROMs byte for byte (see "Versions"). Every change must keep that true. This file gives
the rules and the checks. The longer runbooks are in [AGENTS.md](AGENTS.md) and `tools/*.md`.

## What never goes into the repository

- **No ROM and no part of a ROM.** The build extracts everything it needs from your own copy.
- **No assets.** Assets are textures, palettes, models, animations, audio, microcode and other large
  binary data. They stay data that the build extracts from the ROM.
- **No game text.** Game text is the text content of the game: dialogue, menus, subtitles, credits,
  and the tables of task, level, character and item names. Do not copy it into the repository as C
  strings or initializers, in comments, or in commit messages. A table that holds game text stays
  extracted data, and the C code refers to it through an `extern`.
  Identifiers are not game text. A symbol can name the character, model, level or item that the code
  handles, for example `MODEL_TEDIZ`. That is how a reader recognises the code.
  The code's own strings are code data and go into C. Examples are `printf` formats, source file paths
  and the names of debug tunables.
- **No secrets.** Never commit a token, a key or a private URL.

## The checks

Each pull request runs the matching gate in CI. The gate builds the ROM from scratch and then runs
these checks, in one job for each version. All of them must pass. The `Matching gate result` job
succeeds only when every version's job succeeds; it is the check that a pull request needs to merge.

| Check | What it requires |
|---|---|
| ROM sha1s | `conker/build/conker.us.bin` and `build/conker.us.z64` are byte-identical to the original |
| `tools/accounting.tsv` | The committed manifest agrees with the build: the same ranges are C, hand-written asm or padding (`tools/manifest_cmp.py`). If your change moves or renames functions, run `python3 tools/accounting.py` and commit the new manifest |
| `tools/accounting.py` | Each function is matched C, or hand-written assembly with a recorded proof |
| `tools/linkcheck.py` | The code and data can move. There is no pinned address, no pointer written as a number in data, no address built from numbers in code, and no jump without a relocation. An address name (`func_XXXXXXXX`, `D_XXXXXXXX`) is at its own address. Reviewed exceptions are listed in `tools/linkcheck_allow.tsv` |
| `tools/warncheck.py` | The number of IDO warnings is not above the limit in `tools/warnings_max.txt`. If you remove warnings, lower the limit in the same change. A file that tests `VERSION` includes `version.h` |
| `tools/devicecheck.py` | No class of matching device has more sites than its limit in `tools/devices_max.txt`, and a count that went down has its new limit in your change. Reviewed sites that are not devices are listed in `tools/devicecheck_allow.tsv` (see "Matching devices") |
| `tools/assetids.py --check` | `conker/include/assetids.h` and `conker/assetsyms.<v>.txt` are what the script writes from `config/`, and every id in symbol form is used in `conker/src` (AGENTS.md, "Asset ids") |
| `tools/accounting_doc.py --check` | The generated parts of ACCOUNTING.md (section "Debug": the tables of unnamed data slices and their totals) are what the script writes from `conker/conker.debug.yaml` and `tools/debug_slices.tsv`. Run `python3 tools/accounting_doc.py` and commit the result; never edit those numbers by hand |
| `tools/listcheck.py` | No shared object or function of another version goes back to that ROM's asm, no `conker/unmatched.<v>.txt` gains a line, and a function of the debug list has no debug-only code in its C body (see "Versions") |
| Other versions | One job for each other version: the EU, debug and ECTS code bins and ROMs (shared source plus the ROM asm of `conker/unmatched.<v>.txt`), `tools/accounting.py --version <v>` (that ROM's asm only for what the list names), and the IDO warnings that the version's build has and the US build does not, against `tools/warnings_max.<v>.txt`; `tools/linkcheck.py --version <v>` for EU and debug (ECTS is not fully linked yet) |

CI builds and checks what would land: the merge of your pull request into the newest commit of its base
branch, not your branch's head. A pull request that conflicts with its base branch fails at once: merge the
base branch into it and resolve the conflicts. A rerun of the checks uses the base commit of the run that it
repeats. To check against a newer base branch, push to the branch, or close and reopen the pull request.

CI uses the check scripts of the base branch, not the copies in your change. If you change a check,
the new version applies only after it is merged. There is one exception. If your change modifies
`tools/assetids.py` (the merge's copy differs from the base branch's) and the base branch's copy
rejects the outputs, CI runs your copy in the sandboxed
container. The check passes if your copy accepts the outputs that you committed. CI then prints a
notice in the job summary, so the reviewer reads the generator's diff.

Run the same build locally before you open a pull request. [README.md](README.md) has the commands.
The IDO warning count is correct only after a clean build of the objects.

## Emulator shift test (optional)

The checks above do not boot the game. The shift test moves the code and boots the game in an
emulator. It needs your ROM (`baserom.us.z64`) and Podman or Docker:

```sh
tools/shifttest/shift_test.sh
```

The script copies the tracked files of your working tree to `build/shifttest/tree`. Untracked files
are not copied, so `git add` a new file first. It builds three ROMs with `NON_MATCHING=1`:
- the base ROM, which must still match the original,
- one ROM with 16 bytes of code (two empty functions) added to the first C file of the init segment,
- one ROM with the same change in the game segment.

It boots each ROM in mupen64plus in emulator modes 0 (interpreter) and 2 (dynamic recompiler), and
saves a screenshot at frames 600, 1200 and 2400. Each run must give 3 screenshots. The script prints
a table and writes `build/shifttest/summary.txt` and `build/shifttest/montage.png`. If a check
fails, it exits with 1. `--help` gives the options. For example, `shift_test.sh base debugger`
tests the debugger segment.

To test EU, add `--version eu`. It needs `baserom.eu.z64`, and its output goes to `build/shifttest-eu/`.
The padded files are the first C files that EU builds from `conker/src` (not an object of
`conker/unmatched.eu.txt`), and the level ROMs switch off EU's own sums (below). The base ROM must match
the EU ROM.

To test the debug ROM, add `--version debug`. It needs `baserom.debug.z64`, and its output goes to
`build/shifttest-debug/`. The padded files are the first C files of `conker/src` that `conker/unmatched.debug.txt`
does not name in any line. The debug ROM has no anti-tamper checks (below). Its front end's data is the ROM's,
so the warp changes the menu table in the ROM's data file, and the multiplayer warp is not there.

If the images do not exist, the script builds them: the toolchain image (`conker`, as in README.md)
and the emulator image (`tools/shifttest/Containerfile`). The output contains game data, so never
commit it.

These runs reach only the attract mode. Much of the game runs only in a level. To test a level too,
add `--levels`:

```sh
tools/shifttest/shift_test.sh --levels              # levels 4 and 28
tools/shifttest/shift_test.sh --levels "L0 L19"     # other levels (enum LevelId in game.h)
```

For the level runs, the script builds a second ROM of each variant, and of base too, from the same
copy with two more changes. `tools/dyntrace/levelpatch.py` makes them, the same as for dyntrace:
- A level warp. On the first menu frame, the game starts in the level that the emulator front end
  (`tools/dyntrace/m64run.py`) wrote into memory.
- The seven anti-tamper checks are switched off (see "Anti-tamper checks" below). Six of them sum a
  range of code, and the sum changes when what that code calls or reads moves, so every level crashes.
  The checks are off only to test the rest of the moved code.

These ROMs do not match the original. The base ROM of the attract runs is still the matching build.
Each level run saves screenshots at frames 1200, 1800 and 2400 (the level starts at about frame
1000). A level run passes if all three of these are true:
- it has all its screenshots,
- at the end, the game is in the requested level,
- the game did not stop. If a run renders no frame for 30 seconds, for example after a crash, the
  table marks it `STALLED`.

The base row shows whether the warp itself works. Thus a failure of a moved variant is not mistaken
for a warp problem. The table has a second part for the level runs, and the screenshots are in
`build/shifttest/montage-levels.png`.

Without `--levels`, the script takes about 6 minutes on a fast host. Most of it is the 6 attract
runs, about 1 minute 45 seconds each, two at a time. The default levels add about 1.5 minutes. The
level runs are short (10 to 20 seconds each), because the emulator runs them at full speed.

## Anti-tamper checks

The game has seven anti-tamper checks. Six of them combine the words of a range of code, and one reads a
word of the ROM. Each one compares the result with a fixed constant. If the result is wrong, the check
quietly breaks something, and the game crashes or misbehaves later. The matching ROM passes all of them.

| Function | File (under `conker/src/game/`) | What a failed check breaks |
|---|---|---|
| `save_checkCodeTamper` | `Save/FrontEnd/frontend.c` | `osSpTaskLoad`: its first instruction becomes 0 |
| `effect_spawnAttachedBursts` | `Effects/AttachedBurst/attachedburst.c` | object list 35: it is emptied |
| `effect_spawnHitSplash` | `Effects/ContactEffects/contacteffects.c` | memory near `gPageSlots`, the TLB slot table: one random word |
| `effect_spawnImpactRing` | `Effects/ImpactRing/impactring.c` | the bone-matrix pool: `gBonePoolSize` becomes 0 |
| `particle_spawnMoveHitBurst` | `Particle/MoveHitBurst/movehitburst.c` | player 1's controller: `gPlayerChannels[0]` becomes 0xFF |
| `particle_spawnSoundPulse` | `Particle/SoundPulse/soundpulse.c` | the save slot: `gCurrentSaveSlot` becomes -1 |
| `particle_spawnLavaBallBurst` | `Particle/SprayObjects/sprayobjects.c` | `heap_free`: it becomes an empty function (this check reads ROM offset 0x340) |

`save_checkCodeTamper` is named for its check. The other six checks are inside effect functions. Each
check has a comment that starts with "Anti-tamper check:" and gives the range, the constant and the
effect (`grep -rn "Anti-tamper check" conker/src`).

A sum changes when anything that its code range calls or reads moves. So in a build with moved code, the
six code checks fail, and a level crashes in its first frames. The attract mode does not run the checks.
A modified build in which code moves must switch off the six code checks. `tools/dyntrace/levelpatch.py`
does this in a copy of the tree, for dyntrace and for the shift test's level runs (`--levels`). It finds
each comparison by its constant (`TAMPER_SUMS`, per version: six EU sums differ and are under
`#if VERSION`, so `--version eu` selects EU's) and changes `if (sum != C)` to `if (0 && sum != C)`. It
also switches off the ROM check in `particle_spawnLavaBallBurst`, although the boot code that it reads
does not move. Do not change these comparisons or constants, or `levelpatch.py` cannot find them.

The October 2000 debug ROM has none of the seven checks: `save_checkCodeTamper` does not exist in it, and the
six effect functions are shorter there by the check (`TAMPER_SUMS` in `levelpatch.py` has the evidence). No
debug code reads a word of code.

Three more checks read a word of the ROM's boot code: in `collision_allocQuadTree`,
`collision_loadMapSettings` and `zone_updateActor`. The boot code does not move, so they pass in any
build made from your ROM.

## C code

- **The original form wins.** Write the code as Rare most likely wrote it. If the evidence shows an
  old style, keep it, for example K&R definitions and unprototyped declarations. A modern form that
  gives the same bytes does not replace it.
- **No tricks.** Do not hide declarations with `#define`, do not use inline assembly, and do not patch
  compiled instructions or data. If C does not match, the function stays assembly until it does.
  The build changes one thing in compiled objects: it removes IDO's alignment padding at some file
  boundaries (`tools/rodata_extern.py`). Some of the project's files are parts of one original file,
  and the original had no padding there.
- **Code that exists only to match.** Some functions match only with a device that the original
  probably did not have: an empty label that nothing jumps to, a temp that shapes IDO's output, a
  local view of a function compiled with another prototype, an unused stack slot. Give each such
  device a `matching:` comment at the site that says what it does. Longer notes, for example what
  was tried, go in that comment too. `grep -rn "matching:" conker/src` lists the marked devices.
  `tools/devicecheck.py` counts the devices and keeps their numbers from growing (see "Matching
  devices"). Natural C that matches in their place is welcome. A block that only scopes real locals
  to the code that uses them is natural C, not a device, and needs no comment. Before you add a dead
  label, try such a block: with `-g3`, the start and end of a block that declares a local stop as1's
  reordering just as a label does.
- **One declaration for each symbol.** A function or global that other files use is declared once,
  in the subsystem header of the file that owns it (`conker/include/conker/<subsystem>.h`). IDO
  rejects a second declaration that does not agree. A local declaration in a C file is allowed only
  when the header route does not match. Examples are a caller compiled with another prototype, or a
  block-scope declaration that shapes IDO's output. Put a `/* matching: */` comment above it that
  says why ([tools/HEADERS.md](tools/HEADERS.md), "Callers that disagree with the definition").
- **Adding an extern can move another file's `.bss`.** IDO orders a file's `.bss` by a counter that
  every declaration before it advances. A file that defines its `.bss` after the headers can change
  when a header gains externs. If you can, define a file's `.bss` before its headers.
- **Data goes with its owner.** A C file defines its own `.data`, `.rodata` and `.bss`, with real
  types and initializers. [tools/PERFILE.md](tools/PERFILE.md) gives the rules and the IDO facts
  about data order.
- **Code and data can move.** You can add code or data in any segment. Some fixed sizes remain, and the
  build stops with a message if a change goes past one of them:
  - The page-fault handler (`pagefault.s`) maps 0x1FC000 bytes of game code. A link `ASSERT` in
    `conker/undefined_syms.us.txt` checks it.
  - The compressed game code and data each have a reserved size in the ROM (`conker/Makefile`).
    When one outgrows its reservation, `tools/pad_to.py` fails.
  - The ROM is 64 MB. When the linked ROM is larger, the build fails.
- **Casts and types.** [tools/CASTS.md](tools/CASTS.md) and [tools/HEADERS.md](tools/HEADERS.md) give
  the rules.

## Matching devices

The C must read like the code that Rare wrote, so the number of matching devices may only go down.
`tools/devicecheck.py` counts them in `conker/src` and `conker/include` and compares each count with
its limit in `tools/devices_max.txt`:

| Class | What it counts |
|---|---|
| `matching_comments` | each `matching:` in a comment |
| `raw_offset` | a byte pointer plus a constant: `(u8 *)p + 0x24`, `*(s16 *)((u8 *)p + 8)` (its outer cast counts as a `cast_view` too) |
| `byte_pun` | a read or write through a cast of `&x`: `*(u8 *)&x`, `((u8 *)&x)[3]`, `*(s32 *)&f` |
| `cast_view` | a cast pointer read at a constant index: `((s16 *)mtx)[12]`, `*((s32 *)p + 2)`, `*(s32 *)p` (index 0) |
| `pad_uncommented` | an unused local named `pad*`, `unused*` or `dummy*` without a `matching:` comment |
| `volatile` | each `volatile` keyword |
| `empty_stmt` | `if (1)`, `if (0)`, `if (x) {}`, an empty `else`, `while (0)`, a bare `;`, an empty `{}` |

The docstring of `tools/devicecheck.py` gives the exact rules, and the hits that are not devices (the
SDK's own code in `conker/src/libultra`, and a few idioms). The check reads every branch of a version
conditional (`#if VERSION ...` with its `#elif` and `#else`): a device in EU-only code counts as much
as a device that all versions share. A device counts once, however many versions compile it. Of other
conditionals the check reads only the first branch, and it never reads the branch of an `#if 0`. The
check reads only the source, so you can run it without a build:

```sh
python3 tools/devicecheck.py                     # counts and limits; fails as CI does
python3 tools/devicecheck.py --list byte_pun     # every site of one class (--list alone: all classes)
```

`tools/devicecheck_allow.tsv` lists reviewed sites of `raw_offset`, `byte_pun` and `cast_view` that are not
devices: the SDK's own code, anti-tamper code, a word read from a byte buffer and others. They are not
counted. Each row names the file, the function and the cast's text, not a line number. The check fails if a
row matches no site, so remove a row in the change that removes its site. `tools/rename.py` and
`tools/mvfile.py` keep the rows up to date. A new row takes the place of a removed row at once only when the
same site moved to another file or was renamed; the docstring of `tools/devicecheck.py` has the rule.

The rules:
- If your change removes devices, lower each limit that went down to the new count, in the same
  change. CI fails if a count is below the base branch's limit and your `tools/devices_max.txt` does
  not give the new count.
- If your change needs a new device, its count goes up, and so does `matching_comments`, because the
  device needs its comment. First open a pull request that only raises those limits and says why.
  When it is merged, your change can pass. CI reads the limits from the base branch, so the higher
  limit must be on the base branch first. CI also fails if your limit file sets a limit below the
  count, or raises a limit in a change that removes devices. Raising the warning limit works in the
  same way.
- An unused pad local always has a `matching:` comment, so `pad_uncommented` stays at 0.
- A new row in `tools/devicecheck_allow.tsv` changes the gate, so it needs the owner's approval. Put it in a
  pull request of its own, with the reason in its row. CI reads the base branch's list, as it does for
  `tools/linkcheck_allow.tsv`, so the row applies only after it merges. Then the count is below the limit,
  and the next change lowers it. A device never gets a row.

## Versions

The tree builds four ROMs from one shared source tree, `conker/src`. US is the main version. EU, the
debug prototype (October 2000) and the ECTS show build (August 2000) have their own split of the code. Build a version with `VERSION=<v>` (AGENTS.md, "Versions", has the commands). Every version
builds byte-identically from the first day:

- **One macro.** The Makefile passes `-DVERSION=VERSION_<V>`. `conker/include/version.h` orders the
  versions by build date: `VERSION_ECTS < VERSION_DEBUG < VERSION_US < VERSION_EU`. Test it as
  `#if VERSION >= VERSION_US` (code that US added), `#if VERSION == VERSION_EU` (code only EU has),
  `#if VERSION == VERSION_DEBUG` (code only debug has) or `#if VERSION <= VERSION_DEBUG` (debug and ECTS).
  A file that tests `VERSION` includes `"version.h"` (warncheck fails otherwise). There is no other
  version or feature macro: debug-only code is a version test too. Its developer identifiers, debug labels
  and debug messages are code data and may be in the source; player-visible game text never is.
- **Look for one form first.** Write `#if` only where no single form gives every version's bytes.
- **Small differences inline.** Put `#if` around the smallest unit that reads well: a statement, a
  block, a field or a constant. Write a whole second body under `#if` only when most of the function
  differs. A layout difference goes in the struct definition, never in the code that uses the struct.
- **Each `#if` is a real difference** between two builds of Rare's source. It needs no `matching:`
  comment, but say what differs when that is not obvious.
- **Residue devices.** Try natural C first, then the permuter. After that, the last residue of an object
  for another version may use a device class that US code already has: an unused pad local, a scope block,
  a same-line form or a statement order. Give each device a `matching:` comment that says what it forces.
  A clear fake (a dummy assignment, a no-op expression, an unused label, `if (0) {}`, `volatile`) needs the
  maintainer's approval. Each wave raises the limits in one pull request that lists its devices. That pull
  request is merged before the changes that use the devices.
- **The not-yet-matched list.** `conker/unmatched.<v>.txt` lists what the shared source does not build for
  that version yet, one line each, sorted between comment lines (`tools/unmatched.py`). An `OBJECT` line
  (a yaml name) takes the whole object, with its `.data`, `.rodata` and `.bss`, from that version's ROM asm;
  the EU list has only these. The debug and ECTS lists also have `OBJECT:FUNCTION` lines: the build compiles a
  copy of the object's C file in which that function is the ROM's asm (a US function that the version does not
  have is left out, a function that only the version has is added), so the other functions of the object are shared C
  from the first day. Data stays by object: an `OBJECT:.data` line takes the object's `.data`, `.rodata`
  and `.bss` from the ROM, because IDO lays out a file's data as a whole. There are no stubs in the C
  files. A listed function's C body holds no debug-only code: no `#else` that only debug reaches and no
  block under a test that is true for debug and not for US (`< VERSION_US`, `<= VERSION_DEBUG`,
  `== VERSION_DEBUG`). No build would compile or check that code. A `#if VERSION >= VERSION_US` (or
  EU-only) guard with no `#else`, which only hides US code or names that debug's headers lack, is fine,
  and so is a version `#if` on the definition's head (but not a second, debug-only definition under it).
  A conditional in such a body tests only `VERSION` and `VERSION_<V>` (no `#ifdef`, no other macro), and
  a US/EU difference there is written `#if VERSION == VERSION_EU <EU> #else <US> #endif`, not
  `#if VERSION == VERSION_US ... #else`, whose `#else` debug would read.
  `tools/listcheck.py` checks this (`--bodies conker`
  runs it alone). To match an object or a function for a version, make its source build both versions' bytes,
  then remove its line. A hand-written file whose code differs in a version has that version's own file,
  `src/<path>_<v>.s`, with its own proof (see "Hand-written assembly").
- **Shared code never goes back to asm.** `tools/listcheck.py` (run from the base branch, like
  `devicecheck.py`) compares each version's yaml and list with the base branch's. It fails if an object
  that the base builds from the shared source is not shared in the change, if a shared object's code
  shrinks, if the version's shared code bytes go down, or if the list gains a line. Removing a line is
  always fine, and so is replacing an `OBJECT` line by lines of that object's functions and data. A
  function line keeps its place under a new name only when the function was really renamed, as
  `tools/rename.py` does it: `symbol_addrs.<v>.txt` has the new name at the old name's address, and the old
  name is gone. A file split or merge (ACCOUNTING.md, "File boundaries") moves code between objects: an
  object may then shrink or go when every byte of its base code range is in the change's shared objects
  (by address, the base's C code stays C and its hand-written code stays hand-written, whatever the
  objects' sizes; only the US yaml's own type change turns one into the other), a listed function (one that the base lists) moves
  with its code, and an `OBJECT:.data` line may be added only for an object that takes some of the code
  that the base took from the ROM's asm, out of an object whose data the base took from the ROM
  (`tools/test_listcheck.py`). The list is read strictly: a line twice, or an object both whole and in part, fails.
  Another version's `symbol_addrs.<v>.txt` has two line forms only, `NAME = 0xADDR;` and `NAME = 0xADDR;
  // type:func` (with comment lines): no other splat attribute (`size:`, `ignore:`), each name once, and no
  version-tagged data name (`D_<v>_<addr>`) as a function. The checks take the function starts and sizes from
  the base branch's copy of that file, so a change cannot move a shared function into a listed one's asm.
  Both checks also work by address, because a name can always move: the code that a change takes from the
  ROM's asm (asm entries, whole objects, and each listed function from its start in the change's file to the
  next start) must lie in the code that the base took from it. A function start outside the code, an
  address for a listed function that has no code in the base, and a new line of `undefined_syms.<v>.txt` that
  names a function fail too. A renamed file counts as the same object only when it is a real move, as
  `tools/mvfile.py` makes it: the US yaml has the new name at the old name's start, and in `conker/src`
  the old file is gone and the new one exists. A `c` entry may turn `hasm` only where the US yaml does
  too. One exception: the bytes of a function that the base lists (`OBJECT:FUNCTION`) may become a hasm entry
  of the version's own file `<path>_<v>` (with its proof; see "Hand-written assembly"), since that code was
  the ROM's asm. Shared C that the base does not list never becomes hasm this way. If that file takes the
  start of a C object, the object's first function starts at the file's end in the change (the debug entry stub
  `entrypoint_debug.s` takes 0x10001000..0x10001050 of bootmain, so `boot_entry` starts at 0x10001050): the
  checks read the base's start of that function at the file's end, when the change's `symbol_addrs.<v>.txt`
  puts it there and the base has no other function start in front of it (`split_moves` in `tools/listcheck.py`). Each code segment keeps its code bytes, and a version's list and yaml cannot be deleted. The
  check reads the yaml line by line, so the segment lists keep the exact entry and key forms they have
  now, each key once; any other line fails it. If an object really has to go back to that ROM's asm, ask the
  maintainer first: the check has no limit file to raise. `tools/accounting.py --version` also fails
  when a listed object's asm holds a function of another object (by the base branch's names), when the
  linked code of a segment does not span the yaml's, when a C copy is not what the base branch's
  `tools/unmatched.py` writes from the C file and the list, or when the asm of a listed function holds
  more than that function.
- **A change to shared source must keep every version matching.** `cw.py land`, `mw.py land`,
  `rename.py` and `mvfile.py` gate every version that your tree has extracted (`make VERSION=eu
  extract`). Without that ROM they gate US only, and CI gates the rest. If a cleanup changes the bytes of
  another version, find the form that keeps both.
- **Warnings.** The EU, debug and ECTS builds have their own warning limits, `tools/warnings_max.eu.txt`,
  `tools/warnings_max.debug.txt` and `tools/warnings_max.ects.txt`. Each counts only the warnings that the
  version's build has and the US build of the same tree does not: the warnings of that version's `#if` code
  and layouts (the C copies of a list keep their files' line numbers). The EU, debug and ECTS jobs of the gate
  build US too and run
  `tools/warncheck.py build-inner.log tools/warnings_max.<v>.txt --us-log build-inner.us.log`. Two warnings are the same when
  their file, line, warning number and message are the same. If a line warns more times in EU than in
  US, the extra warnings count. `warnings_max.txt` already counts the warnings that EU shares with US,
  so a change that makes an object shared does not raise the EU count. The same ratchet rules apply as
  for `warnings_max.txt`.
- **Names.** A shared symbol keeps its US name in every version ([tools/RENAMING.md](tools/RENAMING.md)).
  An address name must be true in the version that uses it.
- **Asset ids.** Write a texture asset id with its name from `include/assetids.h`, never as a number,
  and an array with one entry per id as `[ASSET_COUNT]`. The enum lists every file of the texture pool
  in ROM order, and a file that only some versions have is under `#if` there, so the name gives each
  version's value by itself: `ASSET_0909` is 0x909 in US and 0x90B in EU, which has two files of its own
  before it. Where the code loads an id as a symbol address (a `lui`/`addiu` pair with relocations, which
  a constant does not give), use its symbol form `AssetSym_<n>` (`(s32)AssetSym_0A48`): its value comes
  from the generated linker script `conker/assetsyms.<v>.txt`, so it needs no `#if` either. Both are
  generated (`tools/assetids.py`; AGENTS.md, "Asset ids"; names: tools/RENAMING.md, "Asset ids").
- **Message ids.** Write an object message id (the `eventType` that the senders pass and the message
  handlers compare) with its name from `enum MessageId` in `include/effects.h`, never as a number. Debug has
  no `MSG_0E` and has `MSG_50` before `MSG_4E`, so most ids differ between US and debug; the enum's order
  gives each version's value (names: tools/RENAMING.md, "Message ids").

## Hand-written assembly

A function can stay in a `.s` file only with a proof that IDO 5.3 did not produce it, or with the
search evidence that [ACCOUNTING.md](ACCOUNTING.md) describes. A function that has not been matched yet
is not hand-written. ACCOUNTING.md also gives the proof rules. A new hand-written function needs a
proof row in `tools/hasm_proofs.tsv` or a rule that `tools/accounting.py` checks.

A `.s` file that every version builds is one source with one proof. Where another version's hand-written
code differs, that version has a file of its own next to the shared one, `src/<path>_<v>.s` (yaml name
`<path>_<v>`, only in `conker/conker.<v>.yaml`; the US build does not assemble it). Its functions need their
own proofs: a computed rule, or a row `<v>:<function>` in `tools/hasm_proofs.tsv`, which applies only to
that version's files.

If you match a function that is now hand-written assembly, that is a welcome change. Move it to C and
remove its proof.

## Names

[tools/RENAMING.md](tools/RENAMING.md) gives the conventions and the evidence order:

1. original names (from the debug prototype's struct viewer, and from source paths in the US ROM and in the
   prerelease builds),
2. names from the Nintendo SDK,
3. descriptive names that the code supports.

If there is no evidence, the address name stays. Functions are `prefix_camelCase`, for example
`math_mtxIdentity`. Globals are `gCamelCase`. A name can say what the code handles, but it must not
quote game text, such as a line of dialogue or a menu string.

Use `tools/rename.py` to rename symbols. It changes every reference and rebuilds. Then it compares the
ROM, and it commits only a matching result. Use `tools/mvfile.py` to move files in the same way.

## Pull requests

- Keep a pull request to one subject: a set of matches, a set of names, or one tool change.
- Say in the description what changed and how you checked it.
- Commits must not include build output (`assets/`, `rzip/`, `build/`, `conker/asm/`,
  `conker/build/`).
- Generated files that change with almost every change are not part of a pull request, so that pull requests
  do not conflict in them. `viewer/src/gen/syms.other.ts` is not committed: the viewer's npm scripts and its CI
  write it (`node scripts/gen.ts --uncommitted`). `viewer/src/gen/map.us.ts` (the US symbol table of the code
  views) is committed, but no pull request changes it: it is refreshed from a clean US build of master, in a pull
  request that changes nothing else, with `node scripts/gen.ts --map-refresh` in `viewer/`. Between refreshes its
  addresses and lines can lag master. The land tools (`cw.py`, `mw.py`, `rename.py`, `mvfile.py`) and
  `npm run gen` leave it as it is.
