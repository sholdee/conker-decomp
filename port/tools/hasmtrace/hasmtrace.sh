#!/usr/bin/env bash
# Which hand-written routines run in the attract mode (port/docs/research/hasm-equiv.md).
#
#   port/tools/hasmtrace/hasmtrace.sh [--frames 2400] [--emumode 1] [--out build/hasmtrace]
#
# Needs: the US ROM at baserom.us.z64, the matching build's ELF (conker/build/conker.us.elf: make extract,
# make -C conker extract, make -C conker), the toolchain container conker-tc (for objdump) and the image
# conker-emu-dyntrace (tools/dyntrace builds it). The script builds the image conker-emu-hasmtrace from
# Containerfile when it is missing. xvfb-run must not be the container's first process (it then waits forever). Every output stays under --out, which git ignores.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../../.." && pwd)"
FRAMES=2400 EMUMODE=1 OUT="$REPO/build/hasmtrace" SET=hasm
while [ $# -gt 0 ]; do
  case "$1" in
    --frames) FRAMES="$2"; shift 2 ;;
    --emumode) EMUMODE="$2"; shift 2 ;;
    --out) OUT="$2"; shift 2 ;;
    --set) SET="$2"; shift 2 ;;  # hasm: the routines (routines.tsv); c: their C callers (ccallers.tsv), into OUT/c
    *) echo "unknown option $1" >&2; exit 2 ;;
  esac
done
mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"
python3 "$HERE/entries.py" --out "$OUT"
podman image exists conker-emu-hasmtrace || podman build -t conker-emu-hasmtrace -f "$HERE/Containerfile" "$HERE"
LIST=routines.tsv RUN="$OUT"
if [ "$SET" = c ]; then LIST=ccallers.tsv RUN="$OUT/c"; mkdir -p "$RUN"; fi
cp "$REPO/baserom.us.z64" "$OUT/rom.z64"
podman run --rm --network none --userns=keep-id --security-opt label=disable -v "$OUT:/out" \
  -v "$HERE:/hasmtrace:ro" -v "$REPO/tools/dyntrace:/dyntrace:ro" -w /opt/m64p conker-emu-hasmtrace bash -c \
  "timeout 7200 xvfb-run -a -s '-screen 0 640x480x24' python3 /hasmtrace/hasmtrace.py run /out/rom.z64 /out/$LIST /out${RUN#"$OUT"} \
     --frames $FRAMES --emumode $EMUMODE" 2>&1 | tee "$RUN/emu.log" | grep -E '^(frame|hasmtrace)'
rm -f "$OUT/rom.z64"
if [ "$SET" = hasm ]; then python3 "$HERE/hasmtrace.py" report "$OUT"; fi
