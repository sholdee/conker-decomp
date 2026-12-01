#!/usr/bin/env bash
# Build the toolchain image and start the long-lived `conker-tc` container that mw.py and the
# runbook use. Paths are mounted at the same location inside, so commands run unchanged.
# Overrides (use the same values for mw.py and cw.py): CONKER_WS (workspace directory, default
# ~/conker-ws), CONKER_CONTAINER and CONKER_IMAGE (both default conker-tc), CONKER_RAM (optional: a RAM
# directory for workspace build/ trees, for example /dev/shm/conker-build; unset, they stay on disk).
# Note: this replaces any existing container of the same name.
set -euo pipefail
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
WS="${CONKER_WS:-$HOME/conker-ws}"
NAME="${CONKER_CONTAINER:-conker-tc}"
IMAGE="${CONKER_IMAGE:-conker-tc}"
mkdir -p "$WS"
MOUNTS=(-v "$REPO:$REPO" -v "$WS:$WS")
if [ -n "${CONKER_RAM:-}" ]; then   # workspace build/ dirs live there (mw.py ensure_build)
  mkdir -p "$CONKER_RAM"
  MOUNTS+=(-v "$CONKER_RAM:$CONKER_RAM")
fi
podman build -t "$IMAGE" -f "$REPO/tools/toolchain/Containerfile" "$REPO"
podman rm -f "$NAME" >/dev/null 2>&1 || true
# --init reaps exited exec children (`sleep infinity` as PID 1 never does; the zombies end all forking).
podman run -d --init --name "$NAME" --userns=keep-id --security-opt label=disable \
  "${MOUNTS[@]}" \
  --tmpfs /tmp:rw,size=8g,mode=1777 -e HOME="$HOME" "$IMAGE" sleep infinity
# Command daemon: mw.py talks to it over a socket instead of paying podman's exec lock per call.
podman exec -d "$NAME" python3 "$REPO/tools/toolchain/tcd.py" "$WS/.tcd.sock"
