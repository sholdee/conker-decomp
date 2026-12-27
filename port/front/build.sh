#!/usr/bin/env bash
# Build the standalone software presenter for Linux or, with --windows, MinGW.
set -euo pipefail
if (( $# > 1 )) || [[ $# == 1 && $1 != --windows ]]; then
    echo "usage: $0 [--windows]" >&2
    exit 2
fi
here=$(cd -- "$(dirname -- "$0")" && pwd)
out="$here/../build/front"
mkdir -p "$out"
exec 9>"$out/build.lock"
flock 9

fetch_archive() {
    local archive=$1 sha256=$2 url=$3
    if [[ ! -f "$archive" ]]; then
        curl -fsSL --retry 3 -o "$archive.part" "$url"
        echo "$sha256  $archive.part" | sha256sum -c -
        mv "$archive.part" "$archive"
    fi
    echo "$sha256  $archive" | sha256sum -c -
}

# Dear ImGui v1.91.9b, from its own upstream.
pin=f5befd2d29e66809cd1110a152e375a7f1981f06
sha256=85f4ce357df05bcc331b587f01976f47fb55f19fadf477a7907289686bc3f4c8
archive="$out/imgui-$pin.tar.gz"
fetch_archive "$archive" "$sha256" "https://codeload.github.com/ocornut/imgui/tar.gz/$pin"
tar -tzf "$archive" "imgui-$pin"/backends/imgui_impl_{sdl2,sdlrenderer2}.{h,cpp}
tar -xzf "$archive" -C "$out"

if [[ ${1:-} == --windows ]]; then
    sdl=SDL2-2.32.10
    sha256=5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165
    archive="$out/$sdl.tar.gz"
    fetch_archive "$archive" "$sha256" \
        "https://github.com/libsdl-org/SDL/releases/download/release-${sdl#SDL2-}/$sdl.tar.gz"
    tar -xzf "$archive" -C "$out"
    cd "$here/.."
    # One Wine prefix serves all Windows builds and tests of this repository.
    flock build/wine.lock toolchain/windows/run.sh bash -eu -c '
        out=$PWD/build/front
        win=$out/windows
        # The game overrides the layout of bit fields. Keep the Windows ABI here.
        args=(-G Ninja -DCMAKE_TOOLCHAIN_FILE="$PWD/toolchain/windows/x86_64-w64-mingw32.cmake"
              -DCMAKE_BUILD_TYPE=Release)
        # Asserts hold source paths. Keep the folders of this machine out of the files for players.
        # CMake splits the flags at spaces, so the flag has quotes of its own.
        paths="\"-ffile-prefix-map=$PWD/=\""
        cmake -S "$out/$1" -B "$win/sdl" "${args[@]}" -DCMAKE_INSTALL_PREFIX="$win/prefix" \
            -DCMAKE_C_FLAGS="$paths" -DSDL_STATIC=ON -DSDL_SHARED=ON -DSDL_TEST=OFF -DSDL_HIDAPI=OFF
        cmake --build "$win/sdl" -j8
        cmake --install "$win/sdl"
        # The launcher and the audio helper load the same release as SDL2.dll (tools/oschannel.py).
        cp "$win/prefix/bin/SDL2.dll" "$win/SDL2.dll"
        cmake -S front -B "$win" "${args[@]}" -DCMAKE_CXX_FLAGS="$paths" \
            -DCMAKE_PREFIX_PATH="$win/prefix" -DIMGUI="$out/imgui-$2"
        cmake --build "$win" -j8
        # A search for /home/ does not work: the llvm-mingw runtime has paths of its own build machine.
        # The home folder can be unknown or "/". Then only the path of the port folder counts.
        # With the flag, Clang writes the paths of a Windows build with backslashes. Search both forms.
        own=(-e "$PWD/" -e "${PWD//\//\\}\\") home=${3%/}
        [[ -z $home ]] || own+=(-e "$home/" -e "${home//\//\\}\\")
        # Status 1 of grep means no match. Any other error stops the script.
        found=$(grep -alF "${own[@]}" "$win/presenter.exe" "$win/SDL2.dll" || [[ $? == 1 ]])
        if [[ -n $found ]]; then
            echo "Deleted presenter.exe and SDL2.dll. A path of this machine was in:" "$found" >&2
            rm -f -- "$win/presenter.exe" "$win/SDL2.dll"
            exit 1
        fi
        export LC_ALL=C.UTF-8 SDL_VIDEODRIVER=dummy WINEDLLOVERRIDES="winedbg.exe=d;mscoree=;mshtml="
        ctest --test-dir "$win" --output-on-failure
        # The program icon of the window: resource group 1 is the .ico of port/package/icon (README.md there).
        python3 -B package/iconcheck.py "$win/presenter.exe"
    ' bash "$sdl" "$pin" "${HOME:-}"
    echo "Built $out/windows/presenter.exe and $out/windows/SDL2.dll"
    exit 0
fi

rt64="$here/../rt64"
image=$(podman build --quiet -f "$rt64/Containerfile" "$rt64")
mkdir -p "$out/obj"
podman run --rm --pull=never --network none --security-opt label=disable \
    -v "$here:/port/front:ro" -v "$rt64/live_title.h:/port/rt64/live_title.h:ro" \
    -v "$here/../package/icon:/port/package/icon:ro" \
    -v "$out/imgui-$pin:/imgui:ro" -v "$out/obj:/obj" -e CXX=clang++ "$image" bash -eu -c '
    cmake -S /port/front -B /obj -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/opt/sdl2 -DIMGUI=/imgui
    cmake --build /obj -j8
    ctest --test-dir /obj --output-on-failure
'
ln -sfn obj/presenter "$out/presenter"
echo "Built $out/presenter"
