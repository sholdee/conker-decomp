#!/usr/bin/env bash
# Usage (in the toolchain container): build-ugen.sh RECOMP_CHECKOUT OUTDIR
#   RECOMP_CHECKOUT: a clone of decompals/ido-static-recomp at tag v1.2, the release that the toolchain image
#   installs. OUTDIR gets OUTDIR/ugen, IDO 5.3's code generator with the trace prints of patch_ugen.py.
# Example:
#   git clone -b v1.2 https://github.com/decompals/ido-static-recomp "$CONKER_WS/ugen-trace/recomp"
#   podman exec conker-tc bash "$PWD/tools/ugen-trace/build-ugen.sh" "$CONKER_WS/ugen-trace/recomp" "$CONKER_WS/ugen-trace"
# Without UGEN_TRACE in the environment the new ugen writes the same output as the image's ugen. Use it for
# traces only, never for the build, and do not commit the binary.
set -euo pipefail
[ $# -eq 2 ] || { sed -n '2,4p' "$0"; exit 2; }
src=$(realpath "$1")
mkdir -p "$2"
out=$(realpath "$2")
here=$(dirname "$(realpath "$0")")
[ -f "$src/ido/5.3/usr/lib/ugen" ] || { echo "$src: no ido/5.3/usr/lib/ugen (not an ido-static-recomp checkout?)" >&2; exit 1; }

# The recompiler (and its disassembler library)
make -C "$src" VERSION=5.3 RELEASE=1 setup
# IRIX's ugen as C. The release's Makefile gives ugen --conservative: ugen reads stack words that it never wrote.
"$src/build/recomp.elf" --conservative "$src/ido/5.3/usr/lib/ugen" > "$out/ugen_c.c"
python3 -I "$here/patch_ugen.py" "$out/ugen_c.c"
gcc -c -O1 -fno-strict-aliasing -I "$src" -o "$out/ugen_c.o" "$out/ugen_c.c"
gcc -c -O2 -fno-strict-aliasing -I "$src" -DIDO53 -o "$out/libc_impl.o" "$src/libc_impl.c"
gcc -c -O2 -I "$src" -DIDO53 -DPACKAGE_VERSION='"ido-static-recomp v1.2 + ugen-trace"' -DDATETIME='"n/a"' \
    -o "$out/version_info.o" "$src/version_info.c"
gcc -o "$out/ugen" "$out/ugen_c.o" "$out/libc_impl.o" "$out/version_info.o" -lm
rm -f "$out/ugen_c.c" "$out"/*.o
echo "$out/ugen"
