# Licenses of the presenter's third-party code

The presenter links SDL 2.32.10 statically. Linux uses the build in the `port/rt64/Containerfile` image.
For Windows, `build.sh --windows` builds the same release with llvm-mingw and HIDAPI off.
Its license is `LICENSE.SDL2` here, a copy of `port/rt64/LICENSE.SDL2`. The other SDL 2 notices that
cover the static library are in `port/rt64/LICENSE.SDL2-*`.

`build.sh` fetches Dear ImGui v1.91.9b (commit `f5befd2d29e66809cd1110a152e375a7f1981f06`) from its own upstream.
The presenter links ImGui and its SDL 2 and SDL renderer back ends. The MIT license in `LICENSE.imgui` comes
from that commit's `LICENSE.txt`.
