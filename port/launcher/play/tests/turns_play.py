"""turns_play.py --launcher PROGRAM --game FAKEGAME --presenter FAKEPRESENTER --repo REPO --work DIR

"Invert camera left/right" turns only the camera, through the native launcher and the fake game. The game
says before each read which cameras C left and C right turn (FAKEGAME turns=N:BITS, port/src/platform/cameraturn.h). Checks:
- with the row on, the two buttons change places only for the ports of the byte, also while they are held, for one to
  four controllers, in RT64 play and in N64 mode; with the row off, never;
- the automatic recording stores the words that the game got, and its replay gives them back without the byte;
- --record and --replay do not ask for the byte;
- a game program that does not send the byte ends play with a clear message, with and without a recording or a pak.
The free camera is on, but the game's own camera leads: the right stick turns the view the way that it goes, so
it presses C left to the right. Checks, with the look input of launcher/look.h:
- only in the ports of the byte, only with the row "Free camera" on, and never in N64 mode, --record or a replay;
- C buttons on other buttons and on the keyboard keep their side, also at the same time as the stick;
- the player's own binding of the stick, no binding, the inversion, a change of the two rows in the menu, a controller
  that leaves, the automatic recording and its replay.
It needs REPO/baserom.us.z64 (else status 77). No window and no sound: the scripted controllers stand in for SDL."""
import argparse, json, shutil, struct, sys, time
from pathlib import Path

from rumble_play import prepare, run

RIGHT, LEFT = 0x10000, 0x20000
ON = "[input]\ninvert_camera_x = true\n"
ASKS = "PORT_LIVE_CAMERA_TURNS=1"


def words(root):
    """The words of each read of the fake game, those of ports with a controller."""
    lines = (root / "children.log.pad").read_text().splitlines()
    return [[int(word, 16) for word in line.split() if word != "ffffffff"] for line in lines]


def pads(count):
    """Controllers that hold C right on ports 1 and 3 and C left on ports 2 and 4."""
    return "".join(f"controller Pad {n}\naxis 2 {-30000 if n % 2 else 30000} 0 1000\n" for n in range(count))


