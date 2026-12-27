#!/usr/bin/env bash
# Run a command while this machine's lock of port/ci.sh is held, so that only one port/ci.sh runs at a time.
#
#     port/toolchain/cilock.sh COMMAND [ARG...]
#
# A full port/ci.sh run can use about 12 GB of memory, so two runs at a time can fill the memory.
# So port/ci.sh calls this script on the host, before it starts the container. If another run holds the lock,
# this script prints a message and waits until that run ends. The lock is the file
# ${XDG_RUNTIME_DIR:-/tmp}/conker-port-ci.lock, or CONKER_PORT_CI_LOCK if it is set. The lock belongs to this
# script's process, and COMMAND does not inherit it, so no process that COMMAND leaves behind can keep it.
# This script ends only after COMMAND ends: a SIGTERM, SIGINT or SIGHUP goes on to COMMAND as SIGTERM, and the
# script waits for it. For port/ci.sh, podman then stops the container. Only a
# SIGKILL of this script frees the lock while COMMAND still runs.
set -uo pipefail
if [ $# -eq 0 ]; then
  echo "usage: port/toolchain/cilock.sh COMMAND [ARG...]" >&2
  exit 2
fi
LOCK="${CONKER_PORT_CI_LOCK:-${XDG_RUNTIME_DIR:-/tmp}/conker-port-ci.lock}"
exec 9>>"$LOCK" || exit 2
if ! flock -n 9; then
  echo "port/ci.sh: another port/ci.sh run holds $LOCK. Only one run at a time is allowed on this machine," \
    "because of memory. This run waits until the other run ends." >&2
  flock 9 || exit 2
  echo "port/ci.sh: the other run ended. This run starts now." >&2
fi
# A command in the background gets /dev/null as its input, so it gets this script's input back from fd 8.
# The trap is set before the child starts, so no signal can come between the start and the trap.
# The trap reads $!, not $child, because $! is set as soon as the child starts. A signal
# that comes before the child starts ends the script, and the child never starts.
exec 8<&0
trap 'if [ -n "${!:-}" ]; then kill -TERM "$!" 2>/dev/null; else exit 143; fi' TERM INT HUP
"$@" 0<&8 8<&- 9>&- &
child=$!
while :; do
  wait "$child"
  status=$?
  kill -0 "$child" 2>/dev/null || break  # wait also returns when a signal comes: then wait again
done
exit "$status"
