#!/usr/bin/env python3
"""The message windows of failed starts through the whole launcher: its start role with its real play role.

    message_start.py --launcher PROGRAM --game FAKEGAME --presenter FAKEPRESENTER --work DIR [--wine]

compare_start.py and start_test.cpp test each window with a stub of the play role. This test proves the two texts that
come from the play role itself (an unknown option, a wrong value), so a change of play's usage text shows here. It uses
the package folders of play/tests/start_play.py. No ROM is necessary, because play reads its options first.

No window opens: the script of SLOPRANO64_TEST takes the texts. On Linux the start role shows a window only with a
display, so a case can name one that no X server has. The file dialog then answers that it cannot open.
"""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
from unittest import mock

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parents[1] / "play/tests"), str(HERE.parents[2] / "oracle")]
import native_movie  # noqa: E402
import start_play  # noqa: E402

NO_SUCH_DISPLAY = ":startmsg-no-such-display"
HELP = (r"\n\nCorrect the options\. The README has a list of them\. If you use a shortcut, the options are in the "
        r"properties of the shortcut\. Then start Sloprano 64 again\.")


def last_session(folder, kind):
    """The last session: sound, damaged (its text is cut), unreadable (no permission), or in a locked folder."""
    folder.mkdir(parents=True)
    movie = folder / "native-movie.json"
    blank = b"\xff" * 2048
    state = dict(level=0, checkpoint_spawn=0, frontend=0, cutscene=0, player=[0.0, 0.0, 0.0])
    (folder / "start.eep").write_bytes(blank)
    native_movie.save_session(folder, None, [[[0, 0, 0], None, None, None]], [state], dict(pad_count=1, state=state),
                              blank, blank)
    native_movie.load_session(folder)
    if kind == "damaged":
        movie.write_bytes(movie.read_bytes()[:-20])
    if kind == "unreadable":
        movie.chmod(0)
    if kind == "locked":
        folder.chmod(0)


def case(run, name, words, *, display=True, session=None):
    """start_play's case without a ROM in the package. It removes DISPLAY, so display puts one back."""
    folder = run.args.work / name / "sessions/20261222-120000"
    if session:
        shutil.rmtree(run.args.work / name, ignore_errors=True)
        last_session(folder, session)
    real = subprocess.run

    def with_display(command, **more):
        if display and "env" in more:
            more["env"] = {**more["env"], "DISPLAY": NO_SUCH_DISPLAY}
        return real(command, **more)

    with mock.patch.object(start_play.subprocess, "run", with_display):
        try:
            return run.case(name, words, rom=False, again=bool(session))
        finally:
            if session:
                folder.chmod(0o755)


def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    for name in "launcher", "game", "presenter", "work":
        p.add_argument(f"--{name}", type=lambda text: Path(text).resolve(), required=True)
    p.add_argument("--wine", action="store_true")
    args = p.parse_args()
    args.rom = args.runner = args.shim = None
    args.work.mkdir(parents=True, exist_ok=True)
    if args.wine:
        args.runner = args.work / "runner.exe"
        subprocess.run(["x86_64-w64-mingw32-clang", "-std=c11", "-O2", "-municode",
                        HERE.parents[2] / "package/starter/test/runner.c", "-o", args.runner], check=True)
    run = start_play.Run(args)
    check = start_play.check
    results = []

    def refused(name, words, reason, *windows, **more):
        """Play refuses the options: status 2 and its usage text on stdout and in the start log, as before."""
        results.append(check(name, case(run, name, words, **more), 2, out=(reason, r"(?m)^Log: "),
                             log=(reason, r"(?m)^Exit status 2$"), messages=windows, roles=[]))

    unknown = r"error: unrecognized arguments: --widescren\n"
    refused("misspelled", ["none.z64", "--widescren"], unknown,
            r"Sloprano 64 does not know this option:\n  --widescren" + HELP)
    refused("misspelled-automatic", ["none.z64", "--widescren", "--frames", "5"], unknown)
    refused("wrong-value", ["none.z64", "--frame-rate", "7"], r"error: argument --frame-rate: use a rate",
            r"Sloprano 64 cannot start with these options:\n  --frame-rate: use a rate from 31 to 1000 or display" + HELP)
    refused("two-options", ["none.z64", "--record", "a", "--no-record"], r"error: argument --no-record: not allowed",
            r"Sloprano 64 cannot start with these options:\n  --no-record: not allowed with argument --record" + HELP)
    refused("two-files", ["one.z64", "two.z64"], r"error: unrecognized arguments: two\.z64\n",
            r"Sloprano 64 can use only one ROM, but it got more than one:\n  one\.z64\n  two\.z64\n\nStart Sloprano 64 "
            r"again with only one of them\.")

    # Play loads the session before it looks at the ROM, so the ROM that does not exist ends only the sound one.
    def replayed(name, session, reason, *windows, words=(), status=1):
        result = case(run, name, ["none.z64", "--replay-last", *words], session=session)
        results.append(check(name, result, status, log=(reason, rf"(?m)^Exit status {status}$"), roles=[], messages=[
            r"Sloprano 64 cannot play your last session again\. The reason:\n  " + window +
            r"\n\nYou can play as usual if you start Sloprano 64 without --replay-last\." for window in windows]))

    place = r"\n\nThe session is in this folder:\n  .*20261222-120000"
    replayed("replay-damaged", "damaged", r"", r"The recording is damaged \(.+\)\." + place)
    replayed("replay-damaged-automatic", "damaged", r"", words=["--fast"])
    # Play refuses the frame rate and never reads the session, so no window may blame the session.
    replayed("replay-damaged-other-reason", "damaged", r"--frame-rate: use a rate", words=["--frame-rate", "7"], status=2)
    if os.geteuid() != 0:  # root can read every file
        if args.wine:
            # Wine refuses even the time of such a file, so the start role stops before play.
            denied, window = r"\[WinError 5\] ", r"\[WinError 5\] .+native-movie\.json'"
        else:
            denied = r"Permission denied"
            window = r"A file of the session cannot be read \(Permission denied\)\." + place
        replayed("replay-unreadable", "unreadable", denied, window)
        replayed("replay-unreadable-automatic", "unreadable", denied, words=["--fast"])
        # The console and the log keep start.py's text, which ignores a folder that cannot be read.
        none = r"There is no finished session in .*sessions"
        replayed("replay-locked", "locked", none, r"A folder of your sessions cannot be read \(Permission denied\):\n  "
                 r".*20261222-120000")
        replayed("replay-locked-automatic", "locked", none, words=["--fast"])
    replayed("replay-sound", "sound", r"none\.z64")
    if not args.wine:  # Wine would open the real file dialog of Windows
        refused("misspelled-no-display", ["none.z64", "--widescren"], unknown, display=False)
        dropped = args.work / "dropped.v64"
        dropped.write_bytes(b"not a ROM\n")
        needs = r"Sloprano 64 needs your own ROM of the US version of the game\..*"
        results.append(check("wrong-rom", case(run, "wrong-rom", [str(dropped)]), 1, err=(needs,), messages=(
            rf"This file is not the ROM of the US version of the game:\n  {re.escape(str(dropped))}\nChoose the US ROM "
            r"in the big-endian format \(\.z64\)\. Its SHA-1 is [0-9a-f]{40}\.", needs), roles=[]))
    print(f"message_start: {sum(results)} of {len(results)} cases passed")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
