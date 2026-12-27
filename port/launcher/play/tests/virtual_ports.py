"""virtual_ports.py --launcher PROGRAM --game FAKEGAME --presenter FAKEPRESENTER --repo REPO --work DIR

Four controllers through SDL's virtual game controllers: the native launcher of the test SDL
(port/launcher/sdl/build.sh, the virtual tree) records a session with four scripted virtual controllers and the fake
game, and then replays it. The script's sdl-virtual line makes the launcher attach SDL virtual joysticks and set
them before each SDL update, so the controllers take SDL's own path (instance numbers, the game controller map,
removal events). The launcher checks the ROM, so the test needs REPO/baserom.us.z64 (else it is skipped, status 77).
Checks:
- the movie is version 7 with boot_ports 15, and each port has the A presses of its own controller, in the order of
  the script, at the same reads (one shift for all);
- port 3 is null while its controller is detached, and the same controller takes port 3 again;
- the replay sends the game the same four words at every read: the fake game's .pad logs are equal, with one line for
  each recorded sample;
- the menu follows port 1: two controllers play, controller 1 disconnects and connects again
  (it takes port 1 again), and its Back opens the menu. Then controller 2 presses down on the directional pad and
  controller 1 presses A. In N64 mode (the presenter's menu) and in RT64 play (the window's menu) the menu gets
  controller 1's A and nothing of controller 2, and A closes it. The fake menus stay open until A (tests/fake_menu.h).
- Rumble Paks: in ordinary play, controllers 1 and 3 can rumble (SDL's Rumble callback of a virtual
  controller), so the game gets the pak mask 5, and SDL rumbles each while the fake game's motor of its port runs.
- the same when controller 1 disconnects and connects again while the menu is open,
  in free play and in RT64's automatic recording (which ends at the disconnect);
- a button that a player of port 2 holds when the menu closes reaches the game only after its release: in free play
  (the words of the game, in each case above) and in the automatic recording (the movie's samples), also at the read
  where a disconnect of controller 1 ends the recording.
No window and no sound (SDL offscreen and dummy). bwrap, where the machine has it, hides /dev/input."""
import argparse, json, shutil, subprocess, sys
from pathlib import Path

A = 0x8000
WINDOWS = {1: (4, 4), 2: (10, 4), 3: (16, 4), 4: (22, 4)}  # controller: (first read, reads) with A down
DETACH, ATTACH = 30, 36  # controller 3
# The menu cases (read numbers): controller 1 is away at MENU_DETACH..MENU_ATTACH - 1, presses Back at MENU_BACK and A
# at MENU_A; controller 2 presses down on the directional pad (SDL button 12) at MENU_DOWN, while the menu is open.
MENU_DETACH, MENU_ATTACH, MENU_BACK, MENU_DOWN, MENU_A = 20, 30, 50, 80, 120
# Controller 1 away while the menu is open; controller 2 holds A from the pause to after the close, and presses it again.
PAUSE_DETACH, PAUSE_ATTACH, HELD_A, AGAIN_A = 65, 75, (80, 90), (180, 4)
# Controller 1 leaves after the menu while controller 2 still holds A: the read of the disconnect ends the recording.
LATE_DETACH = 150
# Controller 2 leaves before the menu and comes back while it is open, with A down from then until after the close.
RETURN_DETACH, RETURN_ATTACH, RETURN_A = 40, 90, (95, 40)


def script(messages, rumble_log):
    lines = ["sdl-virtual", f"messages {messages}", f"rumble-log {rumble_log}"]
    for c in range(1, 5):
        lines += [f"controller Virtual {c}", "button 0 %d %d" % WINDOWS[c]]
        if c in (1, 3):
            lines += ["rumble"]
        if c == 3:
            lines += [f"detach {DETACH}", f"attach {ATTACH}", "button 0 44 2"]
    return "\n".join(lines) + "\n"


