#!/usr/bin/env bash
# Build the native launcher with its SDL parts (the controller and the sound) and run their tests:
# ctest, then the same controller script and the same sound cases through Python's helpers and the native code.
#
#     port/launcher/sdl/build.sh             Linux, in the image of port/launcher/sdl/Containerfile
#     port/launcher/sdl/build.sh --windows   Windows (llvm-mingw), the tests under Wine
#
# Linux: the image builds SDL 2.32.10 static with ALSA, PulseAudio, PipeWire and udev. Output: port/build/launcher-sdl.
# The container has no network, no display and no input devices, so no real controller joins the tests, and
# SDL_AUDIODRIVER is dummy or disk in every test: no sound reaches a speaker.
#
# Windows: it links the static SDL of port/front/build.sh --windows (port/build/front/windows/prefix, the release
# of SDL2.dll), so run that first. With PORT_WIN_PYTHON set to an embeddable Windows python.exe, the comparison with
# Python's sound helper also runs under Wine. Output: port/build/launcher-windows.
#
# Both are large builds: run one at a time on a small machine.
set -euo pipefail
if (( $# > 1 )) || [[ $# == 1 && $1 != --windows ]]; then
    echo "usage: $0 [--windows]" >&2
    exit 2
fi
here=$(cd -- "$(dirname -- "$0")" && pwd)
repo=$(cd -- "$here/../../.." && pwd)
cd "$repo"

if [[ ${1:-} == --windows ]]; then
    prefix=port/build/front/windows/prefix
    if [[ ! -f $prefix/lib/libSDL2.a ]]; then
        echo "$prefix has no static SDL: run port/front/build.sh --windows first" >&2
        exit 1
    fi
    python=${PORT_WIN_PYTHON:-}
    # One Wine prefix serves all Windows builds and tests of this repository.
    flock port/build/wine.lock port/toolchain/windows/run.sh bash -eu -c '
        out=port/build/launcher-windows
        cmake -S port/launcher -B "$out" -G Ninja -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_TOOLCHAIN_FILE="$PWD/port/toolchain/windows/x86_64-w64-mingw32.cmake" \
            -DCMAKE_PREFIX_PATH="$PWD/$1"
        cmake --build "$out" -j6
        export LC_ALL=C.UTF-8 SDL_AUDIODRIVER=dummy SDL_VIDEODRIVER=dummy \
            WINEDLLOVERRIDES="winedbg.exe=d;mscoree=;mshtml="
        ctest --test-dir "$out" --output-on-failure --timeout 300
        # The program icon: resource group 1 is the .ico of port/package/icon (README.md there).
        python3 -B port/package/iconcheck.py "$out/play/sloprano64.exe"
        if [[ -n $2 ]]; then
            # virtual.txt does not run here: SDL builds its virtual joystick only with HIDAPI, which SDL2.dll and
            # the launcher leave out on Windows. The Linux run covers it with a test SDL.
            export CONKER_TEST_SDL2=$PWD/$1/bin/SDL2.dll
            timeout 600 wine "$2" -B port/launcher/input/tests/sdl_pad_compare.py \
                port/launcher/input/tests/nodevice.txt "$out/input/sdl_pad_test.exe"
            timeout 900 wine "$2" -B port/launcher/audio/tests/helper_test.py "$out/audio/audio_helper.exe"
        else
            echo "PORT_WIN_PYTHON is not set: the comparison with Python under Wine did not run" >&2
        fi
    ' bash "$prefix" "$python"
    exit 0
fi

image=localhost/conker-launcher-sdl:$(sha256sum "$here/Containerfile" | cut -c1-12)
podman image exists "$image" || podman build -t "$image" -f "$here/Containerfile" "$here"
out=port/build/launcher-sdl
mkdir -p "$out" "$out-virtual"
# --init collects finished processes. The source is read-only; only the build folders are written.
podman run --rm --init --pull=never --network none --security-opt label=disable \
    -v "$repo:$repo:ro" -v "$repo/$out:$repo/$out" -v "$repo/$out-virtual:$repo/$out-virtual" -w "$repo" "$image" \
    bash -eu -c '
    out=$1
    cmake -S port/launcher -B "$out" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++ \
        -DCMAKE_PREFIX_PATH=/opt/sdl2
    cmake --build "$out" -j6
    export SDL_AUDIODRIVER=dummy SDL_VIDEODRIVER=dummy
    ctest --test-dir "$out" --output-on-failure
    sdl=$(readlink -f /usr/lib/x86_64-linux-gnu/libSDL2-2.0.so.0)
    echo "== Python ($sdl) against native (the shipped SDL): the controller with no controller attached"
    timeout 300 python3 -B port/launcher/input/tests/sdl_pad_compare.py port/launcher/input/tests/nodevice.txt \
        "$out/input/sdl_pad_test"
    echo "== the controller through SDL: the virtual joystick needs HIDAPI, so a second tree links the test SDL"
    cmake -S port/launcher -B "$out-virtual" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++ \
        -DCMAKE_PREFIX_PATH=/opt/sdl2-virtual
    cmake --build "$out-virtual" -j6 --target sdl_pad_test sloprano64 fakegame fakepresenter
    ctest --test-dir "$out-virtual" --output-on-failure -R "sdl_pad_virtual|sdl_pad_ports|play_virtual_ports"
    echo "== Python ($sdl) against native (the test SDL): the virtual controller"
    timeout 300 python3 -B port/launcher/input/tests/sdl_pad_compare.py port/launcher/input/tests/virtual.txt \
        "$out-virtual/input/sdl_pad_test"
    echo "== Python against native: the sound helper"
    timeout 900 python3 -B port/launcher/audio/tests/helper_test.py "$out/audio/audio_helper"
' bash "$out"
