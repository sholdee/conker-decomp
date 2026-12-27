#!/usr/bin/env bash
# Load the release programs of port/build/release on each target system of targets.sh:
#
#     port/package/release/loadcheck.sh
#
# A second proof beside symcheck.py, on the real systems. Each target is its official image, pinned by digest, with
# the run-time packages of a desktop that the programs need (GTK 3 and zlib) from the distribution's own archive.
# So this check needs the network. In the container, ldd -r loads each program as the dynamic loader does at a start,
# with every symbol bound, and runs no program code. A library or symbol version that the system lacks shows as
# "not found", a symbol as "undefined symbol". The presenter then runs once with --settings, which prints the
# default settings without SDL and without a window. No game runs and no ROM is used.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
out=$(cd -- "$here/../../build/release" && pwd)
source "$here/targets.sh"
for program in strict/conker rt64/game/conker-play rt64/libconker-gpu.so front/presenter; do
    [[ -f $out/$program ]] || { echo "missing $out/$program: run port/package/release/build.sh first" >&2; exit 1; }
done
status=0
for target in $(printf '%s\n' "${!TARGETS[@]}" | sort); do
    echo "== $target ${TARGETS[$target]}"
    # --init: no process is left behind. The programs are mounted read-only at the layout of build/release, so
    # conker-play finds libconker-gpu.so through its RUNPATH $ORIGIN/.., as in a package.
    if podman run --rm --init --security-opt label=disable -v "$out/strict/conker:/r/conker:ro" \
        -v "$out/rt64/libconker-gpu.so:/r/rt64/libconker-gpu.so:ro" \
        -v "$out/rt64/game/conker-play:/r/rt64/game/conker-play:ro" -v "$out/front/presenter:/r/presenter:ro" \
        -e DEBIAN_FRONTEND=noninteractive "${TARGETS[$target]}" bash -eu -o pipefail -c '
        apt-get update -qq >/dev/null
        apt-get install -y -qq --no-install-recommends libgtk-3-0 zlib1g >/dev/null
        . /etc/os-release
        echo "$PRETTY_NAME, $(ldd --version | head -1)"
        bad=0
        for program in /r/conker /r/rt64/game/conker-play /r/rt64/libconker-gpu.so /r/presenter; do
            # The library alone: its undefined symbols are the game program'"'"'s, so it gets ldd without -r.
            flags=(-r)
            [[ $program == *.so ]] && flags=()
            report=$(ldd "${flags[@]}" "$program" 2>&1) || { echo "$program: ldd failed"; bad=1; }
            problems=$(grep -E "not found|undefined symbol|No such file" <<<"$report" || [[ $? == 1 ]])
            if [[ -n $problems ]]; then
                echo "$program: FAIL"; echo "$problems" | sed "s/^/    /"; bad=1
            else
                echo "$program: PASS ($(grep -c "=>" <<<"$report") libraries)"
            fi
        done
        settings=$(XDG_CONFIG_HOME=$(mktemp -d) /r/presenter --settings) || { echo "presenter --settings failed"; bad=1; }
        echo "presenter --settings: $(wc -l <<<"$settings") lines"
        exit $bad
    '; then
        echo "$target: PASS"
    else
        echo "$target: FAIL"
        status=1
    fi
done
exit $status
