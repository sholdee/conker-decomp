#!/usr/bin/env bash
# Build the Linux Vulkan renderer and the pipe control from the pinned public source. The Conker GBI's vertex
# rules (conker/rt64_conker_ucode.cpp) and live.cpp compile from this directory (CONKER_LIVE_DIR), so an
# edit of them rebuilds without a new source tree.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
out="$here/../build/rt64"
pin=d9817c68ffd7328cd0af383af124971489366e18
# Microsoft's DXC release for Linux x64. Only its LLVM/NCSA files are used, at build time.
dxc_url=https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.8.2403.2/linux_dxc_2024_03_29.x86_64.tar.gz
dxc_sha256=26051824ec198854b41a481e7040ad295200774616d45698019a05b9f9cf32df
jobs=${RT64_JOBS:-4}
[[ $jobs =~ ^[1-9][0-9]*$ ]] || { echo "RT64_JOBS must be a positive integer" >&2; exit 2; }
mkdir -p "$out"
exec 9>"$out/build.lock"
flock 9

# A patch or upstream change starts a different build. HLSL include changes
# in particular must invalidate all shaders, including upstream custom commands.
# build.sh holds the RT64 and DXC pins, and the Containerfile the SDL pin.
key=$("$here/patches.sh" key)
work="$out/$pin-$key"
src="$work/src"
if [[ ! -f "$work/prepared" ]]; then
    mkdir -p "$work"
    # Clear only the generated, incomplete source directory after a failed fetch.
    rm -rf -- "$src"
    git init -q "$src"
    # Three paths come from emulators (ADR 0020). The fetch takes no file contents, and
    # the sparse checkout then fetches and writes every file except these three paths.
    git -C "$src" fetch --depth=1 --filter=blob:none https://github.com/rt64/rt64 "$pin"
    git -C "$src" sparse-checkout set --no-cone '/*' '!/src/contrib/mupen64plus-core' \
        '!/src/contrib/mupen64plus-win32-deps' '!/src/contrib/project64'
    git -C "$src" checkout --quiet --detach "$pin"
    # No later git command in this tree may download the left-out files.
    git -C "$src" config --unset "remote.https://github.com/rt64/rt64.promisor"
    git -C "$src" config --unset "remote.https://github.com/rt64/rt64.partialclonefilter"
    git -C "$src" submodule update --init --depth=1 --jobs="$jobs" -- \
        src/contrib/{ddspp,hlslpp,im3d,imgui,implot,nativefiledialog-extended,plume,re-spirv,stb,xxHash}
    git -C "$src/src/contrib/plume" submodule update --init --depth=1 --jobs="$jobs" -- \
        contrib/{volk,VulkanMemoryAllocator,Vulkan-Headers}
    git -C "$src/src/contrib/re-spirv" submodule update --init --depth=1 -- external/SPIRV-Headers
    # DXC goes where RT64's CMake expects its dxc-bin submodule. Only the compiler,
    # its library and its headers are extracted: libdxil.so, under Microsoft's
    # proprietary terms, is never extracted. Nothing from DXC ships in the executable.
    # The archive also holds libdxil.so, so it is deleted on every exit, failure included.
    dxc="$work/dxc"
    trap 'rm -rf -- "$dxc" "$work/dxc.tar.gz"' EXIT
    rm -rf -- "$dxc"
    mkdir -p "$dxc"
    curl -fsSL -o "$work/dxc.tar.gz" "$dxc_url"
    echo "$dxc_sha256  $work/dxc.tar.gz" | sha256sum -c --quiet -
    tar -xzf "$work/dxc.tar.gz" -C "$dxc" ./bin/dxc ./lib/libdxcompiler.so ./include/dxc
    install -D "$dxc/bin/dxc" "$src/src/contrib/dxc/bin/x64/dxc-linux"
    install -D "$dxc/lib/libdxcompiler.so" "$src/src/contrib/dxc/lib/x64/libdxcompiler.so"
    install -D -m644 -t "$src/src/contrib/dxc/inc" "$dxc"/include/dxc/*
    rm -rf -- "$dxc" "$work/dxc.tar.gz"
    trap - EXIT
    "$here/patches.sh" apply "$src"
    git -C "$src/src/contrib/plume" apply "$here/plume-stencil.patch"
    touch "$work/prepared"
fi

image=$(podman build --quiet -f "$here/Containerfile" "$here")
mkdir -p "$work/obj"
podman run --rm --pull=never --network none --security-opt label=disable \
    -v "$here:/live:ro" -v "$here/../src:/src:ro" -v "$here/../front:/front:ro" -v "$src:/upstream:ro" -v "$work/obj:/obj" \
    -v "$here/../package/icon:/package/icon:ro" \
    -e CC=clang -e CXX=clang++ "$image" bash -eu -c '
    cmake -S /upstream -B /obj -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DRT64_STATIC=ON -DRT64_SDL_WINDOW_VULKAN=ON -DRT64_PRIMITIVE_DEPTH_DELTA=ON \
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DCMAKE_PREFIX_PATH=/opt/sdl2 -DCONKER_LIVE_DIR=/live
    cmake --build /obj --target conker-live conker-gbi-probe conker-gpu menu_font_test --parallel "$1"
    /obj/menu_font_test
' bash "$jobs"
# conker-gbi-probe is the RT64 column of port/rt64/conker/test/run.sh.
ln -sfn "$(basename "$work")/obj/conker-live" "$out/conker-live"
ln -sfn "$(basename "$work")/obj/conker-gbi-probe" "$out/conker-gbi-probe"
ln -sfn "$(basename "$work")/obj/libconker-gpu.so" "$out/libconker-gpu.so"

# Only the explicit play build needs the GPU library. Compile the game with its own toolchain.
port=$(cd "$here/.." && pwd)
"$port/toolchain/run.sh" bash -eu -c '
    # A card can refuse a shader that needs an extra feature.
    python3 -B "$1/tools/spirvcheck.py" "$1/build/rt64/libconker-gpu.so"
    # The play probe is outside the strict build. Compile its STATE observer
    # with both versions of the game ABI as well as the Clang play build.
    gcc --version | head -1
    for width in 32 64; do
        defs=()
        if [[ $width == 64 ]]; then defs=(-DPORT_64BIT=1 -DNATIVE_PORT=1); fi
        gcc -m"$width" -malign-double -std=c11 -Wall -Wextra -Wpedantic -Werror \
            -D_LANGUAGE_C -DF3DEX_GBI_2 -D_MIPS_SZLONG=32 -DVERSION=VERSION_US "${defs[@]}" \
            -I"$1/include" -isystem "$1/../conker/include" -isystem "$1/../conker/include/2.0L" \
            -isystem "$1/../conker/include/2.0L/PR" -c "$1/tests/interpolation_play.c" \
            -o "$1/build/rt64/interpolation_play-$width.o"
    done
    cmake -S "$1" -B "$1/build/rt64/game" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_COMPILER=clang -DPORT_64BIT=ON -DPORT_RT64_INPROC=ON
    cmake --build "$1/build/rt64/game" --target conker-play conker-play-check conker-play-probe conker-reads \
        test_play_graphics test_play_side test_play_surfaces test_play_cpuwrite test_draw_census test_side_replay test_widescreen_views test_wide_capacity --parallel "$2"
    ctest --test-dir "$1/build/rt64/game" -R "^(play_graphics|play_side|play_surfaces|play_cpuwrite|draw_census|widescreen_views)$" --output-on-failure
    cmake -S "$1" -B "$1/build/rt64/software" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang
    cmake --build "$1/build/rt64/software" --target conker-reads --parallel "$2"
' bash "$port" "$jobs"
ln -sfn game/conker-play "$out/conker-play"
echo "Built $out/conker-play, conker-live and conker-gbi-probe"
