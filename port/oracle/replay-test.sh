#!/usr/bin/env bash
# replay-test.sh: the completeness test of a recording (README.md, "Replay").
#
# It records the scenario with record.sh (the reference timing), then replays the recording twice in the same
# test ROM under other timing: once with the core's RandomizeInterrupt on, once with the cached interpreter
# (R4300Emulator 1) in place of the dynamic recompiler. In replay mode the trace code gives the game the
# recording's inputs in place of the real reads. The test passes if each replay gives the recording's
# main-thread records again: every STATE record (less the host's frame number), and every input record in the
# same order. If a replay differs, dump.py --replay-check prints the first record that differs and the input
# before it; if the replay stopped, the input record where it stopped and why.
#
# Usage: port/oracle/replay-test.sh [options] SCENARIO
#   SCENARIO, --frames N, --input LIST, --out DIR: as record.sh
#   --recording FILE   replay FILE (a recording of the test ROM in DIR) instead of recording the scenario
# Writes OUT/<scenario>.orc, OUT/<scenario>.replay-ri.orc and OUT/<scenario>.replay-cached.orc (.FAILED.orc for a
# replay that did not complete). Exit status: 0 when both replays pass, else 1.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
OUT="$REPO/build/oracle"
SCEN=""
REC=""
ARGS=()
SCARGS=()

die() { echo "replay-test: $*" >&2; exit 2; }

while [ $# -gt 0 ]; do
  case "$1" in
    --frames) ARGS+=(--frames "$2"); shift 2 ;;
    --input) SCARGS+=(--input "$2"); shift 2 ;;
    --out) OUT="$(realpath -m "$2")"; shift 2 ;;
    --recording) REC="$(realpath "$2")"; shift 2 ;;
    -h|--help) sed -n '2,/^set -euo/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 0 ;;
    attract|L[0-9]*) [ -z "$SCEN" ] || die "one scenario at a time"; SCEN="$1"; shift ;;
    *) die "unknown argument: $1 (see --help)" ;;
  esac
done
[ -n "$SCEN" ] || die "name a scenario (see --help)"

if [ -z "$REC" ]; then
  "$HERE/record.sh" "$SCEN" "${SCARGS[@]}" "${ARGS[@]}" --reuse --out "$OUT" || die "the recording failed"
  REC="$OUT/$SCEN.orc"
  cp "$REC" "$OUT/$SCEN.recorded.orc"  # record.sh --replay names its output <scenario>.replay.orc
  REC="$OUT/$SCEN.recorded.orc"
fi

FAILED=0
for variant in ri cached; do
  case "$variant" in
    ri) TIMING=(--randomize-interrupt 1) ;;
    cached) TIMING=(--emumode 1) ;;
  esac
  rm -f "$OUT/$SCEN.replay-$variant.orc" "$OUT/$SCEN.replay-$variant.FAILED.orc"
  "$HERE/record.sh" "$SCEN" "${SCARGS[@]}" --out "$OUT" --replay "$REC" "${TIMING[@]}" || true
  if [ -f "$OUT/$SCEN.replay.orc" ]; then
    out="$OUT/$SCEN.replay-$variant.orc"; mv "$OUT/$SCEN.replay.orc" "$out"
  elif [ -f "$OUT/$SCEN.replay.FAILED.orc" ]; then
    out="$OUT/$SCEN.replay-$variant.FAILED.orc"; mv "$OUT/$SCEN.replay.FAILED.orc" "$out"
  else
    echo "== replay $variant (${TIMING[*]}): no output, see $OUT/runs/$SCEN.replay/emu.log"; FAILED=$((FAILED + 1)); continue
  fi
  echo "== replay $variant (${TIMING[*]}):"
  python3 "$HERE/dump.py" --replay-check "$REC" "$out" || FAILED=$((FAILED + 1))
done
[ "$FAILED" = 0 ] || { echo "replay-test: $FAILED replay(s) did not give the recording again" >&2; exit 1; }
echo "replay-test: PASS ($SCEN)"
