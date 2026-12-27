#!/usr/bin/env bash
# Start one isolated original replay with the pinned story observer.
set -euo pipefail
umask 077
if (( $# != 4 )); then
    echo "usage: $0 MOVIE_ARCHIVE REFERENCE_BUILD STOCK_RUNTIME NEW_OUTPUT" >&2
    exit 2
fi
root=$(realpath "$(dirname "$0")/../..")
movie=$(realpath -- "$1")
reference=$(realpath -- "$2")
runtime=$(realpath -- "$3")
out=$(realpath -m -- "$4")
case "$out" in
    "$root"/build/*) ;;
    *) echo "use a new directory under the worktree's ignored build directory" >&2; exit 2 ;;
esac

read -r image core frames < <(PYTHONPATH="$root/port/oracle" python3 -B -c '
from pathlib import Path
import sys
import route
import story_movie
observer = route.read_json(story_movie.CATALOG)["observer"]
recipe = route.recording_recipe(Path(sys.argv[1]) / "controller-movie.json")
if recipe["version"] != 2:
    sys.exit("expected a controller movie recipe")
print(observer["image_id"], observer["core_sha256"], recipe["frames"])
' "$movie")
mkdir -- "$out"
trap 'if [[ -s "$out/engine.cid" ]]; then podman rm -f "$(cat "$out/engine.cid")" >/dev/null; fi' EXIT

# The image carries the observer core. Mount the ordinary runtime to check the original movie identity.
podman run --init --pull=never --cidfile "$out/engine.cid" --network none --shm-size=512m \
    --ulimit core=0:0 --security-opt label=disable --userns=keep-id \
    -v "$root/port/oracle:/oracle:ro" -v "$root/tools/dyntrace:/dyntrace:ro" \
    -v "$movie:/movie:ro" -v "$out:/out" -v "$reference:/reference:ro" -v "$runtime:/runtime:ro" \
    -v "$runtime/opt/m64p/movie-input.so:/opt/m64p/movie-input.so:ro" \
    -e LP_NUM_THREADS=2 -e PYTHONPATH=/oracle -e LD_LIBRARY_PATH=/runtime/usr/lib/x86_64-linux-gnu \
    -e SDL_VIDEODRIVER=x11 -e SDL_AUDIODRIVER=dummy -e PULSE_SERVER=unix:/absent \
    -e DBUS_SESSION_BUS_ADDRESS=unix:path=/absent -e "STORY_OBSERVER_CORE=$core" \
    "$image" xvfb-run -a -s '-screen 0 900x700x24 -nolisten tcp' python3 -Bu -c '
import os
from pathlib import Path
import sys
import orarun
raise SystemExit(orarun.main(sys.argv[1:], movie_observer=(Path("/runtime/opt/m64p"), os.environ["STORY_OBSERVER_CORE"])))
' /reference/build/test.z64 --m64p /opt/m64p --low-level --frames "$frames" --out /out \
    --route /movie/controller-movie.json --movie-replay /movie/movie.json \
    --build-stamp /reference/build/stamp.json --gen /reference/gen/gen.json \
    --load 0x80410000:/reference/build/load/trace.bin --load 0x80420000:/reference/build/load/state_tab.bin \
    --guard /reference/build/load/guard.json >"$out/launch.log" 2>&1

container=$(cat "$out/engine.cid")
actual_image=$(podman container inspect --format '{{.Image}}' "$container")
if [[ ${actual_image#sha256:} != "$image" ]]; then
    echo "the engine ran a different image" >&2
    exit 1
fi
cmp "$out/stream.bin" "$movie/stream.bin"
cmp "$out/final.eep" "$movie/final.eep"
test -s "$out/story.tsv"
cp -- "$out/engine.cid" "$out/launch-id"
PYTHONPATH="$root/port/oracle" python3 -B -c '
import json
from pathlib import Path
import sys
from story_movie import file_sha256

out, image, container = Path(sys.argv[1]), *sys.argv[2:]
receipt = dict(version=1, image_id=image, container_id=container,
               events_sha256=file_sha256(out / "story.tsv"),
               stream_sha256=file_sha256(out / "stream.bin"),
               final_eeprom_sha256=file_sha256(out / "final.eep"))
with (out / "launch.json").open("x") as stream:
    json.dump(receipt, stream)
    stream.write("\n")
' "$out" "$image" "$container"
