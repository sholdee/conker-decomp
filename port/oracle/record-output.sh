#!/usr/bin/env bash
# Capture and qualify complete US attract picture and audio reference streams.
set -euo pipefail
[ "$#" = 2 ] || { echo "usage: record-output.sh EXISTING-ATTRACT-RECORD-DIR NEW-OUTPUT-DIR" >&2; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
reference=$(realpath "$1")
out=$(realpath -m "$2")
case "$out/" in
    "$repo/build/"*) ;;
    "$repo/"*) echo "keep output under build/" >&2; exit 2 ;;
esac
python3 -B "$here/capture_audio.py" "$reference"
python3 -B - "$here" "$reference/build/tree/conker/build/conker.us.elf" <<'PYTHON'
import sys
from pathlib import Path
sys.path.insert(0, sys.argv[1])
from oracle import elf_symbols
symbols = elf_symbols(Path(sys.argv[2]))
for name, address in (("gFramebuffers", 0x8002aae8), ("gScreenWidth", 0x800be620),
                      ("gScreenHeight", 0x800be624), ("__osRunningThread", 0x8002be00),
                      ("music_startLevelMusic", 0x150000b0), ("audio_setOutputMode", 0x10017870),
                      ("audio_playSound", 0x10017438), ("boot_clearFramebuffers", 0x10003acc),
                      ("osViSwapBuffer", 0x10024830), ("osViSetMode", 0x100247c0),
                      ("osViBlack", 0x10026250)):
    if symbols.get(name) != {address}:
        sys.exit(f"output observer expects {name} at {address:08x}")
PYTHON
engine=${CONTAINER_ENGINE:-podman}
case "$(basename "$engine")" in
    podman) user_args=(--userns=keep-id --security-opt label=disable) ;;
    docker) user_args=(--user "$(id -u):$(id -g)") ;;
    *) echo "expected podman or docker" >&2; exit 2 ;;
esac
mkdir -p "$(dirname "$out")"
mkdir "$out"
declare -A images
for variant in stock stock-output corrected; do
    case "$variant" in
        stock) tag=${FIDELITY_IMAGE:-localhost/conker-emu-fidelity} ;;
        stock-output) tag=${STOCK_AV_OBSERVER_IMAGE:-localhost/conker-emu-stock-output} ;;
        corrected) tag=${AV_OBSERVER_IMAGE:-localhost/conker-emu-output} ;;
    esac
    images[$variant]=$("$engine" image inspect --format '{{.Id}}' "$tag")
    printf '%s\t%s\t%s\n' "$variant" "$tag" "${images[$variant]}" >> "$out/images.tsv"
done
for trial in stock stock-output disabled first repeat; do
    target="$out/$trial"
    mkdir "$target"
    args=()
    image=${images[corrected]}
    case "$trial" in
        stock) image=${images[stock]} ;;
        stock-output) image=${images[stock-output]}
            args+=(--env CONKER_AV_CAPTURE=/out/output.gz) ;;
        first|repeat) args+=(--env CONKER_AV_CAPTURE=/out/output.gz --env CONKER_AV_CLOCK=/out/events.tsv) ;;
    esac
    timeout 660 "$engine" run --rm --init --pull=never --network none "${user_args[@]}" "${args[@]}" \
        -v "$target:/out" -v "$reference/build/test.z64:/rom/test.z64:ro" \
        -v "$reference/build/load:/load:ro" -v "$here:/oracle:ro" -v "$repo/tools/dyntrace:/dyntrace:ro" \
        -w /opt/m64p "$image" timeout 540 xvfb-run -a -s '-screen 0 640x480x24' \
        python3 -B /oracle/orarun.py /rom/test.z64 --low-level --frames 2400 --emumode 2 \
        --randomize-interrupt 0 --load 0x80410000:/load/trace.bin --load 0x80420000:/load/state_tab.bin \
        --guard /load/guard.json --out /out > "$target/emu.log" 2>&1
    python3 -B "$here/oracle.py" pack --gen "$reference/gen" --base "$reference/build/tree/conker/src" \
        --tree "$reference/build/tree/conker/src" --run "$target" --out "$target/reference.orc" \
        --level -1 --spawn 0 --frames 2400 --input "" --stamp "$reference/build/stamp.json" \
        --rom "$reference/build/test.z64" --code "$reference/build/load/trace.bin"
    cmp "$reference/attract.orc" "$target/reference.orc"
done
python3 -B "$here/avcapture.py" --attract "$out/first/output.gz" "$out/repeat/output.gz"
python3 -B "$here/avcapture.py" --attract --stock-control "$out/stock-output/output.gz" "$out/first/output.gz"
cmp "$out/first/events.tsv" "$out/repeat/events.tsv"
