"""look_play.py --launcher PROGRAM --game FAKEGAME --presenter FAKEPRESENTER --repo REPO --work DIR

The look input of the modern controls (launcher/look.h), through the native launcher and the fake game in
RT64 mode. The fake game reads the 32 bytes of each read, and in a movie it reports the mouse movement and the camera
before each state, as port/src/play/play_look.c does. Its window moves the mouse at each read. Checks:
- with both switches off, the game gets no look input and the recording is version 7;
- only play that a person starts, with interpolation and a modern control, allows the row Fast camera response;
- with a switch on, play shows every refresh of the display, except with --frame-rate, and the saved rate stays;
- the right stick, its C buttons, the speeds and the switches reach the game;
- the automatic recording is version 8 and its replay gives the game the same look input;
- a change of a speed in the menu applies at the next read, and the replay repeats it at the same read;
- play goes on when the controller disconnects, and a recovery keeps the look input;
- a session without a controller records with the modern controls, if ordinary play records, and its replay matches;
- a recording with another revision of the look rules does not replay and does not recover, and stays as it is;
- --record, N64 mode and a failed RT64 start have no modern controls, and a version 8 movie does not replay there.
It needs REPO/baserom.us.z64 (else status 77). No window and no sound: the scripted controllers stand in for SDL."""
import argparse, json, shutil, struct, sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "oracle"))
import native_movie
import rumble_play

RULES = 21  # the revision of the look rules (PORT_LOOK_REVISION). Each change of the rules changes it here too.
BOTH = "[input]\nfree_camera = true\nmodern_aiming = true\n"
AIM = "[input]\nmodern_aiming = true\n"
MODERN = {"invert_camera_y", "camera_stick_speed", "free_camera", "modern_aiming", "look_stick_speed", "look_stick_invert_y", "look_mouse_speed",
          "look_mouse_invert_y", "fast_camera_response", "aiming_dot"}
# The right stick to the right as far as it goes, from read 0. In the fake game, the game's own camera turns (turns=), so with
# the free camera on, the stick presses C left (turns_play.py).
RIGHT = "controller Look Pad\naxis 2 32767 0 100000\n"


def run(args, root, command, game, script="", settings="", clean=True):
    for name in ("children.log.look", "children.log.pad"):
        (root / name).unlink(missing_ok=True)
    status, err, _, _ = rumble_play.run(args, root, command, game, script, settings, clean)
    children = (root / "children.log").read_text()
    look = root / "children.log.look"
    records = [struct.unpack("<" + "bbBx" * 4 + "2h5hH", bytes.fromhex(line)) for line in
               look.read_text().splitlines()] if look.exists() else []
    env = [word.split("=", 1)[1] for word in children.split() if word.startswith("PORT_LIVE_LOOK=")]
    pads = (root / "children.log.pad").read_text().splitlines()
    return status, err, env, records, pads


def movie_of(root):
    found = sorted((root / "sessions").glob("*/native-movie.json"))
    if len(found) != 1:
        sys.exit(f"look_play: {len(found)} automatic recordings in {root}")
    return found[0].parent, json.loads(found[0].read_text())


def rate_of(root):
    """The rate of the game's last start, and whether the window keeps it (CONKER_EVERY_REFRESH)."""
    words = (root / "children.log").read_text().splitlines()[-1].split()
    rates = [word.strip("[]").split("=")[1] for word in words if word.startswith("[--frame-rate=")]
    return rates[0] if rates else None, "CONKER_EVERY_REFRESH=1" in words


