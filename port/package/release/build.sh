#!/usr/bin/env bash
# Build the Linux release programs in the release image (port/package/release/Containerfile, Ubuntu 22.04):
#
#     port/package/release/build.sh [--rom ROM] [--extracted DIR]
#
# Into port/build/release:
#   strict/conker              the 64-bit strict game (N64 mode), as the 64-bit Clang Release tree of port/ci.sh
#   rt64/libconker-gpu.so      RT64, as port/rt64/build.sh builds it
#   rt64/game/conker-play      the play game (RT64 in process). Its RUNPATH $ORIGIN/.. finds rt64/libconker-gpu.so.
#   front/presenter            the presenter, as port/front/build.sh builds it
#   rt64/conker-gbi-probe      a test program for port/tools/rt64gate.py. It does not ship.
#   MANIFEST.txt               the image, the commit and the SHA-256 of each program (and of the probe and the built
#                              game programs). Written last: a failed or stopped build leaves no manifest.
#
# The two game programs are release programs (ADR 0025). Their trees have the CMake option PORT_ROM_TABLES on. Then
# port/package/romrelease.py runs the ROM table tool on each, which sets its ROM-equal runs to zero, and the release
# search, which must find no run of 31 bytes or more outside the allow list. The program that the build wrote stays
# beside it as strict/conker-built and rt64/game/conker-play-built, and does not ship. romtables/ keeps the output of
# the tool and the search, with the tool's reports (addresses, sources and hashes; no game bytes). The variable pass of
# the tool reads the game's variables from strict/conker-built and strict/conker.map of the same build. The tool runs
# on the host (python3 and GNU objdump) and needs the US ROM and the extract of `make extract`: ROM and DIR, by default
# baserom.us.z64 and assets of the repository. Without them the script stops before it builds anything.
#
# The gated builds (port/build/rt64, port/build/front, the trees of port/ci.sh) are not touched. The release programs
# must pass the same exactness checks as the gated programs (strict replays and STATEs) before any release.
# The checks at the end: symcheck.py (the fast first check that every program runs on Ubuntu 22.04 and Debian 12),
# runcheck.py (no bytes of the game in a program), no path of this machine in a program, and loader.sh, the final word:
# the real loader of the pinned Ubuntu 22.04 image loads each program. RELEASE_JOBS sets the build jobs (default 4).
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
port=$(cd -- "$here/../.." && pwd)
repo=$(cd -- "$port/.." && pwd)
out="$port/build/release"
jobs=${RELEASE_JOBS:-4}
[[ $jobs =~ ^[1-9][0-9]*$ ]] || { echo "RELEASE_JOBS must be a positive integer" >&2; exit 2; }
rom=$repo/baserom.us.z64
extracted=$repo/assets
while (( $# )); do
    case $1 in
        --rom|--extracted) (( $# > 1 )) || { echo "$1 needs a path" >&2; exit 2; }
            if [[ $1 == --rom ]]; then rom=$2; else extracted=$2; fi
            shift 2 ;;
        *) echo "usage: port/package/release/build.sh [--rom ROM] [--extracted DIR]" >&2; exit 2 ;;
    esac
done
mkdir -p "$out"
exec 9>"$out/build.lock"
flock 9
# The manifest is written last, after every check. A failed or stopped build leaves none, so mixed outputs of two
# builds never look finished. It goes first, before any check can stop the build.
rm -f -- "$out/MANIFEST.txt" "$out/MANIFEST.txt.part"
# The release programs need the ROM and the extract (ADR 0025). Check them before an hour of building.
python3 -B "$port/package/romrelease.py" --rom "$rom" --extracted "$extracted" --sources || exit 1

# The image is tagged with a hash of the Containerfile and its SDL patch, as port/toolchain/run.sh does.
image_key=$(cat "$here/Containerfile" "$here/sdl2-no-xvnc.patch" | sha256sum | cut -c1-16)
image="conker-release:$image_key"
if ! podman image exists "$image"; then
    podman build -q --security-opt label=disable -t "$image" -f "$here/Containerfile" "$here" >/dev/null
fi
run=(podman run --rm --pull=never --network none --security-opt label=disable)

# 1. The RT64 source, with the pins and patches of port/rt64/build.sh and the same steps: the three emulator paths of
# ADR 0020 are never fetched, and only DXC's compiler is extracted. The pins are read from that script. The steps and
# the CMake options are copied, and port/tests/test_release_image.py compares them with the gated scripts.
pin=$(sed -n 's/^pin=\([0-9a-f]\{40\}\)$/\1/p' "$port/rt64/build.sh")
dxc_url=$(sed -n 's/^dxc_url=\(https:.*\)$/\1/p' "$port/rt64/build.sh")
dxc_sha256=$(sed -n 's/^dxc_sha256=\([0-9a-f]\{64\}\)$/\1/p' "$port/rt64/build.sh")
[[ -n $pin && -n $dxc_url && -n $dxc_sha256 ]] || { echo "cannot read the pins of port/rt64/build.sh" >&2; exit 1; }
# The key also holds this image's key, so a changed image builds RT64 in a new folder.
rt64_key=$("$port/rt64/patches.sh" key)
key=$(echo "$rt64_key $image_key" | sha256sum | cut -c1-16)
work="$out/rt64-$pin-$key"
src="$work/src"
if [[ ! -f "$work/prepared" ]]; then
    mkdir -p "$work"
    rm -rf -- "$src"
    git init -q "$src"
    git -C "$src" fetch --depth=1 --filter=blob:none https://github.com/rt64/rt64 "$pin"
    git -C "$src" sparse-checkout set --no-cone '/*' '!/src/contrib/mupen64plus-core' \
        '!/src/contrib/mupen64plus-win32-deps' '!/src/contrib/project64'
    git -C "$src" checkout --quiet --detach "$pin"
    git -C "$src" config --unset "remote.https://github.com/rt64/rt64.promisor"
    git -C "$src" config --unset "remote.https://github.com/rt64/rt64.partialclonefilter"
    git -C "$src" submodule update --init --depth=1 --jobs="$jobs" -- \
        src/contrib/{ddspp,hlslpp,im3d,imgui,implot,nativefiledialog-extended,plume,re-spirv,stb,xxHash}
    git -C "$src/src/contrib/plume" submodule update --init --depth=1 --jobs="$jobs" -- \
        contrib/{volk,VulkanMemoryAllocator,Vulkan-Headers}
    git -C "$src/src/contrib/re-spirv" submodule update --init --depth=1 -- external/SPIRV-Headers
    # libdxil.so, under Microsoft's proprietary terms, is never extracted, and the archive is deleted on every exit.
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
    "$port/rt64/patches.sh" apply "$src"
    git -C "$src/src/contrib/plume" apply "$port/rt64/plume-stencil.patch"
    touch "$work/prepared"
fi

# 2. RT64, with the CMake options of port/rt64/build.sh. The sources are mounted at neutral paths, so the library
# holds no path of this machine.
mkdir -p "$work/obj" "$out/rt64"
"${run[@]}" -v "$port/rt64:/live:ro" -v "$port/src:/src:ro" -v "$port/front:/front:ro" -v "$src:/upstream:ro" \
    -v "$work/obj:/obj" -v "$port/package/icon:/package/icon:ro" -e CC=clang -e CXX=clang++ "$image" bash -eu -c '
    cmake -S /upstream -B /obj -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DRT64_STATIC=ON -DRT64_SDL_WINDOW_VULKAN=ON -DRT64_PRIMITIVE_DEPTH_DELTA=ON \
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DCMAKE_PREFIX_PATH=/opt/sdl2 -DCONKER_LIVE_DIR=/live
    cmake --build /obj --target conker-gbi-probe conker-gpu menu_font_test --parallel "$1"
    /obj/menu_font_test
' bash "$jobs"
python3 -B "$port/tools/spirvcheck.py" "$work/obj/libconker-gpu.so"
cp -f "$work/obj/libconker-gpu.so" "$work/obj/conker-gbi-probe" "$out/rt64/"

# 3. The game programs, in the port's CMake. The repository is mounted at its own path, as port/toolchain/run.sh
# does (romdata.py asks git for the tracked files). The play game links build/rt64/libconker-gpu.so of the source
# tree (port/CMakeLists.txt). Inside this container that folder is the release library's folder. Outside, the gated
# build/rt64 stays as it is; the mount point is made if it is missing.
mkdir -p "$port/build/rt64"
mounts=(-v "$repo:$repo" -v "$out/rt64:$port/build/rt64:ro")
common=$(git -C "$repo" rev-parse --path-format=absolute --git-common-dir)
[[ ${common#"$repo"/} != "$common" ]] || mounts+=(-v "$common:$common:ro")
"${run[@]}" --userns=keep-id "${mounts[@]}" -w "$repo" -e HOME=/tmp -e PYTHONDONTWRITEBYTECODE=1 "$image" \
    bash -eu -c '
    port=$1 out=$2 jobs=$3
    clang --version | head -1
    # Clean trees, as port/ci.sh builds them.
    rm -rf "$out/strict" "$out/rt64/game"
    # The strict game for N64 mode: the 64-bit Clang Release tree of port/ci.sh. pointer_zexts checks the counts of
    # the rewrite against port/idoconv.txt, as ci.sh does for its 64-bit tree.
    cmake -S "$port" -B "$out/strict" -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_BUILD_TYPE=Release -DPORT_64BIT=ON \
        -DPORT_ROM_TABLES=ON
    cmake --build "$out/strict" --target conker test_zext_pointers --parallel "$jobs"
    ctest --test-dir "$out/strict" -R "^(pointer_zexts|zext_pointers)$" --no-tests=error --output-on-failure
    # The play game, with the targets and tests of port/rt64/build.sh.
    cmake -S "$port" -B "$out/rt64/game" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_COMPILER=clang -DPORT_64BIT=ON -DPORT_RT64_INPROC=ON -DPORT_ROM_TABLES=ON
    cmake --build "$out/rt64/game" --target conker-play conker-play-check conker-play-probe conker-reads \
        test_play_graphics test_play_side test_play_surfaces test_play_cpuwrite test_draw_census test_side_replay \
        test_widescreen_views test_wide_capacity \
        --parallel "$jobs"
    ctest --test-dir "$out/rt64/game" -R "^(play_graphics|play_side|play_surfaces|play_cpuwrite|draw_census|widescreen_views)$" \
        --no-tests=error \
        --output-on-failure
' bash "$port" "$out" "$jobs"

# 3b. The release programs (ADR 0025): the ROM table tool and the release search of romrelease.py, on the host. Both
# programs of the build move to *-built first, so no program that the tool did not make stays at a shipping path. If
# the tool or the search refuses one program, neither shipping path keeps a program, and no package can take one.
rm -rf -- "$out/romtables"
programs=(strict/conker rt64/game/conker-play)
for program in "${programs[@]}"; do
    mv -f -- "$out/$program" "$out/$program-built"
done
# The variable pass of the tool reads the game's variables from the strict conker of this build and its GNU ld
# map: the same commit and the same tree, and the tool stops if the two do not fit together.
game=(--game-elf "$out/strict/conker-built" --game-map "$out/strict/conker.map")
for program in "${programs[@]}"; do
    if ! python3 -B "$port/package/romrelease.py" --rom "$rom" --extracted "$extracted" --logs "$out/romtables" \
            "${game[@]}" "$out/$program-built" "$out/$program"; then
        for shipped in "${programs[@]}"; do
            rm -f -- "$out/$shipped"
        done
        echo "No release programs: the ROM table tool or the release search refused $program" >&2
        exit 1
    fi
done

# 4. The presenter, with the Dear ImGui pin of port/front/build.sh.
imgui=$(sed -n 's/^pin=\([0-9a-f]\{40\}\)$/\1/p' "$port/front/build.sh" | head -1)
imgui_sha256=$(sed -n 's/^sha256=\([0-9a-f]\{64\}\)$/\1/p' "$port/front/build.sh" | head -1)
[[ -n $imgui && -n $imgui_sha256 ]] || { echo "cannot read the ImGui pin of port/front/build.sh" >&2; exit 1; }
archive="$out/imgui-$imgui.tar.gz"
if [[ ! -f $archive ]]; then
    curl -fsSL --retry 3 -o "$archive.part" "https://codeload.github.com/ocornut/imgui/tar.gz/$imgui"
    mv "$archive.part" "$archive"
fi
echo "$imgui_sha256  $archive" | sha256sum -c -
rm -rf -- "$out/imgui-$imgui"
tar -xzf "$archive" -C "$out"
rm -rf -- "$out/front"
mkdir -p "$out/front"
"${run[@]}" -v "$port/front:/port/front:ro" -v "$port/rt64/live_title.h:/port/rt64/live_title.h:ro" \
    -v "$port/package/icon:/port/package/icon:ro" -v "$out/imgui-$imgui:/imgui:ro" -v "$out/front:/obj" \
    -e CXX=clang++ "$image" bash -eu -c '
    cmake -S /port/front -B /obj -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/opt/sdl2 -DIMGUI=/imgui
    cmake --build /obj --parallel "$1"
    ctest --test-dir /obj --output-on-failure
' bash "$jobs"

# 5. The checks. A program that fails one is deleted, so that no package can take it.
programs=("$out/strict/conker" "$out/rt64/game/conker-play" "$out/rt64/libconker-gpu.so" "$out/front/presenter")
if ! python3 -B "$here/symcheck.py" check "${programs[@]}"; then
    rm -f -- "${programs[@]}"
    echo "Deleted the release programs: the symbol check failed" >&2
    exit 1
fi
# The libraries hold no bytes of the game. romrelease.py searched the two game programs before.
if ! python3 -B "$here/runcheck.py" --rom "$rom" --extracted "$extracted" "${programs[@]}"; then
    rm -f -- "${programs[@]}"
    echo "Deleted the release programs: one holds bytes of the game" >&2
    exit 1
fi
own=(-e "$repo/")
[[ -z ${HOME:-} || ${HOME%/} == "" ]] || own+=(-e "${HOME%/}/")
found=$(grep -alF "${own[@]}" "${programs[@]}" || [[ $? == 1 ]])
if [[ -n $found ]]; then
    rm -f -- "${programs[@]}"
    echo "Deleted the release programs. A path of this machine was in:" "$found" >&2
    exit 1
fi
# loader.sh always checks the four programs of port/build/release at their package paths.
if ! "$here/loader.sh"; then
    rm -f -- "${programs[@]}"
    echo "Deleted the release programs: the loader of Ubuntu 22.04 refused one" >&2
    exit 1
fi
loader="conker-release-loader:$(sha256sum "$here/Loader.Containerfile" | cut -c1-16)"
# A command that fails inside the text of an echo does not stop the script. So each field is a variable first: the
# script then stops without a MANIFEST.txt.
row() {  # row FILE [NOTE]
    local sum size
    sum=$(sha256sum < "$1" | cut -c1-64)
    size=$(stat -c %s "$1")
    echo "$sum $size ${1#"$out/"}${2:-}"
}
{
    id=$(podman image inspect "$image" --format '{{.Id}}')
    echo "image $image $id"
    id=$(podman image inspect "$loader" --format '{{.Id}}')
    echo "loader $loader $id"
    commit=$(git -C "$repo" rev-parse HEAD)
    changes=$(git -C "$repo" status --porcelain)
    echo "commit $commit${changes:+ (with local changes)}"
    for program in "${programs[@]}"; do
        row "$program"
    done
    row "$out/rt64/conker-gbi-probe" " (test only, not shipped)"
    for built in "$out/strict/conker-built" "$out/strict/conker.map" "$out/rt64/game/conker-play-built"; do
        row "$built" " (the build, not shipped)"
    done
} > "$out/MANIFEST.txt.part"
mv -- "$out/MANIFEST.txt.part" "$out/MANIFEST.txt"
cat "$out/MANIFEST.txt"
echo "Built the release programs in $out"
