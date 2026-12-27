---
status: accepted (2026-12-04)
---
# The oracle defines "faithful", and it exists before feature work

The port is faithful when, under the same recorded input, its named game state equals the state of the reference build
in the reference emulator at each logic frame. The reference build is the same game source, built for the N64 with trace
code, a level warp and the code-sum checks switched off. It is not the matching build: its code is laid out differently,
and its run differs in timing from the matching ROM's run. So the claim that the oracle supports is "same code, same
recorded input, same state". The port's oracle build is made from the same patched copy of the tree as the reference
build. The oracle is built before any feature work, as the port's equivalent of the check that the N64 build gives the
ROM's SHA-1. Without it, only play finds an error.

## Consequences

Timing is recorded input. The reference run records each timing-dependent value that the game reads: controller data at
each poll, the retrace count of each frame, and each `osGetCount` result. In oracle mode the port replays that recording
in place of its own clock, so it needs no model of console timing.

A recording is complete when a replay of it in the reference build under changed timing gives the same state records,
and a test measures this. Values that another thread writes and the main thread reads are recorded input too.

The reference emulator is the mupen64plus core that `tools/dyntrace` pins. The compared state is a committed list of
named globals and struct fields that grows with each milestone. Frames (software rasterizer) and audio samples are part
of the oracle when those parts exist.

Note of 2026-12-11: the port follows the reference by default ([question 86](../questions.md#question-86)). The
reference keeps denormal float results and operands. After its manual, the CPU of the N64 flushes a tiny result while
the FS bit of FCR31 is set, and the game sets FS. The port follows the reference by default, so that the recordings
replay. The reference stays as it is: a patch that made it flush lost the Cog movie's timing at STATE record 4,834. The
flush is the build option `PORT_FLUSH_DENORMALS`, off by default.
