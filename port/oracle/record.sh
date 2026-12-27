#!/usr/bin/env bash
# record.sh: record the reference run of a scenario for the oracle of the native port (README.md).
#
# It builds the US ROM from this tree (the sha1 check on), links the oracle's trace code into the upper RAM, and
# makes the test ROM: the US build with the words of the patch plan changed in place, so that every symbol keeps
# its US address (oracle.py patch and layout, README.md "The layout check"). It runs the test ROM in the reference
# emulator (orarun.py in the tools/dyntrace image) and writes the recording: the timing inputs that the game read
# and the state trace.
#
# Usage: port/oracle/record.sh [options] SCENARIO
#   SCENARIO   attract       boot as usual (intro and attract mode)
#              normal        boot through the front end with the authored recipe
#              L<n>[s<m>]    start in level n (at spawn point m), with the dyntrace warp
#   --route FILE   version 1 recipe for normal boot, including the holds and the callback horizon
#   --reference-build DIR  use the verified build/ and gen/ of a read-only reference for a fresh normal trial
#   --frames N     rendered frames to record for attract or a level (default 3000)
#   --input LIST   controller input for a level scenario, as tools/dyntrace/dyntrace.sh --input (for example walk)
#   --capture-provenance  record the container ID, resolved image ID and ORC digest for each fresh normal launch
#   --repeat K     run the scenario K times and compare the recordings byte for byte (default 1)
#   --emumode M    the core's CPU: 0 pure interpreter, 1 cached interpreter, 2 dynamic recompiler (default 2)
#   --randomize-interrupt 0|1   the core's RandomizeInterrupt setting (default 0: off)
#   --out DIR      output directory (default build/oracle); inside the repository only under build/
#   --reuse        keep the test ROM of an earlier run in DIR if it was built from the same commit, the same
#                  uncommitted changes (oracle.py stamp) and the same generated files
#   --replay REC   replay the recording REC with the test ROM in DIR, which must be REC's build (README.md,
#                  "Replay"); writes OUT/<scenario>.replay.orc. Use the scenario and --input of REC.
# Environment: CONTAINER_ENGINE (podman or docker), TOOLCHAIN_IMAGE (default conker),
#   EMU_IMAGE (default conker-emu-dyntrace, from tools/dyntrace/Containerfile).
#   ORARUN_ARGS: more options for orarun.py (for example --no-drain, which tests the overflow path).
#
# Writes OUT/<scenario>.orc (or OUT/<scenario>.<k>.orc with --repeat). A run that did not complete writes
# OUT/<name>.FAILED.orc instead. Everything stays in OUT (build/ is gitignored): the ROMs, the tree and the logs.
# A recording holds only numbers, but it is never committed.
# Exit status: 0 when every run is complete (and, with --repeat, the recordings are equal), else 1 or 2.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
OUT="$REPO/build/oracle"
FRAMES=""
INPUT=""
INPUT_SET=0
ROUTE=""
REFERENCE=""
REPEAT=1
CAPTURE_PROVENANCE=0
EMUMODE=2
RANDINT=0
REUSE=0
REPLAY=""
SCEN=""

die() { echo "record: $*" >&2; exit 2; }

while [ $# -gt 0 ]; do
  case "$1" in
    --frames) FRAMES="$2"; shift 2 ;;
    --reference-build) REFERENCE="$(realpath -e "$2")"; shift 2 ;;
    --route) ROUTE="$(realpath "$2")"; shift 2 ;;
    --input) INPUT_SET=1; INPUT="$(python3 "$REPO/tools/dyntrace/inputs.py" "$2")" || die "bad --input: $2"; shift 2 ;;
    --capture-provenance) CAPTURE_PROVENANCE=1; shift ;;
    --repeat) REPEAT="$2"; shift 2 ;;
    --emumode) EMUMODE="$2"; shift 2 ;;
    --randomize-interrupt) RANDINT="$2"; shift 2 ;;
    --out) OUT="$(realpath -m "$2")"; shift 2 ;;
    --reuse) REUSE=1; shift ;;
    --replay) REPLAY="$(realpath "$2")"; shift 2 ;;
    -h|--help) sed -n '2,/^set -euo/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 0 ;;
    attract|normal|L[0-9]*) [ -z "$SCEN" ] || die "one scenario at a time"; SCEN="$1"; shift ;;
    *) die "unknown argument: $1 (see --help)" ;;
  esac
