#!/usr/bin/env bash
# Capture stock, disabled, and duplicate observed runs with the same US attract build.
# Usage: port/oracle/record-audio-timing.sh RECORD_DIR OUT
set -euo pipefail

die() { echo "audio capture: $*" >&2; exit 2; }
[ "$#" = 2 ] || die 'usage: record-audio-timing.sh RECORD_DIR OUT'
[ "$(uname -m)" = x86_64 ] || die 'the mode-2 observer requires x86-64 Linux'
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
reference=$(realpath "$1")
out=$(realpath -m "$2")
case "$out/" in
    "$repo/build/"*) ;;
    "$repo/"*) die 'output inside the repository must be under build/' ;;
esac

engine=${CONTAINER_ENGINE:-}
if [ -z "$engine" ]; then
    if command -v podman >/dev/null; then engine=podman
    elif command -v docker >/dev/null; then engine=docker
    else die 'podman or docker is necessary'; fi
fi
case "$(basename "$engine")" in
    podman) user_args=(--userns=keep-id --security-opt label=disable) ;;
    *) user_args=(--user "$(id -u):$(id -g)") ;;
esac

python3 -B "$here/capture_audio.py" "$reference"
mkdir -p "$(dirname "$out")"
mkdir "$out"
for name in stock disabled observe-1 observe-2; do
    image=${AUDIO_OBSERVER_IMAGE:-conker-emu-audio-observer}
    environment=()
    case "$name" in
        stock) image=${EMU_IMAGE:-conker-emu-dyntrace} ;;
        observe-*) environment=(--env CONKER_Q54_EVENTS=/out/events.tsv) ;;
    esac
    run="$out/$name"
    mkdir "$run"
    if ! timeout 660 "$engine" run --pull=never --rm --network none "${user_args[@]}" "${environment[@]}" \
        -v "$run:/out" -v "$reference/build/test.z64:/rom/rom.z64:ro" -v "$reference/build/load:/load:ro" \
        -v "$repo/tools/dyntrace:/dyntrace:ro" -v "$here:/oracle:ro" -w /opt/m64p "$image" \
        timeout 540 xvfb-run -a -s '-screen 0 640x480x24' python3 -B /oracle/orarun.py /rom/rom.z64 \
        --frames 2404 --out /out --load 0x80410000:/load/trace.bin --load 0x80420000:/load/state_tab.bin \
        --guard /load/guard.json --emumode 2 --randomize-interrupt 0 >"$run/emu.log" 2>&1; then
        die "$name failed, see $run/emu.log"
    fi
done
python3 -B "$here/capture_audio.py" "$reference" --captures "$out"
