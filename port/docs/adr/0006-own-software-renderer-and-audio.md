---
status: accepted (2026-12-04)
---
# Version 1 draws with our own software rasterizer and mixes audio in our own C

The game's microcode is a Rare build of F3DEX2 that no permissive renderer supports, and the audio microcode exists only
as ROM bytes. Version 1 uses our own display-list interpreter with a software rasterizer at the original 292 x 216, and
our own C implementation of the 16 audio commands, both written from `docs/formats` and the viewer's code. A software
rasterizer gives the same picture on every host, so frames and samples join the oracle, CI needs no GPU, and the game's
direct reads and writes of the colour and Z buffers need no special case. A GPU renderer is an added feature for later.

## Consequences

Speed is a risk that a prototype must confirm. The audio output must equal the reference emulator's samples.

On 2026-12-06 RT64 became an optional play mode on Linux. The native oracle continues to use the software renderer and C
mixer. [Renderer selection](0018-play-renderers.md)

On 2026-12-13 RT64 became the GPU renderer of the port. The software rasterizer stays the version 1 oracle.
[RT64 GPU renderer](0020-rt64-gpu-renderer.md)
