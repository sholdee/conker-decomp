#!/usr/bin/env bash
# Test the Conker GBI's vertex rules against microcodes 0, 1, 4 and 5 of the user's ROM.
#
#     port/rt64/conker/test/run.sh ROM [CASES_PER_FORM] [SEED]
#
# Builds the probe with the RT64 toolchain image (port/rt64/Containerfile, no network) and the viewer's
# RSP machine (viewer/scripts/build-wasm.sh) when it is missing, then runs test_ucode.ts with Node.
# Outputs go to port/build/rt64-conker-test. The probe is static, so it runs on the host.
#
# If port/rt64/build.sh has built conker-gbi-probe (or RT64_PROBE names one), the test also runs the tasks
# through RT64's interpreter with the Conker GBI. The probe needs no Vulkan device.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
repo=$(cd -- "$here/../../../.." && pwd)
rom=$(realpath "${1:?usage: run.sh ROM [CASES_PER_FORM] [SEED]}")
out="$repo/port/build/rt64-conker-test"
mkdir -p "$out"

wasm="$repo/viewer/src/wasm/conker_gfx.wasm"
[[ -f $wasm ]] || "$repo/viewer/scripts/build-wasm.sh"

image=$(podman build --quiet -f "$repo/port/rt64/Containerfile" "$repo/port/rt64")
podman run --rm --pull=never --network none --security-opt label=disable \
    -v "$repo/port:/port:ro" -v "$out:/out" "$image" bash -eu -c '
    flags="-O2 -Wall -Wextra -Werror"
    clang -std=c11 $flags -c /port/src/picture/geometry.c -o /out/geometry.o
    clang++ -std=c++17 $flags -c /port/rt64/conker/rt64_conker_ucode.cpp -o /out/rt64_conker_ucode.o
    clang++ -std=c++17 $flags -c /port/rt64/conker/test/ucode_probe.cpp -o /out/ucode_probe.o
    clang++ -static /out/ucode_probe.o /out/rt64_conker_ucode.o /out/geometry.o -o /out/ucode_probe
    clang++ -std=c++17 $flags -static /port/rt64/conker/test/test_tri4.cpp /out/rt64_conker_ucode.o -o /out/test_tri4
    clang++ -std=c++17 $flags -static -I /port/rt64/conker/test/stand_in /port/rt64/conker/test/test_start.cpp -o /out/test_start
'
"$out/test_tri4"
"$out/test_start"
rt64=${RT64_PROBE:-$repo/port/build/rt64/conker-gbi-probe}
if [[ -x $rt64 ]]; then
    # glibc fills each new allocation with 254. A field that the sample path
    # leaves unset, such as the scratch queue's debugger camera, then fails.
    MALLOC_PERTURB_=254 "$rt64" --groups "$rom"
    node "$here/test_ucode.ts" "$wasm" "$rom" "$out/ucode_probe" "${2:-40}" "${3:-1}" "$rt64"
else
    echo "No conker-gbi-probe: run port/rt64/build.sh for the RT64 column"
    node "$here/test_ucode.ts" "$wasm" "$rom" "$out/ucode_probe" "${2:-40}" "${3:-1}"
fi