done
[ -n "$SCEN" ] || die "name a scenario (see --help)"
N='(0|[1-9][0-9]*)'
[[ "$SCEN" =~ ^(attract|normal|L$N(s$N)?)$ ]] || die "bad scenario: $SCEN"
PACK_ROUTE=()
if [ "$SCEN" = normal ]; then
  [ -n "$ROUTE" ] || die "normal boot requires --route"
  [ -z "$FRAMES" ] && [ "$INPUT_SET" = 0 ] || die "normal boot reads frames and input from its recipe"
  case "$OUT/" in
    "$REPO/build/phase5/"?*/) ;;
    *) die "use a separate trial directory under build/phase5 for --out" ;;
  esac
  if [ -z "$REPLAY" ] || [ -n "$REFERENCE" ]; then
    [ ! -e "$OUT" ] || die "normal recording requires a fresh trial, $OUT already exists"
  fi
  FRAMES="$(python3 -B "$HERE/route.py" frames "$ROUTE" --rom "$REPO/baserom.us.z64")" || exit 2
  PACK_ROUTE=(--route "$ROUTE")
else
  [ -z "$ROUTE" ] && [ -z "$REFERENCE" ] || die "--route and --reference-build require normal boot"
  FRAMES=${FRAMES:-3000}
fi
[[ "$FRAMES" =~ ^[1-9][0-9]*$ && "$REPEAT" =~ ^[1-9][0-9]*$ && "$EMUMODE" =~ ^[012]$ && "$RANDINT" =~ ^[01]$ ]] \
  || die "--frames and --repeat must be positive numbers, --emumode 0-2, --randomize-interrupt 0 or 1"
[ "$SCEN" != attract ] || [ -z "$INPUT" ] || die "--input works only in a level scenario (the attract mode plays its demo)"
case "$OUT/" in  # the output holds game data: inside the repository it must be under build/ (gitignored)
  "$REPO/build/"*) ;;
  "$REPO/"*) die "--out inside the repository must be under build/ (git ignores only that)" ;;
esac

ENGINE="${CONTAINER_ENGINE:-}"
if [ -z "$ENGINE" ]; then
  if command -v podman >/dev/null; then ENGINE=podman; elif command -v docker >/dev/null; then ENGINE=docker
  else die "podman or docker is necessary"; fi
fi
case "$(basename "$ENGINE")" in
  podman) USERARGS=(--userns=keep-id --security-opt label=disable) ;;
  *) USERARGS=(--user "$(id -u):$(id -g)") ;;
esac
EMU_IMAGE="${EMU_IMAGE:-conker-emu-dyntrace}"

# Resolve the image before launch so retagging cannot change the capture's identity.
LAUNCH_CMD=""
LAUNCH_FLAGS=()
if [ "$CAPTURE_PROVENANCE" = 1 ]; then
  [ "$SCEN" = normal ] && [ -z "$REPLAY" ] || die "--capture-provenance requires an original normal recording"
  EMU_IMAGE="$("$ENGINE" image inspect --format '{{.Id}}' "$EMU_IMAGE")" || die "cannot resolve emulator image"
  EMU_IMAGE="${EMU_IMAGE#sha256:}"
  [[ "$EMU_IMAGE" =~ ^[0-9a-f]{64}$ ]] || die "invalid emulator image ID"
  # Both engines remove the cidfile with --rm. Copy it while this container is running.
  LAUNCH_CMD='cp /out/.container.cid /out/container.id &&'
fi

SOURCE=${REFERENCE:-$OUT}
BUILD="$SOURCE/build"
GEN="$SOURCE/gen"
if [ -n "$REPLAY" ]; then
  FRAMES="$(python3 -B "$HERE/route.py" replay-frames "$REPLAY" "$SOURCE" "$SCEN" --input "$INPUT" "${PACK_ROUTE[@]}")" || exit 2
