"""rumble_play.py --launcher PROGRAM --game FAKEGAME --presenter FAKEPRESENTER --repo REPO --work DIR

Rumble Paks, through the native launcher and the fake game in RT64 mode. A scripted controller with
a "rumble" line can rumble, and the script's rumble log gets each rumble call of the launcher. The fake game sends the
motor byte of each read (FAKEGAME motor=N:BITS) when it gets PORT_LIVE_PAKS, as port/src/platform/cont.c does. Checks:
- ordinary play gives a pak to each port whose controller can rumble, if the rumble setting is on (the default), and
  rumbles that controller while its motor runs; the menu stops the rumble when it opens;
- no pak with the setting off, for a controller that cannot rumble, and with --record;
- the automatic recording stores the paks (version 7), and its replay gives the game the same paks and rumbles
  nothing;
- a version 6 movie replays with no pak;
- a game that ends while its motor runs leaves no rumble: the error path stops it.
It needs REPO/baserom.us.z64 (else status 77). No window and no sound: the scripted controllers stand in for SDL."""
import argparse, hashlib, json, shutil, subprocess, sys
from pathlib import Path

ON = "49152 49152 250"  # Motors.STRENGTH for both motors, for Motors.LEASE_MS
OFF = "0 0 0"


def run(args, root, command, game, script="", settings="", clean=True, extra={}):
    if clean:
        shutil.rmtree(root, ignore_errors=True)
    for name in ("home", "config", "data", "state", "cache", "runtime", "sessions"):
        (root / name).mkdir(parents=True, exist_ok=True)
    (root / "runtime").chmod(0o700)
    (root / "config" / "sloprano64").mkdir(exist_ok=True)
    (root / "config" / "sloprano64" / "settings.ini").write_text("[audio]\nenabled = false\n" + settings,
                                                                          encoding="utf-8")
    log = root / "rumble.log"
    log.unlink(missing_ok=True)
    (root / "children.log").unlink(missing_ok=True)
    (root / "script.txt").write_text(script + f"messages {root / 'messages.txt'}\nrumble-log {log}\n",
                                     encoding="utf-8")
    env = {"PATH": f"{args.tools}:/usr/bin:/bin", "HOME": str(root / "home"), "LC_ALL": "C.UTF-8",
           "XDG_CONFIG_HOME": str(root / "config"), "XDG_DATA_HOME": str(root / "data"),
           "XDG_STATE_HOME": str(root / "state"), "XDG_CACHE_HOME": str(root / "cache"),
           "XDG_RUNTIME_DIR": str(root / "runtime"), "CONKER_SESSIONS": str(root / "sessions"),
           "CONKER_PLAY": str(args.tools / "fakegame-play"), "CONKER_NATIVE": str(args.tools / "fakegame-n64"),
           "CONKER_ROM": str(args.rom), "FAKEGAME": game, "FAKEGAME_LOG": str(root / "children.log"),
           "SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "SLOPRANO64_TEST": str(root / "script.txt"), **extra}
    jail = ["bwrap", "--die-with-parent", "--dev-bind", "/", "/", "--tmpfs", "/dev/input", "--"] \
        if shutil.which("bwrap") else []
    done = subprocess.run(jail + [str(args.native), "--play-role", *command], cwd=root, env=env,
                          stdin=subprocess.DEVNULL, capture_output=True, timeout=300)
    children = (root / "children.log").read_text() if (root / "children.log").exists() else ""
    paks = [word.split("=", 1)[1] for word in children.split() if word.startswith("PORT_LIVE_PAKS=")]
    calls = log.read_text().splitlines() if log.exists() else []
    return done.returncode, done.stderr.decode("utf-8", "replace"), paks, calls


def prepare(args, name):
    """A new work folder with the package and the fake game's names. None without a ROM (also for ports_play.py)."""
    args.rom = (args.repo / "baserom.us.z64").resolve()
    if not args.rom.is_file():
        print(f"{name}: no ROM at {args.rom}; skipped")
        return None
    work = args.work.resolve()
    shutil.rmtree(work, ignore_errors=True)
    package, args.tools = work / "package", work / "bin"
    package.mkdir(parents=True)
    args.tools.mkdir()
    shutil.copy2(args.launcher, package / "sloprano64")
    shutil.copy2(args.presenter, package / "presenter")
    (package / "version.txt").write_text(name + "\n", encoding="utf-8")
    for game in ("fakegame-play", "fakegame-n64"):
        shutil.copy2(args.game, args.tools / game)
    (args.tools / "zenity").write_text("#!/bin/sh\nexit 1\n", encoding="utf-8")
    (args.tools / "zenity").chmod(0o755)
    args.native = package / "sloprano64"
    return work


def main():
    p = argparse.ArgumentParser()
    for name in ("launcher", "game", "presenter", "repo", "work"):
        p.add_argument("--" + name, type=Path, required=True)
    args = p.parse_args()
    work = prepare(args, "rumble_play")
    if not work:
        return 77
    failures = []

    def check(ok, text):
        if not ok:
            failures.append(text)
            print("FAIL:", text)

    rumbling = "controller Rumble Pad\nrumble\n"
    plain = "controller Plain Pad\n"
    live = ["--frames", "10", "--fast"]
    # The motor of port 1 runs for reads 3 to 5: the controller rumbles at each of them and stops at read 6.
    status, err, paks, calls = run(args, work / "live", live, "motor=3:1;6:0", rumbling)
    check(status == 0 and paks == ["1"], f"live: status {status}, PORT_LIVE_PAKS {paks}: {err}")
    check(calls == [f"Rumble Pad {ON}"] * 3 + [f"Rumble Pad {OFF}"], f"live: rumble calls {calls}")
    check("Rumble Paks on ports mask 1." in err, f"live: the launcher's line: {err}")
    # Two controllers that can rumble: each port has its pak and its own motor.
    status, err, paks, calls = run(args, work / "two", live, "motor=2:2;4:3;5:0", rumbling + "controller Second\nrumble\n")
    check(status == 0 and paks == ["3"], f"two: status {status}, PORT_LIVE_PAKS {paks}: {err}")
    check(calls == [f"Second {ON}"] * 2 + [f"Rumble Pad {ON}", f"Second {ON}", f"Rumble Pad {OFF}", f"Second {OFF}"],
          f"two: rumble calls {calls}")
    # A controller that cannot rumble gets no pak, also next to one that can.
    status, err, paks, calls = run(args, work / "mixed", live, "motor=2:3", plain + rumbling)
    # The motor still runs at the end: play's end stops the rumble.
    check(status == 0 and paks == ["2"] and calls == [f"Rumble Pad {ON}"] * 8 + [f"Rumble Pad {OFF}"],
          f"mixed: status {status}, PORT_LIVE_PAKS {paks}, calls {calls}: {err}")
    status, err, paks, calls = run(args, work / "plain", live, "motor=2:1", plain)
    check(status == 0 and paks == [] and calls == [], f"plain: status {status}, PORT_LIVE_PAKS {paks}: {err}")
    # The rumble setting off: no pak.
    status, err, paks, calls = run(args, work / "off", live, "motor=2:1", rumbling, "[input]\nrumble = false\n")
    check(status == 0 and paks == [] and calls == [], f"setting off: status {status}, PORT_LIVE_PAKS {paks}: {err}")
    # The menu stops the rumble when it opens (at read 4, after that read's motors). The motor keeps running, so the
    # rumble goes on after the menu, up to the end of play.
    status, err, paks, calls = run(args, work / "menu", live, "motor=2:1,menu=4:open+close", rumbling)
    check(status == 0 and calls == [f"Rumble Pad {ON}"] * 3 + [f"Rumble Pad {OFF}"] + [f"Rumble Pad {ON}"] * 5 +
          [f"Rumble Pad {OFF}"], f"menu: status {status}, calls {calls}: {err}")
    # An explicit --record has no pak, as Python play.
    status, err, paks, calls = run(args, work / "explicit", ["--record", "rec", "--fast", "--stop-after-pads", "6"],
                                   "motor=2:1", rumbling)
    check(status == 0 and paks == [] and calls == [], f"--record: status {status}, PORT_LIVE_PAKS {paks}: {err}")
    explicit = json.loads((work / "explicit" / "rec" / "native-movie.json").read_text())
    check(explicit["version"] == 7 and explicit["paks"] == 0, f"--record: movie {explicit['version']} {explicit.get('paks')}")

    # A game that ends while its motor runs, in the automatic recording: the launcher's error path stops the rumble
    # too, with a last call of strength 0, and does not leave it to the lease.
    status, err, paks, calls = run(args, work / "die", [], "motor=2:1,die=4", rumbling)
    check(status != 0 and paks == ["1"] and calls[:1] == [f"Rumble Pad {ON}"] and calls[-1:] == [f"Rumble Pad {OFF}"],
          f"die: status {status}, PORT_LIVE_PAKS {paks}, calls {calls}: {err}")

    # The automatic recording keeps the paks. Its replay gives the game the same paks and rumbles nothing.
    status, err, paks, calls = run(args, work / "record", [], "frames=10,motor=2:1", rumbling)
    check(status == 0 and paks == ["1"] and f"Rumble Pad {ON}" in calls, f"record: {status} {paks} {calls}: {err}")
    sessions = sorted((work / "record" / "sessions").glob("*/native-movie.json"))
    if len(sessions) != 1:
        print(err)
        sys.exit(f"rumble_play: {len(sessions)} automatic recordings")
    movie = json.loads(sessions[0].read_text())
    check(movie["version"] == 7 and movie["boot_ports"] == 1 and movie["paks"] == 1,
          f"record: movie version {movie['version']}, paks {movie.get('paks')}")
    shutil.copytree(sessions[0].parent, work / "rec-copy")
    status, err, paks, calls = run(args, work / "replay", ["--replay", str(work / "rec-copy"), "--fast"],
                                   "frames=1000,motor=2:1", rumbling)
    check(status == 0 and "Replay matched" in err, f"replay: status {status}: {err}")
    check(paks == ["1"] and calls == [], f"replay: PORT_LIVE_PAKS {paks}, rumble calls {calls}")
    # The same replay without a controller: the paks come from the movie alone.
    status, err, paks, calls = run(args, work / "replay-none", ["--replay", str(work / "rec-copy"), "--fast"],
                                   "frames=1000,motor=2:1")
    check(status == 0 and paks == ["1"] and calls == [], f"replay with no controller: {status} {paks}: {err}")

    # A version 6 movie (the automatic recording as one controller without a pak) replays with no pak, as such a movie
    # was recorded. It has device changes, so its replay sends command 3 with one pad word.
    old = dict(movie)
    check(bool(old.get("device")), f"record: the fake game's device changes {old.get('device')}")
    del old["movie_sha256"], old["paks"], old["boot_ports"]
    old["version"] = 6
    old["samples"] = [sample[0] for sample in old["samples"]]
    # oracle/live_movie.py canonical_json
    canonical = lambda value: json.dumps(value, sort_keys=True, separators=(",", ":"), allow_nan=False).encode() + b"\n"
    old["movie_sha256"] = hashlib.sha256(canonical(old)).hexdigest()
    shutil.copytree(work / "rec-copy", work / "old")
    (work / "old" / "native-movie.json").write_bytes(canonical(old))
    status, err, paks, calls = run(args, work / "replay-old", ["--replay", str(work / "old"), "--fast"],
                                   "frames=1000,motor=2:1", rumbling)
    check(status == 0 and "Replay matched" in err and paks == [] and calls == [],
          f"version 6 replay: status {status}, PORT_LIVE_PAKS {paks}: {err}")
    if failures:
        return 1
    print("rumble_play: all cases passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
