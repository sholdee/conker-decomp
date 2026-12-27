#!/usr/bin/env bash
# Link three programs again, with a link map for tables.py and windows.py. Their builds write none. The game programs
# of the package write their own maps (windows.py, RELEASE).
# Run it in the container: port/toolchain/windows/run.sh port/package/maps.sh
# The new file must equal the built one: the programs hold no link time (port/toolchain/windows). MAP.sha256 then names
# the SHA-256 of the program and of its map, and windows.py takes the map only for a program with those bytes. So the
# map stays good when a later step links the same program again. One run works at a time (package-maps/lock). It links
# in a folder of its own and publishes a map only if the built program is still the one of its link.
set -euo pipefail
build=$(cd -- "$(dirname -- "$0")/../build" && pwd)
mkdir -p "$build/package-maps"
exec 9>"$build/package-maps/lock"
flock 9
own=$(mktemp -d "$build/package-maps/.link-XXXXXXXX")
trap 'rm -rf -- "$own"' EXIT
hash() { sha256sum < "$1" | cut -c1-64; }
# Stop if the built program is no longer the one of the link.
same() {
    [[ $(hash "$(readlink -f "$build/$path")") == "$(hash "$new")" ]] && return
    echo "$program: another build replaced it during this run. Run this script again" >&2
    exit 1
}
for path in rt64/conker-gpu.dll front/windows/presenter.exe launcher-windows/play/sloprano64.exe; do
    program=${path##*/}
    built=$(readlink -f "$build/$path")
    # The build folder of the program is the nearest folder above it with a build.ninja.
    dir=$(dirname "$built")
    while [[ ! -f $dir/build.ninja ]]; do
        if [[ $dir == / ]]; then
            echo "$program: no folder above $built holds a build.ninja: build it first" >&2
            exit 1
        fi
        dir=$(dirname "$dir")
    done
    cd "$dir"
    output=${built#"$dir"/}
    # The output name stays the same, because a DLL holds its own name.
    link=$(ninja -t commands "$output" | grep -- " -o $output " | tail -1 | sed 's/^: && //; s/ && .*$//')
    new=$own/$program map=$own/$program.map public=$build/package-maps/$program.map
    named=' -o "$new" -Wl,-Map="$map" '
    eval "${link/ -o $output /"$named"}"
    # A map that is there stays: windows.py takes it only for a program with the bytes of its hash.
    if ! cmp "$new" "$built" >&2; then
        echo "$program: the new link differs from the built file. Build it again" >&2
        exit 1
    fi
    { hash "$new"; hash "$map"; } > "$map.sha256"
    same
    mv -f -- "$map" "$public"
    mv -f -- "$map.sha256" "$public.sha256"
    same  # A build in the moment of the move: the map is old already.
    echo "$program: map written"
done
