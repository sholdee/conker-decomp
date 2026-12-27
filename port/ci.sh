#!/usr/bin/env bash
# Run every check of the port, in the toolchain container (port/docs/testing.md, "Checks").
#
#     port/ci.sh [--quick] [--equiv-deep-all]
#
# On the host it waits for this machine's lock of port/ci.sh (port/toolchain/cilock.sh), so that only one run
# goes at a time, then starts itself again inside the container (port/toolchain/run.sh). It builds the port's
# code and tests with GCC and Clang, Debug (with sanitizers) and Release, runs the tests, does the same with the 64-bit
# Clang Release build (PORT_64BIT: some unit tests can fail only at 64 bits), runs the unit
# tests of the check scripts and of the oracle tools (port/oracle/test_*.py; a test that needs an archive outside the
# repository skips), the count of the game's rewritten float-to-unsigned conversions (port/tools/idoconvcheck.py),
# the census of the game source with its warning limit and the narrow-return check (port/tools/narrowretcheck.py),
# the port-edit check, the game-data check, the allow-list check (port/package/allowcheck.py), and the native
# launcher's core (port/launcher) with its tests. It prints a table and exits non-zero if any step fails. Each step's
# output is in port/build/ci/<step>.log.
#
# Optional: CONKER_PORT_ROM=<your ROM> compares port/ with the ROM's bytes, and CONKER_PORT_EXTRACTED=<dir> with the
# files there (for example the assets/ that `make extract` writes). With the ROM, the settings isolation replay runs too,
# if you have a recording of the attract mode (port/oracle/README.md): in the folder CONKER_PORT_ATTRACT, or in
# build/oracle-fixtures/attract-v5. Without the recording this step says SKIP.
#
# The deep run: in GCC Release and Clang Release, the test equiv_deep runs the equivalence specs (routines) whose spec
# file or C version changed since the base commit, with --count 20 (port/tools/equiv/deep.py). A change to the
# tool outside its specs, to a header outside port/front/ and port/launcher/, to tests/equiv_runner.c or to
# CMakeLists.txt runs every spec. With no such change it adds nothing. --equiv-deep-all runs every spec (about 3 minutes
# more in each build). Use it before you merge a change to the compiler options.
#
# The base commit: the deep run, the warning limit, the port-edit check and the allow-list check compare the tree with
# the commit that the change starts from. In a clone of the published repository that is the merge base with
# origin/master, or the commit before it if you changed nothing. PORT_BASE_REF=<branch> names another branch. The rules
# are in port/tools/portbase.py. A check that finds no base fails: a clone with --depth 1 has too little history.
#
# --quick is the quick tier, for a contributor before a pull request. It is not a merge gate: a maintainer runs the
# full port/ci.sh on the merge result. It builds Clang Release only (the build that counts for the replay gates,
# ADR 0019) and runs its tests with the same deep run, the argument-order check of Clang Release, the unit tests of
# the check scripts and of the oracle tools, the census with its warning limit and the narrow-return check, the port-edit
# check, the game-data check, the allow-list check and the native launcher's core with its tests. The census
# compiles the game with both compilers itself, so the warning limit runs in the quick tier too. The table and the
# last line say QUICK.
set -uo pipefail
PORT="$(cd "$(dirname "$0")" && pwd)"
if [ -z "${CONKER_PORT_TC:-}" ]; then
  if [ -n "${CONKER_PORT_ROM:-}" ] && [ -z "${CONKER_PORT_ATTRACT:-}" ] &&
      [ -d "$PORT/../build/oracle-fixtures/attract-v5" ]; then
    export CONKER_PORT_ATTRACT="$PORT/../build/oracle-fixtures/attract-v5"
  fi
  exec "$PORT/toolchain/cilock.sh" "$PORT/toolchain/run.sh" "$PORT/ci.sh" "$@"
fi
cd "$PORT/.." || exit 2
deep_args=()
quick=0
for arg in "$@"; do
  case $arg in
    --equiv-deep-all) deep_args+=(--all) ;;
    --quick) quick=1 ;;
    *) echo "port/ci.sh: unknown option $arg" >&2; exit 2 ;;
  esac
done
LOGS=port/build/ci
rm -rf "$LOGS" && mkdir -p "$LOGS"
results=()
failed=0

step() {   # step NAME COMMAND...: run one step, log its output, record the result
  local name=$1 start end status
  shift
  start=$(date +%s)
  if "$@" >"$LOGS/$name.log" 2>&1; then status=PASS; else status=FAIL; failed=1; fi
  end=$(date +%s)
  results+=("$(printf '%-28s %s  %3ss  %s' "$name" "$status" $((end - start)) "$(tail -n 1 "$LOGS/$name.log" | cut -c1-70)")")
  if [ "$status" = FAIL ]; then
    echo "--- $name failed; the end of $LOGS/$name.log:"
    tail -n 20 "$LOGS/$name.log"
  fi
}

