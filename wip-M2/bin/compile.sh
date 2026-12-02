#!/bin/bash
# the permuter's compile, plus: a form whose jump table differs from the ROM's is no form (exit 1)
/opt/ido/5.3/cc -c -32 -G 0 -Xcpluscomm -signed -nostdinc -non_shared -Wab,-r4300_mul -D_LANGUAGE_C -D_FINALROM -DF3DEX_GBI_2 -D_MIPS_SZLONG=32 -woff 649,838 -w -O2 -g3 -Olimit 3000 -mips2 -o32 -o "$3" "$1" || exit 1
python3 "$(dirname "$0")/jtcheck.py" "$3" || { rm -f "$3"; exit 1; }
