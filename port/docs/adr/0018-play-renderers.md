---
status: accepted (2026-12-06)
---
# Choose the renderer when starting a native game

Note of 2026-12-25: this decision is out of date in three points. RT64 is the default for play since 2026-12-14
([ADR 0022](0022-front-end.md)). It runs in the process of the game (`conker-play`), on Linux and on Windows. The
software renderer is N64 mode, and it stays the renderer of every strict replay.

The original game draws at 292 × 216. Linux players can now choose either that picture or a higher-resolution picture.
The play command defaults to software. Selecting RT64 starts a separate Vulkan process for the same native game. Both
modes offer the same Xbox controls, live stereo and fullscreen shortcuts. RT64 renders to suit the window while
preserving the game's proportions.

Reference captures continue to run the original game with cxd4 and serial angrylion. Their native counterpart always
uses software rendering and the C mixer. Both the ordinary build and the oracle run on machines without Vulkan. Check
the software path on the same revision that offers RT64. Graphics, controller input and device audio settings of a
person's session cannot change the comparison. [Original renderer decision](0006-own-software-renderer-and-audio.md)

Keep the GPU build optional. Pin its upstream sources and keep the port-specific changes in this repository, so that a
fresh checkout can reproduce the build. The initial RT64 acceptance route follows the Chapters menu to playable Scaredy
Birdy. Normal New Game through the throne-room sequence is the next milestone. RT64 remains experimental while its route
coverage and framebuffer behavior are incomplete.

On 2026-12-13 RT64 became the GPU renderer of the port. After the 64-bit build it moves into the game's process at the
HLE seam (the place where RT64 gets whole display lists). The separate process and the raw RDP pipe stay until that seam
works. [RT64 GPU renderer](0020-rt64-gpu-renderer.md)
