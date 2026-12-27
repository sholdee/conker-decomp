"""ports_play.py --launcher PROGRAM --game FAKEGAME --presenter FAKEPRESENTER --repo REPO --work DIR

Controllers in XInput slots (Windows), through the native launcher and the fake game. SDL numbers those of the start
from slot 3 down to slot 0, so the script names the controller of slot 1 first. Checks:
- port 1 has the controller of slot 0, and port 2 that of slot 1, in the words that the game gets;
- the automatic recording stores the pads by port, so its replay gives the game the same words, with the controllers
  in the other order and with no controller at all.
It needs REPO/baserom.us.z64 (else status 77). No window and no sound: the scripted controllers stand in for SDL."""
import argparse, json, shutil, sys
from pathlib import Path

from rumble_play import prepare, run

A, B = 0x8000, 0x4000


def words(root):
    """The words of ports 1 and 2 at each read of the fake game."""
    lines = (root / "children.log.pad").read_text().splitlines()
    return [tuple(int(word, 16) for word in line.split()[:2]) for line in lines]


def main():
    p = argparse.ArgumentParser()
    for name in ("launcher", "game", "presenter", "repo", "work"):
        p.add_argument("--" + name, type=Path, required=True)
    args = p.parse_args()
    work = prepare(args, "ports_play")
    if not work:
        return 77
    failures = []

    def check(ok, text):
        if not ok:
            failures.append(text)
            print("FAIL:", text)

    # The controller of slot 0 holds A, and that of slot 1 holds B.
    one = "controller Slot One\nxinput-slot 1\nbutton 1 0 1000\n"
    zero = "controller Slot Zero\nxinput-slot 0\nbutton 0 0 1000\n"
    status, err, _, _ = run(args, work / "record", [], "frames=10", one + zero)
    check(status == 0 and "Controller 1: Slot Zero" in err and "Controller 2 attached: Slot One" in err,
          f"record: status {status}: {err}")
    played = words(work / "record")
    check(played and set(played) == {(A << 16, B << 16)}, f"record: the game's words {played[:3]}")
    sessions = sorted((work / "record" / "sessions").glob("*/native-movie.json"))
    if len(sessions) != 1:
        sys.exit(f"ports_play: {len(sessions)} automatic recordings: {err}")
    movie = json.loads(sessions[0].read_text())
    check(movie["boot_ports"] == 3 and all(sample == [[A, 0, 0], [B, 0, 0], None, None] for sample in movie["samples"]),
          f"record: boot ports {movie['boot_ports']}, first sample {movie['samples'][:1]}")
    shutil.copytree(sessions[0].parent, work / "rec-copy")
    for name, script in (("same", one + zero), ("other-order", one.replace("slot 1", "slot 0") +
                                                zero.replace("slot 0", "slot 1")), ("none", "")):
        status, err, _, _ = run(args, work / name, ["--replay", str(work / "rec-copy"), "--fast"], "frames=1000", script)
        check(status == 0 and "Replay matched" in err, f"replay {name}: status {status}: {err}")
        got = words(work / name)
        check(got == played[:len(got)] and len(got) == len(movie["samples"]),
              f"replay {name}: {len(got)} reads for {len(movie['samples'])} samples, {got[:3]}")
    if failures:
        return 1
    print("ports_play: all cases passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
