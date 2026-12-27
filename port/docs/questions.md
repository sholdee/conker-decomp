# The numbered questions

Comments of the port cite some decisions as "question N". During the work, the maintainer of the port got numbered
questions, and each answer became a rule. This page gives the question, the answer and the reason for each number that
the code or another page of these documents cites. A number that is not here has no use there.

Some terms, which the [glossary](../GLOSSARY.md) explains in full:

- A port edit is a change in the game source inside `#ifdef NATIVE_PORT`. A check counts each one.
- A replay runs the port with the recorded input of the original game and compares the game's values.
- The reference is the original game that runs on a reference emulator. A probe is a run of the reference that prints
  one value of the game.
- A STALE record holds bytes that the original game reads although no code wrote them.
- Phase 6 is the work for the 64-bit build. Its comments start with `port: phase 6`.
- A stop by name ends the program with a message that names the place.

Two series of questions use some of the same numbers. If a number has two meanings, the entry gives both. The marker
`phase 6` in a comment tells which one applies.

## Rules for the 64-bit build

[ADR 0021](adr/0021-phase6-64bit-plan.md) has the plan of the 64-bit build. In this build, the game's memory keeps its
32-bit addresses, and a pointer has 8 bytes.

### Question 2

Can the 64-bit build turn a 32-bit number into a pointer without a change of the game source? Yes. `tools/idorewrite.py`
fills the upper half of the pointer with zeros in the compiler's intermediate code. The reason: the compiler copies the
sign bit into the upper half, and addresses from 0x80000000 have that bit set.

### Question 4

Which build has the address sanitizer (a compiler tool that finds wrong memory reads)? The 32-bit Clang Debug build. The
64-bit Clang Debug build has only the sanitizer for undefined behavior. The reason: on x86-64, the address sanitizer
needs the addresses that hold the game's memory.

### Question 6

How does the 64-bit build start the 32-bit words that hold an address? A linker cannot write a 32-bit address into them.
So a port edit leaves the start value out, and a small function in the same file writes it. `src/data/fillstatics.c`
calls these functions before any game code runs, in the 32-bit build too.

### Question 7

Can a structure keep the size that it has in the ROM? Yes. A counted port edit changes a pointer field into a 32-bit
number (a four-byte slot). A cast at each use turns it back into a pointer. The reason: files from the ROM have 4 bytes
for each address, and one set of structures is enough for both builds.

### Question 9

What happens to the `long` type in the SDK header `gbi.h` and in the C library? A port edit changes these lines in
place. The reason: `long` has 64 bits on a 64-bit Linux, and these words have 32 bits on the N64. A second copy of the
header is not needed.

### Question 10

Do the size checks of `structsizes.c` stay in the port? No. One port edit leaves them out, because the sizes differ in a
64-bit build. The ROM build keeps them. `tests/test_game_abi.c` holds the sizes of the port.

### Question 32

Do the edits for the 64-bit build count together with the other port edits? No. They have a limit of their own, the row
`phase6_edits` of `portedits_max.txt`. The reason: the row `port_edits` counts the changes for the behavior of the game.

### Question 33

The audio library reads one object through two structures. In a 64-bit build, their fields are at different places. Can
the library use the structure that the object has? Yes, with a port edit at each such read. The comments say "runtime
layout".

### Question 34

Can a 64-bit build change the size and the alignment of memory that the game takes at run time? Yes, where the wider
structures need it, for example in the audio heap. The comments say "heap" or "runtime layout".

### Question 49

In phase 6: the source has numbers and structures that hold a size or a distance of the 32-bit layout. Can a port edit
replace them? Yes, in three forms. A size or an offset comes from the real structure. A second view of a structure gets
padding from the real offsets. A callback gets a parameter type that can hold a pointer.

In the audio code: what does the port do if `audio_fetchBank` finds no free record for a sound bank? A replay stops by
name. Ordinary play returns NULL, as the original does, and the game tries that sound again. The reason: a probe showed
that the original does not take this path in the attract mode, so a replay that takes it has another fault.

### Question 51

Can a port edit change a structure that exists only while the game runs? Yes. If two views of one object share a word
that holds an address, that word stays a four-byte slot, and each use gets a cast. The comments say "runtime-view slot"
or "runtime-view cast".

