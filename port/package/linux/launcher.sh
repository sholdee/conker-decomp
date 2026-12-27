#!/usr/bin/env bash
# Build the native launcher of the AppImage, for the oldest Linux systems that v1 supports (glibc 2.35):
#
#     port/package/linux/launcher.sh
#
# Into port/build/release/launcher:
#   sloprano64      the launcher (port/launcher) with its static SDL: the controller, the sound, the message windows
#   MANIFEST.txt    the image, the commit and the SHA-256 of the launcher. Written last: a failed build leaves none.
#
# Run port/package/release/build.sh first: it makes the release image and the game programs. This build is small. It
# has an image of its own (Containerfile.launcher), because the SDL of the release image has no sound and no udev.
# The sources are mounted at neutral paths, so the launcher holds no path of this machine. The container has no
# network, no display and no input devices, and SDL's dummy drivers. The launcher's own tests that need no Python run
# in it. Then symcheck.py checks that the launcher runs on Ubuntu 22.04 and Debian 12. LAUNCHER_JOBS sets the build
# jobs (default 4).
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
port=$(cd -- "$here/../.." && pwd)
repo=$(cd -- "$port/.." && pwd)
out="$port/build/release/launcher"
jobs=${LAUNCHER_JOBS:-4}
[[ $jobs =~ ^[1-9][0-9]*$ ]] || { echo "LAUNCHER_JOBS must be a positive integer" >&2; exit 2; }
(( $# == 0 )) || { echo "usage: port/package/linux/launcher.sh" >&2; exit 2; }
mkdir -p "$out"
exec 9>"$out/build.lock"
flock 9
rm -f -- "$out/MANIFEST.txt" "$out/MANIFEST.txt.part" "$out/sloprano64"

# The tag of the release image is that of port/package/release/build.sh.
release="$port/package/release"
sources=("$release/Containerfile" "$release/sdl2-no-xvnc.patch")
base="conker-release:$(cat "${sources[@]}" | sha256sum | cut -c1-16)"
podman image exists "$base" || { echo "no release image $base: run port/package/release/build.sh first" >&2; exit 1; }
image="conker-release-launcher:$(cat "${sources[@]}" "$here/Containerfile.launcher" | sha256sum | cut -c1-16)"
if ! podman image exists "$image"; then
    podman build -q --pull=never --security-opt label=disable --build-arg "BASE=localhost/$base" -t "$image" \
        -f "$here/Containerfile.launcher" "$release" >/dev/null
fi
rm -rf -- "$out/obj"
mkdir -p "$out/obj"
podman run --rm --init --pull=never --network none --security-opt label=disable \
    -v "$port/launcher:/port/launcher:ro" -v "$port/front:/port/front:ro" \
    -v "$port/package/icon:/port/package/icon:ro" -v "$port/textures:/port/textures:ro" -v "$out/obj:/obj" \
    -e SDL_AUDIODRIVER=dummy -e SDL_VIDEODRIVER=dummy "$image" bash -eu -c '
    # The std::stable_sort of GCC 12 calls std::get_temporary_buffer, which it marks as deprecated, and Clang 18 warns
    # about that in the header of the library. Our own code calls no deprecated function: the image of
    # port/launcher/sdl builds it with -Werror and a newer library.
    cmake -S /port/launcher -B /obj -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++ \
        -DCMAKE_CXX_FLAGS=-Wno-error=deprecated-declarations \
        -DCMAKE_PREFIX_PATH=/opt/sdl2-launcher -DBUILD_TESTING=OFF
    cmake --build /obj --parallel "$1"
    ctest --test-dir /obj --no-tests=error --output-on-failure
' bash "$jobs"

built="$out/obj/play/sloprano64"
[[ -f $built ]] || { echo "the build made no launcher with SDL ($built)" >&2; exit 1; }
python3 -B "$port/package/release/symcheck.py" check "$built"
own=(-e "$repo/")
[[ -z ${HOME:-} || ${HOME%/} == "" ]] || own+=(-e "${HOME%/}/")
if grep -qaF "${own[@]}" "$built"; then
    echo "a path of this machine is in $built" >&2
    exit 1
fi
install -m755 "$built" "$out/sloprano64"
{
    echo "image $image $(podman image inspect "$image" --format '{{.Id}}')"
    changes=$(git -C "$repo" status --porcelain)
    echo "commit $(git -C "$repo" rev-parse HEAD)${changes:+ (with local changes)}"
    echo "$(sha256sum "$out/sloprano64" | cut -c1-64) $(stat -c %s "$out/sloprano64") sloprano64"
} > "$out/MANIFEST.txt.part"
mv -- "$out/MANIFEST.txt.part" "$out/MANIFEST.txt"
cat "$out/MANIFEST.txt"
