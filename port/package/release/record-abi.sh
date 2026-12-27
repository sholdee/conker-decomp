#!/usr/bin/env bash
# Print the version rows of abi.tsv from the target systems' own libraries:
#
#     port/package/release/record-abi.sh > rows.tsv
#
# Each target is its official container image, pinned by digest. The libraries are copied out of a container without
# network and read by symcheck.py record. Replace the versions rows of abi.tsv with the output when a target changes.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
# The targets (distributions from about 2022): the same digests as loadcheck.sh.
source "$here/targets.sh"
libs=(ld-linux-x86-64.so.2 libc.so.6 libm.so.6 libstdc++.so.6 libgcc_s.so.1 libz.so.1)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
for target in "${!TARGETS[@]}"; do
    mkdir "$tmp/$target"
    podman run --rm --network none --security-opt label=disable --userns=keep-id -v "$tmp/$target:/out" \
        "${TARGETS[$target]}" sh -eu -c 'for lib in "$@"; do cp -L "/lib/x86_64-linux-gnu/$lib" /out/; done' sh "${libs[@]}"
    python3 -B "$here/symcheck.py" record "$target" "${libs[@]/#/$tmp/$target/}"
done | sort