elif [ -n "$REFERENCE" ]; then
  python3 -B "$HERE/route.py" check-archive "$REFERENCE" || exit 2
fi
if [ -n "$ROUTE" ] && { [ -z "$REPLAY" ] || [ -n "$REFERENCE" ]; }; then
  mkdir -p "$(dirname "$OUT")"
  mkdir "$OUT" || die "could not reserve a fresh trial directory at $OUT"
else
  mkdir -p "$OUT"
fi
if [ -z "$REPLAY" ] && [ -z "$REFERENCE" ]; then
  tc() {  # tc DIR COMMANDS: run in the toolchain container, in DIR
    "$ENGINE" run --rm --network none "${USERARGS[@]}" -v "$1:/t" -w /t "${TOOLCHAIN_IMAGE:-conker}" bash -c "$2"
  }
  python3 "$HERE/oracle.py" stamp --repo "$REPO" > "$OUT/stamp.new"
  if [ "$REUSE" = 1 ] && [ -f "$BUILD/test.z64" ] && cmp -s "$OUT/stamp.new" "$BUILD/stamp.json"; then
    rm -f "$OUT/stamp.new"
    echo "== reusing the test ROM $BUILD/test.z64"
  else
    # 1. the US build: the tracked files of this tree, the ROM extracted, built with the sha1 check on
    rm -rf "$BUILD" && mkdir -p "$BUILD/logs" "$BUILD/load"
    echo "== copying the tracked files to $BUILD/tree and extracting the ROM (log: $BUILD/logs/extract.log)"
    mkdir -p "$BUILD/tree"
    (cd "$REPO" && git ls-files -z --recurse-submodules | tar --null -T - --ignore-failed-read -cf - 2>/dev/null) \
      | tar -C "$BUILD/tree" -xf -
    cp "$REPO/baserom.us.z64" "$BUILD/tree/baserom.us.z64"
    tc "$BUILD/tree" 'python3 tools/toolchain/patch_splat.py && make extract && make -C conker extract' \
      >"$BUILD/logs/extract.log" 2>&1 || die "extraction failed, see $BUILD/logs/extract.log"
    echo "== building the US ROM (log: $BUILD/logs/build.log)"
    tc "$BUILD/tree" 'set -e; make -C conker -j"$(nproc)"; make -C conker replace; make -j"$(nproc)"' \
      >"$BUILD/logs/build.log" 2>&1 || die "the US build failed or is not the US ROM, see $BUILD/logs/build.log"
    cp "$BUILD/tree/conker/build/conker.us.elf" "$BUILD/us.elf"
    # 2. the trace code for this build and state list, compiled as a game file (IDO, -O2) but on its own and linked
    # at its place in the upper RAM with the symbols of the US build (trace.ld); state_tab.c is never linked
    rm -rf "$OUT/gen"
    python3 "$HERE/oracle.py" gen --src "$BUILD/tree/conker/src" --elf "$BUILD/us.elf" --out "$OUT/gen"
    CC_LINE="$(grep -m1 -- ' -o build/src/game/Audio/Mp3Frame/mp3frame.c.o ' "$BUILD/logs/build.log")" \
      || die "no compile command of mp3frame.c in $BUILD/logs/build.log"
    CC="${CC_LINE% -o build/*}"
    CC="${CC/ -g / -O2 }"
    "$ENGINE" run --rm --network none "${USERARGS[@]}" -v "$BUILD/tree:/t:ro" -v "$OUT/gen:/gen:ro" \
      -v "$BUILD:/out" -v "$HERE:/oracle:ro" -w /t/conker "${TOOLCHAIN_IMAGE:-conker}" bash -c "set -e
        $CC -o /out/trace.o /gen/trace.c
        $CC -o /out/state_tab.o /gen/state_tab.c
        mips-linux-gnu-ld -T /oracle/trace.ld -R /out/us.elf -Map /out/trace.map -o /out/trace.elf /out/trace.o" \
      >"$BUILD/logs/trace.log" 2>&1 || die "the trace code did not compile or link, see $BUILD/logs/trace.log"
    python3 "$HERE/oracle.py" check --gen "$OUT/gen" --tree "$BUILD/tree"
    # 3. the test ROM: the US ELF with the planned words changed in place, then the ROM steps of the build again
    python3 "$HERE/oracle.py" patch --gen "$OUT/gen" --elf "$BUILD/tree/conker/build/conker.us.elf" \
      --us-elf "$BUILD/us.elf" --trace "$BUILD/trace.elf"
    tc "$BUILD/tree" 'set -e; make -C conker replace NON_MATCHING=1; rm -f build/conker.us.z64
      make -j"$(nproc)" NON_MATCHING=1; python3 tools/n64crc.py build/conker.us.z64 --check' \
      >>"$BUILD/logs/build.log" 2>&1 || die "the test ROM did not build, see $BUILD/logs/build.log"
    cp "$BUILD/tree/build/conker.us.z64" "$BUILD/test.z64"
    python3 "$HERE/oracle.py" layout --gen "$OUT/gen" --elf "$BUILD/tree/conker/build/conker.us.elf" \
      --us-elf "$BUILD/us.elf" --us-rom "$REPO/baserom.us.z64" --rom "$BUILD/test.z64" --map "$BUILD/tree/build/conker.us.map"
    mv "$OUT/stamp.new" "$BUILD/stamp.json"  # what the ROM was built from (the header's build_commit)
    python3 -c 'import json, sys; s = json.load(open(sys.argv[1]))
