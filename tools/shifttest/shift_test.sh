#!/usr/bin/env bash
# shift_test.sh: check that the game still runs when its code moves.
#
# The script copies the tracked files of this working tree to build/shifttest/tree, extracts your ROM
# there, and builds one ROM per variant with NON_MATCHING=1:
#   base   no change (it must still match the original ROM)
#   init   two empty functions (16 bytes of code) added at the end of the first C file of the init segment
#   game   the same for the game segment
#   debugger  the same for the debugger segment (not in the default list)
# Then it boots each ROM in mupen64plus, in emulator modes 0 (interpreter) and 2 (dynamic recompiler),
# and takes screenshots at fixed frame numbers (--testshots). A run that stops early, for example
# because the game crashed or hung, gives fewer screenshots. These runs reach only the attract mode.
#
# Level scenarios (--levels) also start the game in a level. For them the script builds a second ROM of
# each variant, and of base too, from a patched copy (tools/dyntrace/levelpatch.py, the same edits as
# dyntrace): a level warp, and the seven anti-tamper checks switched off. Six of them add up a range of
# code and damage the game when the sum is wrong. Moved code changes what that code calls, so with the
# checks on, every level of a variant with moved code crashes. The patched ROMs never match the original,
# and the base ROM above is still the matching build. Each level run (tools/dyntrace/m64run.py) writes the level
# into the warp mailbox, takes screenshots at --level-frames (the level starts at about frame 1000) and
# passes when it has all its screenshots, the game is in that level at the end, and the run did not stall
# (no rendered frame for 30 s, for example after a crash).
#
# Usage: tools/shifttest/shift_test.sh [options] [VARIANT...]     (default variants: base init game)
#   --version us|eu|debug    the ROM to test (default us; eu and debug need baserom.<v>.z64). They build what
#                            conker/unmatched.<v>.txt lists from their ROM's asm: the padded files are shared C
#                            that the list does not name at all, and the level ROMs switch off the version's own
#                            sums (debug has none; levelpatch.py)
#   --modes "0 2"            emulator modes
#   --frames 600,1200,2400   frame numbers of the screenshots
#   --levels ["L4 L28"]      also run these level scenarios (default L4 L28): L<n> is level n (enum LevelId in
#                            conker/include/conker/game.h), L<n>s<m> is level n at spawn point m
#   --level-frames 1200,1800,2400   frame numbers of the screenshots in the level runs
#   --timeout 420            seconds that one emulator run may take
#   --jobs N                 emulator runs at the same time (default 2)
#   --make-jobs N            parallel jobs of each build's make (default: the number of CPUs)
#   --rebuild                build the container images again, even if they exist
# Environment: CONTAINER_ENGINE (podman or docker; default: podman if installed),
#   TOOLCHAIN_IMAGE (default conker, the image README.md builds), EMU_IMAGE (default conker-emu-shifttest),
#   LEVEL_EMU_IMAGE (default conker-emu-dyntrace, from tools/dyntrace/Containerfile; level runs only).
# Time on a fast host: about 6 minutes with the default variants (one attract run takes about 1 min 45 s,
# and two run at a time). --levels adds about 1.5 minutes: 3 more builds of a few seconds, and 12 level
# runs of 10 to 20 s, because m64run.py runs the emulator without its speed limit.
#
# Everything goes to build/shifttest/ (EU: build/shifttest-eu/, debug: build/shifttest-debug/), which is gitignored: the ROMs, the
# screenshots, the logs, summary.txt, montage.png and montage-levels.png. Never commit them: they contain
# game data.
set -euo pipefail

REPO="$(cd "$(dirname "$0")/../.." && pwd)"
VER=us
MODES="0 2"
FRAMES="600,1200,2400"
EMU_TIMEOUT=420
JOBS=2
MAKE_JOBS=""
REBUILD=0
VARIANTS=()
DEFAULT_LEVELS="L4 L28"
LEVELS=""
LEVEL_FRAMES="1200,1800,2400"

die() { echo "shift_test: $*" >&2; exit 2; }

while [ $# -gt 0 ]; do
  case "$1" in
    --version) VER="$2"; shift 2 ;;
    --modes) MODES="$2"; shift 2 ;;
    --frames) FRAMES="$2"; shift 2 ;;
    --levels) if [[ "${2:-}" =~ ^L[0-9] ]]; then LEVELS="$2"; shift 2; else LEVELS="$DEFAULT_LEVELS"; shift; fi ;;
    --level-frames) LEVEL_FRAMES="$2"; shift 2 ;;
    --timeout) EMU_TIMEOUT="$2"; shift 2 ;;
    --jobs) JOBS="$2"; shift 2 ;;
    --make-jobs) MAKE_JOBS="$2"; shift 2 ;;
    --rebuild) REBUILD=1; shift ;;
    -h|--help) sed -n '2,/^set -euo/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 0 ;;
    base|init|game|debugger) VARIANTS+=("$1"); shift ;;
    *) die "unknown argument: $1 (see --help)" ;;
  esac
