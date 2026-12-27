"""keyboard_play.py --launcher PROGRAM --game FAKEGAME --presenter FAKEPRESENTER --repo REPO --work DIR

The keyboard and mouse buttons of player 1 (launcher/keyboard.h), through the native launcher and the
fake game in RT64 mode: the fake window sends "key", "mouse" and "keys clear" messages on its menu channel before
chosen pads (FAKEGAME menu=N:...), and the test reads the words that the game got (FAKEGAME_LOG.pad) and the movie.
In N64 mode the fake presenter sends them at its start (FAKEPRESENTER_KEYS), for the recordings of N64 mode, whose
game does not pause for the menu.
Python play reads no keyboard, so this test is native only. It needs REPO/baserom.us.z64 (else status 77).
No window and no sound: the scripted controller (SLOPRANO64_TEST) stands in for SDL."""
import argparse, json, shutil, subprocess, sys
from pathlib import Path

ABSENT = "ffffffff"


def run(args, root, command, game, script="", env_more=None):
    shutil.rmtree(root, ignore_errors=True)
    for name in ("home", "config", "data", "state", "cache", "runtime", "sessions"):
        (root / name).mkdir(parents=True)
    (root / "runtime").chmod(0o700)
    (root / "config" / "sloprano64").mkdir()
    (root / "config" / "sloprano64" / "settings.ini").write_text("[audio]\nenabled = false\n", encoding="utf-8")
    (root / "script.txt").write_text(script + f"messages {root / 'messages.txt'}\n", encoding="utf-8")
    env = {"PATH": f"{args.tools}:/usr/bin:/bin", "HOME": str(root / "home"), "LC_ALL": "C.UTF-8",
           "XDG_CONFIG_HOME": str(root / "config"), "XDG_DATA_HOME": str(root / "data"),
           "XDG_STATE_HOME": str(root / "state"), "XDG_CACHE_HOME": str(root / "cache"),
           "XDG_RUNTIME_DIR": str(root / "runtime"), "CONKER_SESSIONS": str(root / "sessions"),
           "CONKER_PLAY": str(args.tools / "fakegame-play"), "CONKER_NATIVE": str(args.tools / "fakegame-n64"),
           "CONKER_ROM": str(args.rom), "FAKEGAME": game, "FAKEGAME_LOG": str(root / "children.log"),
           "SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "SLOPRANO64_TEST": str(root / "script.txt")}
    env.update(env_more or {})
    jail = ["bwrap", "--die-with-parent", "--dev-bind", "/", "/", "--tmpfs", "/dev/input", "--"] \
        if shutil.which("bwrap") else []
    done = subprocess.run(jail + [str(args.native), "--play-role", *command], cwd=root, env=env,
                          stdin=subprocess.DEVNULL, capture_output=True, timeout=300)
    pad = root / "children.log.pad"
    words = [line.split()[0] for line in pad.read_text().splitlines()] if pad.exists() else []
    return done.returncode, done.stderr.decode("utf-8", "replace"), words


def main():
    p = argparse.ArgumentParser()
    for name in ("launcher", "game", "presenter", "repo", "work"):
        p.add_argument("--" + name, type=Path, required=True)
    args = p.parse_args()
    args.rom = (args.repo / "baserom.us.z64").resolve()
    if not args.rom.is_file():
        print(f"keyboard_play: no ROM at {args.rom}; skipped")
        return 77
    work = args.work.resolve()
    shutil.rmtree(work, ignore_errors=True)
    package, args.tools = work / "package", work / "bin"
    package.mkdir(parents=True)
    args.tools.mkdir()
    shutil.copy2(args.launcher, package / "sloprano64")
    shutil.copy2(args.presenter, package / "presenter")
    (package / "version.txt").write_text("keyboard_play\n", encoding="utf-8")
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

    # No controller: port 1 is absent until a bound key joins; then the keyboard is port 1, also with no key down.
    # Space is A, W the stick up; Escape is never sent (the window keeps it), a key with no binding does not join.
    status, err, words = run(args, work / "alone", ["--frames", "14", "--fast"],
                             "menu=2:key 57 1;3:key 44 1;6:key 44 0+key 26 1;9:keys clear;11:mouse 1 1")
    check(status == 0, f"alone: status {status}: {err}")
    check(words[:3] == [ABSENT] * 3, f"alone: absent before a bound key, got {words[:3]}")
    check(words[3:6] == ["80000000"] * 3, f"alone: Space is A, got {words[3:6]}")
    check(words[6:9] == ["00000050"] * 3, f"alone: W is the stick up, got {words[6:9]}")
    check(words[9:14] == ["00000000"] * 5, f"alone: joined, no key down (a mouse button with no binding), got {words[9:14]}")

    # With a controller (B held, stick left): the keyboard adds its buttons, and its stick wins while a stick key is
    # down. The menu clears the keys: a key that is down when it opens is up after it.
    steady = "controller Steady Pad\nbutton 1 0 100000\naxis 0 -32768 0 100000\n"
    status, err, words = run(args, work / "extra", ["--frames", "14", "--fast"],
                             "menu=3:key 44 1;5:key 7 1;7:key 7 0;9:open+close", steady)
    check(status == 0, f"extra: status {status}: {err}")
    check(words[:3] == ["4000b000"] * 3, f"extra: the controller alone, got {words[:3]}")
    check(words[3:5] == ["c000b000"] * 2, f"extra: A from Space with B, got {words[3:5]}")
    check(words[5:7] == ["c0005000"] * 2, f"extra: D is the stick right over the controller's left, got {words[5:7]}")
    check(words[7:9] == ["c000b000"] * 2, f"extra: the controller's stick again, got {words[7:9]}")
    # After the menu, B is held since before it, so free play leaves it out until its release (HeldButtons); the
    # keyboard's A of read 3 is gone too.
    check(words[9:12] == ["0000b000"] * 3, f"extra: the menu cleared the keys, got {words[9:12]}")

    # The automatic recording of ordinary play stores the keyboard's part; its replay sends the recorded words and
    # reads no keys. (With an explicit --record, RT64 play has no menu channel, so no keyboard.)
    status, err, recorded = run(args, work / "record", [], "frames=20,menu=4:key 44 1;8:key 44 0+key 22 1;12:key 22 0",
                                steady)
    check(status == 0, f"record: status {status}: {err}")
    sessions = sorted((work / "record" / "sessions").glob("*/native-movie.json"))
    if len(sessions) != 1:
        print(err)
        sys.exit(f"keyboard_play: {len(sessions)} automatic recordings")
    shutil.copytree(sessions[0].parent, work / "record" / "rec")
    movie = json.loads((work / "record" / "rec" / "native-movie.json").read_text())
    ports = [sample[0] for sample in movie["samples"]]
    check(ports[4] == [0xC000, -80, 0] and ports[8] == [0x4000, 0, -80] and ports[12] == [0x4000, -80, 0],
          f"record: the samples of port 1: {ports[3:14]}")
    shutil.copytree(work / "record" / "rec", work / "rec-copy")
    root = work / "replay"
    status, err, replayed = run(args, root, ["--replay", str(work / "rec-copy"), "--fast"],
                                "frames=1000,menu=2:key 26 1;6:mouse 1 1", steady)
    check(status == 0, f"replay: status {status}: {err}")
    check(replayed[:len(ports)] == recorded[:len(ports)], "replay: the recorded words, no keys")

    # The window's W stays down while controller 1 disconnects in the automatic recording: the read that ends the
    # recording has the joined keyboard on port 1, as every read after it.
    status, err, words = run(args, work / "detach", [], "frames=20,menu=3:key 26 1", steady + "detach 12\n")
    check(status == 0 and "The recording ends at " in err, f"detach: status {status}: {err}")
    check(words[3:] and ABSENT not in words[3:] and words[-1] == "00000050",
          f"detach: the keyboard's stick up at every read from its press, got {words}")

    # N64 mode records with no pause for the menu (the presenter keeps it closed), in ordinary play and with --record.
    # The keyboard still plays, and the movie has it.
    for name, command in (("n64-auto", ["--renderer", "software"]),
                          ("n64-record", ["--renderer", "software", "--record", "rec", "--fast"])):
        status, err, words = run(args, work / name, command, "frames=20", steady, {"FAKEPRESENTER_KEYS": "key 44 1"})
        check(status == 0, f"{name}: status {status}: {err}")
        found = sorted((work / name).glob("rec/native-movie.json")) + \
            sorted((work / name / "sessions").glob("*/native-movie.json"))
        samples = json.loads(found[0].read_text())["samples"] if found else []
        check(samples and samples[-1][0] == [0xC000, -80, 0] and words[-1] == "c000b000",
              f"{name}: Space is A over the controller's B, in the game and the movie: {words} {samples[-1:]}")

    # A malformed key message is an error of the window, as any unknown command.
    status, err, _ = run(args, work / "bad", ["--frames", "10", "--fast"], "menu=3:key x 1")
    check(status == 1 and "Unrecognized menu command" in err, f"bad: status {status}: {err}")
    if failures:
        return 1
    print("keyboard_play: all cases passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