def menu_script(messages, rumble_log=None, away=(MENU_DETACH, MENU_ATTACH), hold=False):
    # The controllers of the menu cases cannot rumble.
    lines = ["sdl-virtual", f"messages {messages}", "controller Virtual 1"]
    if away:
        lines += [f"detach {away[0]}"] + ([f"attach {away[1]}"] if away[1] is not None else [])
    lines += [f"button 4 {MENU_BACK} 4", f"button 0 {MENU_A} 6", "controller Virtual 2", f"button 12 {MENU_DOWN} 6"]
    if hold:
        lines += ["button 0 %d %d" % HELD_A, "button 0 %d %d" % AGAIN_A]
    return "\n".join(lines) + "\n"


def return_script(messages, rumble_log=None):
    """Controller 1 opens and closes the menu. Controller 2 is away from before the menu until it is open, holds A when
    it comes back and after the close, and then presses A again."""
    lines = ["sdl-virtual", f"messages {messages}", "controller Virtual 1", f"button 4 {MENU_BACK} 4",
             f"button 0 {MENU_A} 6", "controller Virtual 2", f"detach {RETURN_DETACH}", f"attach {RETURN_ATTACH}",
             "button 0 %d %d" % RETURN_A, "button 0 %d %d" % AGAIN_A]
    return "\n".join(lines) + "\n"


def runs(flags):
    """The runs of True in a list, as (first, length)."""
    found, first = [], None
    for i, flag in enumerate(list(flags) + [False]):
        if flag and first is None:
            first = i
        elif not flag and first is not None:
            found.append((first, i - first))
            first = None
    return found


def run(args, root, command, game, make_script=script, env_more=None):
    for name in ("home", "config/sloprano64", "data", "state", "cache", "runtime", "sessions"):
        (root / name).mkdir(parents=True, exist_ok=True)
    (root / "runtime").chmod(0o700)
    # The automatic recording plays sound unless the settings turn it off (--fast does too).
    (root / "config" / "sloprano64" / "settings.ini").write_text("[audio]\nenabled = false\n", encoding="utf-8")
    (root / "script.txt").write_text(make_script(root / "messages.txt", root / "rumble.log"), encoding="utf-8")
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
    (root / "stderr.txt").write_bytes(done.stderr)
    return done


