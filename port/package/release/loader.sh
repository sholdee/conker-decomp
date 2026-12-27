#!/usr/bin/env bash
# The loader check of the release build: the real dynamic loader of Ubuntu 22.04 loads each release program.
#
#     port/package/release/loader.sh                  the four programs of port/build/release
#     port/package/release/loader.sh NAME=FILE...     the same four, with FILE in place of the program NAME
#
# The four programs are always checked, each at its package path: strict/conker, rt64/game/conker-play,
# rt64/libconker-gpu.so and front/presenter. NAME=FILE replaces one of them for a test (a gated or a crafted file).
# port/package/release/build.sh runs this check with no arguments, and deletes the programs if it fails.
#
# The container is the loader image (Loader.Containerfile: the pinned ubuntu:22.04 base with GTK 3). Its package
# versions must equal loader-packages.txt. It runs with no network, and the programs are mounted read-only at their
# package paths, so conker-play finds libconker-gpu.so through its RUNPATH $ORIGIN/.. as in a package. ldd -r loads
# each program as the loader does at a start, with every symbol bound, and runs no program code. libconker-gpu.so's
# undefined symbols are those of GTK, GLib and the C and C++ libraries, so ldd -r binds them too.
#
# ldd exits with status 0 even when a library or version is missing, so the check reads the whole report. Every line
# must have one of these forms, and anything else fails:
#     <tab>linux-vdso.so.1 (0x...)                      once
#     <tab>/lib64/ld-linux-x86-64.so.2 (0x...)          once: the program's interpreter (PT_INTERP)
#     <tab>NAME => /lib/x86_64-linux-gnu/NAME (0x...)   a system library, under its own name
#     <tab>libconker-gpu.so => /r/rt64/game/../libconker-gpu.so (0x...)   conker-play only
# libc.so.6 must be in the report, and ldd must exit with status 0. symcheck.py is the fast first check. This check
# is the final word.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
out=$(cd -- "$here/../.." && pwd)/build/release
names=(strict/conker rt64/game/conker-play rt64/libconker-gpu.so front/presenter)
declare -A files=()
for name in "${names[@]}"; do
    files[$name]=$out/$name
done
declare -A replaced=()
for pair in "$@"; do
    name=${pair%%=*}
    [[ $pair == *=* && -v "files[$name]" && ! -v "replaced[$name]" ]] \
        || { echo "loader.sh: not one of the four programs, or given twice: $pair" >&2; exit 2; }
    files[$name]=${pair#*=}
    replaced[$name]=1
done
mounts=()
for name in "${names[@]}"; do
    file=${files[$name]}
    [[ -f $file ]] || { echo "loader.sh: missing $file" >&2; exit 2; }
    [[ -x $file ]] || { echo "loader.sh: $file is not executable" >&2; exit 2; }
    mounts+=(-v "$(realpath -- "$file"):/r/$name:ro")
done
image="conker-release-loader:$(sha256sum "$here/Loader.Containerfile" | cut -c1-16)"
if ! podman image exists "$image"; then
    podman build -q --security-opt label=disable -t "$image" -f "$here/Loader.Containerfile" "$here" >/dev/null
fi
podman run --rm --pull=never --network none --init --security-opt label=disable \
    -v "$here/loader-packages.txt:/expected-packages.txt:ro" "${mounts[@]}" "$image" bash -u -o pipefail -c '
    . /etc/os-release
    echo "loader: $PRETTY_NAME, $(ldd --version | head -1)"
    if ! diff /expected-packages.txt /loader-packages.txt; then
        echo "loader: the image packages differ from loader-packages.txt"
        exit 1
    fi
    bad=0
    for program in "$@"; do
        report=$(ldd -r "$program" 2>&1)
        status=$?
        problems="" vdso=0 interp=0 libc=0
        while IFS= read -r line; do
            if [[ $line =~ ^$'"'"'\t'"'"'linux-vdso\.so\.1\ \(0x[0-9a-f]+\)$ ]]; then
                vdso=$((vdso + 1))
            elif [[ $line =~ ^$'"'"'\t'"'"'/lib64/ld-linux-x86-64\.so\.2\ \(0x[0-9a-f]+\)$ ]]; then
                interp=$((interp + 1))
            elif [[ $line =~ ^$'"'"'\t'"'"'([A-Za-z0-9_.+-]+)\ =\>\ (/[^ ]+)\ \(0x[0-9a-f]+\)$ ]] && {
                    [[ ${BASH_REMATCH[2]} == "/lib/x86_64-linux-gnu/${BASH_REMATCH[1]}" ]] ||
                    [[ $program == /r/rt64/game/conker-play && ${BASH_REMATCH[1]} == libconker-gpu.so &&
                       ${BASH_REMATCH[2]} == /r/rt64/game/../libconker-gpu.so ]]; }; then
                [[ ${BASH_REMATCH[1]} == libc.so.6 ]] && libc=$((libc + 1))
            else
                problems+="$line"$'"'"'\n'"'"'
            fi
        done <<<"$report"
        [[ $vdso == 1 ]] || problems+="linux-vdso.so.1 is in the report $vdso times"$'"'"'\n'"'"'
        [[ $interp == 1 ]] || problems+="/lib64/ld-linux-x86-64.so.2 is in the report $interp times"$'"'"'\n'"'"'
        [[ $libc == 1 ]] || problems+="libc.so.6 is in the report $libc times"$'"'"'\n'"'"'
        if [[ $status -ne 0 || -n $problems ]]; then
            echo "${program#/r/}: FAIL (ldd status $status)"
            printf "%s" "$problems" | sed "s/^/    problem: /"
            sed "s/^/    /" <<<"$report" | head -20
            bad=1
        else
            echo "${program#/r/}: PASS ($(grep -c "=>" <<<"$report") libraries)"
        fi
    done
    exit $bad
' bash "${names[@]/#//r/}"