def main():
    p = argparse.ArgumentParser()
    for name in ("launcher", "game", "presenter", "repo", "work"):
        p.add_argument("--" + name, type=Path, required=True)
    args = p.parse_args()
    work = prepare(args, "turns_play")
    if not work:
        return 77
    failures = []

    def check(ok, text):
        if not ok:
            failures.append(text)
            print("FAIL:", text)

    def asks(root):
        return ASKS in (root / "children.log").read_text()

    def expected(count, reads, turns, on=True):
        """turns(read): the byte of the fake game."""
        real = [LEFT if n % 2 else RIGHT for n in range(count)]
        return [[LEFT + RIGHT - word if on and turns(read) >> n & 1 else word for n, word in enumerate(real)]
                for read in range(reads)]

    steps = "turns=0:0;3:5;5:10;7:15;8:0"  # the buttons are held all the time
    at = lambda read: 0 if read < 3 else 5 if read < 5 else 10 if read < 7 else 15 if read < 8 else 0
    for mode, renderer in (("rt64", []), ("n64", ["--renderer", "software"])):
        for count in range(1, 5):
            for on in (True, False):
                name = f"{mode}-{count}-{'on' if on else 'off'}"
                status, err, _, _ = run(args, work / name, ["--frames", "10", "--fast", *renderer], steps, pads(count),
                                        ON if on else "")
                got = words(work / name)
                check(status == 0 and got == expected(count, 10, at, on), f"{name}: status {status}, {got}: {err}")
                check(asks(work / name), f"{name}: the game is not asked")

    status, err, _, _ = run(args, work / "ordinary", [], "frames=10," + steps, pads(2), ON)
    played = words(work / "ordinary")
    check(status == 0 and played == expected(2, len(played), at) and len(played) >= 10,
          f"ordinary: status {status}, {played}: {err}")
    sessions = sorted((work / "ordinary" / "sessions").glob("*/native-movie.json"))
    if len(sessions) != 1:
        sys.exit(f"turns_play: {len(sessions)} automatic recordings: {err}")
    movie = json.loads(sessions[0].read_text())
    stored = [[pad[0] << 16 for pad in sample if pad] for sample in movie["samples"]]
    check(stored == played[:len(stored)] and len(stored) >= 10, f"ordinary: the movie stores {stored}")
    shutil.copytree(sessions[0].parent, work / "rec-copy")
    status, err, _, _ = run(args, work / "replay", ["--replay", str(work / "rec-copy"), "--fast"],
                            "frames=1000,turns=0:15", "", ON)
    check(status == 0 and "Replay matched" in err and words(work / "replay") == stored and not asks(work / "replay"),
          f"replay: status {status}: {err}")
    status, err, _, _ = run(args, work / "record", ["--record", "rec", "--fast", "--stop-after-pads", "10"],
                            "frames=1000,turns=0:15", pads(1), ON)
    check(status == 0 and words(work / "record") == [[RIGHT]] * 10 and not asks(work / "record"),
          f"--record: status {status}: {words(work / 'record')}: {err}")

    # A game program from before the byte: its first bytes are the motors, the state of a movie or the request.
    for name, command, script in (("free", ["--frames", "10", "--fast"], pads(1)), ("movie", [], pads(1)),
                                  ("free-pak", ["--frames", "10", "--fast"], pads(1) + "rumble\n"),
                                  ("movie-pak", [], pads(1) + "rumble\n"),
                                  ("n64", ["--frames", "10", "--fast", "--renderer", "software"], pads(1))):
        start = time.monotonic()
        status, err, _, _ = run(args, work / ("old-" + name), command, "frames=10,oldturns=1", script, ON)
        check(status != 0 and "The game program does not say which cameras turn." in err and
              time.monotonic() - start < 30, f"old {name}: status {status}, {time.monotonic() - start:.1f} s: {err}")
    # The stick where the game's own camera leads. A step is what the game got in one read: C (1 right, 2 left, 3 both) and
    # the part of it that the look input names as the stick's.
    free, aim, invert = "free_camera = true\n", "modern_aiming = true\n", "invert_camera_x = true\n"
    right, left = "controller Pad\naxis 2 30000 0 1000\n", "controller Pad\naxis 2 -30000 0 1000\n"

    def steps_of(root, port=0):
        look = root / "children.log.look"
        got = words(root)
        parts = [struct.unpack("<" + "bbBx" * 4, bytes.fromhex(line)[:16])[3 * port + 2] for line in look.read_text().splitlines()
                 ] if look.exists() else [None] * len(got)
        lines = [int(line.split()[port], 16) for line in (root / "children.log.pad").read_text().splitlines()]
        return [(None if word == 0xFFFFFFFF else word >> 16, part) for word, part in zip(lines, parts)]

    def stick(name, script, settings, want, game=steps, command=("--frames", "10", "--fast"), port=0, more=""):
        status, err, _, _ = run(args, work / name, list(command), game, script, "[input]\n" + settings + more)
        got = steps_of(work / name, port)
        check(status == 0 and got[:len(want)] == want and len(got) >= len(want), f"{name}: status {status}, {got}, not {want}: {err}")

    def where(port, there, elsewhere):
        return [there if at(read) >> port & 1 else elsewhere for read in range(10)]

    for port in range(4):
        script = "".join(f"controller Pad {n}\n" + (f"axis 2 {(-1) ** n * 30000} 0 1000\n") for n in range(4))
        plain, swapped = ((2, 2), (1, 1)) if port % 2 else ((1, 1), (2, 2))
        stick(f"stick-{port + 1}", script, free, where(port, swapped, plain), port=port)
        stick(f"stick-{port + 1}-invert", script, free + invert, where(port, plain, plain), port=port)
    # With the row off, the stick has the side of its C buttons, also with the modern aiming alone and in N64 mode.
    stick("stick-aim", right, aim, where(0, (1, 1), (1, 1)))
    stick("stick-aim-invert", right, aim + invert, where(0, (2, 2), (1, 1)))
    stick("stick-both", right, free + aim, where(0, (2, 2), (1, 1)))
    stick("stick-off", right, "", [(1, None)] * 10)
    stick("stick-n64", right, free, [(1, None)] * 10, command=("--frames", "10", "--fast", "--renderer", "software"))
    stick("stick-record", right, free, [(1, None)] * 10, game="frames=1000",
          command=("--record", "rec", "--fast", "--stop-after-pads", "10"))
    # RT64 does not start, so the game plays in N64 mode.
    status, err, _, _ = run(args, work / "stick-failed", ["--frames", "10", "--fast"], steps + ",ready=E", right, "[input]\n" + free)
    got = words(work / "stick-failed")
    check(status == 0 and len(got) >= 10 and got == [[RIGHT]] * len(got), f"stick-failed: status {status}, {got}: {err}")

    # The keys of C right (79) and C left (80) keep their side. If the two ask for both sides, the game gets both. If both press
    # C left, the look input has no button of the stick, so after that the stick presses nothing until it rests.
    always = "turns=0:15,menu="
    stick("stick-key-same", right, free, [(2, 2)] * 3 + [(3, 2)] * 3 + [(2, 2)] * 4, always + "3:key 79 1;6:key 79 0")
    stick("stick-key-other", right, free, [(2, 2)] * 3 + [(2, 0)] * 3 + [(0, 0)] * 4, always + "3:key 80 1;6:key 80 0")
    stick("stick-key-recorded", right, free, [(2, 2)] * 3 + [(2, 0)] * 3 + [(0, 0)] * 4,
          "frames=10," + always + "3:key 80 1;6:key 80 0", command=())
    stick("stick-key-next", right, free, [(2, 2)] * 3 + [(2, 0)] * 3 + [(1, 0)] * 4, always + "3:key 80 1;6:key 80 0+key 79 1")
    stick("stick-key-off", right, aim, [(1, 1)] * 3 + [(1, 0)] * 3 + [(1, 1)] * 4, always + "3:key 79 1;6:key 79 0")
    stick("stick-key-diagonal", right + "axis 3 -30000 0 1000\n", free, [(10, 10)] * 3 + [(10, 8)] * 3 + [(10, 10)] * 4,
          always + "3:key 80 1;6:key 80 0")
    # The menu holds C left back, which the player bound to the stick's right. Up is C right, a button of the other axis.
    stick("bound-axes", "controller Pad\naxis 2 30000 0 1000\naxis 3 -30000 0 1000\n", free, [(3, 3)] * 2 + [(0, 0)] * 8,
          always + "2:open+close", more="[player1]\nc_left = +rightx\nc_right = -righty\nc_up = none\n")
    stick("stick-key-invert", right, free + invert, [(1, 1)] * 3 + [(3, 1)] * 3 + [(1, 1)] * 4, always + "3:key 79 1;6:key 79 0")
    stick("key", "controller Pad\n", free, [(0, 0)] * 3 + [(1, 0)] * 3 + [(2, 0)] * 4, always + "3:key 79 1;6:key 79 0+key 80 1")
    # The stick is held since the menu, so it presses nothing until it rests, also beside the key of the same button.
    stick("stick-held-key", right, free, [(2, 2)] * 2 + [(0, 0)] * 2 + [(1, 0)] * 6, always + "2:open+close;4:key 79 1")
    # The stick is away after the key of C left. It rests only at the close of the menu and then goes left: a new push. A stick
    # that is still held then presses nothing.
    for name, game, command in (("free", "", ("--frames", "10", "--fast")), ("recorded", "frames=10,", ())):
        for held, rest, after in (("", 14, (1, 1)), ("-held", 1000, (0, 0))):
            stick(f"stick-menu-{name}{held}", f"controller Pad\naxis 2 30000 0 {rest}\naxis 2 -30000 {rest + 1} 1000\n", free,
                  [(2, 2)] * 2 + [(2, 0)] * 2 + [(0, 0)] + [after] * 5, game + always + "2:key 80 1;4:key 80 0;5:open+close",
                  command=command)
    # Another controller takes port 2 in the read that drops the old one, whose stick is away (its LB is C left too).
    stick("stick-replaced", "controller Pad\ncontroller Two\naxis 2 30000 0 1000\nbutton 9 0 1000\ndetach 10\n"
          "controller Three\naxis 3 -30000 0 1000\ndetach 0\nattach 10\n", free, [(2, 0)] * 5 + [(8, 8)] * 5, "turns=0:15",
          port=1, more="[player2]\nc_left = leftshoulder\nl = none\n")
    # The player's bindings: C left on LB beside C right on the stick, the two buttons the other way round, the N64 stick on
    # the right stick, the two away from the stick, and another controller in port 2 with its own.
    push = "button 9 0 1000\n"
    stick("bound-both", right + push, free, [(2, 0)] * 10, "turns=0:15", more="[player1]\nc_left = leftshoulder\nl = none\n")
    stick("bound-both-left", left + push, free, [(1, 0)] * 10, "turns=0:15",
          more="[player1]\nc_right = leftshoulder\nl = none\n")
    stick("bound-button", "controller Pad\n" + push, free, [(1, 0)] * 10, "turns=0:15",
          more="[player1]\nc_right = leftshoulder\nl = none\n")
    crossed = "[player1]\nc_right = -rightx\nc_left = +rightx\n"
    stick("bound-crossed", right, free, where(0, (2, 2), (2, 2)), more=crossed)
    stick("bound-crossed-off", right, aim, where(0, (2, 2), (2, 2)), more=crossed)
    stick("bound-none", right, free, [(0, 0)] * 10, more="[player1]\nc_right = none\nc_left = none\n")
    changed = ("[player1]\nstick_up = -righty\nstick_down = +righty\nstick_left = -rightx\nstick_right = +rightx\n"
               "c_right = +leftx\nc_left = -leftx\nc_up = none\nc_down = none\n")
    stick("bound-sticks", "controller Pad\naxis 0 30000 0 1000\n", free, where(0, (2, 2), (1, 1)), more=changed)
    stick("bound-second", "controller Pad\ncontroller Two\naxis 2 30000 0 1000\n", free, [(2, 2)] * 10, "turns=0:15",
          port=1, more="[player2]\nc_right = -rightx\nc_left = +rightx\n")

    # The menu during a hold: "Free camera" waits for the next start, and the inversion counts at once.
    stick("menu-free-off", right, free, [(2, 2)] * 10, always + "4:set input.free_camera=false")
    stick("menu-free-on", right, aim, [(1, 1)] * 10, always + "4:set input.free_camera=true")
    status, err, _, _ = run(args, work / "menu-invert", ["--frames", "10", "--fast"], always + "4:set input.invert_camera_x=true", right,
                            "[input]\n" + free)
    got = steps_of(work / "menu-invert")
    count = got.count((2, 2))
    check(status == 0 and 0 < count < 10 and got == [(2, 2)] * count + [(1, 1)] * (10 - count), f"menu-invert: {status}, {got}: {err}")

    # The automatic recording holds the sides that the game got. Its replay gives them back and does not ask for the byte.
    status, err, _, _ = run(args, work / "stick-auto", [], "frames=10," + steps, right, "[input]\n" + free)
    played = steps_of(work / "stick-auto")
    movie_folder = sorted((work / "stick-auto" / "sessions").glob("*/native-movie.json"))
    check(status == 0 and played == where(0, (2, 2), (1, 1)) and len(movie_folder) == 1, f"stick-auto: {status}, {played}: {err}")
    if len(movie_folder) == 1:
        movie = json.loads(movie_folder[0].read_text())
        stored = [(sample[0][0], sample[4][2]) for sample in movie["samples"]]
        check(stored == played, f"stick-auto: the movie stores {stored}")
        shutil.copytree(movie_folder[0].parent, work / "stick-copy")
        for name, settings in (("free", free), ("off", ""), ("invert", free + invert)):
            status, err, _, _ = run(args, work / f"stick-replay-{name}", ["--replay", str(work / "stick-copy"), "--fast"],
                                    "frames=1000,turns=0:15", "", "[input]\n" + settings)
            again = steps_of(work / f"stick-replay-{name}")
            check(status == 0 and "Replay matched" in err and again[:len(stored)] == stored and not asks(work / f"stick-replay-{name}"),
                  f"stick-replay-{name}: {status}, {again}: {err}")
    # Controller 1 leaves during the recording: port 2 goes on in that read and after it, and the controller comes back.
    status, err, _, _ = run(args, work / "stick-leave", [], "frames=50,turns=0:15", right + "detach 18\nattach 30\n" +
                            left.replace("Pad", "Two"), "[input]\n" + free)
    one, two = steps_of(work / "stick-leave"), steps_of(work / "stick-leave", 1)
    check(status == 0 and set(two) == {(1, 1)} and set(one) == {(2, 2), (None, 0)} and one[0] == one[-1] == (2, 2),
          f"stick-leave: {status}, {one}, {two}: {err}")
    # A button of port 2 is held since the menu when controller 1 leaves: also the read in which it leaves does not have it.
    status, err, _, _ = run(args, work / "leave-held", [], "frames=50,turns=0:15,menu=3:open+close",
                            "controller Pad\ndetach 18\ncontroller Two\nbutton 1 0 1000\n", "[input]\n" + free)
    lines = [line.split()[:2] for line in (work / "leave-held" / "children.log.pad").read_text().splitlines()]
    left_at = next((n for n, line in enumerate(lines) if line[0] == "ffffffff"), 0)
    check(status == 0 and left_at > 4 and [line[1] for line in lines[:3]] == ["40000000"] * 3 and
          {line[1] for line in lines[3:]} == {"00000000"}, f"leave-held: {status}, controller 1 leaves at {left_at}, {lines}: {err}")
    if failures:
        return 1
    print("turns_play: all cases passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
