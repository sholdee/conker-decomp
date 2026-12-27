"""best_model_play.py --launcher PROGRAM --game FAKEGAME --presenter FAKEPRESENTER --repo REPO --work DIR

The option --best-model, through the native launcher and the fake game. Only the RT64 game gets
the argument --best-model, and a session with it is never recorded, because no movie version carries the option: ordinary
play makes no recording, and --record, --replay and --recover refuse it. N64 mode never gets it: not with --original,
not with a saved Renderer = N64, and not after RT64 failed to start.
Python play does not have the option, so this test is native only. It needs REPO/baserom.us.z64 (else status 77).
No window and no sound: the scripted controller (SLOPRANO64_TEST) stands in for SDL."""
import argparse, re, shutil, subprocess, sys
from pathlib import Path

STEADY = "controller Steady Pad\nbutton 0 0 100000\n"
ARGUMENT = "[--best-model]"  # as fakegame writes it
ON = "Best model: on. This session is NOT recorded"
OFF = "Best model: off. N64 mode always keeps the original models."


def run(args, name, command, game="frames=12", video="", more=None, script=STEADY):
    """(status, stderr, the starts of the two games, the number of recordings)"""
    root = args.work / name
    shutil.rmtree(root, ignore_errors=True)
    for folder in ("home", "config/sloprano64", "data", "state", "cache", "runtime", "sessions"):
        (root / folder).mkdir(parents=True)
    (root / "runtime").chmod(0o700)
    (root / "config/sloprano64/settings.ini").write_text("[audio]\nenabled = false\n" + video, encoding="utf-8")
    (root / "script.txt").write_text(script + f"messages {root / 'messages.txt'}\n", encoding="utf-8")
    env = {"PATH": f"{args.tools}:/usr/bin:/bin", "HOME": str(root / "home"), "LC_ALL": "C.UTF-8",
           "XDG_CONFIG_HOME": str(root / "config"), "XDG_DATA_HOME": str(root / "data"),
           "XDG_STATE_HOME": str(root / "state"), "XDG_CACHE_HOME": str(root / "cache"),
           "XDG_RUNTIME_DIR": str(root / "runtime"), "CONKER_SESSIONS": str(root / "sessions"),
           "CONKER_PLAY": str(args.tools / "fakegame-play"), "CONKER_NATIVE": str(args.tools / "fakegame-n64"),
           "CONKER_ROM": str(args.rom), "FAKEGAME": game, "FAKEGAME_LOG": str(root / "children.log"),
           "SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "SLOPRANO64_TEST": str(root / "script.txt")}
    env.update(more or {})
    jail = ["bwrap", "--die-with-parent", "--dev-bind", "/", "/", "--tmpfs", "/dev/input", "--"] \
        if shutil.which("bwrap") else []
    done = subprocess.run(jail + [str(args.native), "--play-role", *command], cwd=root, env=env,
                          stdin=subprocess.DEVNULL, capture_output=True, timeout=300)
    log = root / "children.log"
    starts = [line for line in log.read_text().splitlines() if "PORT_" in line] if log.exists() else []
    return done.returncode, done.stderr.decode("utf-8", "replace"), starts, len(list((root / "sessions").iterdir()))


def main():
    p = argparse.ArgumentParser()
    for name in ("launcher", "game", "presenter", "repo", "work"):
        p.add_argument("--" + name, type=Path, required=True)
    args = p.parse_args()
    args.rom = (args.repo / "baserom.us.z64").resolve()
    if not args.rom.is_file():
        print(f"best_model_play: no ROM at {args.rom}; skipped")
        return 77
    args.work = args.work.resolve()
    shutil.rmtree(args.work, ignore_errors=True)
    package, args.tools = args.work / "package", args.work / "bin"
    package.mkdir(parents=True)
    args.tools.mkdir()
    shutil.copy2(args.launcher, package / "sloprano64")
    shutil.copy2(args.presenter, package / "presenter")
    (package / "version.txt").write_text("best_model_play\n", encoding="utf-8")
    for name in ("fakegame-play", "fakegame-n64"):
        shutil.copy2(args.game, args.tools / name)
    (args.tools / "zenity").write_text("#!/bin/sh\nexit 1\n", encoding="utf-8")
    (args.tools / "zenity").chmod(0o755)
    args.native = package / "sloprano64"
    failures = []

    def check(ok, text):
        if not ok:
            failures.append(text)
            print("FAIL:", text)

    def play(name, command, *, on, off, given, recordings, look=(), **more):
        """on, off: whether each line comes. given: for each start of a game, whether it gets the argument. look: the
        values of PORT_LIVE_LOOK, in all starts."""
        status, err, starts, sessions = run(args, name, command, **more)
        got = [ARGUMENT in line.split() for line in starts]
        check(status == 0, f"{name}: status {status}: {err}")
        check((ON in err, OFF in err) == (on, off), f"{name}: the lines on and off, expected {on} and {off}: {err}")
        check(got == given, f"{name}: {ARGUMENT} for each start, expected {given}, got {got}: {starts}")
        looks = [word.split("=", 1)[1] for line in starts for word in line.split() if word.startswith("PORT_LIVE_LOOK=")]
        check(looks == list(look), f"{name}: PORT_LIVE_LOOK, expected {list(look)}, got {looks}")
        check(sessions == recordings, f"{name}: {sessions} recordings, expected {recordings}")
        check(("Recording this session to " in err) == (recordings > 0), f"{name}: the recording's line: {err}")

    # The first case is the control: without the option, ordinary play records and no game gets the argument.
    play("ordinary", [], on=False, off=False, given=[False], recordings=1)
    play("best", ["--best-model"], on=True, off=False, given=[True], recordings=0)
    play("best-saved-rt64", ["--best-model"], video="[video]\nrenderer = rt64\n", on=True, off=False, given=[True],
         recordings=0)
    # The row Record sessions of the menu does not bring a recording back.
    play("best-records-on", ["--best-model"], video="[menu]\nrecord_sessions = true\n", on=True, off=False, given=[True],
         recordings=0)
    play("n64", ["--best-model", "--original"], on=False, off=True, given=[False], recordings=1)
    play("n64-saved", ["--best-model"], video="[video]\nrenderer = software\n", on=False, off=True, given=[False],
         recordings=1)
    play("rt64-fails", ["--best-model"], game="ready=E,frames=12", on=True, off=True, given=[True, False], recordings=0)
    # The row "Best Conker model" of the menu does the same as the option, also with Record sessions on. The
    # game's menu learns the value of the option (CONKER_RUNNING_VALUES). N64 mode does not show the row and ignores it,
    # and so do --record and --replay.
    row = "[video]\nbest_model = true\n"
    play("row", [], video=row, on=True, off=False, given=[True], recordings=0)
    play("row-records-on", [], video=row + "[menu]\nrecord_sessions = true\n", on=True, off=False,
         given=[True], recordings=0)
    play("row-off", [], video="[video]\nbest_model = false\n", on=False, off=False, given=[False], recordings=1)
    play("row-wrong", [], video="[video]\nbest_model = perhaps\n", on=False, off=False, given=[False], recordings=1)
    play("row-original", ["--original"], video=row, on=False, off=False, given=[False], recordings=1)
    play("row-n64-saved", [], video=row + "renderer = software\n", on=False, off=False, given=[False], recordings=1)
    play("row-rt64-fails", [], video=row, game="ready=E,frames=12", on=True, off=True, given=[True, False],
         recordings=0)
    # --stop-after-pads always records, so it is stronger than the row.
    play("row-stop-after-pads", ["--stop-after-pads", "6"], video=row, on=False, off=False, given=[False],
         recordings=1)
    for name, command, shown in (("menu-option", ["--best-model"], True), ("menu-off", [], False)):
        _, _, starts, _ = run(args, name, command)
        check(len(starts) == 1 and ("video.best_model=true" in starts[0]) == shown,
              f"{name}: the menu's value: {starts}")
    rt64 = ["--renderer", "rt64"]
    status, err, starts, _ = run(args, "row-record", rt64 + ["--record", "rec", "--fast", "--stop-after-pads", "6"],
                                 video=row)
    movie = args.work / "row-record/rec"
    check(status == 0 and len(starts) == 1 and ARGUMENT not in starts[0].split() and ON not in err and
          OFF not in err,
          f"row-record: status {status}: {starts} {err}")
    shutil.copytree(movie, args.work / "row-movie")
    status, err, starts, _ = run(args, "row-replay", rt64 + ["--replay", str(args.work / "row-movie"), "--fast"],
                                 game="frames=1000", video=row)
    check(status == 0 and len(starts) == 1 and ARGUMENT not in starts[0].split() and "Replay matched" in err and
          ON not in err and OFF not in err,
          f"row-replay: status {status}: {starts} {err}")
    # The modern controls record ordinary play also without a controller. With --best-model they still reach
    # the game, but the session has no recording. N64 mode has neither, so it records as before if a controller is there.
    source = (args.repo / "port/launcher/include/launcher/look.h").read_text(encoding="utf-8")
    both = [re.search(r"constexpr int REVISION = (\d+);", source)[1] + ":3"]  # the revision, and both switches
    modern = {"video": "[input]\nfree_camera = true\nmodern_aiming = true\n"}
    alone = {**modern, "script": "controller Late Pad\ndetach 0\nattach 6\n"}
    play("look", [], on=False, off=False, given=[False], look=both, recordings=1, **modern)
    play("look-best", ["--best-model"], on=True, off=False, given=[True], look=both, recordings=0, **modern)
    play("look-alone", [], on=False, off=False, given=[False], look=both, recordings=1, **alone)
    play("look-alone-best", ["--best-model"], on=True, off=False, given=[True], look=both, recordings=0, **alone)
    play("look-n64", ["--best-model", "--original"], on=False, off=True, given=[False], recordings=1, **modern)
    play("look-rt64-fails", ["--best-model"], game="ready=E,frames=12", on=True, off=True, given=[True, False],
         look=both, recordings=0, **modern)
    for name, command in (("record", ["--record", "rec"]), ("replay", ["--replay", "rec"]),
                          ("recover", ["--recover", "part", "--out", "out"])):
        status, err, starts, sessions = run(args, name, ["--best-model", *command])
        check(status == 2 and "--best-model plays without a recording" in err, f"{name}: status {status}: {err}")
        check(not starts and not sessions, f"{name}: a game started, or a recording is there")
    if failures:
        return 1
    print("best_model_play: all cases passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