build() {   # build CC TYPE [64]: a clean CMake tree, the build and the tests (with the deep run in 32-bit Release)
  local dir="port/build/cmake-$1-${2,,}${3:+-$3}" deep="" width=OFF
  [ "${3:-}" = 64 ] && width=ON
  [ "$2" = Release ] && [ "$width" = OFF ] && deep=$deep_specs
  rm -rf "$dir"
  cmake -S port -B "$dir" -G Ninja -DCMAKE_C_COMPILER="$1" -DCMAKE_BUILD_TYPE="$2" "-DEQUIV_DEEP=$deep" \
    -DPORT_64BIT="$width" &&
    cmake --build "$dir" && ctest --test-dir "$dir" --no-tests=error --output-on-failure -j "$(nproc)" &&
    # Only a 64-bit tree registers pointer_zexts, so this stops a tree that is not 64-bit or lost the test.
    { [ "$width" = OFF ] || ctest --test-dir "$dir" -R '^pointer_zexts$' --no-tests=error --output-on-failure; }
}

step equiv-deep-select python3 port/tools/equiv/deep.py --out "$LOGS/equiv-deep.txt" "${deep_args[@]}"
deep_specs=$(cat "$LOGS/equiv-deep.txt" 2>/dev/null)
skip() {   # skip NAME REASON: record a step that the quick tier does not run
  results+=("$(printf '%-28s %s  %3ss  %s' "$1" SKIP 0 "$2")")
}

builds=()
for cc in gcc clang; do
  for type in Debug Release; do
    if [ "$quick" -eq 1 ] && [ "$cc-$type" != clang-Release ]; then
      # An old tree of a skipped build must not stay: a later full attract check would gate on its binary.
      rm -rf "port/build/cmake-$cc-${type,,}"
      skip "build-$cc-${type,,}" "quick tier: Clang Release only (old tree removed)"
    else
      builds+=("port/build/cmake-$cc-${type,,}")
      step "build-$cc-${type,,}" build "$cc" "$type"
    fi
  done
done
# The native launcher's core (port/launcher): a CMake project of its own, apart from the game build. Both tiers build
# it with Clang Release and run its tests, which compare its bytes with Python's.
launcher() {
  local dir=port/build/cmake-launcher
  rm -rf "$dir"
  cmake -S port/launcher -B "$dir" -G Ninja -DCMAKE_CXX_COMPILER=clang++-18 -DCMAKE_BUILD_TYPE=Release &&
    cmake --build "$dir" -j 8 && ctest --test-dir "$dir" --no-tests=error --output-on-failure -j 4
}
step launcher launcher
# The 64-bit tree is not in builds: the front-end check reads the four 32-bit game builds.
if [ "$quick" -eq 1 ]; then
  skip build-clang-release-64 "quick tier: Clang Release only"
else
  step build-clang-release-64 build clang Release 64
fi
if [ "$quick" -eq 1 ]; then
  step arg-order python3 port/tools/argorder.py --builds clang-release
else
  step arg-order python3 port/tools/argorder.py
fi
step ido-conversions python3 port/tools/idoconvcheck.py
step front-end python3 port/tools/frontcheck.py "${builds[@]}"
step check-unit-tests python3 -m unittest discover -s port/tests -t port/tests -v
# PYTHONDONTWRITEBYTECODE: the Python processes that the tests start write no __pycache__ either (python3 -B covers only
# the test process). Other steps that import the oracle modules, such as the build (tools/genstate.py), still write one.
step oracle-unit-tests env PYTHONDONTWRITEBYTECODE=1 python3 -B -m unittest discover -s port/oracle -t port/oracle -v
if [ -z "${CONKER_PORT_ROM:-}" ]; then
  skip settings-isolation "needs CONKER_PORT_ROM"
elif [ -z "${CONKER_PORT_ATTRACT:-}" ]; then
  skip settings-isolation "needs a recording of the attract mode (CONKER_PORT_ATTRACT)"
else
  step settings-isolation python3 -B port/oracle/check_settings.py
fi
step census python3 port/tools/census.py
step narrow-returns python3 port/tools/narrowretcheck.py
step warning-limit python3 port/tools/warnlimit.py
step port-edits python3 port/tools/porteditcheck.py
data_args=()
[ -n "${CONKER_PORT_ROM:-}" ] && data_args+=(--rom "$CONKER_PORT_ROM")
[ -n "${CONKER_PORT_EXTRACTED:-}" ] && data_args+=(--extracted "$CONKER_PORT_EXTRACTED")
step game-data python3 port/tools/gamedatacheck.py "${data_args[@]}"
# Only a maintainer approves a change of the allow list of the packages: each commit that changes it names the approval.
step allow-list python3 port/package/allowcheck.py

tier=""
echo
if [ "$quick" -eq 1 ]; then
  tier=" --quick (QUICK tier: not a merge gate)"
  echo "QUICK tier: Clang Release only. The merge gate is the full port/ci.sh on the merge result."
fi
printf '%-28s %s  %4s  %s\n' STEP RESULT TIME "LAST LINE"
printf '%s\n' "${results[@]}"
if [ "$failed" -ne 0 ]; then
  echo "port/ci.sh$tier: FAIL"
  exit 1
fi
echo "port/ci.sh$tier: PASS"
