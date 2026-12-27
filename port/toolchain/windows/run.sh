#!/usr/bin/env bash
# Run a command in the port's Windows cross toolchain container (port/toolchain/windows/Containerfile): llvm-mingw
# (Clang 18 for x86_64-w64-windows-gnu) and Wine.
#
#     port/toolchain/windows/run.sh COMMAND [ARG...]
#
# It builds the image first if it does not exist. The repository is mounted read-write at the same path inside, and
# the command runs in the current directory (or at the repository root, when the current directory is outside it).
# The container has no network. Wine keeps its prefix in port/build/wine of this repository (WINEPREFIX), so nothing
# writes to the home folder. The ROM baserom.us.z64 of the repository (often a hard link shared with other
# worktrees) is mounted read-only over itself. CONKER_PORT_ROM, if set, and each path of CONKER_PORT_WIN_RO (a list
# separated by colons, for example a replay's reference folder) are mounted read-only at their real paths. Set
# CONKER_PORT_WIN_IMAGE to use another image (default localhost/conker-port-win:20261216).
set -euo pipefail
REPO="$(cd "$(dirname "$0")/../../.." && pwd)"
IMAGE="${CONKER_PORT_WIN_IMAGE:-localhost/conker-port-win:20261216}"
if [ $# -eq 0 ]; then
  echo "usage: port/toolchain/windows/run.sh COMMAND [ARG...]" >&2
  exit 2
fi
if ! podman image exists "$IMAGE"; then
  podman build -q -t "$IMAGE" -f "$REPO/port/toolchain/windows/Containerfile" "$REPO/port/toolchain/windows" >/dev/null
fi
MOUNTS=(-v "$REPO:$REPO")
COMMON="$(git -C "$REPO" rev-parse --path-format=absolute --git-common-dir 2>/dev/null || true)"
if [ -n "$COMMON" ] && [ "${COMMON#"$REPO"/}" = "$COMMON" ]; then
  MOUNTS+=(-v "$COMMON:$COMMON:ro")
fi
ENVS=()
for var in CONKER_PORT_ROM; do
  if [ -n "${!var:-}" ]; then
    path="$(realpath "${!var}")"
    MOUNTS+=(-v "$path:$path:ro")
    ENVS+=(-e "$var=$path")
  fi
done
if [ -f "$REPO/baserom.us.z64" ]; then
  MOUNTS+=(-v "$REPO/baserom.us.z64:$REPO/baserom.us.z64:ro")
fi
IFS=: read -r -a RO <<<"${CONKER_PORT_WIN_RO:-}"
for path in "${RO[@]}"; do
  [ -n "$path" ] || continue
  path="$(realpath "$path")"
  MOUNTS+=(-v "$path:$path:ro")
done
WORKDIR="$PWD"
case "$PWD/" in "$REPO"/*) ;; *) WORKDIR="$REPO" ;; esac
mkdir -p "$REPO/port/build/wine"
TTY=()
[ -t 0 ] && [ -t 1 ] && TTY=(-it)
# --init collects the finished processes of Wine. Without it they stay in the process list of this machine, and the
# counts of running games include them.
exec podman run --rm --init "${TTY[@]}" --network=none --userns=keep-id --security-opt label=disable \
  "${MOUNTS[@]}" "${ENVS[@]}" -w "$WORKDIR" -e HOME=/tmp -e CONKER_PORT_WIN_TC=1 \
  -e WINEPREFIX="$REPO/port/build/wine" -e WINEDEBUG=-all -e WINEARCH=win64 "$IMAGE" "$@"
