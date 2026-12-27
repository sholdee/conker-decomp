"""monitor_play.py --launcher PROGRAM --game FAKEGAME --presenter FAKEPRESENTER --repo REPO --work DIR

The file with the monitor of the last play (port/front/monitor.h), through the native launcher and the fake
game. The launcher only names the file (CONKER_MONITOR_FILE), and the window reads and writes it. Checks:
- ordinary play names it, with and without a recording: to RT64 play, to N64 mode, and to N64 mode after RT64 failed;
- --record, a replay, a recovery and runs with --frames, --fast or --stop-after-pads name none;
- a run with a test script names none without the script's line "monitor";
- a value from outside does not get through;
- the launcher itself neither makes nor changes the file.
It needs REPO/baserom.us.z64 (else status 77). No window and no sound."""
import argparse, shutil, sys
from pathlib import Path

from rumble_play import prepare, run

WINDOWS = ("rt64", "presenter")  # the names in the log of the fake programs


def main():
    p = argparse.ArgumentParser()
    for name in ("launcher", "game", "presenter", "repo", "work"):
        p.add_argument("--" + name, type=Path, required=True)
    args = p.parse_args()
    work = prepare(args, "monitor_play")
    if not work:
        return 77
    failures = []

    def play(name, command, settings="", script="controller Pad\nmonitor\n", want=0, root=None, game="frames=12"):
        """The CONKER_MONITOR_FILE of each program with a window, in order, or None. The game of N64 mode has no window."""
        root = root or work / name
        status, err, _, _ = run(args, root, command, game, script, settings, clean=False,
                                extra={"CONKER_MONITOR_FILE": "/from/outside"})
        log = root / "children.log"
        lines = [line.split(" ") for line in log.read_text().splitlines()] if log.exists() else []
        got = [next((word.split("=", 1)[1] for word in line if word.startswith("CONKER_MONITOR_FILE=")), None)
               for line in lines if line[0] in WINDOWS]
        if status != want or not got:
            failures.append(f"{name}: status {status}, {len(got)} windows: {err}")
        if (root / "state/sloprano64/monitor").exists():
            failures.append(f"{name}: the launcher made the file")
        return got, root

    def check(name, command, named, windows=1, **options):
        got, root = play(name, command, **options)
        want = [str(root / "state/sloprano64/monitor") if named else None] * windows
        if got != want:
            failures.append(f"{name}: {got}, not {want}")
        return root

    software = ["--renderer", "software"]
    recorded = check("ordinary", [], True, settings="[menu]\nrecord_sessions = true\n")
    check("unrecorded", [], True, settings="[menu]\nrecord_sessions = false\n")
    check("no-record", ["--no-record"], True)
    check("n64", software + ["--no-record"], True)
    check("fallback", ["--no-record"], True, windows=2, game="frames=12,ready=E")  # RT64 fails, then N64 mode
    check("windowed", ["--no-record", "--window"], True)
    check("no-line", ["--no-record"], False, script="controller Pad\n")
    check("n64-no-line", software + ["--no-record"], False, script="controller Pad\n")
    check("record", ["--record", str(work / "movie")], False)
    check("frames", ["--frames", "10"], False)
    check("fast", ["--fast", "--no-record"], False)
    check("stop-after-pads", ["--stop-after-pads", "6"], False)
    check("original", ["--original", "--no-record"], True)
    sessions = sorted((recorded / "sessions").iterdir())
    if len(sessions) != 1:
        failures.append(f"ordinary: {len(sessions)} recordings")
    for name, session in [("replay-ordinary", folder) for folder in sessions] + [("replay-record", work / "movie")]:
        check(name, ["--replay", str(session)], False)
    # A recording that stopped early: without its last file.
    part = work / "part"
    shutil.copytree(work / "movie", part)
    (part / "native-movie.json").unlink()
    check("recover", ["--recover", str(part), "--out", str(work / "out")], False)
    for text in failures:
        print("FAIL:", text)
    print(f"monitor_play: {len(failures)} failures")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
