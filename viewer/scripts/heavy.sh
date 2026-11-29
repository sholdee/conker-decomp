#!/usr/bin/env bash
# Runs a ROM-heavy command (vitest, coverage, screenshots) with two guards, so that many agents can
# work in parallel without exhausting RAM:
#   1. a machine-wide slot: at most $CONKER_HEAVY_SLOTS (default 4) heavy commands run at once;
#      the others wait for a free slot.
#   2. a memory cap ($CONKER_HEAVY_MEM, default 6G) on the command's cgroup: a runaway test is killed
#      on its own instead of taking the desktop down.
# Usage: scripts/heavy.sh npx vitest run test/models.test.ts
set -euo pipefail
slots=${CONKER_HEAVY_SLOTS:-4}
mem=${CONKER_HEAVY_MEM:-6G}
dir=/tmp/conker-heavy
mkdir -p "$dir"
while :; do
  for i in $(seq 1 "$slots"); do
    exec {fd}>"$dir/slot$i"
    if flock -n "$fd"; then
      # The slot stays held while the command runs (the fd is inherited and closed at exit).
      exec systemd-run --user --scope -q -p MemoryMax="$mem" -p MemorySwapMax=0 -- "$@"
    fi
    exec {fd}>&-
  done
  sleep 2
done
