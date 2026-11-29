#!/usr/bin/env bash
# dyntrace.sh: see what code runs, by tracing an instrumented test build of the game in an emulator.
#
# The script copies the tracked files of this working tree to OUT/base, extracts your ROM there and
# applies the dyntrace edits to a copy of it, OUT/tree (instrument.py: entry hooks, probes, stubs, the
# level warp, the anti-tamper checks and the trace runtime). It builds one NON_MATCHING ROM, boots it once
# for each scenario in mupen64plus (m64run.py, emulator mode 2) and reads the trace buffer from the emulated
# RAM when the run stops.
# report.py then writes a table: for each function, the scenarios where it ran, how often, from where.
#
# Usage: tools/dyntrace/dyntrace.sh [options] SCENARIO...
#   SCENARIO   attract     boot as usual (intro and attract mode)
#              L<n>        boot straight into level n (enum LevelId in conker/include/conker/game.h)
#              L<n>s<m>    the same, at spawn point m
#              M<row>      a multiplayer match: row <row> of the mode table gModeEntries (frontend.c; 0-12), with
#                          3 bots, or M<row>b<n> with about n bots (1-15): the warp keeps the menu's limits (a
#                          free-for-all row at most 9 or 7 bots; a team row fills its teams as the team page does,
#                          so the count follows from the team size; scenarios.tsv gives the count made). The human
#                          player is controller 1. The rows with a mode intro (0-2, 8-10) skip it, so their results
#                          screen differs from the menu's
#              a suffix +stub runs the scenario with the --stub functions switched off (ablation)
#   --funcs FILE     functions to hook at entry, one name per line (default: tools/dyntrace/candidates.txt;
#                    none with --probes, --census, --focus, --gallery, --hits or --actions: the game code has
#                    no room for both)
#   --probes FILE    targeted probes (see instrument.py; example: tools/dyntrace/probes.tsv)
#   --stub FUNC      a void function to switch off in the +stub scenarios (repeat; up to 16)
#   --frames N       rendered frames per run (default 3000)
#   --shots LIST     frames for PNG screenshots, separated by commas (default: none)
#   --raw LIST       frames for raw PPM frames, for numeric comparison (compare.py; default: none)
#   --input LIST     controller input for the level and match scenarios, separated by commas: FIRST-LAST:BUTTON
#                    items (buttons: A B Z START R L CU CD CL CR and the stick UP DOWN LEFT RIGHT; frames as in
#                    --frames; FIRST-LAST:BUTTON*N/P: N presses, one every P frames) and named scripts of
#                    inputs.tsv (NAME starts at frame 1300, where the player can first move; NAME@F at frame F;
#                    `tools/dyntrace/inputs.py --list` lists them). Default: none, the player stands still.
#                    Example: --input walk (walk forward and back with turns, jumps and B presses, to frame 4460)
#   --shot-on-tag T  take a screenshot and raw frames 2 and 8 frames after each of the first 3 events of
#                    probe tag T (to see what a probe's function shows on the screen)
#   --census         record every live actor (census.tsv hook): census.py then writes OUT/census/*.tsv with,
#                    per run, the actors (level, Actor.type, character_type, unique_id, position) seen in any
#                    frame, the slot transitions, the live actors and the level's spawn records at the end
#   --focus LIST     (implies --census) for each character_type of LIST (numbers separated by commas, up to
#                    16), from frame 1400 (--focus-start) in the level scenarios: find the first actor of that
#                    type (or move the player to its first spawn record and wait), point the camera at it from
#                    4 sides and take at each side a screenshot with it and one without it (OUT/census/focus/)
#   --focus-wait N   frames to wait for an actor of a focus type before the next type (default 200)
#   --focus-borrow   for a focus type that has no spawn record in the level, borrow a removed record of
#                    Actor.type 2 and set its model id to the type (for models that only scripts, cutscenes
#                    or multiplayer spawn; the actor then has the update of type 2)
#   --focus-start N  the frame where the focus sequence starts (default 1400); until the player is moved
#                    to a spawn record or a target is found, the player follows --input
#   --hits           the hit census (hits.tsv): every call of actor_applyHit, actor_resolveHit, actor_hitScripted
#                    and actor_runHitHandler, counted per distinct attack index, handler, attacker, victim and caller
#                    (tally.py: OUT/tally/hits_*.tsv)
#   --actions        the action probes (actions.tsv): the players' anims, ActorCtl state changes, timed events, anim
#                    commands, script ops and footprints, counted per distinct value (OUT/tally/*.tsv); each first
#                    sighting gives the frame and the --input buttons held then
#   --gallery A-B    from frame 1400 (--gallery-start), put part sets A to B (gPartSets ids, 1-175)
#                    on the player one by one, after a round with none, with a screenshot from three sides of
#                    each (45 frames per set; OUT/tally/gallery.tsv and OUT/tally/gallery/). A set that hangs the
#                    game stops the run: give it a run of its own
#   --gallery-start N  the frame where the gallery starts (default 1400)
#   --append FILE.c  more trace code, added after runtime.c (instrument.py --append; repeat). Probes can call its
#                    `s32 dyn_NAME(` functions. tools/fidelity uses it
#   --build-only     stop when the ROM is built (OUT/dyntrace.z64, OUT/syms.txt, OUT/logs/build.log): no scenario
#                    is run. For tools that run the ROM themselves (tools/fidelity)
#   --jobs N         emulator runs at the same time (default 4)
#   --out DIR        output directory (default build/dyntrace); inside the repository only under build/
#   --reuse          keep OUT/base (the extracted tree) from an earlier run
#   --rebuild        build the container images again, even if they exist
# Environment: CONTAINER_ENGINE (podman or docker), TOOLCHAIN_IMAGE (default conker),
#   EMU_IMAGE (default conker-emu-dyntrace, from tools/dyntrace/Containerfile).
#
# Everything goes to OUT (build/ is gitignored): the trees, the ROM, the RAM dumps, the screenshots, the
# logs and report.tsv. Never commit them: the ROM, dumps and screenshots contain game data. The edits
# exist only in OUT/tree; your working tree is not changed.
set -euo pipefail

