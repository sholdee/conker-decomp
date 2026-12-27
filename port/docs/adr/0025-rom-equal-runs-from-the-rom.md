---
status: accepted (2026-12-20, amended 2026-12-21)
---
# Release programs load their ROM-equal runs from the player's ROM

The game's C files define tables with their values. So a compiled game program holds runs of bytes that equal the
ROM. The copy search of `package/romequal.py` found 387 runs of 31 bytes or more in the 64-bit Linux `conker` (59,249
bytes), and 396 runs in the Windows `conker.exe` (59,542 bytes). A release must not ship them.

## Decision

- The CMake option `PORT_ROM_TABLES` (off by default) builds a game program with a loader and an empty map
  (`src/data/romtables.c`, `include/port/romtables.h`). It is for the 64-bit programs of Linux and Windows only.
- After the link, by run. `package/romtables.py` runs the copy search on the linked program, at
  a window of 16 bytes: it finds each run of 31 bytes or more that holds an indexed window (the limit is below). The
  search keeps the windows of names and paths, and it looks at every offset, so it finds a run that starts inside
  another run (`romequal.ProgramIndex`). The scan of the repository check goes on at the end of each match, so it can
  miss such a run. For each run it writes the address, the length, the
  source, the byte order (1, 2 or 4) and an FNV-1a hash into the map. Then it sets the run to zero. The source is the
  ROM file, or one packed stream of the game segment (game_data or one page of the game code). For a stream the map
  holds its ROM place, its length, its unpacked length and a hash of its packed bytes. The map holds no game bytes.
- At start-up, before anything else of the program, the loader checks that the map is at its link address (the tool
  writes that address into the map), and stops if it is not. On Windows the new `main` first maps the fixed address
  ranges, so that the loader's memory cannot take them. Then the loader opens the ROM file and checks it as
  `port_romLoad` does. It reads only the parts that the map names. It checks the hash of each packed stream before it
  unpacks it, and the hash of each run before it writes it. A wrong ROM stops the program with a message. Read-only
  pages are made writable for the copy and read-only again. Then the loader frees its memory and returns.
- The loader stops through its own short path (`src/data/romtables_fail.c`): the message on stderr, a message box on
  Windows when the program has no stderr, then exit status 2. It never calls `port_fatal`, whose path reads strings
  and calls port functions while some runs can still be zero. On Windows, `host_mapFixed` stops through it too in a
  program with the option.
- The option compiles the `main` of `main.c` as `port_romTablesMain`, and `romtables_main.c` holds the program's
  `main`, which loads the runs first. So `main.c` does not change, and with the option off no object and no program
  changes.
- The allow list is the five tables of the port's inflate (`kMask`, `kLenBase`, `kLenExtra`, `kDistBase`, `kDistExtra`).
  They are the constants of the DEFLATE format, and the loader needs them before it has written anything. Each counts at
  its size in `inflate.c`, with up to 15 zero bytes on each side. The tool keeps only the zero bytes that no other
  symbol holds. The search also accepts a zero byte of another symbol there (only zero bytes, and only beside these five
  tables): in the Windows program, the ROM has a zero byte before its copy of `kLenBase`, and so has the last byte of
  `kBankDepth`. A PE map gives a symbol up to the next one, so the tool cuts it to its size. A new entry of the list
  needs a review.
- `romtables.py --search` is the release search. It fails on any run of 31 bytes or more outside the allow list that
  the search finds.
- Limit of the search: a run is found only if it holds a whole window that a source indexes. That
  is a window at a multiple of 16 in that source, with 4 or more different byte values (`gamedatacheck.Index` leaves
  out the others). So a run whose windows at such places all have fewer than 4 values is not found, at any length,
  even with up to 15 other bytes at each end. Zero fill and tables of small flags are such runs. They stay in a
  release program.
