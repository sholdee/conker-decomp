#!/usr/bin/env bash
# Usage (in the toolchain container): build-uopt.sh RECOMP_CHECKOUT OUTDIR
#   RECOMP_CHECKOUT: a clone of decompals/ido-static-recomp at tag v1.2, the release that the toolchain image
#   installs. OUTDIR gets OUTDIR/uopt, the IDO 5.3 optimizer with ecvt and fcvt (cvt.c), which -zdbug:5 needs.
# Example:
#   git clone -b v1.2 https://github.com/decompals/ido-static-recomp "$CONKER_WS/uopt-trace/recomp"
#   podman exec conker-tc bash "$PWD/tools/uopt-trace/build-uopt.sh" "$CONKER_WS/uopt-trace/recomp" "$CONKER_WS/uopt-trace"
# Only uopt is rebuilt. The other programs and the release's uopt stay as the image installs them.
set -euo pipefail
[ $# -eq 2 ] || { sed -n '2,4p' "$0"; exit 2; }
src=$(realpath "$1")
mkdir -p "$2"
out=$(realpath "$2")
here=$(dirname "$(realpath "$0")")
[ -f "$src/ido/5.3/usr/lib/uopt" ] || { echo "$src: no ido/5.3/usr/lib/uopt (not an ido-static-recomp checkout?)" >&2; exit 1; }

# The recompiler (and its disassembler library)
make -C "$src" VERSION=5.3 RELEASE=1 setup
# IRIX's uopt as C
"$src/build/recomp.elf" "$src/ido/5.3/usr/lib/uopt" > "$out/uopt_c.c"
# -O1 -g: a debugger can follow the optimizer's own code; the output is the same as at -O2 or -Os
gcc -c -O1 -g -fno-strict-aliasing -I "$src" -o "$out/uopt_c.o" "$out/uopt_c.c"
# The C library layer, with its two stopping stubs renamed out of the way of cvt.c's functions
gcc -c -O2 -fno-strict-aliasing -I "$src" -DIDO53 \
    -Dwrapper_ecvt=unused_wrapper_ecvt -Dwrapper_fcvt=unused_wrapper_fcvt \
    -o "$out/libc_impl.o" "$src/libc_impl.c"
gcc -c -O2 -I "$src" -DIDO53 -DPACKAGE_VERSION='"ido-static-recomp v1.2 + uopt-trace cvt.c"' -DDATETIME='"n/a"' \
    -o "$out/version_info.o" "$src/version_info.c"
gcc -c -O2 -fno-strict-aliasing -I "$src" -o "$out/cvt.o" "$here/cvt.c"
gcc -o "$out/uopt" "$out/uopt_c.o" "$out/libc_impl.o" "$out/version_info.o" "$out/cvt.o" -lm
rm -f "$out/uopt_c.c" "$out"/*.o
echo "$out/uopt"
