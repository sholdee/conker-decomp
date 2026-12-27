#!/usr/bin/env bash
# Build the AppImage runtime of the package from source, without Zstandard:
#
#     port/package/linux/runtime.sh
#
# Into port/build/release/runtime:
#   sources/               what appimage.py packs into the source archive beside the AppImage: the three upstream
#                          archives, and the files of port/package/linux/runtime-source
#   runtime-x86_64         the program at the start of the AppImage
#   runtime-x86_64.debug   its symbols, for the names of a run that appimage.py finds
#   runtime.map            its link map
#   packages.txt           the packages of the build image
#   MANIFEST.txt           the image, the commit and the SHA-256 of the runtime and of each source. Written last.
#
# The AppImage project's own runtime holds two tables of Zstandard (ML_base and ML_bits) whose bytes also stand in the
# ROM, and a package holds no such bytes. So this build leaves Zstandard out.
#
# The runtime links libfuse (LGPL 2.1) statically, so a player must be able to change libfuse and to link the runtime
# again (section 6 of that license). So the build here uses nothing but sources/ and the image of its
# Containerfile, in a container without network: each build shows that the archive is enough. Only the image and the
# three downloads need the network, once. The build runs no program of ours and reads no game file.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
repo=$(cd -- "$here/../../.." && pwd)
out="$repo/port/build/release/runtime"
downloads="$repo/port/build/release/runtime-downloads"
(( $# == 0 )) || { echo "usage: port/package/linux/runtime.sh" >&2; exit 2; }
mkdir -p "$out" "$downloads"
exec 9>"$out/build.lock"
flock 9
rm -rf -- "$out"/{MANIFEST.txt,MANIFEST.txt.part,runtime-x86_64,runtime-x86_64.debug,runtime.map,packages.txt,sources}

fetch() { # NAME URL
    [[ ! -f $downloads/$1 ]] || return 0
    curl -fsSL --retry 3 -o "$downloads/$1.part" "$2"
    mv -- "$downloads/$1.part" "$downloads/$1"
}
fetch type2-runtime-20251108.tar.gz https://github.com/AppImage/type2-runtime/archive/refs/tags/20251108.tar.gz
fetch fuse-3.15.0.tar.xz https://github.com/libfuse/libfuse/releases/download/fuse-3.15.0/fuse-3.15.0.tar.xz
fetch squashfuse-0.5.2.tar.gz https://github.com/vasi/squashfuse/archive/0.5.2.tar.gz
mkdir "$out/sources"
cp "$here"/runtime-source/* "$out/sources/"
(cd "$downloads" && sha256sum -c "$out/sources/SHA256SUMS") >&2
cp "$downloads"/*.tar.* "$out/sources/"

image="conker-appimage-runtime:$(sha256sum "$here/runtime-source/Containerfile" | cut -c1-16)"
if ! podman image exists "$image"; then
    podman build -q --security-opt label=disable -t "$image" -f "$here/runtime-source/Containerfile" \
        "$here/runtime-source" >/dev/null
fi
podman run --rm --init --pull=never --network none --security-opt label=disable -v "$out/sources:/source:ro" \
    -v "$out:/out" "$image" sh /source/build.sh /out > "$out/build.log" 2>&1 \
    || { tail -40 "$out/build.log" >&2; exit 1; }
(cd "$out" && sha256sum runtime-x86_64) > "$out/sources/RUNTIME-SHA256"
{
    echo "image $image $(podman image inspect "$image" --format '{{.Id}}')"
    changes=$(git -C "$repo" status --porcelain)
    echo "commit $(git -C "$repo" rev-parse HEAD)${changes:+ (with local changes)}"
    (cd "$out" && for f in runtime-x86_64 sources/*; do
        echo "$(sha256sum "$f" | cut -c1-64) $(stat -c %s "$f") $f"
    done)
} > "$out/MANIFEST.txt.part"
mv -- "$out/MANIFEST.txt.part" "$out/MANIFEST.txt"
cat "$out/MANIFEST.txt"