- The string pass: after the runs, the tool also takes each string of 8 printable bytes
  or more, with at least 4 different byte values and a zero byte after it in the program, whose text the ROM file,
  game_data or a code page holds. The tool takes no run shorter than 31 bytes from the copy search, so a shorter
  string needs this pass. Only the text becomes zero. The loader makes it again like a run of byte order 1. Up
  to 3 printable bytes before the text can belong to the datum before it (the high byte of a float): the string is the
  longest end of the match that a source holds (`STRAY = 3`). If a run took the start of a string,
  the part that the run leaves is looked up in the same way. `--search` runs the string pass too: it fails on a string
  that the pass would take, and lists the strings that stay under L1.
- The refusal rule. Code that runs before the loader returns reads the bytes as they are in the file.
  `package/romrefs.py` (the reference scan) finds that code with GNU `objdump`. Its roots are the entry point,
  `DT_INIT`, `DT_PREINIT_ARRAY` and `DT_INIT_ARRAY` from the dynamic tags, the PE TLS callbacks, the `__xi`, `__xc`,
  `__xd` and `__xl` tables (their ends from the map and from the `.refptr` slots) and the C++ constructors of
  `__CTOR_LIST__` (which the mingw `__main` runs), the C++ destructors of `__DTOR_LIST__` (which `__do_global_dtors`
  runs, from `__do_global_dtors.p`), the functions that the program exports, `main` of `romtables_main.c` (without its
  call of `port_romTablesMain`), the loader and its stop. It follows direct calls and jumps, calls through a pointer
  slot, code addresses that the code takes, and the code before a label that is not a function (ELF `STT_FUNC`, PE COFF
  type 0x20) into that label. `xchg %ax,%ax` is padding. If code of the closure runs on into the next function (it has
  only padding, or its last instruction is not a jump, a return or a call of a function on the list
  `romrefs.NO_RETURN`), the tool stops. The bytes that the code names (the symbol, else 64 bytes and the rest of a
  string), loads (the width of the register), or reaches through a pointer are protected. A pointer is 8 bytes at any
  offset: in a slot, in a load of 8 bytes, or in the extent of an address that the code names. A PE symbol ends at the
  next symbol or at the end of its input section in the map. The 64 bytes from a PE address without a symbol end at its
  input section too. The tool leaves the protected bytes of a run or a string as they are (rule L1), and lists them. The
  tool has no rule by object file, because a GNU ld map gives a merged constant or string section to its first object,
  so the object of a byte is not known. The tool stops on an indirect call of that code that the scan cannot follow,
  unless `romrefs.REVIEWED` lists the function with that count and a reason (S5). A call of a dispatcher (a function
  that jumps to the address in a register, such as `__guard_dispatch_icall_dummy`) counts at its caller. `REVIEWED` has
  one list for each format (ELF, PE). A count does not show where a reviewed call goes, so the tool stops when other
  code can choose its target: any code or data word that names `___w64_mingwthr_add_key_dtor`, a caller of the `signal`
  thunk other than `_gnu_exception_handler`, or a user of `__imp_signal` other than the thunk, and a name of
  `__mingw_oldexcpt_handler` (also in `.bss`) other than in `_gnu_exception_handler`, of its `.refptr` slot other than
  in `__tmainCRTStartup`, or a word other than that slot that holds its address. If `_gnu_exception_handler` or
  `__mingw_TLScallback` runs before the loader and the program does not name what these rules check, the tool stops. On
  ELF it stops on an `R_X86_64_IRELATIVE` relocation. The tool also stops if the code does not name an address inside
  each table of the inflate, and inside `port_dataStubCount` on Windows (a canary for a scan that misses code). A read
  that only overlaps a table does not count.