if s["diff_crc"]: print("record: note: the test ROM was built from %s with uncommitted changes (CRC32 0x%08X in the header)" % (s["commit"], s["diff_crc"]))' "$BUILD/stamp.json"
  fi
fi

# 4. the runs
POKES=()
LEVEL=-1
SPAWN=0
if [[ "$SCEN" =~ ^L([0-9]+)(s([0-9]+))?$ ]]; then  # the warp mailbox of tools/dyntrace (runtime.c, warp.c)
  LEVEL="${BASH_REMATCH[1]}"; SPAWN="${BASH_REMATCH[3]:-0}"
  POKES+=(--poke 0x80400010=0x4459 --poke 0x80400012=0x4E57 --poke "0x80400014=$LEVEL" --poke "0x80400016=$SPAWN")
fi
for h in ${INPUT//,/ }; do POKES+=(--hold "$h"); done
MOUNTS=()
if [ -n "$ROUTE" ]; then
  POKES+=(--route "/recipe/$(basename "$ROUTE")" --build-stamp /identity/stamp.json --gen /identity/gen.json)
  MOUNTS+=(-v "$BUILD/stamp.json:/identity/stamp.json:ro" -v "$GEN/gen.json:/identity/gen.json:ro")
  MOUNTS+=(-v "$ROUTE:/recipe/$(basename "$ROUTE"):ro")
fi
if [ -n "$REPLAY" ]; then  # the replay ends when the game asks for an input after the last one
  if [ -n "$ROUTE" ]; then
    MOUNTS+=(-v "${REPLAY%.*}.manifest.json:/rec/rec.manifest.json:ro")
  fi
  POKES+=(--replay /rec/rec.orc)
  MOUNTS+=(-v "$REPLAY:/rec/rec.orc:ro")
fi
TIMEOUT=$((FRAMES / 10 + 300))
FAILED=0
FILES=()
for k in $(seq 1 "$REPEAT"); do  # one after the other: emulators that start together sometimes die (tools/fidelity)
  name="$SCEN"; [ "$REPEAT" = 1 ] || name="$SCEN.$k"
  [ -z "$REPLAY" ] || name="$name.replay"
  dir="$OUT/runs/$name"
  if [ -n "$ROUTE" ]; then
    [ ! -e "$OUT/$name.orc" ] && [ ! -e "$OUT/$name.manifest.json" ] && [ ! -e "$OUT/$name.FAILED.orc" ] \
      || die "normal recording output already exists: $name"
    mkdir -p "$OUT/runs"
    mkdir "$dir" || die "normal recording scratch already exists: $dir"
  else
    rm -rf "$dir"; mkdir -p "$dir"
  fi
  if [ "$CAPTURE_PROVENANCE" = 1 ]; then LAUNCH_FLAGS=(--cidfile "$dir/.container.cid"); fi
  # xvfb-run must not be the container's first process (it then waits forever for the X server)
  timeout $((TIMEOUT + 120)) "$ENGINE" run --rm --network none "${USERARGS[@]}" "${LAUNCH_FLAGS[@]}" -v "$dir:/out" \
    -v "$BUILD/test.z64:/rom/rom.z64:ro" -v "$REPO/tools/dyntrace:/dyntrace:ro" -v "$HERE:/oracle:ro" \
    -v "$BUILD/load:/load:ro" "${MOUNTS[@]}" \
    -w /opt/m64p "$EMU_IMAGE" bash -c \
    "$LAUNCH_CMD timeout $TIMEOUT xvfb-run -a -s '-screen 0 640x480x24' python3 /oracle/orarun.py /rom/rom.z64 \
       --frames $FRAMES --out /out --load 0x80410000:/load/trace.bin \
       --load 0x80420000:/load/state_tab.bin --guard /load/guard.json --emumode $EMUMODE --randomize-interrupt $RANDINT ${POKES[*]} ${ORARUN_ARGS:-}" \
    >"$dir/emu.log" 2>&1 || true
  echo "$name: $(grep '^orarun:' "$dir/emu.log" || tail -1 "$dir/emu.log")"
  if [ ! -f "$dir/run.json" ]; then
    echo "record: the $name run failed, see $dir/emu.log" >&2; FAILED=$((FAILED + 1)); continue
  fi
  [ -n "$ROUTE" ] || rm -f "$OUT/$name.orc" "$OUT/$name.FAILED.orc"
  if python3 "$HERE/oracle.py" pack --gen "$GEN" --base "$BUILD/tree/conker/src" \
    --tree "$BUILD/tree/conker/src" --run "$dir" --out "$dir/rec.orc" --level "$LEVEL" --spawn "$SPAWN" \
    --frames "$FRAMES" --input "$INPUT" --stamp "$BUILD/stamp.json" --rom "$BUILD/test.z64" \
    --code "$BUILD/load/trace.bin" "${PACK_ROUTE[@]}"; then
    mv "$dir/rec.orc" "$OUT/$name.orc"
    [ -z "$ROUTE" ] || mv "$dir/rec.manifest.json" "$OUT/$name.manifest.json"
    if [ "$CAPTURE_PROVENANCE" = 1 ]; then
      container_id="$(cat "$dir/container.id")" || die "missing capture container ID"
      [[ "$container_id" =~ ^[0-9a-f]{64}$ ]] || die "invalid capture container ID"
      orc_digest="$(sha256sum "$OUT/$name.orc")"
      printf '{"version":1,"container_id":"%s","image_id":"%s","orc_sha256":"%s"}\n' \
        "$container_id" "$EMU_IMAGE" "${orc_digest%% *}" > "$dir/launch.json"
    fi
    FILES+=("$OUT/$name.orc")
  else
    FAILED=$((FAILED + 1))
    [ ! -f "$dir/rec.orc" ] || mv "$dir/rec.orc" "$OUT/$name.FAILED.orc"
    echo "record: the $name run did not complete: $OUT/$name.FAILED.orc (dump.py --incomplete reads it)" >&2
  fi
done
if [ "$REPEAT" -gt 1 ] && [ ${#FILES[@]} -gt 1 ]; then
  for f in "${FILES[@]:1}"; do
    if cmp -s "${FILES[0]}" "$f"; then
      echo "== $(basename "$f") is byte-identical to $(basename "${FILES[0]}")"
    else
      echo "== $(basename "$f") differs from $(basename "${FILES[0]}"):"
      python3 "$HERE/dump.py" --diff "${FILES[0]}" "$f" | head -40 || true
      FAILED=$((FAILED + 1))
    fi
  done
fi
echo "time: $((SECONDS / 60)) min $((SECONDS % 60)) s"
[ "$FAILED" = 0 ] || { echo "record: $FAILED run(s) failed or differ" >&2; exit 1; }
