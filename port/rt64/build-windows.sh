#!/usr/bin/env bash
# Cross-compile the RT64 renderer and the play program for Windows (Vulkan only) with port/toolchain/windows, and
# test them under Wine without a GPU. Run port/rt64/build.sh first: this script copies its patched source, so the pins and the list of
# left-out files stay in one place. It then applies rt64-windows.patch to the copy. The Linux build never sees
# that patch. An edit of the presenter rebuilds in place, as in build.sh.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
port=$(cd -- "$here/.." && pwd)
out="$port/build/rt64"
jobs=${RT64_JOBS:-4}
[[ $jobs =~ ^[1-9][0-9]*$ ]] || { echo "RT64_JOBS must be a positive integer" >&2; exit 2; }
# --folder: only print the folder of this checkout's build. package/windows.py takes no library from another one.
if [[ ${1:-} != --folder ]]; then
    mkdir -p "$out"
    exec 9>"$out/build.lock"
    flock 9
fi

# The source tree of build.sh, by the same key.
pin=$(sed -n 's/^pin=//p' "$here/build.sh")
key=$("$here/patches.sh" key)
linux="$out/$pin-$key"
win_key=$(cd "$here" && { echo "$key"; sha256sum build-windows.sh rt64-windows.patch \
    ../toolchain/windows/Containerfile ../toolchain/windows/x86_64-w64-mingw32.cmake; } | sha256sum | cut -c1-16)
work="$out/windows-$win_key"
[[ ${1:-} != --folder ]] || { echo "$work"; exit 0; }
[[ -f "$linux/prepared" ]] || { echo "No patched source for this checkout. Run port/rt64/build.sh first" >&2; exit 2; }

# A link to the folder of another key would give this key to the source of the other one.
for folder in "$linux" "$linux/src" "$work" "$work/src" "$work/obj"; do
    [[ ! -L $folder ]] || { echo "$folder is a link and not a folder of this build. Delete the link" >&2; exit 2; }
done
# The last line of this script writes the stamp again. So a stopped build has none, and package/windows.py refuses its DLL.
# The DLL goes too, so the stamp can only name one that this run linked.
rm -f -- "$work/conker-gpu.stamp" "$work/obj/conker-gpu.dll"

# The SDL release of the Linux build (Containerfile), with its hash.
sdl=$(sed -n 's/^ARG SDL2_VERSION=//p' "$here/Containerfile")
sdl_sha256=$(sed -n 's/^ARG SDL2_SHA256=//p' "$here/Containerfile")
if [[ ! -f "$work/prepared" ]]; then
    rm -rf -- "$work"
    mkdir -p "$work/include" "$work/sdl-src"
    curl -fsSL --retry 3 -o "$work/sdl.tar.gz" \
        "https://github.com/libsdl-org/SDL/releases/download/release-$sdl/SDL2-$sdl.tar.gz"
    echo "$sdl_sha256  $work/sdl.tar.gz" | sha256sum -c --quiet -
    tar -xzf "$work/sdl.tar.gz" -C "$work/sdl-src" --strip-components=1
    rm "$work/sdl.tar.gz"
    cp -a --reflink=auto "$linux/src" "$work/src"
    git -C "$work/src" apply "$here/rt64-windows.patch"
    # RT64 spells three headers as Microsoft's SDK does. MinGW has them in lower case.
    for header in Windows.h Shlobj.h ShellScalingAPI.h; do
        echo "#include <${header,,}>" > "$work/include/$header"
    done
    touch "$work/prepared"
fi