### Question 52

In phase 6: a place of four bytes gets a whole pointer, or the code uses its number as an address. Can a port edit
change the place or the access? Yes. For example, the place gets the size of a pointer, and the other uses read its
32-bit word.

In the other code: original code can load a value through a pointer to memory that is not valid any more. What does the
port do? First, a probe finds out if the value reaches a result. If it does not, the port leaves the load out. The
reason: on a computer the load can crash, and the value has no effect.

### Question 53

Can a port edit change library code that assumes 32 bits? Yes. Examples are a `va_list` that is an array on x86-64, and
a negative index that has an unsigned type.

### Question 54

Can a port edit replace a fixed offset into a file from the ROM? Yes. The edit reads the 32-bit word at its place in the
file. The comments say "literal offset". A second form, the "byte-view rewrite", changes an access through bytes in the
same way.

### Question 55

Four labels of the assembly code have four bytes each, and the 64-bit build stores a pointer there. Can the port give
them eight bytes? Yes. `tools/genstubs.py` does that. The reason: without it, the store changes the next variable.

## Rules for the behavior of the game

The port keeps the behavior of the original game, its faults included. Many of these rules are about memory that the
original reads or writes outside an object. On the N64 the result is always the same. In C on a computer it is not.

### Question 30

A read past the table `D_80090324` gets a word of the next table, and a read in `seqevents.c` gets two texture numbers
in the same way. Can a port edit name the word that the N64 reads? Yes. The reason: the port does not keep the order of
the two objects in memory.

### Question 36

The same rule as question 30, for a read in `materialscroll.c` whose index depends on the picture of an animation.

### Question 39