def main():
    p = argparse.ArgumentParser()
    for name in ("launcher", "game", "presenter", "repo", "work"):
        p.add_argument("--" + name, type=Path, required=True)
    args = p.parse_args()
    work = args.work.resolve()
    shutil.rmtree(work, ignore_errors=True)
    package, args.tools = work / "package", work / "bin"
    package.mkdir(parents=True)
    args.tools.mkdir()
    shutil.copy2(args.launcher, package / "sloprano64")
    shutil.copy2(args.presenter, package / "presenter")
    (package / "version.txt").write_text("virtual_ports\n", encoding="utf-8")
    for name in ("fakegame-play", "fakegame-n64"):
        shutil.copy2(args.game, args.tools / name)
    (args.tools / "zenity").write_text("#!/bin/sh\nexit 1\n", encoding="utf-8")
    (args.tools / "zenity").chmod(0o755)
    args.native = package / "sloprano64"
    args.rom = (args.repo / "baserom.us.z64").resolve()
    if not args.rom.is_file():
        print(f"virtual_ports: no ROM at {args.rom}; skipped")
        return 77
    failures = []

    def check(ok, text):
        if not ok:
            failures.append(text)
            print("FAIL:", text)

    record = run(args, work / "record", ["--record", "rec", "--fast", "--stop-after-pads", "60"], "frames=1000")
    stderr = record.stderr.decode("utf-8", "replace")
    check(record.returncode == 0, f"record status {record.returncode}: {stderr}")
    movie_path = work / "record" / "rec" / "native-movie.json"
    if not movie_path.exists():
        print(stderr)
        sys.exit("virtual_ports: no movie")
    movie = json.loads(movie_path.read_text())
    # --record gives the game no pak (as Python play).
    check(movie["version"] == 7 and movie["boot_ports"] == 15 and movie["paks"] == 0,
          f"version {movie['version']} boot {movie.get('boot_ports')} paks {movie.get('paks')}")
    samples = movie["samples"]
    pressed = {port: [i for i, s in enumerate(samples) if s[port - 1] and s[port - 1][0] & A] for port in range(1, 5)}
    shift = pressed[1][0] - WINDOWS[1][0] if pressed[1] else None
    for c in range(1, 5):
        first, count = WINDOWS[c]
        want = list(range(first + shift, first + shift + count)) if shift is not None else None
        got = [i for i in pressed[c] if i < 40]
        check(got == want, f"port {c}: A at reads {got}, want {want} (each controller on its own port)")
    absent = [i for i, s in enumerate(samples) if s[2] is None]
    check(absent and absent == list(range(absent[0], absent[-1] + 1)) and DETACH - 1 <= absent[0] - shift <= DETACH + 1
          and ATTACH - 1 <= absent[-1] + 1 - shift <= ATTACH + 1,
          f"port 3 null at {absent[:1]}..{absent[-1:]}, want about {DETACH}..{ATTACH - 1} (+{shift})")
    check([i for i in pressed[3] if i >= 40] == [44 + shift, 45 + shift], f"port 3 again: {pressed[3]}")
    check(all(s[p] is not None for s in samples for p in (0, 1, 3)), "ports 1, 2 and 4 always answer")
    check("Controller 3 disconnected." in stderr and stderr.count("Controller 3 attached: ") == 2,
          "the messages of port 3: " + stderr)

    shutil.copytree(work / "record" / "rec", work / "replay" / "rec")
    replay = run(args, work / "replay", ["--replay", "rec", "--fast"], "frames=1000")
    check(replay.returncode == 0, f"replay status {replay.returncode}: {replay.stderr.decode('utf-8', 'replace')}")
    pads = [(work / side / "children.log.pad").read_text() for side in ("record", "replay")]
    lines = pads[0].splitlines()
    check(lines and all(len(line.split()) == 4 for line in lines), "four words in each read")
    check(pads[1] == pads[0] and len(lines) == len(samples),
          f"the replay sends the recorded words: {len(lines)} reads recorded and {len(pads[1].splitlines())} replayed, "
          f"{len(samples)} samples, logs {'equal' if pads[1] == pads[0] else 'different'}")

    # The menu follows port 1 after controller 1 came back, in both menus: before the menu opened, while it was open
    # in free play, and while it was open in RT64's automatic recording (no --frames: ordinary play records).
    cases = [(renderer, when, game, more, command)
             for renderer, game, more in (("software", "frames=200", {"FAKEPRESENTER_MENU": "stay"}),
                                          ("rt64", "frames=200,menu-stay=1", {}))
             for when, command in (("before", ["--frames", "200", "--fast"]), ("pause", ["--frames", "200", "--fast"]))]
    cases.append(("rt64", "record", "frames=200,menu-stay=1", {}, []))
    for renderer, when, game, more, command in cases:
        name = f"menu {renderer} {when}"
        root = work / f"menu-{renderer}-{when}"
        away = (MENU_DETACH, MENU_ATTACH) if when == "before" else (PAUSE_DETACH, PAUSE_ATTACH)
        done = run(args, root, command + ["--renderer", renderer], game,
                   lambda messages, rumble_log: menu_script(messages, rumble_log, away, hold=True), more)
        err = done.stderr.decode("utf-8", "replace")
        check(done.returncode == 0, f"{name}: status {done.returncode}: {err}")
        log = (root / "children.log.menu").read_text().splitlines() if (root / "children.log.menu").exists() else []
        pads = [int(line[4:], 16) for line in log if line.startswith("pad ")]
        check("Controller 1 disconnected." in err and "Controller 1 attached: " in err,
              f"{name}: controller 1 left and came back: {err}")
        check(when != "record" or "The recording ends at " in err, f"{name}: the disconnect ended the recording: {err}")
        check(log.count("back") == 1 and "held" in log and "timeout" not in log,
              f"{name}: one Back from port 1, and the menu closed by itself: {log}")
        check(any(bits & 1 for bits in pads) and not any(bits & 1 << 12 for bits in pads),
              f"{name}: the menu got controller 1's A and not controller 2's down: {log}")
        # Port 2's A, held when the menu closed, reaches the game only at its next press.
        pad_log = root / "children.log.pad"
        words = [line.split() for line in pad_log.read_text().splitlines()] if pad_log.exists() else []
        held = runs(len(w) == 4 and w[1] != "ffffffff" and int(w[1], 16) & A << 16 for w in words)
        check(len(held) == 1 and held[0][1] <= AGAIN_A[1],
              f"{name}: port 2's A after the menu only at its new press (runs of reads, as first and length): {held}")

    # The automatic recording keeps the same rule for its samples (RT64 play: N64 mode has no menu while it records).
    root = work / "held-record"
    done = run(args, root, ["--renderer", "rt64"], "frames=200,menu-stay=1",
               lambda messages, rumble_log: menu_script(messages, rumble_log, None, hold=True))
    err = done.stderr.decode("utf-8", "replace")
    check(done.returncode == 0, f"held record: status {done.returncode}: {err}")
    movies = sorted((root / "sessions").glob("*/native-movie.json"))
    check(len(movies) == 1, f"held record: {len(movies)} recordings: {err}")
    if movies:
        samples = json.loads(movies[0].read_text())["samples"]
        held = runs(s[1] is not None and s[1][0] & A for s in samples)
        check(len(held) == 1 and held[0][1] <= AGAIN_A[1],
              f"held record: port 2's A in the movie only at its new press (runs of samples): {held}")

    # The same when controller 1 leaves while controller 2 holds A: the read that ends the recording holds it too.
    root = work / "held-detach"
    done = run(args, root, ["--renderer", "rt64"], "frames=200,menu-stay=1",
               lambda messages, rumble_log: menu_script(messages, rumble_log, (LATE_DETACH, None), hold=True))
    err = done.stderr.decode("utf-8", "replace")
    check(done.returncode == 0 and "The recording ends at " in err, f"held detach: status {done.returncode}: {err}")
    pad_log = root / "children.log.pad"
    words = [line.split() for line in pad_log.read_text().splitlines()] if pad_log.exists() else []
    held = runs(len(w) == 4 and w[1] != "ffffffff" and int(w[1], 16) & A << 16 for w in words)
    check(len(held) == 1 and held[0][1] <= AGAIN_A[1], f"held detach: port 2's A only at its new press: {held}")

    # A controller of port 2 that comes back while the menu is open, with A down, takes its port before the resume
    # captures the held buttons: its A reaches the game only at its new press.
    root = work / "held-return"
    done = run(args, root, ["--frames", "200", "--fast", "--renderer", "rt64"], "frames=200,menu-stay=1",
               return_script)
    err = done.stderr.decode("utf-8", "replace")
    check(done.returncode == 0 and err.count("Controller 2 attached: ") == 2,
          f"held return: status {done.returncode}, controller 2 came back: {err}")
    pad_log = root / "children.log.pad"
    words = [line.split() for line in pad_log.read_text().splitlines()] if pad_log.exists() else []
    held = runs(len(w) == 4 and w[1] != "ffffffff" and int(w[1], 16) & A << 16 for w in words)
    check(len(held) == 1 and held[0][1] <= AGAIN_A[1], f"held return: port 2's A only at its new press: {held}")

    # Rumble Paks: SDL calls a virtual controller's Rumble callback at each change of its strength (a renewal with
    # the same strength only moves SDL's end time).
    live = run(args, work / "rumble", ["--frames", "12", "--fast"], "motor=3:5;6:4;8:0")
    check(live.returncode == 0, f"rumble status {live.returncode}: {live.stderr.decode('utf-8', 'replace')}")
    children = (work / "rumble" / "children.log").read_text()
    check("PORT_LIVE_PAKS=5" in children.split(), "rumble: the pak mask of the game: " + children)
    calls = (work / "rumble" / "rumble.log").read_text().splitlines() if (work / "rumble" / "rumble.log").exists() else []
    check(calls == ["Virtual 1 49152 49152", "Virtual 3 49152 49152", "Virtual 1 0 0", "Virtual 3 0 0"],
          f"rumble: SDL's calls {calls}")
    check(not (work / "replay" / "rumble.log").exists() and not (work / "record" / "rumble.log").exists(),
          "rumble: --record and its replay rumble nothing")
    if failures:
        return 1
    print(f"virtual_ports: {len(samples)} reads of four controllers recorded and replayed (shift {shift})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
