#!/usr/bin/env python3
"""The Python twin of save_tool: the same command line and output, through port/tools/player_save.py and oschannel.py.

    python_save.py TOOLS save PATH [options]
    python_save.py TOOLS paths --system linux|mac|windows --launcher DIR [NAME=VALUE ...]

TOOLS is port/tools. See save_tool.cpp for the options and the output.
"""
from contextlib import ExitStack
import argparse
import datetime as datetime_module
import errno
import os
import stat
from pathlib import Path, PureWindowsPath
import sys
import threading
from unittest.mock import patch

sys.path.insert(0, sys.argv[1])
import oschannel  # noqa: E402
import player_save  # noqa: E402

lock = threading.Lock()


def line(text):
    with lock:
        sys.stdout.write(text + "\n")
        sys.stdout.flush()


def paths(argv):
    p = argparse.ArgumentParser()
    p.add_argument("--system", default="linux")
    p.add_argument("--launcher", default=".")
    p.add_argument("env", nargs="*")
    args = p.parse_args(argv)
    env = dict(item.split("=", 1) for item in args.env)
    windows = args.system == "windows"
    with ExitStack() as stack:
        stack.enter_context(patch.dict(os.environ, env, clear=True))
        stack.enter_context(patch.object(oschannel, "WINDOWS", windows))
        stack.enter_context(patch.object(sys, "platform", {"mac": "darwin", "windows": "win32"}.get(args.system,
                                                                                                    "linux")))
        if windows:
            stack.enter_context(patch.object(oschannel, "Path", PureWindowsPath))
        launcher = oschannel.Path(args.launcher)
        for name, get in (("sessions", lambda: oschannel.sessions(launcher)), ("logs", oschannel.logs),
                          ("save", oschannel.player_save)):
            try:
                line(f"{name}: {get()}")
            except ValueError as error:
                line(f"{name}! {error}")
        line(f"packaged: {oschannel.packaged(launcher)}")
        line(f"session_help: {oschannel.session_help(launcher).replace('%%', '%')}")
        line(f"save_help: {oschannel.save_help().replace('%%', '%')}")


def save(argv):
    p = argparse.ArgumentParser()
    p.add_argument("path", type=Path)
    p.add_argument("--repair", action="store_true")
    p.add_argument("--stamp")
    p.add_argument("--quiet", type=float)
    p.add_argument("--last-wait", type=float)
    p.add_argument("--blocks", default="")
    p.add_argument("--raw", default="")
    p.add_argument("--recording", type=Path)
    p.add_argument("--full-disk", action="store_true")
    p.add_argument("--hang-disk", action="store_true")
    p.add_argument("--retry", type=float)
    p.add_argument("--fail-syncs", type=int, default=0)
    p.add_argument("--stderr-report", action="store_true")
    p.add_argument("--no-connect", action="store_true")
    p.add_argument("--hold", action="store_true")
    args = p.parse_args(argv)
    if args.quiet is not None:
        player_save.QUIET = args.quiet
    if args.last_wait is not None:
        player_save.LAST_WAIT = args.last_wait
    if args.stamp:
        fixed = datetime_module.datetime.strptime(args.stamp, "%Y%m%d-%H%M%S")

        class Fixed(datetime_module.datetime):
            @classmethod
            def now(cls, tz=None):
                return fixed

        player_save.datetime = Fixed
    if args.retry is not None:
        player_save.RETRY = args.retry
    if not args.stderr_report:
        player_save.report = lambda text: line(f"report: {text}")
    try:
        save = player_save.PlayerSave(args.path, repair=args.repair)
    except ValueError as error:
        line(f"error: {error}")
        return 1
    line(f"path: {save.path}")
    line(f"notice: {save.notice}")
    line(f"start: {'no' if save.start is None else 'yes'}")
    import hashlib
    line(f"image: {hashlib.sha256(bytes(save.image)).hexdigest()}")
    if not args.no_connect:
        env, handles, launch = {}, [], ExitStack()
        save.connect(env, handles, launch)
        line(f"eeprom: {env.get('PORT_LIVE_EEPROM', '-')}")
        if args.full_disk:  # as test_player_save.Folder.full_disk: no write reaches the disk after the game starts
            patch.object(player_save.os, "fsync", side_effect=OSError(errno.ENOSPC, "No space left on device")).start()
        if args.hang_disk:  # as test_player_save: a disk that does not answer
            patch.object(player_save.os, "fsync", side_effect=lambda fd: threading.Event().wait()).start()
        if args.fail_syncs:  # the first N file syncs after the start fail; the syncs of folders do not count
            real, left = os.fsync, [args.fail_syncs]

            def fsync(fd):
                if left[0] and stat.S_ISREG(os.fstat(fd).st_mode):
                    left[0] -= 1
                    raise OSError(errno.ENOSPC, "No space left on device")
                return real(fd)

            patch.object(player_save.os, "fsync", fsync).start()
        for word in args.blocks.split():
            block, value = (int(n) for n in word.split(":"))
            os.write(handles[0], bytes([block]) + bytes([value]) * 8)
        if args.raw:
            os.write(handles[0], bytes.fromhex(args.raw))
        if args.hold:
            line("ready")
            sys.stdin.readline()
        launch.close()
    try:
        save.close(args.recording)
        line("closed")
    except ValueError as error:
        line(f"close error: {error}")
    line(f"loss: {save.loss}")
    return 0


def main():
    command, rest = sys.argv[2], sys.argv[3:]
    return save(rest) if command == "save" else paths(rest)


if __name__ == "__main__":
    sys.exit(main())