- The variable pass (`package/romvars.py`) runs after the runs and the strings. The copy search
  cannot find a table of structs whose fields have several sizes: the program holds each field in its own byte order,
  so no 16-byte window equals a source at one width. A named data variable of a game object (`conker/src`) of a
  release program is set to zero, and the loader makes it again at start, when all of these hold: it has 31 bytes or
  more; at least 8 of its bytes differ from its most common byte; there is one place in the ROM file, or in a packed
  stream of the game segment, where each naturally aligned 1-, 2- or 4-byte element equals the source in its own byte
  order; and no refusal rule applies (the section, L1, the places of the system loader, a trimmed pointer half, a
  `.refptr` slot, the map; S5 and the canary stop the tool). A refused variable stays whole. The pass takes only the
  bytes that no run or string holds, so their entries do not change. Each piece of one byte order is one entry of the
  map. The map already holds a byte order for each entry, so the loader and the map do not change.
  - The rounds on the release image: with every entry set to zero, a zero byte can end a new string, and the bytes
    beside a zeroed entry can equal a source that holds zero bytes there. The run search and the string pass run again
    on the image with all entries set to zero, until neither finds an entry. The entries before do not change.
  - The release search (`--search`, which needs `--game-elf` and `--game-map` too) makes the program again from its
    map, each entry from its source, and runs the variable pass on it with the entries as earlier entries. A variable
    that it would still take fails the search.
  - A place: the 4-byte groups of the source (from its offset 0, as the loader reads it) cut the variable into units.
    A unit equals the source as it is, with each 2-byte group reversed, or with each 4-byte group reversed; a group
    that equals in no way is cut into its two halves, each as it is or reversed. A 2- or 4-byte order counts only if
    the place and the variable's address are equal modulo 2 or 4, so that each element sits on the variable's own
    grid (naturally aligned). The pieces are cut greedily, each of one width as long as it can be. With more than one
    place the pass takes the one whose cut has the fewest entries, then the ROM file, game_data and the code pages in
    that order, then the lowest offset.
  - The search misses no place: for each of the 8 phases of a place (its offset modulo 8), 8 bytes of the variable lie
    at a source offset that is a multiple of 8, and the source holds each of their two 4-byte groups in one of 5
    orders. The pass indexes the 25 forms of one such window for each phase and scans each source once. If each
    window of a phase holds only one byte value, the anchor is two such windows side by side with different values (16
    bytes, the same in every byte order), found with a plain search of each source. If all of them hold the same
    value v, the anchor is a whole 4-byte group at an end of the variable, outside those windows, in its 5 orders,
    with the v window beside it (12 bytes). Then at most 14 bytes, at the two ends, differ from v, so a variable with
    8 or more such bytes has a group like that with a byte that is not v. A phase without an anchor is not searched,
    and the report says so.
  - Which object a variable comes from: the GNU ld map of the Linux `conker`, with the STT_FILE name of a local symbol
    in a merged constant section. A global in a merged constant section has no certain object, because the
    map gives the section to its first object. `conker-play` takes the objects from `conker` by name (it has no map). A
    Windows program takes its symbols and objects from its lld map and each size from the Linux symbol of that object
    and name (Windows has no symbol sizes). A symbol whose object or size is not certain is left out.
  - The tool stops if the Linux `conker` and its map do not fit together. It stops when a symbol that the map lists
    for a game object is not in the ELF at that address and inside its input section. It stops when the ELF has no
    local data symbols of game objects (stripped, for example with `objcopy --discard-all`). It also stops when more
    than 16 data symbols of a program, and more than 5% of them, have no certain object or size. Measured on
    2026-12-21: 104 of 3,714 in the Linux `conker-play` (its own RT64 objects), and 3 or fewer in the other
    programs. Version 1.1.0 has 223 of 3,901 there, 215 of them locals of files that only `port/src` has. Such a
    local is certain (its STT_FILE name is no name of `conker/src`), so it does not count since 2026-12-25: 8 of 3,901.
- The loader and the new `main` call only the C library, the inflate, the loader's stop and, on Windows,
  `host_mapFixed`: not `port_log`, `host_getenv` or `host_exit`. On Windows `host_getenv` can call `port_fatal`, and
  through it the whole stop path of the port would become code before the loader.
- The release build machine has the ROM and the extract. Each release program needs the Linux `conker` of the same
  commit and its GNU ld map, also on Windows: the variable pass reads the game's variables from them.
  `package/release/build.sh` gives the strict `conker` of its own build. `package/windows.py` builds the Linux
  `conker` in the same run and records the commit and the SHA-256 of it, its map, the built programs, their lld maps
  and then the release programs in a stamp. The tool and the search take it only if the stamp names the package's
  commit and the files are unchanged, and `--check` takes a game program only if it is the stamped release program.
