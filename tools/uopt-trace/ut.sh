#!/usr/bin/env bash
# Usage (in the toolchain container): ut.sh FILE.c OUTDIR MODE UOPT
#   Runs IDO 5.3's front end (cfe) and global optimizer (uopt) on one preprocessed C file, with the phase flags
#   that cc gives them for a game file (conker/Makefile: -O2 -g3 -mips2 -Olimit 3000), and writes uopt's
#   listing to OUTDIR/uoptlist. MODE 6: the colouring log. MODE 5: the live ranges with their priorities.
#   UOPT: the uopt that build-uopt.sh makes. The image's /opt/ido/5.3/uopt stops at the first number it prints
#   with ecvt: at once in mode 5, at the end of the file in mode 6 (the listing then lacks its last part).
#   All paths absolute. Example: podman exec conker-tc bash "$PWD/tools/uopt-trace/ut.sh" \
#     "$CONKER_WS/idiom/targets/FUNC/base.c" "$CONKER_WS/uopt-trace/FUNC-5" 5 "$CONKER_WS/uopt-trace/uopt"
set -uo pipefail
[ $# -eq 4 ] || { sed -n '2,9p' "$0"; exit 2; }
src=$1; out=$2; mode=$3; uopt=$4
ido=/opt/ido/5.3
for p in "$src" "$out" "$uopt"; do
    case "$p" in /*) ;; *) echo "$p: give an absolute path" >&2; exit 2;; esac
done
mkdir -p "$out" && cd "$out" || exit 1
rm -f uoptlist symtab symtab.out cmdfile ucode.B ucode.O cfe.log uopt.log

# The cfe command line is the one `cc -v` prints for the Makefile's game rule, with our own file names
"$ido/cfe" -D_MIPS_FPSET=16 -D_MIPS_ISA=2 -D_ABIO32=1 -D_MIPS_SIM=_ABIO32 -D_MIPS_SZINT=32 -D_MIPS_SZLONG=32 \
    -D_MIPS_SZPTR=32 -D__EXTENSIONS__ -DLANGUAGE_C -D_LANGUAGE_C -D__INLINE_INTRINSICS -Dsgi -D__sgi -Dunix -Dmips \
    -Dhost_mips -D__unix -D__host_mips -D_SVR4_SOURCE -D_MODERN_C -D_SGI_SOURCE -D__DSO__ -DSYSTYPE_SVR4 \
    -D_SYSTYPE_SVR4 -D_LONGLONG -D__mips=2 -I -D_MIPSEB -DMIPSEB -D__STDC__=1 -D_LANGUAGE_C -D_FINALROM \
    -DF3DEX_GBI_2 -D_MIPS_SZLONG=32 "$src" -Xv -D_CFE '-Amachine(mips)' '-Asystem(unix)' -Xwoff649,838 \
    -non_shared -G 0 -std "-XS$out/symtab" -Xcpluscomm -Xsigned -mips2 -EB -Xg3 -O2 "-Xcmd:$out/cmdfile" \
    > ucode.B 2> cfe.log || { echo "cfe failed:" >&2; tail -5 cfe.log >&2; exit 1; }
# uopt as cc runs it, plus the listing: -l FILE names it, -zdbug:N chooses what it holds
"$uopt" -G 0 -Olimit 3000 -mips2 -EB -g3 -O2 ucode.B ucode.O -t "$out/symtab" symtab.out \
    -l uoptlist "-zdbug:$mode" > uopt.log 2>&1 || { echo "uopt failed:" >&2; tail -5 uopt.log >&2; exit 1; }
echo "$out/uoptlist: $(wc -c < uoptlist) bytes"