def main():
    p = argparse.ArgumentParser()
    for name in ("launcher", "game", "presenter", "repo", "work"):
        p.add_argument("--" + name, type=Path, required=True)
    args = p.parse_args()
    work = rumble_play.prepare(args, "look_play")
    if not work:
        return 77
    failures = []

    def check(ok, text):
        if not ok:
            failures.append(text)
            print("FAIL:", text)

    live = ["--frames", "8", "--fast"]
    rest = (0, 0, 0) * 3
    even = (100, 100, 100, 100, 100)
    # Off: the words are the same with and without the switches, and only the switches add the look input.
    status, err, env, records, plain = run(args, work / "off", live, "menu=4:set audio.volume=40", RIGHT)
    check(status == 0 and env == [] and records == [], f"off: {status} {env} {records[:1]}: {err}")
    status, err, env, records, pads = run(args, work / "on", live, "", RIGHT, BOTH)
    check(status == 0 and env == [f"{RULES}:3"] and pads == [pad.replace("0001", "0002", 1) for pad in plain], f"on: {status} {env} {pads[:2]} {plain[:2]}: {err}")
    check(len(records) == 8 and set(records) == {(80, 0, 2, *rest, 0, 0, *even, 1)}, f"on: {records[:2]}")
    # The menu window gets their rows with the switches on and off. A new row of this section must get its case
    # below, so these sets are whole.
    rows = [{line.split("set input.")[1].split("=")[0] for line in (work / name / "children.log.menu").read_text().splitlines()
             if "set input." in line} for name in ("on", "off")]
    always = {"invert_camera_x", "rumble"}
    check(rows == [MODERN | always] * 2, f"the rows for the menu window: {rows}")
    # A change in the menu saves the file, and it turns neither switch on.
    saved = (work / "off/config/sloprano64/settings.ini").read_text()
    check("volume = 40\n" in saved and "= true" not in saved, f"the saved file with the switches off: {saved}")
    status, err, env, records, _ = run(args, work / "aim", live, "", RIGHT, "[input]\nmodern_aiming = true\n")
    check(status == 0 and env == [f"{RULES}:2"], f"aiming alone: {status} {env}: {err}")

    # The aiming dot is only a picture. It comes only with the modern aiming, and never in N64 mode.
    def dot_of(root):
        return [word for word in (root / "children.log").read_text().split() if word.startswith("PORT_LIVE_DOT=")]

    dot = "[input]\naiming_dot = true\nmodern_aiming = true\n"
    for name, command, settings, want in (
            ("dot", live, dot, ["PORT_LIVE_DOT=1"]), ("dot-off", live, BOTH, []),
            ("dot-alone", live, "[input]\naiming_dot = true\n", []),
            ("dot-camera", live, "[input]\naiming_dot = true\nfree_camera = true\n", []),
            ("dot-n64", [*live, "--renderer", "software"], dot, []), ("dot-gate", ["--stop-after-pads", "4"], dot, []),
            ("dot-record", ["--record", "rec", "--fast", "--stop-after-pads", "4"], dot, [])):
        status, err, env, records, pads = run(args, work / name, command, "" if command[0] == live[0] else "frames=1000",
                                              RIGHT, settings)
        check(status == 0 and dot_of(work / name) == want, f"{name}: {status} {dot_of(work / name)} {env}: {err}")

    # Fast camera response. The row is on by default, so this variable alone allows it, also with the row off, because
    # the player can turn it on during play. Only a start by a person, with interpolation and a modern control, has it.
    def fast_of(root):
        return [word for word in (root / "children.log").read_text().split() if word.startswith("CONKER_FAST_CAMERA")]

    off = "[input]\nfast_camera_response = false\n"
    allowed = ["CONKER_FAST_CAMERA=1"]
    play = "frames=20"
    for name, command, game, settings, want in (
            ("fast", [], play, BOTH, allowed), ("fast-camera", [], play, "[input]\nfree_camera = true\n", allowed),
            ("fast-aim", [], play, "[input]\nmodern_aiming = true\n", allowed),
            ("fast-row-off", [], play, off + "free_camera = true\n", allowed),
            ("fast-rate", ["--frame-rate", "90"], play, BOTH, allowed), ("fast-no-record", ["--no-record"], play, BOTH, allowed),
            ("fast-none", [], play, "[input]\nfast_camera_response = true\n", []), ("fast-none-off", [], play, off, []),
            ("fast-still", [], play, "[video]\nframe_interpolation = false\n" + BOTH, []),
            ("fast-frames", ["--frames", "8"], "", BOTH, []), ("fast-fast", ["--fast"], play, BOTH, []),
            ("fast-gate", ["--stop-after-pads", "4"], "frames=1000", BOTH, []),
            ("fast-record", ["--record", "rec", "--fast", "--stop-after-pads", "4"], "frames=1000", BOTH, []),
            ("fast-record-long", ["--record", "rec"], play, BOTH, []),
            ("fast-n64", ["--renderer", "software"], play, BOTH, []), ("fast-original", ["--original"], play, BOTH, [])):
        status, err, _, _, _ = run(args, work / name, command, game, RIGHT, settings)
        check(status == 0 and fast_of(work / name) == want, f"{name}: {status} {fast_of(work / name)}: {err}")
    # The window gets the saved row. Its own default is on, so without this line an "off" of the last session would be lost.
    told = [[line for line in (work / name / "children.log.menu").read_text().splitlines() if "fast_camera_response" in line]
            for name in ("fast-row-off", "fast")]
    check(told == [["set input.fast_camera_response=false"], ["set input.fast_camera_response=true"]], f"the saved row: {told}")
    # Without a modern control, the row changes nothing for the game or its window, whatever it has.
    starts = [(work / name / "children.log").read_text().replace(name + "/", "ROOT/") for name in ("fast-none", "fast-none-off")]
    check(starts[0] == starts[1], f"the row without a modern control: {starts}")
    # A replay of play that had it has none, and a variable from outside does not count.
    folder, _ = movie_of(work / "fast")
    shutil.copytree(folder, work / "fast-copy")
    status, err, _, _, _ = run(args, work / "fast-replay", ["--replay", str(work / "fast-copy"), "--fast"], "frames=1000", "", BOTH)
    check(status == 0 and "Replay matched" in err and fast_of(work / "fast-replay") == [], f"fast-replay: {status}: {err}")
    status, err, _, _ = rumble_play.run(args, work / "fast-outside", [], play, RIGHT, extra={"CONKER_FAST_CAMERA": "1"})
    check(status == 0 and fast_of(work / "fast-outside") == [], f"fast-outside: {status} {fast_of(work / 'fast-outside')}: {err}")
    # The window takes the row itself, and the launcher saves it.
    status, err, _, _, _ = run(args, work / "fast-menu", [], play + ",menu=4:set input.fast_camera_response=false", RIGHT, BOTH)
    saved = (work / "fast-menu/config/sloprano64/settings.ini").read_text()
    check(status == 0 and "fast_camera_response = false\n" in saved, f"fast-menu: {status} {saved}: {err}")

    # The rate of the pictures: each start as the file and the options say, but the display's rate with a modern
    # control. A replay and N64 mode take no part. A change in the menu saves the file, and the player's rate stays in it.
    rate = "[video]\nframe_rate = 48\n"
    for name, command, settings, want in (
            ("rate-off", live, rate, ("48", False)), ("rate-on", live, rate + BOTH, ("display", True)),
            ("rate-aim", live, rate + "[input]\nmodern_aiming = true\n", ("display", True)),
            ("rate-option", [*live, "--frame-rate", "90"], rate + BOTH, ("90", False)),
            ("rate-still", live, rate + "frame_interpolation = false\n" + BOTH, (None, False))):
        status, err, _, _, _ = run(args, work / name, command, "menu=4:set audio.volume=40", RIGHT, settings)
        check(status == 0 and rate_of(work / name) == want, f"{name}: {status} {rate_of(work / name)}: {err}")
        saved = (work / name / "config/sloprano64/settings.ini").read_text()
        check("frame_rate = 48\n" in saved and "frame_rate_match_display = true" not in saved, f"{name}: the saved rate: {saved}")

    # With the camera inversion, the stick presses C right, and it turns the free camera the other way by its speed. The dead
    # zone is a circle, and the other half of the stick's way gives half of the strength.
    half = (32767 + 4096) // 2
    status, err, env, records, pads = run(
        args, work / "speeds", live, "", f"controller Pad\naxis 2 {half} 0 100000\ncontroller Two\naxis 3 -32768 0 100000\n",
        BOTH + "invert_camera_x = true\ncamera_stick_speed = 180\nlook_stick_speed = 150\nlook_stick_invert_y = true\nlook_mouse_speed = 40\n"
        "look_mouse_invert_y = true\n")
    check(status == 0 and len(records) == 8 and
          set(records) == {(40, 0, 1, 0, 80, 8, *(0,) * 6, 0, 0, -180, -150, 40, -40, 180, 1)}, f"speeds: {records[:2]}: {err}")
    check(pads[:1] == ["00010000 00080000 ffffffff ffffffff"], f"speeds: words {pads[:1]}")

    # Off, recorded: version 7 without any trace of the look input.
    status, err, env, _, _ = run(args, work / "rec-off", [], "frames=10", RIGHT)
    _, movie = movie_of(work / "rec-off")
    check(status == 0 and env == [] and movie["version"] == 7 and "look" not in movie and
          all(len(s) == 4 for s in movie["samples"]) and all("view" not in s for s in movie["states"]),
          f"recording, off: {status} {env} version {movie['version']}: {err}")

    # On, recorded, with a change of the mouse speed in the menu at read 4.
    status, err, env, records, pads = run(args, work / "rec", [], "frames=10,menu=4:set input.look_mouse_speed=250",
                                          RIGHT, BOTH)
    folder, movie = movie_of(work / "rec")
    check(status == 0 and movie["version"] == 8 and
          movie["look"] == {"revision": RULES, "features": 3, "percent": list(even)}, f"recording: {status} {movie['look']}: {err}")
    entries = [sample[4] for sample in movie["samples"]]
    want = [[80, 0, 2, *rest, 10 * n, -n] for n in range(len(entries))]
    changed = [n for n, entry in enumerate(entries) if len(entry) == 19]
    check(len(changed) == 1 and entries[changed[0]][14:] == [100, 100, 250, 250, 100], f"recording: speeds {entries}")
    check([entry[:14] for entry in entries] == want, f"recording: look input {entries}")
    check(all(state["view"][0] == n * .5 for n, state in enumerate(movie["states"])), "recording: the camera")
    check(all(record[12:14] == (0, 0) and record[19] == 1 for record in records), f"recording: records {records[:2]}")
    saved = (work / "rec" / "config" / "sloprano64" / "settings.ini").read_text()
    check("look_mouse_speed = 250" in saved, f"recording: the saved speed: {saved}")

    # The replay: the recorded movement in the records, the speeds at their read, and nothing of the player.
    shutil.copytree(folder, work / "copy")
    status, err, env, replayed, words = run(args, work / "replay", ["--replay", str(work / "copy"), "--fast"], "frames=1000",
                                            "controller Other\naxis 3 -32768 0 100000\n")
    check(status == 0 and "Replay matched" in err and env == [f"{RULES}:3"], f"replay: {status} {env}: {err}")
    check(rate_of(work / "rec") == ("display", True) and rate_of(work / "replay") == ("60", False),
          f"replay: the rates {rate_of(work / 'rec')} {rate_of(work / 'replay')}")
    count = len(entries)
    check([tuple(r[:14]) for r in replayed[:count]] == [tuple(e) for e in want] and all(r[19] == 0 for r in replayed) and
          [r[14:19] for r in replayed[:count]] == [r[14:19] for r in records[:count]] and words[:count] == pads[:count],
          f"replay: records {replayed[:3]}")
    # The game says which movement it took. A wrong one ends the replay, also when the camera is as recorded.
    for name, at, text in (("mouse", 3, "native mouse movement differs before pad 4: "),
                           ("mouse-end", count, "native replay differs at the endpoint's mouse movement")):
        status, err, _, _, _ = run_refused(args, work / f"replay-{name}", ["--replay", str(work / "copy"), "--fast"],
                                           f"frames=1000,mousedrift={at}")
        check(status != 0 and text in err, f"replay with a wrong mouse at {at}: {status}: {err}")
    # N64 mode has no camera of the modern controls, so it does not replay this movie.
    status, err, _, _, _ = run_refused(args, work / "replay-n64", ["--replay", str(work / "copy"), "--renderer", "software"])
    check(status != 0 and "modern controls" in err, f"replay in N64 mode: {status}: {err}")
    status, err, _, _, _ = run_refused(args, work / "replay-failed", ["--replay", str(work / "copy"), "--fast"], "ready=E")
    check(status != 0 and "modern controls" in err, f"replay with no RT64: {status}: {err}")

    # Another revision of the rules would turn the same input into another movement, so the launcher refuses it.
    for revision in (1, RULES - 1, RULES + 1):
        old = work / f"revision-{revision}"
        shutil.copytree(folder, old)
        other = json.loads((old / "native-movie.json").read_bytes())
        del other["movie_sha256"]
        other["look"]["revision"] = revision
        other["movie_sha256"] = native_movie.sha256(native_movie.canonical_json(other))
        (old / "native-movie.json").write_bytes(native_movie.canonical_json(other))
        root = work / f"replay-revision-{revision}"
        status, err, _, _, _ = run_refused(args, root, ["--replay", str(old), "--fast"], "frames=1000")
        check(status != 0 and not (root / "children.log").exists() and f"this recording has revision {revision} of the modern controls" in err,
              f"replay of revision {revision}: {status}: {err}")

    # The controller disconnects: the recording ends at its last read, and play goes on with a look input at each read.
    status, err, env, records, pads = run(args, work / "detach", [], "frames=20", RIGHT + "detach 9\n", BOTH)
    journals = sorted((work / "detach" / "sessions").glob("*/native-partial.jsonl"))
    rows = [json.loads(line) for line in journals[0].read_text().splitlines()][1:] if journals else []
    check(status == 0 and "The recording ends at " in err and len(records) == len(pads) > len(rows) > 1 and
          records[-1][:3] == (0, 0, 0), f"disconnect: {status} {len(records)} reads, {len(rows)} rows: {err}")
    check([row["previous_pad"][4] for row in rows[1:]] == [[80, 0, 2, *rest, 10 * n, -n] for n in range(len(rows) - 1)],
          f"disconnect: the journal's look input {rows[1:3]}")

    # The window's title says "Recording" until then, and in a whole recording to the end.
    ended = [int(path.read_text()) if path.exists() else None for path in
             (work / name / "children.log.title" for name in ("rec", "detach"))]
    check(ended[0] is None and ended[1] is not None and abs(ended[1] - len(rows)) <= 2, f"the title: {ended}, {len(rows)} rows")
    # It comes back, without a recording and after one: its stick looks again.
    for name, command, game, script in (("return", ["--frames", "20", "--fast"], "", "detach 9\nattach 15\n"),
                                        ("return-rec", [], "frames=40", "detach 18\nattach 30\n")):
        status, err, _, records, pads = run(args, work / name, command, game, RIGHT + script, BOTH)
        sticks = "".join("1" if record[:3] == (80, 0, 2) else "0" if record[:3] == (0, 0, 0) else "?" for record in records)
        check(status == 0 and sticks.strip("1").strip("0") == "" and "0" in sticks and sticks[0] == sticks[-1] == "1" and
              all((stick == "1") == (pad[:8] != "ffffffff") for stick, pad in zip(sticks, pads)),
              f"{name}: {status} sticks {sticks}: {err}")

    # No controller at the start: the keyboard and the mouse play, so with a modern control on the session
    # records. Port 1 does not answer until a controller joins, and the recording goes on when it leaves again.
    joins = RIGHT + "detach 0\nattach 12\ndetach 24\n"
    status, err, env, records, pads = run(args, work / "alone", [], "frames=40", joins, BOTH)
    folder, movie = movie_of(work / "alone")
    ports = [sample[0] is not None for sample in movie["samples"]]
    turns = "".join("1" if port else "0" for port in ports)
    check(status == 0 and movie["version"] == 8 and movie["boot_ports"] == 1 and "Recording this session to " in err and
          "goes on without a recording" not in err and turns.count("01") == turns.count("10") == 1 and turns[0] == "0" and
          len(turns) == len(pads) and all(port == (pad[:8] != "ffffffff") for port, pad in zip(ports, pads)),
          f"no controller: {status} version {movie['version']} ports {turns}: {err}")
    check([(sample[4] or [0] * 14)[:14] for sample in movie["samples"]] ==
          [[*((80, 0, 2) if port else (0, 0, 0)), *rest, 10 * n, -n] for n, port in enumerate(ports)],
          f"no controller: look input {movie['samples'][:2]}")
    shutil.copytree(folder, work / "alone-copy")
    status, err, _, _, words = run(args, work / "alone-replay", ["--replay", str(work / "alone-copy"), "--fast"], "frames=1000")
    check(status == 0 and "Replay matched" in err and words[:len(pads)] == pads, f"no controller, replay: {status}: {err}")
    # With another controller in port 2, the message of the one that left names its port.
    status, err, _, _, _ = run(args, work / "alone-two", [], "frames=60", RIGHT + "detach 0\nattach 12\ndetach 48\n"
                               "controller Look Two\ndetach 0\nattach 24\n", BOTH)
    check(status == 0 and "Controller 2 attached: " in err and "no controller in port 1 until" in err,
          f"no controller, then two: {status}: {err}")
    # The keyboard alone: W joins at read 4 and is up at read 8, and the recording has it.
    status, err, _, _, pads = run(args, work / "keys", [], "frames=20,menu=4:key 26 1;8:key 26 0", "", BOTH)
    _, movie = movie_of(work / "keys")
    check(status == 0 and [sample[0] for sample in movie["samples"]] == [None] * 4 + [[0, 0, 80]] * 4 + [[0, 0, 0]] * 12 and
          len(pads) == 20, f"the keyboard alone: {status} {movie['samples']}: {err}")
    # The controller opens the menu, leaves and comes back while the menu is open, and closes it with A. The recording
    # goes on, and the open menu has no reads.
    status, err, _, _, pads = run(args, work / "alone-menu", [], "frames=60,menu-stay=1", "controller Look Pad\ndetach 0\n"
                                  "attach 6\nbutton 4 12 4\ndetach 40\nattach 60\nbutton 0 80 6\n", BOTH)
    folder, movie = movie_of(work / "alone-menu")
    log = (work / "alone-menu" / "children.log.menu").read_text().splitlines()
    ports = "".join("0" if sample[0] is None else "1" for sample in movie["samples"])
    check(status == 0 and log.count("back") == 1 and "held" in log and "timeout" not in log and err.count("Controller 1 attached") == 2 and len(ports) == len(pads) == 60 and
          ports.strip("0").strip("1") == "" and "goes on without a recording" not in err,
          f"the open menu without a controller: {status} ports {ports}: {err}")
    # Without a modern control, in N64 mode, or if the player turned the recordings off, there is still no recording.
    for name, command, game, settings in (
            ("alone-off", [], "frames=20", ""),
            ("alone-n64", ["--renderer", "software"], "frames=20", BOTH), ("alone-failed", [], "frames=20,ready=E", BOTH),
            ("alone-no-sessions", [], "frames=20", BOTH + "[menu]\nrecord_sessions = false\n")):
        status, err, env, _, pads = run(args, work / name, command, game, joins, settings)
        found = [path for path in (work / name).glob("sessions/*") if path.is_dir()]
        check(status == 0 and len(pads) > 1 and not found and
              "Recording this session" not in err and
              ("Without a controller, this session has no recording." in err) == (name == "alone-failed") and
              env == ([f"{RULES}:3"] if name in ("alone-no-sessions", "alone-failed") else []),
              f"{name}: {status} {env} {len(pads)} reads, {found}: {err}")

    # The camera inversion in the menu turns the stick's speed at once, and C with it. The mouse has none.
    status, err, _, records, pads = run(args, work / "invert", live, "menu=4:set input.invert_camera_x=true", RIGHT, BOTH)
    sides = [(record[2], *record[14:19]) for record in records]
    before, after = (2, *even), (1, -100, 100, 100, 100, 100)
    count = sides.count(before)
    check(status == 0 and 0 < count < len(sides) and sides == [before] * count + [after] * (len(sides) - count) and
          all(pad[:8] == f"000{record[2]}0000" for record, pad in zip(records, pads)),
          f"the inversion in the menu: {status} {sides} {pads}: {err}")
    # Up/down and the speed each have one row for the free camera and one for an aim, and each row changes only its own
    # speeds. Each modern row but the three switches of the next start changes at once.
    live_rows = (("invert-camera", "invert_camera_y=true", (100, 100, 100, 100, -100)),
                 ("invert-aim", "look_stick_invert_y=true", (100, -100, 100, 100, 100)),
                 ("speed-camera", "camera_stick_speed=70", (70, 100, 100, 100, 70)),
                 ("speed-aim", "look_stick_speed=70", (100, 70, 100, 100, 100)),
                 ("speed-mouse", "look_mouse_speed=70", (100, 100, 70, 70, 100)),
                 ("invert-mouse", "look_mouse_invert_y=true", (100, 100, 100, -100, 100)))
    tested = {change.split("=")[0] for _, change, _ in live_rows}
    check(tested == MODERN - {"free_camera", "modern_aiming", "fast_camera_response", "aiming_dot"}, f"the rows that change at once: {tested}")
    for name, change, after in live_rows:
        status, err, _, records, _ = run(args, work / name, live, f"menu=4:set input.{change}", RIGHT, BOTH)
        speeds = [record[14:19] for record in records]
        count = speeds.count(even)
        check(status == 0 and 0 < count < len(speeds) and speeds == [even] * count + [after] * (len(speeds) - count) and
              change.replace("=", " = ") + "\n" in (work / name / "config/sloprano64/settings.ini").read_text(),
              f"{name} in the menu: {status} {speeds}: {err}")

    # Without the free camera, the inversion acts only while the camera turns, and the look input follows the
    # word at each change.
    status, err, _, records, pads = run(args, work / "turns", live, "turns=3:0;6:15", RIGHT, AIM + "invert_camera_x = true\n")
    sides = [record[2] for record in records]
    check(status == 0 and sides == [2, 2, 2, 1, 1, 1, 2, 2] and
          all(pad[:8] == f"000{side}0000" for side, pad in zip(sides, pads)),
          f"the inversion where the camera turns: {status} {sides} {pads}: {err}")
    # The stick only turns the camera, so it follows the row in each read, also where C keeps its real side.
    speeds = [record[14:18] for record in records]
    check(speeds == [(-100, 100, 100, 100)] * 8, f"the inversion of the stick where C walks: {speeds}")

    # The same in a recording (the first reads), at the read where controller 1 leaves, and in the play after it. Port 2 looks
    # to the right in all of them. Where no camera turns, the look input keeps the side of the stick.
    for name, game, script, seen in (("turns-rec", "frames=10,turns=3:0;6:15", "", {1, 2}),
                                     ("turns-free", "frames=50,turns=24:0;40:15", "detach 18\nattach 30\n", {0, 1, 2}),
                                     ("turns-leave", "frames=20,turns=0:0", "detach 9\n", {0, 1})):
        status, err, _, records, pads = run(args, work / name, [], game, RIGHT + script + RIGHT.replace("Look Pad", "Look Two"),
                                            AIM + "invert_camera_x = true\n")
        sides = [[record[3 * port + 2] for record in records] for port in (0, 1)]
        words = [[None if pad.split()[port] == "ffffffff" else int(pad.split()[port][:4], 16) for pad in pads] for port in (0, 1)]
        check(status == 0 and len(records) == len(pads) and set(sides[0]) == seen and sides[1] == words[1] and
              all(side == (word or 0) for side, word in zip(sides[0], words[0])), f"{name}: {status} {sides} {words}: {err}")

    # The game dies: the journal has the look input, and the recovery's replay and movie keep it.
    status, err, _, _, _ = run(args, work / "die", [], "frames=30,die=12,exit=3", RIGHT, BOTH)
    partial = sorted((work / "die" / "sessions").glob("*/native-partial.jsonl"))
    check(status != 0 and len(partial) == 1, f"a dead game: {status} {partial}: {err}")
    if partial:
        shutil.copytree(partial[0].parent, work / "partial")
        status, err, env, _, _ = run(args, work / "recover", ["--recover", str(work / "partial"), "--out", str(work / "whole"), "--fast"],
                                     "frames=1000")
        whole = json.loads((work / "whole" / "native-movie.json").read_text()) if status == 0 else {}
        check(status == 0 and env == [f"{RULES}:3"] and whole["version"] == 8 and whole["look"]["features"] == 3 and
              [s[4][:14] for s in whole["samples"]] == [[80, 0, 2, *rest, 10 * n, -n] for n in range(len(whole["samples"]))],
              f"recovery: {status} {env} {whole.get('version')}: {err}")
        journal = work / "partial" / "native-partial.jsonl"
        head, rest_of_it = journal.read_bytes().split(b"\n", 1)
        identity = json.loads(head)["identity"]
        identity["look"]["revision"] = 1
        old = native_movie.canonical_json(dict(identity=identity, sha256=native_movie.sha256(native_movie.canonical_json(identity))))
        old = old.rstrip(b"\n") + b"\n" + rest_of_it
        journal.write_bytes(old)
        status, err, _, _, _ = run_refused(args, work / "recover-old", ["--recover", str(work / "partial"), "--out",
                                             str(work / "whole-old"), "--fast"], "frames=1000")
        check(status != 0 and not (work / "recover-old" / "children.log").exists() and "this recording has revision 1 of the modern controls" in err and
              journal.read_bytes() == old and not (work / "whole-old").exists(), f"recovery of revision 1: {status}: {err}")

    # No modern controls in an explicit --record, in N64 mode, and after a failed RT64 start.
    status, err, env, _, _ = run(args, work / "explicit", ["--record", "rec", "--fast", "--stop-after-pads", "6"], "", RIGHT, BOTH)
    movie = json.loads((work / "explicit" / "rec" / "native-movie.json").read_text())
    check(status == 0 and env == [] and movie["version"] == 7, f"--record: {status} {env} {movie['version']}: {err}")
    for name, command, game in (("n64", ["--renderer", "software"], "frames=10"), ("failed", [], "frames=10,ready=E")):
        status, err, _, records, _ = run(args, work / name, command, game, RIGHT, BOTH)
        _, movie = movie_of(work / name)
        check(status == 0 and records == [] and movie["version"] == 7 and "look" not in movie and
              "Recording this session" in err and "Without a controller" not in err,
              f"{name}: {status} version {movie['version']}, {len(records)} records: {err}")
    if failures:
        return 1
    print("look_play: all cases passed")
    return 0


def run_refused(args, root, command, game=""):
    """A run that can end before a game starts."""
    status, err, _, _ = rumble_play.run(args, root, command, game)
    return status, err, [], [], []


if __name__ == "__main__":
    sys.exit(main())