- The packages ship only release programs. `package/romrelease.py` runs the tool on a program that the build wrote with
  the option, loads the result as the loader does (without writing), runs the release search on it, and writes the
  release program only if all pass. It needs the whole extract of the US ROM, which it compares file by file, because
  the tool and the search read one index. `package/windows.py` builds `conker.exe` and `conker-play.exe` with the option
  in trees of their own and uses it; `package/release/build.sh` builds the Linux game trees with the option and uses it.
  The Windows package check reads the map of each shipped game program and refuses a built or a check program. Every
  other shipped file gets the search of `romequal.py` with overlaps and the allow list `known-tables.tsv`, which no
  longer names a run of the game programs.

## Consequences

- A release program is a different program from the program that the replays test. Before any release, a full
  release check runs: all 14 strict segments on Linux and on Windows, and RT64 w3, b1 and brt.
- The tool stops instead of guessing. It takes runs only from `.rodata`, `.rdata`, `.data` and the port's own data
  sections. It stops on a run in a page that can execute, in a section that the system reads before `main` (such as
  `.data.rel.ro`, which is read-only after the dynamic loader has run, or `.got`), outside the loaded sections, or over
  the map. It stops if a packed stream does not unpack to the extracted file, or if the program has no symbol for an
  allowed table.
- The tool also stops on a run over a place that the system loader or the C runtime reads or writes before `main`.
  On ELF these are the targets of the dynamic relocations. On PE these are the data directories (import, IAT, delay
  import, TLS, load configuration, exception, base relocation, resource, debug and the others), and what the import,
  delay import, TLS, debug and load configuration directories point to: lookup tables, names, the TLS template,
  index and callbacks, the debug data, the security cookie and the control flow guard pointers. It stops on an ELF
  program that is not `ET_EXEC` and on a PE program with `DYNAMIC_BASE`. On PE it also stops if the list of mingw
  pseudo-relocations is not empty or the map does not name it (the C runtime writes their targets before `main`;
  the list is empty in `conker.exe`), and on a delay import descriptor whose Attributes are not 1 (RVAs).
- Windows relocates an 8-byte pointer by all 8 bytes when it loads a program away from its link address. The tool
  stops on a run over the low half of a pointer that has a base relocation. It leaves out the zero high half: in the
  Windows `conker.exe`, 11 runs started there. The loader's address check stops such a program before any write.
- The tool keeps `kOrder` and `port_dataStubCount` (with its `.refptr` slot on Windows) as they are: the program
  reads them before the loader has written anything. It stops if a kept or allowed name has more than one symbol,
  and the search stops if one window has more than 256 places in a source (`ProgramIndex.TRIES`), instead of
  missing a run.
- The search is a heuristic. A new compiler or a changed table can change the runs. So the tool makes the map again
  for each release build, and the release search uses the same code. The release check of the packages (`windows.py`
  and `tables.py` with `release = true`) also searches with overlaps (`romequal.release_index`).
- Code that runs before the loader returns and reads a constant that a run shares would read zero. The reference scan
  finds that code and the tool leaves those bytes (rule L1). The scan reads the program, not its shared libraries:
  the C++ static constructors of `libconker-gpu.so` and `conker-gpu.dll` (RT64) read their own bytes, and they read
  the program's bytes only through the functions that the program exports, which are roots of the scan. Code outside
  the game that reads a run only after the loader is no reason to leave the run.
- The scan is a heuristic too: it needs `objdump`, and a call through a register is a stop until a person reviews it.
  A new compiler or C library can add such a call. Then the tool stops, and the reviewed list needs a new entry with
  its reason.
- Real Windows is not tested yet, only Wine. On Windows the loader runs after the fixed ranges are mapped. On Linux
  it runs before them: it allocates and frees less than 1 MB, and Linux gives such blocks back.
- macOS (the window layout of ADR 0021) is not covered. There the loader would have to write at H plus the address.

## Measurements of the first version

On the branch of this change (Linux 64-bit Clang Release, Windows llvm-mingw Clang Release under Wine):

