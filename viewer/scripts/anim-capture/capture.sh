#!/usr/bin/env bash
# capture.sh: captures bone matrices in the real game (tools/dyntrace) and writes the numbers that
# viewer/test/anim.test.ts compares with src/formats/anim/eval.ts.
#
#   viewer/scripts/anim-capture/capture.sh
#
# Three runs (probes.tsv; about 3 minutes in all):
#   walk    L4, the "walk" input, 4600 frames: the player every 64th frame, and every actor and AnimInstance model
#           (bank 0A) whose clip has flag 0x80, 0x20 or 0x10, once per clip quarter.
#   force   L4, the "stand" input, 3800 frames, with force.tsv: the player plays Conker's six 0x10 clips in turn.
#   levels  L25, the "walk" input, 2400 frames (MODEL_RAPTOR_RED, 0xA5, there has the only 0x20 clips that a survey of 33 levels reached).
#
# Needs what tools/dyntrace/dyntrace.sh needs (podman, the toolchain image, baserom.us.z64, the submodules). The
# runs' output (ROM, RAM dumps, the raw matrices in events.tsv) stays in build/anim-capture (gitignored). The
# fixture holds only run-time inputs (anim ids, frame times, root transforms, bone commands) and one hash per bone
# matrix; no ROM bytes and no decoded values.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../../.." && pwd)"
OUT="$REPO/build/anim-capture"
DT="$REPO/tools/dyntrace/dyntrace.sh"
export TOOLCHAIN_IMAGE="${TOOLCHAIN_IMAGE:-conker-tc}"
mkdir -p "$OUT"
cat "$HERE/probes.tsv" "$HERE/force.tsv" > "$OUT/force-probes.tsv"
"$DT" --probes "$HERE/probes.tsv" --input walk --frames 4600 --jobs 1 --out "$OUT/walk" L4
"$DT" --probes "$OUT/force-probes.tsv" --input stand --frames 3800 --jobs 1 --out "$OUT/force" L4
"$DT" --probes "$HERE/probes.tsv" --input walk --frames 2400 --jobs 1 --out "$OUT/levels" L25
node "$HERE/fixture.ts" "walk=$OUT/walk/events.tsv:walk:4600" "force=$OUT/force/events.tsv:stand:3800" \
  "levels=$OUT/levels/events.tsv:walk:2400" > "$REPO/viewer/test/fixtures/anim-capture.json"
echo "wrote viewer/test/fixtures/anim-capture.json"
