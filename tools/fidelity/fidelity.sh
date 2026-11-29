#!/usr/bin/env bash
# fidelity.sh: capture reference frames of the real game for the renderer fidelity check (README.md).
#
# It builds a test ROM with the capture code (tools/dyntrace/dyntrace.sh --build-only with fidelity.tsv and
# fidelity.c), then boots it once per run of the scenes file in the reference emulator: mupen64plus with an LLE
# RSP plugin (cxd4), which runs the game's own graphics microcode, and a software RDP plugin (angrylion-rdp-plus).
# For each scene it saves the frame buffer, the Z buffer and a copy of RDRAM (fidrun.py).
#
# Usage: tools/fidelity/fidelity.sh [options] [RUN...]
#   RUN            ids of the runs of the scenes file to capture (default: all)
#   --scenes FILE  the scenes (default tools/fidelity/scenes.json)
#   --out DIR      output directory (default build/fidelity); inside the repository only under build/
#   --jobs N       emulator runs at the same time (default 3)
#   --reuse        keep the ROM of an earlier run (OUT/build/dyntrace.z64)
#   --rebuild      build the container images again, even if they exist
# Environment: CONTAINER_ENGINE (podman or docker), TOOLCHAIN_IMAGE (default conker),
#   EMU_IMAGE (default conker-emu-fidelity, from tools/fidelity/Containerfile).
#
# Everything goes to OUT: the ROM, the frames and the RDRAM copies. Never commit them: they are game data.
set -euo pipefail

REPO="$(cd "$(dirname "$0")/../.." && pwd)"
HERE="$REPO/tools/fidelity"
OUT="$REPO/build/fidelity"
SCENES="$HERE/scenes.json"
JOBS=3
REUSE=0
REBUILD=()
RUNS=()

die() { echo "fidelity: $*" >&2; exit 2; }

while [ $# -gt 0 ]; do
  case "$1" in
    --scenes) SCENES="$(realpath "$2")"; shift 2 ;;
    --out) OUT="$(realpath -m "$2")"; shift 2 ;;
    --jobs) JOBS="$2"; shift 2 ;;
    --reuse) REUSE=1; shift ;;
    --rebuild) REBUILD=(--rebuild); shift ;;
    -h|--help) sed -n '2,/^set -euo/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 0 ;;
    -*) die "unknown option: $1 (see --help)" ;;
    *) RUNS+=("$1"); shift ;;
  esac
done
case "$OUT/" in  # the output holds game data: inside the repository it must be under build/ (gitignored)
  "$REPO/build/"*) ;;
  "$REPO/"*) die "--out inside the repository must be under build/ (git ignores only that)" ;;
esac
[ -f "$SCENES" ] || die "$SCENES is missing"

ENGINE="${CONTAINER_ENGINE:-}"
if [ -z "$ENGINE" ]; then
  if command -v podman >/dev/null; then ENGINE=podman; elif command -v docker >/dev/null; then ENGINE=docker
  else die "podman or docker is necessary"; fi
fi
case "$(basename "$ENGINE")" in
  podman) USERARGS=(--userns=keep-id --security-opt label=disable) ;;
  *) USERARGS=(--user "$(id -u):$(id -g)") ;;
esac
EMU_IMAGE="${EMU_IMAGE:-conker-emu-fidelity}"

mkdir -p "$OUT/logs"
if [ ${#REBUILD[@]} -gt 0 ] || ! "$ENGINE" image inspect "$EMU_IMAGE" >/dev/null 2>&1; then
  echo "== building the image $EMU_IMAGE (log: $OUT/logs/image-$EMU_IMAGE.log)"
  "$ENGINE" build -t "$EMU_IMAGE" -f "$HERE/Containerfile" "$HERE" >"$OUT/logs/image-$EMU_IMAGE.log" 2>&1 \
    || die "image build failed, see the log"
fi

if [ "$REUSE" = 0 ] || [ ! -f "$OUT/build/dyntrace.z64" ]; then
  "$REPO/tools/dyntrace/dyntrace.sh" --probes "$HERE/fidelity.tsv" --append "$HERE/fidelity.c" --build-only \
    --out "$OUT/build" "${REBUILD[@]}"
fi
# the data symbols of the test ROM (the code moved, so they differ from the matching build's)
grep -E '^[0-9a-f]{8} [A-Za-z] ' "$OUT/build/logs/build.log" | sort >"$OUT/symbols.txt"

# one plan per run of the scenes file
mapfile -t PLANNED < <(python3 - "$SCENES" "$OUT" "${RUNS[@]}" <<'EOF'
import json, os, sys
scenes, out, want = json.load(open(sys.argv[1])), sys.argv[2], sys.argv[3:]
for run in scenes["runs"]:
    if want and run["id"] not in want:
        continue
    d = os.path.join(out, "runs", run["id"])
    os.makedirs(d, exist_ok=True)
    for f in os.listdir(d):
        if f != ".m64cfg":
            os.remove(os.path.join(d, f))
    json.dump(run, open(os.path.join(d, "plan.json"), "w"), indent=1)
    print("%s %d %d %d" % (run["id"], run["level"], run.get("spawn", 0), run.get("maxFrames", 20000)))
EOF
)
[ ${#PLANNED[@]} -gt 0 ] || die "no run of $SCENES matches: ${RUNS[*]}"

run() {  # run ID LEVEL SPAWN MAXFRAMES
  local dir="$OUT/runs/$1" try
  # The emulator sometimes dies as it starts (a bus error before the first frame) when several containers start
  # at once: a run that made no capture is tried again.
  for try in 1 2 3; do
    rm -f "$dir/FAILED"
    # xvfb-run must not be the container's first process (it then waits forever for the X server)
    timeout 1800 "$ENGINE" run --rm --network none "${USERARGS[@]}" -v "$dir:/out" \
      -v "$OUT/build/dyntrace.z64:/rom/rom.z64:ro" -v "$REPO/tools/dyntrace:/dyntrace:ro" -v "$HERE:/fidelity:ro" \
      -v "$OUT/symbols.txt:/rom/symbols.txt:ro" -w /opt/m64p "$EMU_IMAGE" bash -c \
      "timeout 1700 xvfb-run -a -s '-screen 0 640x480x24' python3 /fidelity/fidrun.py /rom/rom.z64 \
         --frames $4 --plan /out/plan.json --symbols /rom/symbols.txt --out /out ${FIDRUN_ARGS:-} \
         --poke 0x80400010=0x4459 --poke 0x80400012=0x4E57 --poke 0x80400014=$2 --poke 0x80400016=$3" \
      >"$dir/emu.log" 2>&1 && break
    touch "$dir/FAILED"
    [ ! -e "$dir/captures.json" ] || break
  done
  [ ! -e "$dir/FAILED" ] || echo "fidelity: the $1 run failed, see $dir/emu.log" >&2
  echo "$1: $(grep '^fidrun: stopped' "$dir/emu.log" || tail -1 "$dir/emu.log")"
}

echo "== capturing ${#PLANNED[@]} run(s) ($JOBS at a time)"
for p in "${PLANNED[@]}"; do
  while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do wait -n || true; done
  # shellcheck disable=SC2086
  run $p &
done
wait
FAILED=0
for p in "${PLANNED[@]}"; do if [ -e "$OUT/runs/${p%% *}/FAILED" ]; then FAILED=$((FAILED + 1)); fi; done
echo "== captures: $OUT/runs/*/captures.json"
echo "time: $((SECONDS / 60)) min $((SECONDS % 60)) s"
[ "$FAILED" = 0 ] || { echo "fidelity: $FAILED run(s) failed" >&2; exit 1; }