| | Linux `conker` | Windows `conker.exe` |
| --- | --- | --- |
| runs set to zero | 394, 59,011 bytes, 2 search rounds | 397, 59,223 bytes, 2 search rounds |
| search of the release program | 0 runs outside the allow list; 5 allowed runs, 225 bytes | the same |
| check program: runs that differ | 0 | 0 (Wine) |
| strict replays of the release program, trap on | w3, b1, brt exact; `.orc` files byte-identical to the gated program's | w3 exact (Wine) |
| option off | every object and program of Clang Release (32 and 64 bits) and GCC Release (32 bits), and `conker` of Clang and GCC Debug (32 bits), byte-identical | every object identical; programs differ only in the two link time stamps |

## Measurements after the first review

The search with overlaps and with the windows of names and paths, the refusals of the system loader's places, the
pointer trims, the address check, the loader's own stop and, on Windows, the fixed ranges before the loader:

| | Linux `conker` | Windows `conker.exe` |
| --- | --- | --- |
| runs set to zero | 448, 59,519 bytes, 2 search rounds | 445, 59,657 bytes, 2 search rounds |
| places that the tool refuses | 66 dynamic relocation targets | 7,653 (directories, import tables and names, TLS, debug data, guard pointers, 7,188 low halves of relocated pointers) |
| runs trimmed at a relocated pointer | none | 11 |
| search of the release program | 0 runs outside the allow list; 6 allowed runs, 281 bytes (two of them overlap) | the same |
| check program: runs that differ | 0 | 0 (Wine) |
| a file that is not the ROM, a ROM with a changed run, a map away from its link address | each stops with the message and status 2 | the same (Wine) |
| strict replays of the release program, trap on | w3, b1, brt exact; `.orc` files byte-identical to the gated program's | w3 exact (Wine) |
| option off | every object and program of Clang Release (32 and 64 bits) and GCC Release (32 bits), and `conker` of Clang and GCC Debug (32 bits), byte-identical | every object identical; `conker.exe` differs only in the two link time stamps |

## Measurements with the reference scan and the string pass

The four 64-bit programs with the option (Linux Clang Release; Windows llvm-mingw Clang Release under Wine). The RT64
programs `conker-play` and `conker-play.exe` are built in separate trees with the option on.

| | Linux `conker-play` | Linux `conker` | Windows `conker-play.exe` | Windows `conker.exe` |
| --- | --- | --- | --- | --- |
| entries set to zero | 508, 60,289 bytes | 509, 60,320 bytes | 505, 60,465 bytes | 505, 60,465 bytes |
| of these, strings of the string pass | 60, 799 bytes | 60, 799 bytes | 61, 809 bytes | 61, 809 bytes |
| code before the loader returns | 47 functions from 20 roots | 47 from 20 | 79 from 8 | 79 from 8 |
| reviewed indirect calls | `<.plt>`, `_init`, `register_tm_clones` | the same | `__do_global_dtors`, `__dyn_tls_init`, `__guard_dispatch_icall_dummy`, `__main`, `__mingw_TLScallback`, `__tmainCRTStartup`, `_gnu_exception_handler`, `_pei386_runtime_relocator`, the loader, its stop, its log line | the same |
| bytes left (rule L1) | 10 (a string that the loader compares with the ROM) | 10 (the same) | 11 (the same string, 1 zero byte of a constant of the inflate) | 11 (the same) |
| search of the release program, window 16 | 0 runs outside the allow list; 6 allowed runs, 281 bytes | the same | the same | the same |
| release search, window 32 | 0 runs of 63 bytes or more | the same | the same | the same |
| check program: runs that differ | 0 | 0 | 0 (Wine) | 0 (Wine) |

- An independent count of the strings (8 printable bytes or more before a zero byte, whose text, or its end after up to
  3 bytes, a source holds) finds 72 in each Linux program and 75 in the Windows `conker-play.exe`. In each release
  program only the string that rule L1 leaves stays: 1 on Linux and 1 on Windows. The others are in runs or in entries
  of the string pass.
