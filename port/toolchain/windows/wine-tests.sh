#!/usr/bin/env bash
# The early warning of the Windows build (phase 7): its unit tests under Wine, then one strict replay under Wine.
# A pass under Wine is not proof that Windows works: Wine maps memory with Linux mmap, and its C runtime is not
# Microsoft's.
#
#     port/toolchain/windows/wine-tests.sh BUILD_DIR [REF_DIR FRAMES]
#
# BUILD_DIR is a Windows build (port/toolchain/windows/x86_64-w64-mingw32.cmake). The tests run with ctest in the
# container (port/toolchain/windows/run.sh), each program under wine. With REF_DIR and FRAMES it then replays the
# reference REF_DIR (reference-prefix.orc, audio.bin, calls.bin, seed.eep, and heap-refusals.bin if present) for FRAMES
# STATE records, as the gate's strict software replay does (picture, mixer, audio timing and calls), and compares the
# output with port/tools/orccompare.py. Outputs: BUILD_DIR/wine-replay/. The replay waits until fewer than
# PORT_GAME_CAP game processes (1 to 16, default 4) run on this computer, so that several test runs do not slow
# each other down. Values outside 1 to 16 use 4. Each run has a time limit.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../../.." && pwd)"
[ $# -eq 1 ] || [ $# -eq 3 ] || { sed -n '2,/^set -uo/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 2; }
BUILD="$(realpath "$1")"
RUN="$HERE/run.sh"
export WINEDLLOVERRIDES="winedbg.exe=d;mscoree=;mshtml="
# The running games, as game_count in port/tools/rt64gate.py. State Z is a finished process that nobody collected.
# In state Zl another thread of it still runs.
games() { ps -eo stat=,comm= | awk '($1 !~ /^Z/ || $1 ~ /l/) && $2 ~ /^(conker|c32|c64)/ && $2 !~ /^conker-(live|gbi-prob)$/' | wc -l; }
wait_slot() {
  local cap=${PORT_GAME_CAP:-4}
  [[ $cap =~ ^([1-9]|1[0-6])$ ]] || cap=4
  while [ "$(games)" -ge "$cap" ]; do
    echo "wine-tests: $(games) game processes run; waiting for fewer than $cap" >&2
    sleep 60
  done
}

# The unit tests start no game program: the tests that run conker.exe (romdata_boot and the oracle checks) need
# CONKER_PORT_ROM, so it is unset here (run.sh would pass it on), and they skip. Their Python starts the program
# without Wine.
echo "== unit tests under Wine (ctest)"
# The lock keeps rt64/build-windows.sh out of the same Wine prefix.
env -u CONKER_PORT_ROM flock "$REPO/port/build/wine.lock" "$RUN" env WINEDLLOVERRIDES="$WINEDLLOVERRIDES" timeout 1800 ctest --test-dir "$BUILD" --output-on-failure \
  --timeout 300 -j 4
TESTS=$?
echo "wine-tests: ctest rc=$TESTS"
[ $# -eq 3 ] || exit $TESTS

REF="$(realpath "$2")" FRAMES="$3"
OUT="$BUILD/wine-replay"
NAME="$(basename "$REF")"
mkdir -p "$OUT"
rm -f "$OUT/$NAME.eep" "$OUT/$NAME.orc" "$OUT/$NAME.final.eep"
cp "$REF/seed.eep" "$OUT/$NAME.eep" && chmod u+w "$OUT/$NAME.eep"  # the reference files are read-only
LIST=() CMP=()
if [ -f "$REF/heap-refusals.bin" ]; then
  LIST=(PORT_ORACLE_HEAP_REFUSALS="$REF/heap-refusals.bin") CMP=(--heap-refusals "$REF/heap-refusals.bin")
fi
echo "== strict replay of $NAME under Wine ($FRAMES STATE records)"
# The lock comes first, so that the count of games is new when the replay starts. The container does not inherit it.
exec 9> "$REPO/port/build/wine.lock"
flock 9
wait_slot
CONKER_PORT_WIN_RO="$REF" "$RUN" env WINEDLLOVERRIDES="$WINEDLLOVERRIDES" PORT_PICTURE=1 PORT_AUDIO_MIXER=1 \
  PORT_ORACLE_REPLAY="$REF/reference-prefix.orc" PORT_ORACLE_AUDIO_TIMING="$REF/audio.bin" \
  PORT_ORACLE_AUDIO_CALLS="$REF/calls.bin" PORT_ORACLE_FRAMES="$FRAMES" PORT_ORACLE_EEPROM="$OUT/$NAME.eep" \
  PORT_ORACLE_OUT="$OUT/$NAME.orc" PORT_ORACLE_EEPROM_OUT="$OUT/$NAME.final.eep" "${LIST[@]}" \
  timeout 3600 wine "$BUILD/conker.exe" "$REPO/baserom.us.z64" > "$OUT/$NAME.log" 2>&1 9>&-
REPLAY=$?
exec 9>&-
echo "wine-tests: replay rc=$REPLAY"
grep "oracle:" "$OUT/$NAME.log" | tail -3
# The replay passes when orccompare.py finds all FRAMES STATE records equal. For the short segments w3, b1 and brt
# the recording has 200 records past the timed window, so "stopped (complete) after FRAMES" with rc 1 also passes,
# as in port/tools/rt64gate.py. A missing output fails.
COMPARE=1
rm -f "$OUT/$NAME.orccompare"
if [ -f "$OUT/$NAME.orc" ]; then
  CONKER_PORT_WIN_RO="$REF" "$RUN" python3 -B port/tools/orccompare.py "$REF/reference-prefix.orc" "$OUT/$NAME.orc" \
    "${CMP[@]}" > "$OUT/$NAME.orccompare" 2>&1
  ORC=$?
  FIRST="$(head -1 "$OUT/$NAME.orccompare")"
  echo "orccompare rc=$ORC" >> "$OUT/$NAME.orccompare"
  head -8 "$OUT/$NAME.orccompare"
  TAIL="first difference: STATE record $FRAMES: the port stopped (complete) after $FRAMES STATE records; the recording has $((FRAMES + 200))"
  if [ $ORC -eq 0 ] && [ "$FIRST" = "orccompare: $FRAMES STATE records match" ]; then
    COMPARE=0
  elif [ $ORC -eq 1 ] && [ "$FIRST" = "$TAIL" ]; then
    case "$NAME" in
      w3|b1|brt) COMPARE=0 ;;
    esac
  fi
else
  echo "wine-tests: no replay output ($OUT/$NAME.orc)"
fi
echo "wine-tests: replay $([ $REPLAY -eq 0 ] && [ $COMPARE -eq 0 ] && echo PASS || echo FAIL) (program rc=$REPLAY, compare $([ $COMPARE -eq 0 ] && echo passed || echo failed))"
rm -f "$OUT/$NAME.eep"
exit $(( TESTS != 0 || REPLAY != 0 || COMPARE != 0 ))
