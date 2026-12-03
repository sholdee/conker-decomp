#!/usr/bin/env bash
# Usage (in the toolchain container): trace.sh CONKER_DIR FILE.c VERSION OUTDIR UGEN
#   Compiles FILE.c as the Makefile compiles a game file (cfe, uopt and ugen with the flags that `cc -v` shows:
#   -O2 -g3 -mips2 -Olimit 3000), with UGEN, the ugen that build-ugen.sh makes, in place of the image's ugen.
#   CONKER_DIR is the conker/ folder of a repository copy; the include paths are taken from there.
#   VERSION is US, EU, DEBUG or ECTS. FILE.c is a file under CONKER_DIR/src, or the build's copy of it
#   (CONKER_DIR/build/<version>/src/...) when the file still has GLOBAL_ASM stubs.
#   OUTDIR gets ugen.trace (the trace, see patch_ugen.py) and ugen.s (ugen's assembly listing, as `cc -S`).
#   All paths absolute. Example: podman exec conker-tc bash "$PWD/tools/ugen-trace/trace.sh" "$PWD/conker" \
#     "$PWD/conker/src/game/Beam/BoltChain/boltchain.c" DEBUG "$CONKER_WS/ugen-trace/boltchain" "$CONKER_WS/ugen-trace/ugen"
set -uo pipefail
[ $# -eq 5 ] || { sed -n '2,11p' "$0"; exit 2; }
conker=$1; src=$2; version=$3; out=$4; ugen=$5
ido=/opt/ido/5.3
for p in "$conker" "$src" "$out" "$ugen"; do
    case "$p" in /*) ;; *) echo "$p: give an absolute path" >&2; exit 2;; esac
done
case "$version" in US|EU|DEBUG|ECTS) ;; *) echo "$version: give US, EU, DEBUG or ECTS" >&2; exit 2;; esac
# The file's own folder, for its local includes (the Makefile passes it for the build's copies)
rel=${src#"$conker"/}
case "$rel" in build/*/src/*) rel=${rel#build/*/} ;; esac
mkdir -p "$out" || exit 1
cd "$conker" || exit 1
rm -f "$out"/{symtab,cmdfile,ucode.B,ucode.O,symtab.out,ugen.G,ugen.s,ugen.trace,cfe.log,uopt.log}

"$ido/cfe" -D_MIPS_FPSET=16 -D_MIPS_ISA=2 -D_ABIO32=1 -D_MIPS_SIM=_ABIO32 -D_MIPS_SZINT=32 -D_MIPS_SZLONG=32 \
    -D_MIPS_SZPTR=32 -D__EXTENSIONS__ -DLANGUAGE_C -D_LANGUAGE_C -D__INLINE_INTRINSICS -Dsgi -D__sgi -Dunix -Dmips \
    -Dhost_mips -D__unix -D__host_mips -D_SVR4_SOURCE -D_MODERN_C -D_SGI_SOURCE -D__DSO__ -DSYSTYPE_SVR4 \
    -D_SYSTYPE_SVR4 -D_LONGLONG -D__mips=2 -I -I. -Iinclude -Iinclude/2.0L -Iinclude/2.0L/PR -Iinclude/libc \
    -Isrc/libultra/os -Isrc/libultra/audio -Isrc/libultra/io -Isrc "-I$(dirname "$rel")" -D_MIPSEB -DMIPSEB \
    -D__STDC__=1 -D_LANGUAGE_C -D_FINALROM -DF3DEX_GBI_2 -D_MIPS_SZLONG=32 "-DVERSION=VERSION_$version" "$src" \
    -Xv -D_CFE '-Amachine(mips)' '-Asystem(unix)' -Xwoff649,838 -non_shared -G 0 -std "-XS$out/symtab" \
    -Xcpluscomm -Xsigned -mips2 -EB -Xg3 -O2 "-Xcmd:$out/cmdfile" \
    > "$out/ucode.B" 2> "$out/cfe.log" || { echo "cfe failed:" >&2; tail -5 "$out/cfe.log" >&2; exit 1; }
cd "$out" || exit 1
"$ido/uopt" -G 0 -Olimit 3000 -mips2 -EB -g3 -O2 ucode.B ucode.O -t symtab symtab.out \
    > uopt.log 2>&1 || { echo "uopt failed:" >&2; tail -5 uopt.log >&2; exit 1; }
# -v: ugen writes each function's name to stderr, between the trace lines of the functions
UGEN_TRACE=1 "$ugen" -v -G 0 -mips2 -EB -g3 -O2 ucode.O -o ugen.G -l ugen.s -t symtab -temp ugen.tmp \
    > /dev/null 2> ugen.trace || { echo "ugen failed:" >&2; tail -5 ugen.trace >&2; exit 1; }
rm -f ugen.tmp
echo "$out/ugen.trace: $(grep -c '^end ' ugen.trace) functions"