REPO="$(cd "$(dirname "$0")/../.." && pwd)"
HERE="$REPO/tools/dyntrace"
OUT="$REPO/build/dyntrace"
FUNCS="$HERE/candidates.txt"
PROBES=""
STUBS=()
FRAMES=3000
SHOTS=""
RAW=""
INPUT=""
SHOTTAG=-1
JOBS=4
CENSUS=0
FUNCS_SET=0
FOCUS=""
FOCUSWAIT=200
FOCUSSTART=1400
FOCUSBORROW=0
HITS=0
ACTIONS=0
GALLERY=""
GALLERYSTART=1400
REUSE=0
REBUILD=0
APPENDS=()
BUILDONLY=0
SCEN=()

die() { echo "dyntrace: $*" >&2; exit 2; }

while [ $# -gt 0 ]; do
  case "$1" in
    --funcs) FUNCS="$(realpath "$2")"; FUNCS_SET=1; shift 2 ;;
    --probes) PROBES="$(realpath "$2")"; shift 2 ;;
    --stub) STUBS+=("$2"); shift 2 ;;
    --frames) FRAMES="$2"; shift 2 ;;
    --shots) SHOTS="$2"; shift 2 ;;
    --raw) RAW="$2"; shift 2 ;;
    --input) INPUT="$(python3 "$HERE/inputs.py" "$2")" || die "bad --input: $2"; shift 2 ;;
    --shot-on-tag) SHOTTAG="$2"; shift 2 ;;
    --jobs) JOBS="$2"; shift 2 ;;
    --census) CENSUS=1; shift ;;
    --focus) FOCUS="$2"; CENSUS=1; shift 2 ;;
    --focus-wait) FOCUSWAIT="$2"; shift 2 ;;
    --focus-start) FOCUSSTART="$2"; shift 2 ;;
    --focus-borrow) FOCUSBORROW=1; shift ;;
    --hits) HITS=1; shift ;;
    --actions) ACTIONS=1; shift ;;
    --gallery) GALLERY="$2"; shift 2 ;;
    --gallery-start) GALLERYSTART="$2"; shift 2 ;;
    --out) OUT="$(realpath -m "$2")"; shift 2 ;;
    --reuse) REUSE=1; shift ;;
    --rebuild) REBUILD=1; shift ;;
    --append) APPENDS+=("$(realpath "$2")"); shift 2 ;;
    --build-only) BUILDONLY=1; shift ;;
    -h|--help) sed -n '2,/^set -euo/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 0 ;;
    attract|attract+stub|L[0-9]*|M[0-9]*) SCEN+=("$1"); shift ;;
    *) die "unknown argument: $1 (see --help)" ;;
  esac
