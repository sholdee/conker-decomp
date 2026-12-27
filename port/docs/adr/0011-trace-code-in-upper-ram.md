---
status: accepted (2026-12-04, replaces an earlier version)
---
# The trace code of the reference build is in the upper RAM, and the test ROM is the US build with words patched in place

The reference must have the US memory layout, or it tests another game: the first version of this decision put hooks
into the game's C source, which made the init code 0x460 bytes longer, and the heap then started 0x470 bytes late, which
is not a multiple of the 64-byte alignment class of `heap_alloc`, so the heap's gaps and first-fit choices differed from
the US game's (8149 of 13776 symbols were not at their US address). So the test ROM is now the US build, made with the
sha1 check on, with 139 words changed at the same size: a `jal` at a call site points at a wrapper, the first two words
of a function become `j wrapper; nop` (the wrapper runs the two moved words from a trampoline and jumps back), seven
anti-tamper branches get the outcome of a correct sum, and one word of `gFrontEndStateHandlers` points at the level
warp. The trace code and the wrappers (`port/oracle/oracle.c`, `hooks.c`) are compiled on their own with `-O2` and
linked with the symbols of the US ELF to run at 0x10410000: the boot code's TLB entry 0 maps 0x10400000 to the physical
0x400000 (`pagesetup.s`), so a `jal` of game code reaches the upper RAM and the trace code can `jal` back. `record.sh`
runs a layout check at each build: every symbol, section and program header of the test build equals the US build's, the
only changed words are the planned ones, and the test ROM differs from the US ROM only in those words, the compressed
game segment and the header's checksum. The other choices were to keep the source hooks and set a heap start equal to US
modulo 64, which still moves every symbol after the init code, and to make room by shrinking other code, which changes
the game. The costs: the reference runs only in an emulator, and it depends on three features of the pinned mupen64plus
2.6.0 core. The core does not model the instruction cache, so the code needs no cache flush. The front end writes the
trace code into the RDRAM through `DebugMemGetPointer` at the core's message "Starting R4300 emulator", after the
power-on clears the RDRAM and before the first instruction, because init code calls the wrappers before the first VI
(the boot cheat codes of the first version came too late for that); a core that sends that message at another point
needs the replay test again. And a patch that the plan does not find at its US value fails the build, so a change of the
decompilation that moves a hooked call needs a change of `hooks.tsv`. The trace code is not covered by the ROM's CRC32
(the recording header has its own CRC32).