`effect_spawnImpactRing` copies more bytes than its object has. The answer is that of [question 64](#question-64).

### Question 40

The matching source of `spindebris.c` writes to `gDebrisPrimAlpha` through an index before another array. The port edit
writes to the variable by its name.

### Question 41

The main loop reads past an array. On the N64, the read gets `gTickRemainder`. The port edit reads that variable by its
name.

### Question 42

`ribbontrail.c` copies more bytes than its object has. The answer is that of [question 64](#question-64).

### Question 43

An original fault writes past an object into the next variable. Does the port keep the effect? Yes. A port edit writes
to that variable by its name. If the bytes on the N64 have no use, the edit gives the write an object with enough room.

### Question 45

Can a port edit define a macro again? Yes, if the original defines the same macro at the same place and no condition of
the original tests it. The check lists each use of the macro. The reason: one edit then changes many equal reads, for
example the reads of a display list command.

### Question 46

How does the compiler treat floating-point numbers? Clang compiles all game code with `-ffp-exception-behavior=maytrap`.
The reason: without it, Clang can move a calculation before the test that protects it.
[ADR 0010](adr/0010-host-c-dialect.md) has the other options.

### Question 47

Can the build force a header into a game file? Yes, but this layout header only repeats declarations of variables of
that file. It adds the attributes `used`, `section` and `aligned`. The reason: some variables must have a fixed order in
memory. [The test page](testing.md#checks) has the exact rule.

### Question 50

Original code reads past an object and gets the value of another place on the stack. What does the port do? First, a
probe measures the value. Then a port edit gives the object that value. The first case is the color of a shadow.

### Question 63

Original code reads a local variable that it never set. What does the port do? First, a probe measures the value. If it
is always the same, a port edit sets it. If it changes, [question 69](#question-69) applies.

### Question 64

Original code copies more bytes than its object has. What does the port do? If no code reads the extra bytes, the port
edit copies the object into a whole one whose other bytes are 0.

### Question 65

Some game code depends on the order in which the compiler calculates the arguments of a call. C does not fix this order.
Which compiler counts for the replays? Clang, because it goes from left to right as the original compiler did.
[ADR 0019](adr/0019-clang-for-replay-gates.md) has the details.

### Question 66

A call passes fewer arguments than the function reads. On the N64, the missing argument is what the register still
holds. What does the port do? If the original machine code shows the value, or a probe confirms it, a port edit passes
it. If the probe shows another value, the port stops by name.

### Question 67

`math_randomU8` is declared with an 8-bit result, but the assembly code returns 32 bits, and its callers use all of
them. Can the port declare the wider type? Yes, with a port edit. The decompilation cannot do it, because the original
compiler then makes other machine code.

### Question 69

Original code reads bytes of the stack that it never wrote, and they differ from read to read. What does the port do?
The recording gets a STALE record with the bytes that the original read. A replay takes the bytes from the recording.
Ordinary play uses a fixed value for each place, or for site 19 one that
follows the cycle type of the drawing. [The oracle page](../oracle/README.md#stale-stack-values) lists the places.

### Question 71

A result of the game depends on the bits of an address in the game's heap. What does the port do? The same as for
question 69. The reason: the heap of the port has another order than that of the original.

### Question 73

Game code reads a field of a heap block that no code set. What does the port do? The same as for question 69. Ordinary
play uses 0.

### Question 77

Game code reads past the end of an array or before its start. What does the port do? The bytes that the original reads
are measured at each such read of the recordings. If the port can name the variable at that place, the port edit reads
it by name. If not, the edit gives the measured value. If the value has no use, the edit leaves the read out.

### Question 78

What is the result if a program changes a negative or a very large floating-point number to an unsigned integer? The
original compiler and x86 give different results. In the Clang builds, `tools/idorewrite.py` calls
`src/platform/idoconv.c`, which gives the result of the original. No change of the game source is necessary. The file
`idoconv.txt` holds the number of these places.

### Question 81

A function ends without a `return`, and a caller uses the result. What does the port do? A port edit returns what the
original machine code leaves in the result register. If the end cannot be reached with correct values, the edit stops by
name. If no caller uses the result, there is no edit.

### Question 82

The matching source keeps one value in the unused bytes of the stack frame, outside each variable. What does the port
do? A port edit keeps the value in a real local variable.

### Question 86

Does the port keep denormal numbers (floating-point numbers that are almost 0)? Yes, as the reference emulator does. The
manual of the N64's processor says that the processor can change them to 0. This project did not measure it on an N64.
The build option `PORT_FLUSH_DENORMALS` changes them to 0.

### Block objects used after their block

Game code takes the address of an array inside a block and uses it after the block ends. What does the port do? A port
edit declares the array at the top of the function. The reason: the original compiler keeps the memory of the array, and
Clang can use it again. Each such edit needs a proof from the original machine code that nothing writes to the array
before the use.

### Turret movement object at index -1

With no player at a turret in multiplayer, `actoractions.c` uses the element before the first one of `movement_obj`.
What does the port do? A port edit gives it an object of its own. Each byte is zero, only `CameraPtr` is 1, as
measured on the original. The reason: in the port, a write there changes other variables, for example the state of the
random numbers.

### Heap refusals

The original's heap can refuse a request for memory. The heap of the port has another order, so it can refuse another
request. What does a replay do? The recording has a list of the refused requests, and the replay refuses exactly those.
[The oracle page](../oracle/README.md#heap-refusals) explains the list.

## Rules for replays and checks

### Question 29

`particle_updatePuffQuad` leaves some bytes unset, as the places of question 69 do. Does it need a STALE record? No,
because its speeds are 0 and the bytes have no effect.

### Question 68

Can a replay go on at a drawing mode that no test has measured? Yes, with `PORT_ORACLE_DEVELOPMENT=1`, and the result
says so. Such a replay does not count as proof. [The replay page](replay.md#development-replay) explains it.

### Question 70

The renderer of N64 mode stops a picture at a command that it does not know. What if the game later reads that part of
the picture? The replay marks all memory that the rest of the picture can change. If the game reads marked memory, the
replay stops by name. The reason: a replay must not go on with a wrong value.

### Question 74

The sound runs in a thread of its own. When does a replay do the game's call of `sound_stop`? After the same number of
sound calculations as in the original. The recording has this number for each call.

### Question 76

Where does the comparison of a recording's pictures and sound end? At the last picture of the last recorded logic frame.
The port first finishes the pictures that the original finished before that moment.

### Question 80

The same rule as question 74, for the moment at which `game_loadLevel` allows the sound code to free its banks.

### Question 84

The game can start a voice file from the sound thread. Does the recording hold the time of such a start? No. It happens
inside a sound calculation, so the replay reaches it by itself.

### Question 85

The same rule as question 74, for each event that the game sends to the sound player.
