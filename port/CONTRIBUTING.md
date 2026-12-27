# Contribute to the native port

This page has the rules for a change of the native port, which is everything under `port/` and the port edits in
`conker/`. The [CONTRIBUTING.md of the repository](../CONTRIBUTING.md) has the rules for the decompilation. Both apply
to a change in `conker/`.

To report a fault, read [Report a fault](README.md#report-a-fault).

## No data of the game

- Do not commit a ROM or a part of one, extracted files, text of the game, pictures, sound, saves or memory dumps.
- Do not commit recordings of the original game. They hold values from the game's memory.
- Write all output into a folder that Git ignores, for example `port/build`.
- `port/tools/gamedatacheck.py` searches `port/` for such data. With `--rom FILE` it also searches for bytes of your
  ROM.
- `port/tests/test_raster_table.c` and `port/tests/test_rect_table.c` have texture layouts: lists of graphics commands
  that load a texture. A new layout must not have more than 4 words in a row from a display list of the game. A longer
  run is game data. Give the layout its own sizes, addresses and masks. `gamedatacheck.py --rom` does not find a run
  that the ROM stores compressed, and it can miss a run of fewer than 63 bytes. So compare the words yourself. Some
  older layouts hold longer runs of the game's words. The comments in the tests say which. Do not add more.

The program reads the assets from the ROM of the player. Do not put them into a program or a package.

## Clean room

- Write the code yourself. Do not copy code from another port, a recompilation of the game or an emulator.
- Do not add code with the GPL or another copyleft licence, and do not link such a library.
- Do not translate the original graphics or sound microcode (the programs of the N64's coprocessor) into code that
  ships. An interpreter of the microcode is a test tool only. One file is an exception: `src/audio/audiomp3.c` was
  written from the disassembled audio microcode ([THIRD_PARTY.md](../THIRD_PARTY.md#material-in-the-repository)).
- RT64 is the one renderer whose source is used and changed, in `port/rt64` for RT64 play. Do not copy its code into
  other parts of the port. THIRD_PARTY.md also lists small changes of libraries (plume, SDL, the AppImage runtime).
- You can read two sources to learn how the N64's graphics hardware works: `parallel-rdp/` of paraLLEl-RDP (MIT) and the
  cxd4 RSP (CC0). Copy no code from them. If you use a rule from them, name the file and the line, and measure the rule
  on the reference emulator.
- If a change needs a new library, name its licence in the pull request. Only permissive licences are possible. Add the
  library to [THIRD_PARTY.md](../THIRD_PARTY.md) and its text to the packages.

The reference emulator and its plugins are tools for the tests. The scripts in `oracle/` download them. They are not
part of the port.

## The behavior of the game

- The default is the behavior of the original, its faults included. A fix is possible only if the fault crashes the
  port, and the comment says so.
- An added feature has a switch in the menu, and it is off by default. Frame interpolation is the exception: it is on by
  default.
- A replay of the original game uses no added feature. N64 mode keeps the picture of the original.
- The game code never reads the settings file. The launcher and the presenter own it
  ([ADR 0022](docs/adr/0022-front-end.md)).

If original code reads or writes memory outside an object, a rule for it possibly exists. Read
[the questions](docs/questions.md) before you write an edit.

## Port edits

First look for a solution in `port/`. If there is none, change the game source with a port edit:

```c
#ifdef NATIVE_PORT /* port: the reason for this edit */
    /* the code of the port */
#else
    /* the original code, unchanged */
#endif
```

- Put a comment that starts with `port:` and gives the reason on the opening line or on the line above it.
- Keep the original code in the `#else` part.
- Do not use `#elif`, `#include`, `#undef` or `#pragma` inside the edit. A `#define` is possible only for a macro that
  the original defines at the same place ([question 45](docs/questions.md#question-45)).
- An edit for the 64-bit build starts with `port: phase 6` and names a question of phase 6.
- The ROM build must give the same ROM as before.

`portedits_max.txt` holds the number of edits. The number can go down in each change. To make it higher, open a pull
request that changes only this file and gives the reason. Add the same amount to the limit and to `pending=`. After it
is merged, open the pull request with the edits, and lower `pending=` by their number.
[The test page](docs/testing.md#checks) has all rules of this check. The other limit files work in the same way.

If a line of the game source is not correct C, look for a form that gives the same ROM. Such a change belongs to the
decompilation and needs no port edit. Put it into a pull request of its own. If a change must touch the decompilation
and the port together, give a commit the line `Decompilation-Change: REASON`, with three different words or more. The
line is a Git trailer, so it counts only in the last paragraph of the commit message. An example is a new name for a
function that the port calls.

## Layout headers

A layout header sets the order of a game file's variables in memory. `gamebuild.tsv` forces it into that file. It only
repeats declarations of the file and adds the attributes `used`, `section` and `aligned`. It has a limit of its own, the
row `layout_headers` of `portedits_max.txt`. [The test page](docs/testing.md#checks) has the exact rule.

## Files and style

- New code of the port is C11 in `src/` and C++ in `front/`, `launcher/` and `rt64/`. It compiles without a warning.
- [Layout](README.md#layout) says which folder a file goes into. The name of a file is unique in `src/`.
- The C version of an assembly routine goes into `src/asm/NAME.c`, where `NAME.s` is the original file. Write a test for
  it in `tools/equiv/specs/NAME.py`. This test runs the original routine and the C version with the same input
  ([hasm-equiv.md](docs/research/hasm-equiv.md)).
- A comment says why the code is as it is. Do not name a person, a chat or a private file.
- Write documents and messages for the player in plain English with short sentences.
- If a decision is hard to change later, write it down as a new file in `docs/adr/`.
- If you use a new term, add it to the [glossary](GLOSSARY.md).

## Tests before a pull request

1. Run the quick checks. They need no ROM:

   ```sh
   port/ci.sh --quick
   ```

2. If you have a ROM and a recording of the attract mode, run
   [the attract check](oracle/README.md#check-headless-us-attract-mode).
3. If you changed `conker/` or `tools/`, build the ROM and compare its checksums
   ([README of the repository](../README.md#building)).
4. If you changed the renderer, play the place that you changed in RT64 play and in N64 mode.
5. In the pull request, show the last lines of each check, and say what you did not test.

Before a change is merged, `port/ci.sh` without `--quick` must pass on the merged tree. The maintainers also replay the
recordings of the whole game if the change can change the game.

## Pull requests

- Give a pull request one subject.
- Write a test that fails without your change, if that is possible.
- Do not change a list of allowed exceptions to make a check pass. Explain the case in the pull request.
- A change of `package/known-tables.tsv` needs the approval of a maintainer. A commit of it has the line
  `Allow-List-Approval: REASON` in the last paragraph of its message, with three different words or more.
- If a tool or an AI model wrote a part of the change, name it in a `Co-Authored-By` line of the commit.
