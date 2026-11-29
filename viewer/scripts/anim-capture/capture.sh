#!/usr/bin/env bash
# capture.sh: captures the player's bone matrices in the real game (tools/dyntrace) and writes the numbers that
# viewer/test/anim.test.ts compares with src/formats/anim/eval.ts.
#
#   viewer/scripts/anim-capture/capture.sh [SCENARIO] [INPUT] [FRAMES]
#   default: L4 walk 4600 (start in level 4, run the "walk" input script; every 64th frame is captured)
#
# Needs what tools/dyntrace/dyntrace.sh needs (podman, the toolchain image, baserom.us.z64, the submodules). The
# run's output (ROM, RAM dumps) stays in build/anim-capture (gitignored). The fixture holds only numbers that the
# game computed at run time (anim ids, frame times, root transforms, bone matrices), no ROM bytes.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../../.." && pwd)"
SCEN="${1:-L4}"
INPUT="${2:-walk}"
FRAMES="${3:-4600}"
OUT="$REPO/build/anim-capture"
export TOOLCHAIN_IMAGE="${TOOLCHAIN_IMAGE:-conker-tc}"
"$REPO/tools/dyntrace/dyntrace.sh" --probes "$HERE/probes.tsv" --input "$INPUT" --frames "$FRAMES" --jobs 1 --out "$OUT" "$SCEN"
node "$HERE/fixture.ts" "$OUT/events.tsv" "$SCEN" "$INPUT" "$FRAMES" > "$REPO/viewer/test/fixtures/anim-capture.json"
echo "wrote viewer/test/fixtures/anim-capture.json"
