"""controls_play.py --launcher PROGRAM --game FAKEGAME --presenter FAKEPRESENTER --repo REPO --work DIR

The controls of ordinary play (launcher/controls.h), through the native launcher and the fake game in RT64
mode: the settings file binds the inputs, the fake window sends "set playerN.KEY=VALUE" changes on its menu channel
(FAKEGAME menu=N:...), and the test reads the words that the game got (FAKEGAME_LOG.pad), the movie and the saved file.
Python play keeps the fixed map, so this test is native only. It needs REPO/baserom.us.z64 (else status 77).
No window and no sound: the scripted controller (SLOPRANO64_TEST) stands in for SDL."""
import argparse, json, shutil, subprocess, sys
from pathlib import Path

ABSENT = "ffffffff"


def run(args, root, command, game, script="", settings=""):
    shutil.rmtree(root, ignore_errors=True)
    for name in ("home", "config", "data", "state", "cache", "runtime", "sessions"):
        (root / name).mkdir(parents=True)
    (root / "runtime").chmod(0o700)
    (root / "config" / "sloprano64").mkdir()
    (root / "config" / "sloprano64" / "settings.ini").write_text("[audio]\nenabled = false\n" + settings,
                                                                          encoding="utf-8")
    (root / "script.txt").write_text(script + f"messages {root / 'messages.txt'}\n", encoding="utf-8")
    env = {"PATH": f"{args.tools}:/usr/bin:/bin", "HOME": str(root / "home"), "LC_ALL": "C.UTF-8",
           "XDG_CONFIG_HOME": str(root / "config"), "XDG_DATA_HOME": str(root / "data"),
           "XDG_STATE_HOME": str(root / "state"), "XDG_CACHE_HOME": str(root / "cache"),
           "XDG_RUNTIME_DIR": str(root / "runtime"), "CONKER_SESSIONS": str(root / "sessions"),
           "CONKER_PLAY": str(args.tools / "fakegame-play"), "CONKER_NATIVE": str(args.tools / "fakegame-n64"),
           "CONKER_ROM": str(args.rom), "FAKEGAME": game, "FAKEGAME_LOG": str(root / "children.log"),
           "SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "SLOPRANO64_TEST": str(root / "script.txt")}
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
        print(f"controls_play: no ROM at {args.rom}; skipped")
        return 77
    work = args.work.resolve()
    shutil.rmtree(work, ignore_errors=True)
    package, args.tools = work / "package", work / "bin"
    package.mkdir(parents=True)
    args.tools.mkdir()
    shutil.copy2(args.launcher, package / "sloprano64")
    shutil.copy2(args.presenter, package / "presenter")
    (package / "version.txt").write_text("controls_play\n", encoding="utf-8")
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

    # The controller holds X, B and D-pad up, with the stick a little left (-2000).
    held = "controller Held Pad\nbutton 2 0 100000\nbutton 1 0 100000\nbutton 11 0 100000\naxis 0 -2000 0 100000\n"
    # The fixed map: B and D-pad up; X has no N64 button, and -2000 is inside the dead zone of 4096.
    fixed = "48000000"
    # X is A, B is none, D-pad up is also the stick up (80), and with no dead zone -2000 is -4 (-2000 * 80 // 32768).
    remap = "[player1]\na = x\nb = none\nstick_up = dpup\ndead_zone = 0\n"
    mapped = "8800fc50"
    status, err, words = run(args, work / "default", ["--frames", "6", "--fast"], "", held)
    check(status == 0 and words[:6] == [fixed] * 6, f"default: {status} {words[:6]}: {err}")
    status, err, words = run(args, work / "remap", ["--frames", "6", "--fast"], "", held, remap)
    check(status == 0 and words[:6] == [mapped] * 6, f"remap: {status} {words[:6]}: {err}")
    # Another player's controls do not change port 1.
    status, err, words = run(args, work / "other", ["--frames", "6", "--fast"], "", held,
                             "[player2]\na = x\nb = none\n")
    check(status == 0 and words[:6] == [fixed] * 6, f"other player: {status} {words[:6]}: {err}")
    # An explicit --record keeps the fixed map.
    status, err, words = run(args, work / "explicit", ["--record", "rec", "--fast", "--stop-after-pads", "6"], "",
                             held, remap)
    check(status == 0 and words[:6] == [fixed] * 6, f"--record: {status} {words[:6]}: {err}")

    # A change in the menu applies at once, and the file keeps it. B is X too from read 3.
    status, err, words = run(args, work / "menu", ["--frames", "8", "--fast"], "menu=3:set player1.b=x", held, remap)
    check(status == 0 and words[:3] == [mapped] * 3 and words[3:8] == ["c800fc50"] * 5,
          f"menu change: {status} {words[:8]}: {err}")
    saved = (work / "menu" / "config" / "sloprano64" / "settings.ini").read_text()
    check("[player1]" in saved and "b = x" in saved and "a = x" in saved and "dead_zone = 0" in saved,
          f"menu change: saved file {saved!r}")
    status, err, _ = run(args, work / "bad", ["--frames", "8", "--fast"], "menu=3:set player1.b=escape", held)
    check(status == 1 and "Unrecognized menu setting" in err, f"bad value: {status}: {err}")

    # The keyboard of player 1 uses its controls: a mouse button as A, and Space unbound.
    status, err, words = run(args, work / "keys", ["--frames", "8", "--fast"], "menu=2:key 44 1;4:mouse 1 1", "",
                             "[player1]\nkey_a = mouse_left\n")
    check(status == 0 and words[:4] == ["ffffffff"] * 4 and words[4:8] == ["80000000"] * 4,
          f"keys: {status} {words[:8]}: {err}")

    # The automatic recording stores the mapped words. Its replay sends them with the default controls.
    status, err, recorded = run(args, work / "record", [], "frames=10", held, remap)
    check(status == 0, f"record: status {status}: {err}")
    sessions = sorted((work / "record" / "sessions").glob("*/native-movie.json"))
    if len(sessions) != 1:
        print(err)
        sys.exit(f"controls_play: {len(sessions)} automatic recordings")
    movie = json.loads(sessions[0].read_text())
    ports = [sample[0] for sample in movie["samples"]]
    check(ports[2:6] == [[0x8800, -4, 80]] * 4, f"record: the samples of port 1: {ports[:8]}")
    shutil.copytree(sessions[0].parent, work / "rec-copy")
    status, err, replayed = run(args, work / "replay", ["--replay", str(work / "rec-copy"), "--fast"], "frames=1000",
                                held)
    check(status == 0, f"replay: status {status}: {err}")
    check(replayed[:len(ports)] == recorded[:len(ports)], "replay: the recorded words")
    if failures:
        return 1
    print("controls_play: all cases passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
