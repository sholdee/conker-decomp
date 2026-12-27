#!/usr/bin/env bash
# Run a command in the port's toolchain container (port/toolchain/Containerfile).
#
#     port/toolchain/run.sh COMMAND [ARG...]
#
# It builds the image first (podman reuses cached layers, so this is fast after the first time). The
# repository is mounted at the same path inside, and the command runs in the current directory (or at the
# repository root, when the current directory is outside it), so paths work unchanged on both sides. The container has no network. Set CONKER_PORT_IMAGE to change the image
# name (default conker-port-tc).
set -euo pipefail
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
IMAGE="${CONKER_PORT_IMAGE:-conker-port-tc}"
if [ $# -eq 0 ]; then
  echo "usage: port/toolchain/run.sh COMMAND [ARG...]" >&2
  exit 2
fi
# The image is tagged with a hash of the Containerfile, so it is built once for each version of the file, and
# later runs need no network.
TAG="$IMAGE:$(sha256sum "$REPO/port/toolchain/Containerfile" | cut -c1-16)"
if ! podman image exists "$TAG"; then
  podman build -q -t "$TAG" -f "$REPO/port/toolchain/Containerfile" "$REPO/port/toolchain" >/dev/null
fi
# The main checkout's .git directory, when REPO is a worktree: git inside needs it.
MOUNTS=(-v "$REPO:$REPO")
COMMON="$(git -C "$REPO" rev-parse --path-format=absolute --git-common-dir 2>/dev/null || true)"
if [ -n "$COMMON" ] && [ "${COMMON#"$REPO"/}" = "$COMMON" ]; then
  MOUNTS+=(-v "$COMMON:$COMMON:ro")
fi
# The optional inputs of port/ci.sh: the ROM, extracted files and attract fixture, read-only at the same paths.
ENVS=()
for var in CONKER_PORT_ROM CONKER_PORT_EXTRACTED CONKER_PORT_ATTRACT; do
  if [ -n "${!var:-}" ]; then
    path="$(realpath -e "${!var}")" || { echo "$0: $var names ${!var}, which does not exist" >&2; exit 2; }
    MOUNTS+=(-v "$path:$path:ro")
    ENVS+=(-e "$var=$path")
  fi
done
# The base branch of the checks that run without --base: allowcheck.py, the limit checks, deep.py and check_attract.py.
if [ -n "${PORT_BASE_REF:-}" ]; then
  ENVS+=(-e "PORT_BASE_REF=$PORT_BASE_REF")
fi
# The command runs in the current directory when it is inside the repository, else at the repository root.
WORKDIR="$PWD"
case "$PWD/" in "$REPO"/*) ;; *) WORKDIR="$REPO" ;; esac
TTY=()
[ -t 0 ] && [ -t 1 ] && TTY=(-it)
exec podman run --rm "${TTY[@]}" --network=none --userns=keep-id --security-opt label=disable \
  "${MOUNTS[@]}" "${ENVS[@]}" -w "$WORKDIR" -e HOME=/tmp -e CONKER_PORT_TC=1 "$TAG" "$@"