- With the string pass off, the tool gave the first version's release `conker` of Linux byte for byte (the same SHA-256,
  not measured again later). On the first version's `conker.exe` it left 1 byte more: the last byte of a 16-byte
  constant that the inflate loads, which is zero in the program and in the ROM. All other bytes were the same.
- The overlap runs that were found in the first version (9 in the Linux programs, 7 in the Windows programs) are
  each in the entries and zero in each release program.
- `rt64gate.py short` (w3, b1, brt) of the release `conker-play` against the tested `conker-play`: each passes with all
  STATE records exact, and the software picture hash, the RT64 picture hash, the scores and `grids.bin` are equal in
  every row. Under Wine, a strict w3 replay of the release `conker-play.exe` (GPU stub) gives a `.orc` file that is
  byte-identical to the one of the tested `conker-play.exe`.
- A file that is not the ROM and a ROM with one changed byte in a run each stop the release `conker-play` with the
  message and status 2.

## Measurements with the variable pass

The same four 64-bit programs with the option, built from one tree. "Without the pass" is the tool of this tree with
the variable pass off. Each release program was made by `romtables.py --out` with `--game-elf` and `--game-map` of the
Linux `conker`.

| | Linux `conker-play` | Linux `conker` | Windows `conker-play.exe` | Windows `conker.exe` |
| --- | --- | --- | --- | --- |
| entries without the pass | 508, 60,289 bytes | 509, 60,320 bytes | 505, 60,465 bytes | 505, 60,465 bytes |
| entries of the variable pass | 3,339, 24,360 bytes, 127 variables | the same | 3,338, 24,335 bytes, 127 variables | the same |
| entries of the rounds on the release image | 2 runs, 47 bytes; 0 strings | the same | 2 runs, 48 bytes; 0 strings | the same |
| entries in all, of a capacity of 4,096 | 3,849, 84,696 bytes | 3,850, 84,727 bytes | 3,845, 84,848 bytes | 3,845, 84,848 bytes |
| game variables of 31 bytes or more | 578: 127 taken, 217 held by earlier entries, 11 fewer than 8 bytes differ, 107 refused, 116 no place | 578: 127, 217, 12, 106, 116 | 580: 127, 217, 13, 187, 36 | 580: the same |
| refusals | `.data.rel.ro` (106), L1 (1) | `.data.rel.ro` (105), L1 (1) | low half of a relocated pointer (187) | the same |
| entries before the pass the same | yes | yes | yes | yes |
| search of the release program, window 16 | 0 runs outside the allow list; 6 allowed runs, 281 bytes; 0 strings; 0 variables | the same | the same | the same |
| release search, window 32 | 0 runs of 63 bytes or more | the same | the same | the same |
| check program: runs that differ | 0 | 0 | 0 (Wine) | 0 (Wine) |

- Every byte of a release program outside the entries of the pass, the runs after it and the map is the same as in
  the release program without the pass.
- The map holds a byte order for each entry, so the map format and the loader did not change. 3,845 to 3,850 of the
  4,096 entries are in use (246 to 251 free), so more matching tables can fill the map. Then the tool stops and
  prints the count.
- The variables with no place: display lists whose address words differ, tables whose layout changes at 64 bits
  (pointer fields that hold numbers or NULL), tables of `double` (8-byte elements, which the pass does not cover),
  the compiler's relative jump tables, and two tables with an address word that the port sets to zero and fills at
  start (`gEffectTextures`, 2,484 bytes, and `D_800907C0`, 44 bytes). On Linux, tables of pointers in `.data` add to
  these.
- A strict w3 replay of the Linux release `conker`: 1,730 exact STATEs of 1,730. `rt64gate.py short` (w3, b1, brt) of
  the release `conker-play`: each passes with all STATE records exact. The software picture hash, the RT64 picture hash,
  the scores and `grids.bin` are equal in every row to the runs of the tested `conker-play` of the same sources. Under
  Wine, a strict w3 replay of the release `conker-play.exe` (GPU stub) gives a `.orc` file that is byte-identical to the
  one of the tested `conker-play.exe`.
- A file that is not the ROM and a ROM with one changed byte in a run each stop the release `conker-play` with the
  message and status 2.