done
[ ${#VARIANTS[@]} -gt 0 ] || VARIANTS=(base init game)
[[ "$VER" =~ ^(us|eu|debug)$ ]] || die "--version is us, eu or debug"
if [ "$VER" = us ]; then OUT="$REPO/build/shifttest"; ELF=conker/build/conker.us.elf
else OUT="$REPO/build/shifttest-$VER"; ELF=conker/build/$VER/conker.$VER.elf; fi
TREE="$OUT/tree"
[[ "$FRAMES" =~ ^[0-9]+(,[0-9]+)*$ ]] || die "--frames must be numbers separated by commas"
[[ "$LEVEL_FRAMES" =~ ^[0-9]+(,[0-9]+)*$ ]] || die "--level-frames must be numbers separated by commas"
for l in $LEVELS; do [[ "$l" =~ ^L[0-9]+(s[0-9]+)?$ ]] || die "bad level scenario: $l (L<n> or L<n>s<m>)"; done
[[ "$EMU_TIMEOUT" =~ ^[0-9]+$ && "$JOBS" =~ ^[1-9][0-9]*$ ]] || die "--timeout and --jobs must be numbers"
[[ -z "$MAKE_JOBS" || "$MAKE_JOBS" =~ ^[1-9][0-9]*$ ]] || die "--make-jobs must be a number"
MAKE_J="${MAKE_JOBS:-\$(nproc)}"
for m in $MODES; do [[ "$m" =~ ^[0-2]$ ]] || die "an emulator mode is 0, 1 or 2"; done
NSHOTS=$(( $(tr -cd , <<<"$FRAMES" | wc -c) + 1 ))
NSHOTS_L=$(( $(tr -cd , <<<"$LEVEL_FRAMES" | wc -c) + 1 ))
LEVEL_END=$(( $(tr , '\n' <<<"$LEVEL_FRAMES" | sort -n | tail -1) + 10 ))
# the level runs: base first (it tells a warp problem from a moved-code problem), then the other variants
LVARIANTS=()
if [ -n "$LEVELS" ]; then
  LVARIANTS=(base)
  for v in "${VARIANTS[@]}"; do [ "$v" = base ] || LVARIANTS+=("$v"); done
fi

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
EMU_IMAGE="${EMU_IMAGE:-conker-emu-shifttest}"
LEVEL_EMU_IMAGE="${LEVEL_EMU_IMAGE:-conker-emu-dyntrace}"

ROM="$REPO/baserom.$VER.z64"
[ -f "$ROM" ] || die "$ROM is missing: copy your ${VER^^} ROM there (README.md, Building)"
[ -f "$REPO/tools/n64splat/split.py" ] || die "the submodules are missing: git submodule update --init"
command -v git >/dev/null && command -v tar >/dev/null || die "git and tar are necessary"

image() {  # image NAME CONTAINERFILE CONTEXT
  if [ "$REBUILD" = 1 ] || ! "$ENGINE" image inspect "$1" >/dev/null 2>&1; then
    echo "== building the image $1 (log: $OUT/logs/image-$1.log)"
    "$ENGINE" build -t "$1" -f "$2" "$3" >"$OUT/logs/image-$1.log" 2>&1 || die "image build failed, see the log"
  fi
}

# tc COMMAND: run COMMAND in the toolchain image, in the copied tree, without network access.
tc() { "$ENGINE" run --rm --network none "${USERARGS[@]}" -v "$TREE:/conker" -w /conker "$TOOLCHAIN_IMAGE" \
         bash -c "$1"; }

rm -rf "$OUT"
mkdir -p "$OUT/logs" "$OUT/roms" "$OUT/shots" "$OUT/syms" "$TREE"
[ -z "$LEVELS" ] || mkdir -p "$OUT/levelshots"
image "$TOOLCHAIN_IMAGE" "$REPO/tools/toolchain/Containerfile" "$REPO"
image "$EMU_IMAGE" "$REPO/tools/shifttest/Containerfile" "$REPO/tools/shifttest"
[ -z "$LEVELS" ] || image "$LEVEL_EMU_IMAGE" "$REPO/tools/dyntrace/Containerfile" "$REPO/tools/dyntrace"

echo "== copying the tracked files of the working tree to $TREE"
(cd "$REPO" && git ls-files -z --recurse-submodules | tar --null -T - --ignore-failed-read -cf - 2>/dev/null) \
  | tar -C "$TREE" -xf -
cp "$ROM" "$TREE/baserom.$VER.z64"

echo "== extracting the ${VER^^} ROM (log: $OUT/logs/extract.log)"
tc "python3 tools/toolchain/patch_splat.py && make VERSION=$VER extract && make -C conker VERSION=$VER extract" \
  >"$OUT/logs/extract.log" 2>&1 || die "extraction failed, see the log"

# first_c SEGMENT: the first C file of a code segment in conker/conker.$VER.yaml that the build takes from
# conker/src, all of it: conker/unmatched.$VER.txt has no line of it (OBJECT, OBJECT:FUNCTION or OBJECT:.data)
# (path below conker/src).
first_c() {
  local list="$TREE/conker/unmatched.$VER.txt"
  [ -f "$list" ] || list=/dev/null
  awk -v seg="$1" '
    FILENAME == ARGV[1] { sub(/#.*/, ""); if (NF) { o = $1; sub(/:.*/, "", o); skip[o] = 1 }; next }
    $1 == "-" && $2 == "name:" { on = ($3 == seg); next }
    on && /\[0x[0-9A-Fa-f]+, *c, *[^]]+\]/ { f = $0; sub(/.*, *c, */, "", f); sub(/\].*/, "", f)
                                            if (!(f in skip)) { print f; exit } }
  ' "$list" "$TREE/conker/conker.$VER.yaml"
}

PAD='
void shift_test_pad(void) {
}

void shift_test_pad2(void) {
}
'
declare -A PADFILE
for v in "${VARIANTS[@]}"; do
  [ "$v" = base ] && continue
  f=$(first_c "$v")
  [ -n "$f" ] && [ -f "$TREE/conker/src/$f.c" ] || die "no first C file found for the $v segment"
  PADFILE[$v]="src/$f.c"
  cp "$TREE/conker/src/$f.c" "$OUT/pristine.$v.c"
done

build() {  # build VARIANT NAME: build the ROM of VARIANT from the tree as it is, as roms/NAME.z64
  local v="$1" name="$2"
  for w in "${!PADFILE[@]}"; do cp "$OUT/pristine.$w.c" "$TREE/conker/${PADFILE[$w]}"; done
  if [ "$v" != base ]; then
    printf '%s' "$PAD" >>"$TREE/conker/${PADFILE[$v]}"
    echo "== building $name: two empty functions added to conker/${PADFILE[$v]}"
  else
    echo "== building $name"
  fi
  tc "set -e
      make -C conker VERSION=$VER -j\"$MAKE_J\" NON_MATCHING=1
      make -C conker VERSION=$VER replace NON_MATCHING=1
      rm -f build/conker.$VER.z64
      make VERSION=$VER -j\"$MAKE_J\" NON_MATCHING=1
      python3 tools/n64crc.py build/conker.$VER.z64 --check
      mips-linux-gnu-nm $ELF" >"$OUT/logs/build-$name.log" 2>&1 \
    || die "the $name build failed, see $OUT/logs/build-$name.log"
  grep -E '^[0-9a-f]{8} [TtWw] ' "$OUT/logs/build-$name.log" | sort -k3 >"$OUT/syms/$name.txt"
  cp "$TREE/build/conker.$VER.z64" "$OUT/roms/$name.z64"
}
for v in "${VARIANTS[@]}"; do build "$v" "$v"; done
for w in "${!PADFILE[@]}"; do cp "$OUT/pristine.$w.c" "$TREE/conker/${PADFILE[$w]}"; done

if [ -n "$LEVELS" ]; then
  # The level ROMs come from the same copy with two more edits (the working tree never changes): the warp
  # and the anti-tamper checks off. The edits move code, so even level-base differs from the original.
  echo "== patching the copy for the level runs: warp and anti-tamper checks off (log: $OUT/logs/levelpatch.log)"
  tc "python3 tools/dyntrace/levelpatch.py /conker --version $VER" >"$OUT/logs/levelpatch.log" 2>&1 \
    || die "tools/dyntrace/levelpatch.py failed, see $OUT/logs/levelpatch.log"
  for w in "${!PADFILE[@]}"; do cp "$TREE/conker/${PADFILE[$w]}" "$OUT/pristine.$w.c"; done
  for v in "${LVARIANTS[@]}"; do build "$v" "level-$v"; done
  for w in "${!PADFILE[@]}"; do cp "$OUT/pristine.$w.c" "$TREE/conker/${PADFILE[$w]}"; done
fi

emu() {  # emu VARIANT MODE
  local shots="$OUT/shots/$1-m$2"
  mkdir -p "$shots"
  timeout $((EMU_TIMEOUT + 120)) "$ENGINE" run --rm --network none "${USERARGS[@]}" \
    -v "$shots:/out" -v "$OUT/roms/$1.z64:/rom/rom.z64:ro" "$EMU_IMAGE" bash -c \
    "mkdir -p /tmp/cfg && timeout $EMU_TIMEOUT xvfb-run -a -s '-screen 0 640x480x24' ./mupen64plus \
       --nosaveoptions --corelib ./libmupen64plus.so.2 --plugindir . --datadir . --configdir /tmp/cfg \
       --gfx mupen64plus-video-rice.so --rsp mupen64plus-rsp-hle.so --audio dummy --input dummy \
       --emumode $2 --resolution 320x240 --set Core[ScreenshotPath]=/out --testshots $FRAMES /rom/rom.z64" \
    >"$OUT/logs/emu-$1-m$2.log" 2>&1 || true
}

levelemu() {  # levelemu VARIANT LEVEL MODE: boot roms/level-VARIANT.z64 into LEVEL (m64run.py)
  local dir="$OUT/levelshots/$1-$2-m$3" addr rc
  mkdir -p "$dir"
  [[ "$2" =~ ^L([0-9]+)(s([0-9]+))?$ ]]
  # the game's current-level global, by name (tools/rename.py does not update this script: keep it in step)
  addr=$(awk '$3 == "level" && $2 ~ /^[BbDdSsGg]$/ { print $1 }' "$OUT/logs/build-level-$1.log")
  # the warp mailbox (warp.c) and, at the end, the warp flag and the current level
  timeout $((EMU_TIMEOUT + 120)) "$ENGINE" run --rm --network none "${USERARGS[@]}" -v "$dir:/out" \
    -v "$OUT/roms/level-$1.z64:/rom/rom.z64:ro" -v "$TREE/tools/dyntrace:/dyntrace:ro" -w /opt/m64p \
    "$LEVEL_EMU_IMAGE" bash -c \
    "timeout $EMU_TIMEOUT xvfb-run -a -s '-screen 0 640x480x24' python3 /dyntrace/m64run.py /rom/rom.z64 \
       --emumode $3 --frames $LEVEL_END --shots $LEVEL_FRAMES --out /out --frame-word 0 \
       --poke 0x80400010=0x4459 --poke 0x80400012=0x4E57 \
       --poke 0x80400014=${BASH_REMATCH[1]} --poke 0x80400016=${BASH_REMATCH[3]:-0} \
       --dump 0x80400018:4:/out/warped.bin ${addr:+--dump 0x$addr:4:/out/level.bin}" \
    >"$OUT/logs/emu-level-$1-$2-m$3.log" 2>&1 && rc=0 || rc=$?
  echo "$rc" >"$dir/exit"
}

echo "== booting ${#VARIANTS[@]} ROM(s) in modes $MODES, screenshots at frames $FRAMES ($JOBS at a time)"
[ -z "$LEVELS" ] || echo "== and ${#LVARIANTS[@]} level ROM(s) in $LEVELS, screenshots at frames $LEVEL_FRAMES"
for v in "${VARIANTS[@]}"; do
  for m in $MODES; do
    while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do wait -n || true; done
    emu "$v" "$m" &
  done
done
for v in "${LVARIANTS[@]}"; do
  for l in $LEVELS; do
    for m in $MODES; do
      while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do wait -n || true; done
      levelemu "$v" "$l" "$m" &
    done
  done
done
wait

word() { [ -s "$1" ] && printf '%d' "0x$(od -An -v -tx1 "$1" | tr -d ' \n')" || echo -; }  # a big-endian u32 dump

base_sha=$(cut -c1-40 "$REPO/conker.$VER.sha1")
fail=0
{
  echo "Version: ${VER^^}"
  printf '%-9s %-12s %-8s %-22s %s\n' VARIANT ROM_SHA1 MOVED PAD_ADDRESS SCREENSHOTS
  for v in "${VARIANTS[@]}"; do
    sha=$(sha1sum "$OUT/roms/$v.z64" | cut -c1-40)
    moved=-
    [ -f "$OUT/syms/base.txt" ] && moved=$(awk 'NR == FNR { a[$3] = $1; next } ($3 in a) && a[$3] != $1 { n++ }
                                               END { print n + 0 }' "$OUT/syms/base.txt" "$OUT/syms/$v.txt")
    pad=$(awk '$3 == "shift_test_pad" { print $1 }' "$OUT/syms/$v.txt")
    note=""
    if [ "$v" = base ]; then
      if [ "$sha" = "$base_sha" ]; then note=" (matches the original ROM)"; else note=" (DIFFERS from the original ROM)"; fail=1; fi
    elif [ -z "$pad" ]; then
      fail=1; pad=MISSING
    fi
    runs=""
    for m in $MODES; do
      n=$(find "$OUT/shots/$v-m$m" -name '*.png' | wc -l)
      [ "$n" -eq "$NSHOTS" ] || fail=1
      runs+="mode $m: $n/$NSHOTS  "
    done
    printf '%-9s %-12s %-8s %-22s %s%s\n' "$v" "${sha:0:12}" "$moved" "${pad:--}" "$runs" "$note"
  done
  echo "MOVED: symbols whose address differs from the base build. PAD_ADDRESS: the address of shift_test_pad."
  if [ -n "$LEVELS" ]; then
    echo
    echo "Level runs (patched copies: level warp, anti-tamper checks off; screenshots at frames $LEVEL_FRAMES):"
    printf '%-9s %-8s %-8s %s\n' VARIANT LEVEL MOVED RUNS
    for v in "${LVARIANTS[@]}"; do
      moved=$(awk 'NR == FNR { a[$3] = $1; next } ($3 in a) && a[$3] != $1 { n++ }
                   END { print n + 0 }' "$OUT/syms/level-base.txt" "$OUT/syms/level-$v.txt")
      for l in $LEVELS; do
        want=${l#L}; want=${want%%s*}
        runs=""
        for m in $MODES; do
          dir="$OUT/levelshots/$v-$l-m$m"
          n=$(find "$dir" -maxdepth 1 -name '*.png' | wc -l)
          rc=$(cat "$dir/exit" 2>/dev/null || echo -)
          warped=$(word "$dir/warped.bin")
          lv=$(word "$dir/level.bin")
          st="$n/$NSHOTS_L"
          if [ "$warped" != 1 ]; then st+=" no-warp"; fi
          if [ "$lv" != "$want" ]; then st+=" level=$lv"; fi
          if grep -q STALLED "$OUT/logs/emu-level-$v-$l-m$m.log"; then st+=" STALLED"
          elif [ "$rc" != 0 ]; then st+=" exit=$rc"; fi
          [ "$st" = "$n/$NSHOTS_L" ] && [ "$n" -eq "$NSHOTS_L" ] || fail=1
          runs+="mode $m: $st  "
        done
        printf '%-9s %-8s %-8s %s\n' "$v" "$l" "$moved" "$runs"
      done
    done
    echo "MOVED: symbols whose address differs from the patched base build. A run passes with all its"
    echo "screenshots, in the level at the end, and no stall. no-warp: the warp did not run; level=N: the game"
    echo "was in level N at the end; STALLED: no frame for 30 s (a crash or a hang)."
  fi
  if [ "$fail" = 0 ]; then echo "RESULT: PASS"; else echo "RESULT: FAIL"; fi
  echo "time: $((SECONDS / 60)) min $((SECONDS % 60)) s"
} >"$OUT/summary.txt"
cat "$OUT/summary.txt"

# One row of screenshots for each run, to look at by eye.
"$ENGINE" run --rm --network none "${USERARGS[@]}" -v "$OUT:/st" -w /st/shots "$EMU_IMAGE" bash -c \
  'set -- */*.png; [ -e "$1" ] && montage -font /opt/m64p/font.ttf -label "%d" -geometry 160x120+2+2 -tile '"$NSHOTS"'x */*.png /st/montage.png' \
  >"$OUT/logs/montage.log" 2>&1 && echo "screenshots: $OUT/montage.png" || true
if [ -n "$LEVELS" ]; then
  "$ENGINE" run --rm --network none "${USERARGS[@]}" -v "$OUT:/st" -w /st/levelshots "$EMU_IMAGE" bash -c \
    'set -- */*.png; [ -e "$1" ] && montage -font /opt/m64p/font.ttf -label "%d" -geometry 160x120+2+2 -tile '"$NSHOTS_L"'x */*.png /st/montage-levels.png' \
    >"$OUT/logs/montage-levels.log" 2>&1 && echo "level screenshots: $OUT/montage-levels.png" || true
fi
exit "$fail"