cd "$port"
# The lock keeps toolchain/windows/wine-tests.sh out of the same Wine prefix.
flock "$port/build/wine.lock" toolchain/windows/run.sh bash -eu -o pipefail -c '
    work=$1 live=$2 jobs=$3 home=$4 port=$PWD
    # The game overrides the layout of bit-fields. RT64 and SDL keep the Windows ABI. tools/gpulayoutcheck.py
    # compares the structs that the game shares with the renderer (side_list.h, inproc.h).
    args=(-G Ninja -DCMAKE_TOOLCHAIN_FILE="$PWD/toolchain/windows/x86_64-w64-mingw32.cmake" -DCMAKE_BUILD_TYPE=Release)
    # The build runs file_to_c under Wine, many at a time. Make the Wine prefix of a new checkout first, alone.
    export WINEDLLOVERRIDES="winedbg.exe=d;mscoree=;mshtml="
    wineboot --init
    # Asserts hold source paths. Keep the folders of this machine out of the DLL.
    # CMake splits the flags at spaces, so each flag has quotes of its own.
    paths="\"-ffile-prefix-map=$work/=\""
    # SDL makes the window and loads Vulkan. Its Direct3D renderers stay out.
    cmake -S "$work/sdl-src" -B "$work/sdl" "${args[@]}" -DCMAKE_C_FLAGS="$paths" -DCMAKE_INSTALL_PREFIX="$work/prefix" \
        -DSDL_STATIC=ON -DSDL_SHARED=OFF -DSDL_TEST=OFF -DSDL2_DISABLE_SDL2MAIN=ON -DSDL_HIDAPI=OFF -DSDL_DIRECTX=OFF
    cmake --build "$work/sdl" --parallel "$jobs"
    cmake --install "$work/sdl" >/dev/null
    cmake -S "$work/src" -B "$work/obj" "${args[@]}" -DCMAKE_C_FLAGS="\"-I$work/include\" $paths" \
        -DCMAKE_CXX_FLAGS="\"-I$work/include\" $paths" -DCMAKE_EXE_LINKER_FLAGS=-static -DCMAKE_SHARED_LINKER_FLAGS=-static \
        -DRT64_STATIC=ON -DRT64_PRIMITIVE_DEPTH_DELTA=ON -DCMAKE_PREFIX_PATH="$work/prefix" -DCONKER_LIVE_DIR="$live"
    cmake --build "$work/obj" --target conker-gpu conker-gbi-probe menu_font_test --parallel "$jobs"

    # conker-play.exe. A wrong struct in its calls to the DLL would give no error, so compare the layouts first.
    game=$port/build/rt64/game-windows
    cmake -S . -B "$game" "${args[@]}" -DPORT_64BIT=ON -DPORT_RT64_INPROC=ON
    cmake --build "$game" --target conker-play --parallel "$jobs"
    python3 -B tools/gpulayoutcheck.py "$game" "$work/obj"
    python3 -B tools/spirvcheck.py "$work/obj/conker-gpu.dll"

    cd "$work/obj"
    # The DLL exports the interface of inproc.h only. It imports system DLLs of Windows 10 only.
    exports=$(llvm-readobj --coff-exports conker-gpu.dll | sed -n "s/^ *Name: //p" | sort)
    [[ $exports == "$(sed -n "s/^    //p" "$live/gpu.def" | sort)" ]] || { echo "conker-gpu.dll exports: $exports" >&2; exit 1; }
    imports=$(llvm-readobj --coff-imports conker-gpu.dll | sed -n "s/^ *Name: //p")
    system="kernel32|user32|gdi32|shell32|ole32|oleaut32|shcore|winmm|dwmapi|advapi32|imm32|version|setupapi"
    # Status 1 of grep means no match. Any other error stops the script, here and below.
    other=$(grep -viE "^($system|api-ms-win-crt-[a-z0-9-]+)\.dll$" <<<"$imports" || [[ $? == 1 ]])
    direct3d=$(grep -aioE "dxil\.dll|dxcompiler\.dll|d3d12\.dll" conker-gpu.dll || [[ $? == 1 ]])
    if [[ -z $imports || -n $other || -n $direct3d ]]; then
        echo "conker-gpu.dll needs a DLL that the port does not ship: $other $direct3d" >&2
        exit 1
    fi
    # The home folder can be unknown or "/". Then only the build folder counts. With -ffile-prefix-map, Clang writes
    # the source paths of a Windows build with backslashes.
    own=()
    for folder in "$work" "${home%/}"; do
        [[ -z $folder ]] || own+=(-e "$folder/" -e "${folder//\//\\}\\")
    done
    found=$(grep -aoF "${own[@]}" conker-gpu.dll "$game/conker-play.exe" || [[ $? == 1 ]])
    if [[ -n $found ]]; then
        echo "A built file contains a path of this machine:" "$(sort -u <<<"$found")" >&2
        exit 1
    fi
    # An import would load the DLL before main reserves the addresses of the game.
    imports=$(llvm-readobj --coff-imports "$game/conker-play.exe" | sed -n "s/^ *Name: //p")
    other=$(grep -viE "^(kernel32|api-ms-win-(crt|core)-[a-z0-9-]+)\.dll$" <<<"$imports" || [[ $? == 1 ]])
    if [[ -z $imports || -n $other ]]; then
        echo "conker-play.exe imports another DLL: $other" >&2
        exit 1
    fi
    # The program icon of the game window: resource group 1 is the .ico of port/package/icon (README.md there).
    python3 -B "$port/package/iconcheck.py" "$game/conker-play.exe"

    # Wine runs the tests with no GPU and no Vulkan loader. win32-play.o (the manifest and the icon, port/src/play/win32-play.rc)
    # is an input of conker-play, so the build above makes it.
    x86_64-w64-mingw32-clang++ -std=c++17 -O2 -Wall -Wextra -Werror -static "$live/conker/test/windows_gpu.cpp" \
        "$game/win32-play.o" libconker-gpu.dll.a -o windows_gpu.exe
    timeout 120 wine windows_gpu.exe
    timeout 120 wine menu_font_test.exe
    stub=(x86_64-w64-mingw32-clang -std=c11 -O2 -Wall -Wextra -Werror -static -shared -DPORT_64BIT=1 -I"$port/include"
          "$live/conker/test/stub_gpu.c")
    # The hash of interface.cmake, computed a second way.
    hash=$(cat <(sha256sum < "$live/inproc.h") <(sha256sum < "$live/side_list.h") | cut -c1-64 | tr -d "\n" | sha256sum)
    "${stub[@]}" -DCONKER_GPU_INTERFACE="\"other\"" "$live/gpu.def" -o stub-other.dll
    stub+=(-DCONKER_GPU_INTERFACE="\"${hash%% *}\"")
    "${stub[@]}" "$live/gpu.def" -o stub-gpu.dll
    grep -v conker_gpu_end "$live/gpu.def" > stub-old.def
    "${stub[@]}" -DSTUB_WITHOUT_END stub-old.def -o stub-old.dll
    python3 -B "$live/conker/test/play_start.py" "$game/conker-play.exe" conker-gpu.dll stub-gpu.dll \
        stub-old.dll stub-other.dll windows_gpu.exe
    if [[ -f $live/../../baserom.us.z64 ]]; then
        timeout 600 wine conker-gbi-probe.exe --groups "$live/../../baserom.us.z64"
    else
        echo "No baserom.us.z64: the interpreter test did not run"
    fi
' bash "$work" "$here" "$jobs" "${HOME:-}"
ln -sfn "windows-$win_key/obj/conker-gpu.dll" "$out/conker-gpu.dll"
ln -sfn "windows-$win_key/obj/conker-gbi-probe.exe" "$out/conker-gbi-probe.exe"
ln -sfn game-windows/conker-play.exe "$out/conker-play.exe"
echo "Built $out/conker-play.exe, conker-gpu.dll and conker-gbi-probe.exe"
# The build key and the SHA-256 of the DLL that passed the tests.
sum=$(sha256sum < "$work/obj/conker-gpu.dll" | cut -c1-64)
echo "$win_key $sum" > "$work/conker-gpu.stamp"