done
[ ${#SCEN[@]} -gt 0 ] || [ "$BUILDONLY" = 1 ] || die "name at least one scenario (see --help)"
for s in "${SCEN[@]}"; do
  # numbers without leading zeros (bash and m64run.py would read 08 as octal)
  N='(0|[1-9][0-9]*)'
  [[ "$s" =~ ^(attract|L$N(s$N)?|M$N(b$N)?)(\+stub)?$ ]] || die "bad scenario: $s"
  if [[ "$s" =~ ^M([0-9]+)(b([0-9]+))? ]]; then
    [ "${BASH_REMATCH[1]}" -le 12 ] && [ "${BASH_REMATCH[3]:-3}" -ge 1 ] && [ "${BASH_REMATCH[3]:-3}" -le 15 ] \
      || die "bad match scenario: $s (M<row 0-12>b<bots 1-15>)"
  fi
done
[[ "$FRAMES" =~ ^[0-9]+$ && "$JOBS" =~ ^[1-9][0-9]*$ ]] || die "--frames and --jobs must be numbers"
[ ${#STUBS[@]} -le 16 ] || die "at most 16 --stub functions"
FOCUSTYPES=()
if [ -n "$FOCUS" ]; then
  for t in ${FOCUS//,/ }; do
    [[ "$t" =~ ^(0x[0-9A-Fa-f]+|[0-9]+)$ ]] && [ "$((t))" -le 255 ] || die "bad --focus type: $t (0 to 0xFF)"
    FOCUSTYPES+=("$((t))")
  done
  [ ${#FOCUSTYPES[@]} -le 16 ] || die "at most 16 --focus types"
fi
[[ "$FOCUSWAIT" =~ ^[0-9]+$ && "$FOCUSSTART" =~ ^[0-9]+$ ]] && [ "$FOCUSWAIT" -lt 65536 ] \
  && [ "$FOCUSSTART" -lt 65536 ] || die "--focus-wait and --focus-start must be numbers below 65536"
if [ -n "$GALLERY" ]; then
  [[ "$GALLERY" =~ ^([0-9]+)-([0-9]+)$ ]] && [ "${BASH_REMATCH[1]}" -ge 1 ] \
    && [ "${BASH_REMATCH[2]}" -le 175 ] && [ "${BASH_REMATCH[1]}" -le "${BASH_REMATCH[2]}" ] \
    || die "bad --gallery: $GALLERY (A-B, part sets 1 to 175)"
  GALFIRST="${BASH_REMATCH[1]}"; GALLAST="${BASH_REMATCH[2]}"
  [[ "$GALLERYSTART" =~ ^[0-9]+$ ]] && [ "$GALLERYSTART" -lt 65536 ] || die "--gallery-start must be below 65536"
fi
[ -f "$FUNCS" ] || die "$FUNCS is missing"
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
TOOLCHAIN_IMAGE="${TOOLCHAIN_IMAGE:-conker}"
EMU_IMAGE="${EMU_IMAGE:-conker-emu-dyntrace}"
ROM="$REPO/baserom.us.z64"
[ -f "$ROM" ] || die "$ROM is missing: copy your US ROM there (README.md, Building)"
[ -f "$REPO/tools/n64splat/split.py" ] || die "the submodules are missing: git submodule update --init"

mkdir -p "$OUT/logs"
image() {  # image NAME CONTAINERFILE CONTEXT
  if [ "$REBUILD" = 1 ] || ! "$ENGINE" image inspect "$1" >/dev/null 2>&1; then
    echo "== building the image $1 (log: $OUT/logs/image-$1.log)"
    "$ENGINE" build -t "$1" -f "$2" "$3" >"$OUT/logs/image-$1.log" 2>&1 || die "image build failed, see the log"
  fi
}
image "$TOOLCHAIN_IMAGE" "$REPO/tools/toolchain/Containerfile" "$REPO"
image "$EMU_IMAGE" "$HERE/Containerfile" "$HERE"

tc() {  # tc DIR COMMAND: run COMMAND in the toolchain image, in DIR, without network access
  "$ENGINE" run --rm --network none "${USERARGS[@]}" -v "$1:/conker" -v "$HERE:/dyntrace:ro" -w /conker \
    "$TOOLCHAIN_IMAGE" bash -c "$2"
}

if [ "$REUSE" = 0 ] || [ ! -f "$OUT/base/.dyntrace-copy" ]; then
  rm -rf "$OUT/base"
  mkdir -p "$OUT/base"
  echo "== copying the tracked files of the working tree to $OUT/base"
  (cd "$REPO" && git ls-files -z --recurse-submodules | tar --null -T - --ignore-failed-read -cf - 2>/dev/null) \
    | tar -C "$OUT/base" -xf -
  cp "$ROM" "$OUT/base/baserom.us.z64"
  echo "== extracting the ROM (log: $OUT/logs/extract.log)"
  tc "$OUT/base" 'python3 tools/toolchain/patch_splat.py && make extract && make -C conker extract' \
    >"$OUT/logs/extract.log" 2>&1 || die "extraction failed, see the log"
  touch "$OUT/base/.dyntrace-copy"
fi

echo "== applying the edits to a copy: $OUT/tree"
rm -rf "$OUT/tree"
cp -a --reflink=auto "$OUT/base" "$OUT/tree"
if { [ "$CENSUS$HITS$ACTIONS" != 000 ] || [ -n "$GALLERY$PROBES" ]; } && [ "$FUNCS_SET" = 0 ]; then
  # --probes, --census, --focus, --gallery, --hits and --actions hook no functions by default: with the 174 entry
  # hooks too, the game code grows past the 0x1FC000 bytes that the page-fault handler pages in, and the link fails
  : >"$OUT/funcs.txt"
else
  cp "$FUNCS" "$OUT/funcs.txt"
fi
IARGS=(/conker --funcs /out/funcs.txt --map /out/map.tsv)
if [ -n "$PROBES" ]; then cp "$PROBES" "$OUT/probes.tsv"; IARGS+=(--probes /out/probes.tsv); fi
# the parts of runtime.c that the run needs (the game code has only about 7.9 KB of room: see runtime.c)
# a probe file needs the distinct-event code only for a uNNN tag or a helper of that part of runtime.c
DISTINCT_USE='[[:space:]]u[0-9]|dyn_(logu|actorKey|ownerKey|ctx|anim|source|hitTable|hitApply|hitResolve|hitScripted|playerAnim|timedEvent|scriptOp|actionsFrame)\b'
if [ "$HITS$ACTIONS" != 00 ] || { [ -n "$PROBES" ] && grep -v '^#' "$PROBES" | grep -qE "$DISTINCT_USE"; }; then
  IARGS+=(--define DYN_MODE_DISTINCT)
fi
if [ "$CENSUS" = 1 ]; then IARGS+=(--probes /dyntrace/census.tsv --define DYN_MODE_CENSUS); fi
if [ -n "$FOCUS" ]; then IARGS+=(--probes /dyntrace/focus.tsv --define DYN_MODE_FOCUS); fi
if [ -n "$GALLERY" ]; then IARGS+=(--probes /dyntrace/gallery.tsv --define DYN_MODE_GALLERY); fi
if [ "$HITS" = 1 ]; then IARGS+=(--probes /dyntrace/hits.tsv); fi
if [ "$ACTIONS" = 1 ]; then IARGS+=(--probes /dyntrace/actions.tsv); fi
for f in "${STUBS[@]}"; do IARGS+=(--stub "$f"); done
for k in "${!APPENDS[@]}"; do cp "${APPENDS[$k]}" "$OUT/append$k.c"; IARGS+=(--append "/out/append$k.c"); done
"$ENGINE" run --rm --network none "${USERARGS[@]}" -v "$OUT/tree:/conker" -v "$OUT:/out" -v "$HERE:/dyntrace:ro" \
  "$TOOLCHAIN_IMAGE" python3 /dyntrace/instrument.py "${IARGS[@]}"

echo "== building the ROM (log: $OUT/logs/build.log)"
tc "$OUT/tree" 'set -e
    make -C conker -j"$(nproc)" NON_MATCHING=1
    make -C conker replace NON_MATCHING=1
    rm -f build/conker.us.z64
    make -j"$(nproc)" NON_MATCHING=1
    python3 tools/n64crc.py build/conker.us.z64 --check
    mips-linux-gnu-nm conker/build/conker.us.elf' >"$OUT/logs/build.log" 2>&1 \
  || die "the build failed, see $OUT/logs/build.log (an old toolchain image without /opt/ido fails too: try --rebuild)"
grep -E '^[0-9a-f]{8} [TtWw] ' "$OUT/logs/build.log" | sort >"$OUT/syms.txt"
cp "$OUT/tree/build/conker.us.z64" "$OUT/dyntrace.z64"
if [ "$BUILDONLY" = 1 ]; then
  echo "== built $OUT/dyntrace.z64 (--build-only)"
  exit 0
fi

run() {  # run SCENARIO
  local s="$1" dir="$OUT/runs/$1" pokes=()
  rm -rf "$dir"; mkdir -p "$dir"
  if [[ "$s" =~ ^(L([0-9]+)(s([0-9]+))?|M([0-9]+)(b([0-9]+))?) ]]; then
    pokes+=(--poke 0x80400010=0x4459 --poke 0x80400012=0x4E57
            --poke "0x80400014=${BASH_REMATCH[2]:-0}" --poke "0x80400016=${BASH_REMATCH[4]:-0}")
    if [ -n "${BASH_REMATCH[5]}" ]; then  # a match (warp.c): the mode row and the number of bots
      pokes+=(--poke 0x8040001C=0x4D50 --poke "0x8040001E=$(( ${BASH_REMATCH[5]} | ${BASH_REMATCH[7]:-3} << 8 ))")
    fi
    for h in ${INPUT//,/ }; do pokes+=(--hold "$h"); done
    if [ ${#FOCUSTYPES[@]} -gt 0 ]; then  # the focus mailbox (runtime.c)
      pokes+=(--poke 0x80400050=0x4643 --poke "0x80400052=${#FOCUSTYPES[@]}" --poke "0x80400054=$FOCUSSTART"
              --poke "0x80400056=$FOCUSWAIT" --poke "0x8040007C=$FOCUSBORROW")
      for k in "${!FOCUSTYPES[@]}"; do pokes+=(--poke "$((0x80400058 + 2 * k))=${FOCUSTYPES[$k]}"); done
    fi
    if [ -n "$GALLERY" ]; then  # the gallery mailbox (runtime.c)
      pokes+=(--poke 0x804000B0=0x4741 --poke "0x804000B2=$GALLERYSTART" --poke "0x804000B4=$GALFIRST"
              --poke "0x804000B6=$GALLAST")
    fi
  fi
  if [[ "$s" == *+stub ]]; then
    pokes+=(--poke 0x80400030=0x5354 --poke "0x80400032=$(( (1 << ${#STUBS[@]}) - 1 ))")
  fi
  # xvfb-run must not be the container's first process (it then waits forever for the X server)
  timeout $((EMU_TIMEOUT + 120)) "$ENGINE" run --rm --network none "${USERARGS[@]}" -v "$dir:/out" \
    -v "$OUT/dyntrace.z64:/rom/rom.z64:ro" -v "$HERE:/dyntrace:ro" -w /opt/m64p "$EMU_IMAGE" bash -c \
    "timeout $EMU_TIMEOUT xvfb-run -a -s '-screen 0 640x480x24' python3 /dyntrace/m64run.py /rom/rom.z64 \
       --frames $FRAMES --shots '$SHOTS' --raw '$RAW' --shot-on-tag $SHOTTAG --shot-word 0x80400040 \
       --out /out ${pokes[*]} \
       --dump 0x80400000:0x400000:/out/trace.bin --dump 0x80000000:0x400000:/out/ram.bin" \
    >"$dir/emu.log" 2>&1 || { echo "dyntrace: the $s run failed, see $dir/emu.log" >&2; touch "$dir/FAILED"; }
  tail -1 "$dir/emu.log"
}

EMU_TIMEOUT=$((FRAMES / 10 + 300))
echo "$INPUT" | tr , '\n' >"$OUT/input.txt"  # the buttons held, for tally.py
echo "== running ${#SCEN[@]} scenario(s), $FRAMES frames each ($JOBS at a time)"
for s in "${SCEN[@]}"; do
  while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do wait -n || true; done
  run "$s" &
done
wait

python3 "$HERE/report.py" "$OUT" "${SCEN[@]}" >"$OUT/report.tsv"
if [ "$CENSUS" = 1 ]; then python3 "$HERE/census.py" "$OUT" "${SCEN[@]}"; fi
python3 "$HERE/tally.py" "$OUT" "${SCEN[@]}"  # the distinct events (uNNN probes, --hits, --actions, --gallery)
FAILED=0
for s in "${SCEN[@]}"; do if [ -e "$OUT/runs/$s/FAILED" ]; then FAILED=$((FAILED + 1)); fi; done
echo "== report: $OUT/report.tsv (events: $OUT/events.tsv)"
echo "time: $((SECONDS / 60)) min $((SECONDS % 60)) s"
if [ "$FAILED" -gt 0 ]; then
  echo "dyntrace: $FAILED run(s) failed or rendered no frame for 30 s (STALLED); their traces are partial" >&2
  exit 1
fi
