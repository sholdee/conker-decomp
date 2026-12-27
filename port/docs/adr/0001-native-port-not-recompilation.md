---
status: accepted (2026-12-04)
---
# The port is a native port, not a static recompilation

Playable static recompilations of the game exist (US ROM, N64Recomp with N64ModernRuntime and RT64). We build a native
port: the faithful C of this tree compiled for the host. The readable source is the product of this repository, so the
port builds from it. A binary that links N64ModernRuntime is GPL version 3. The recompilation projects also do not
accept changes that AI wrote.

## Consequences

The port must solve what a recompilation avoids: pointer size, byte order, a renderer for Rare's F3DEX2 variant, the
audio microcode's commands and the MP3 assembly.
