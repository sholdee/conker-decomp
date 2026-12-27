#!/usr/bin/env python3
"""The recording's journal on a slow disk, through Python play and the native launcher.

    journal_queue.py --launcher PROGRAM --game FAKEGAME --presenter FAKEPRESENTER --repo REPO --work DIR
                     [--part K/N | --part short]

The journal (native-partial.jsonl) gets one row for each confirmed pad. Its write calls must not hold the game: the
game waits for its next pad while the launcher writes, and a slow write held one game for up to 236 ms.
The native launcher writes the rows from a queue of JOURNAL_QUEUE_ROWS rows on a thread of its
own (launcher/movie.h). Python play, which is not shipped, still writes each row before the game
goes on (oracle/native_movie.py): it is the reference that the native files must equal. This test
uses the packages and the fake children of compare_play.py, with the script line "journal-delay
MS": each write call of a journal row waits MS milliseconds first, on both sides. The fake game's
"waits" choice logs how long the game waited for each pad. The cases, on both sides:

  slow-short  20 pads, each row 300 ms late. Native: the game never waits 150 ms for a pad after the first (the first
              boundary writes the header and its row before the game goes on). Every file equals the other side's and
              the journal equals the journal of the same recording on a fast disk (fast-short).
  slow-full   80 pads, each row 40 ms late. Native: the script line "journal-hold" makes the disk write only while the
              launcher waits for it, so the queue fills at any speed of the machine. The first boundary that waits
              for room must find exactly JOURNAL_QUEUE_ROWS rows. No row is dropped: the journal and the movie equal
              those of the fast disk (fast-full), on both sides.
  end-*       each way that a recording ends early, on a fast disk and with each row 100 ms late: the game dies, the
              window has an error, the window closes, the controller is unplugged, Ctrl+C (Linux). Rows wait when it
              ends, and the launcher writes them all: each file equals the fast disk's, on both sides.
  term-*      Linux: SIGTERM to the launcher (the terminal closes) after 25 pads, in ordinary play with the player's
              save and in a --record session without it, on a fast and on a slow disk. The journal has every pad but
              the last one that the game got (P - 1 of P), as the synchronous journal had. The player's save has the
              blocks that the game sent, the same on both sides and both disks.
  slow-kill   each row 100 ms late, and the launcher is killed (SIGKILL; TerminateProcess on Windows) after the game
              got 60 pads. The native promise: the journal has a complete header and at least P - 1 -
              JOURNAL_QUEUE_ROWS rows, where P is the number of pads that the game got. Python's synchronous journal
              has at least P - 1. Then --recover replays the journal into a new movie with exactly those rows.

  ports-*     native only (Python play reads one controller and no pak): version 7 through the journal's thread.
              Three controllers, of which ports 1 and 3 can rumble, so boot_ports 7 and paks 5; the motors run; port
              2's controller leaves at read 12 and comes back at 16 (null pads of port 2 in rows 7 and 8 only); the
              game reports device changes. ports-ref is ordinary play to the game's end on a fast disk, and its movie
              replays.
              ports-term-fast and ports-term-slow (Linux, each row 100 ms late) get SIGTERM after 25 pads: each
              journal has ports-ref's header and its rows in the same order, with every pad but the last one that the
              game got. ports-kill (each row 100 ms late) is killed after the game got 60 pads: its rows are
              ports-ref's in the same order, --recover makes a movie of exactly those rows with boot_ports and paks,
              and that movie replays. The movie of ports-ref as version 6 (port 1's pads, no boot_ports, no paks)
              replays too, with one pad word for each read.

--part short runs only fast-short and slow-short, the two cases that measure a time, so ctest runs them alone.
--part K/N runs part K of N of all the others (parts.py). A case always runs with its fast case.

Without the ROM the test ends with 77 (skipped), as compare_play.py.
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import signal
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parent))
import compare_play  # noqa: E402
import parts  # noqa: E402
from compare_play import Case, DETACH, MOVING, NO_SOUND, SIDES, STEADY, WINDOWS  # noqa: E402

# JOURNAL_QUEUE_ROWS of launcher/movie.h.
QUEUE = 32
SHORT = ["--record", "rec", "--fast", "--stop-after-pads", "20"]
FULL = ["--record", "rec", "--fast", "--stop-after-pads", "80"]
KILL_AFTER = 60

CASES = [
    Case("fast-short", SHORT, script=MOVING, game="frames=1000,waits", status=0),
    Case("slow-short", SHORT, script=MOVING + "journal-delay 300\n", game="frames=1000,waits", status=0),
    Case("fast-full", FULL, script=MOVING, game="frames=1000,waits", status=0),
    Case("slow-full", FULL, script=MOVING + "journal-delay 40\njournal-hold\n", game="frames=1000,waits", status=0),
]
RECORD = ["--record", "rec", "--fast"]
# The early ends of a recording: (name, arguments, script, fake game, Linux only).
ENDS = [
    ("end-dies", RECORD, MOVING, "frames=1000,die=25,exit=3", False),
    ("end-error", RECORD, MOVING, "frames=1000,error=25", False),
    ("end-closed", RECORD, MOVING, "frames=25", False),
    ("end-detach", RECORD, DETACH, "frames=1000", False),
    ("end-ctrlc", RECORD, MOVING, "frames=1000,interrupt=25", True),
]
def later_blocks(image, last, first=26, every=4):
    """`image` with the save blocks that the fake game (saveevery=4) sends from step `first` to `last`."""
    data = bytearray(image)
    for i in range(first, last + 1):
        if i % every == every - 1:
            at = i // every % 256 * 8
            data[at:at + 8] = bytes((i + k) & 0xff for k in range(8))
    return bytes(data)


# The pads that the game gets at least in each early end.
END_PADS = {"end-dies": 25, "end-error": 25, "end-closed": 25, "end-detach": 18, "end-ctrlc": 25}
for name, words, script, game, posix in ENDS:
    for disk, delay in (("fast", ""), ("slow", "journal-delay 100\n")):
        CASES.append(Case(f"{name}-{disk}", words, script=script + delay, game=game, posix=posix))
# SIGTERM: ordinary play (the player's save takes SIGTERM too) and a --record session without the save.
TERMS = [
    ("term-save", [], STEADY, "frames=1000,term=25,saveevery=4", NO_SOUND),
    ("term-nosave", RECORD, MOVING, "frames=1000,term=25", None),
]
for name, words, script, game, settings in TERMS:
    for disk, delay in (("fast", ""), ("slow", "journal-delay 100\n")):
        CASES.append(Case(f"{name}-{disk}", words, script=script + delay, game=game, settings=settings, posix=True))


# Version 7 through the journal: three controllers, paks on ports 1 and 3, and a port change.
PORTS_SCRIPT = (MOVING + "rumble\ncontroller Second Pad\nguid 03000000000000000000000000000002\nbutton 0 2 6\n"
                "button 1 10 4\ndetach 12\nattach 16\nbutton 0 20 3\ncontroller Third Pad\n"
                "guid 03000000000000000000000000000003\nbutton 2 4 9\naxis 0 20000 7 11\nrumble\n")
PORTS_GAME = "motor=3:1;8:5;14:4;30:0"
PORTS_KILL_AFTER = 60


def ports_case(name, game, delay="", posix=False):
    return Case(name, [], script=PORTS_SCRIPT + delay, game=game + "," + PORTS_GAME, settings=NO_SOUND, posix=posix)


# The groups of cases with their usual seconds (parts.py): a pair of a fast and a slow disk, ports and slow-kill.
TIMED = "short"
SECONDS = {"full": 8, "end-dies": 7, "end-error": 29, "end-closed": 8, "end-detach": 6, "end-ctrlc": 8,
           "term-save": 13, "term-nosave": 12, "ports": 17, "slow-kill": 14}


def group(name):
    """The group of a case of CASES: its name without fast- or slow-."""
    return name.removeprefix("fast-").removeprefix("slow-").removesuffix("-fast").removesuffix("-slow")


def part(text):
    """argparse type of --part."""
    return text if text == TIMED else parts.part(text)


def wanted_groups(which, others):
    """The groups of --part, or all of them without it. others: the names of the groups that are not in CASES."""
    names = dict.fromkeys([group(case.name) for case in CASES] + list(others))
    if which is None:
        return set(names)
    if which == TIMED:
        return {TIMED}
    return parts.chosen({name: SECONDS.get(name, 10) for name in names if name != TIMED}, which)


def killed(case, command, tools, work, rom, after):
    """run_side of the native side, with a launcher that is killed after the game got `after` pads."""
    root = work / case.name / "native"

    def popen(args, **options):
        options.pop("timeout", None)
        options.pop("preexec_fn", None)
        if args and args[0] == "bwrap":  # the kill must reach the launcher itself
            args = args[args.index("--") + 1:]
        process = subprocess.Popen(args, **options)
        pads = root / "children.log.pad"
        limit = time.monotonic() + 120
        while time.monotonic() < limit and process.poll() is None:
            if pads.exists() and len(pads.read_bytes().splitlines()) >= after:
                break
            time.sleep(.01)
        process.kill()
        stdout, stderr = process.communicate(timeout=60)
        return subprocess.CompletedProcess(args, process.returncode, stdout, stderr)

    real = compare_play.subprocess.run
    compare_play.subprocess.run = popen
    try:
        done = compare_play.run_side(case, "native", command, tools, work, rom, {})
    finally:
        compare_play.subprocess.run = real
    time.sleep(1)  # the fake game ends when its channel closes
    return done


def session_of(root):
    """The dated session folder of ordinary play."""
    found = sorted((root / "sessions").glob("*/native-partial.jsonl"))
    return found[0].parent if found else None


def replay_movie(name, folder, command, tools, work, rom):
    """--replay of a copy of `folder` on the native side. Returns a problem or None."""
    case = Case(name, ["--replay", "rec", "--fast"], game="frames=100000",
                prepare=lambda target: shutil.copytree(folder, target / "rec", copy_function=compare_play.copy))
    done = compare_play.run_side(case, "native", command, tools, work, rom, {})
    if done["status"] != 0 or not any("Replay matched" in line for line in done["stderr"]):
        return f"{name}: status {done['status']}: {done['stderr'][-4:]}"
    return None


def run_ports(command, tools, work, rom):
    """The ports-* cases on the native side. Returns the problems."""
    problems, kept, got_of = [], {}, {}
    cases = [(ports_case("ports-ref", "frames=80"), None),
             (ports_case("ports-term-fast", "frames=1000,term=25", posix=True), None),
             (ports_case("ports-term-slow", "frames=1000,term=25", "journal-delay 100\n", posix=True), None),
             (ports_case("ports-kill", "frames=100000", "journal-delay 100\n"), PORTS_KILL_AFTER)]
    for case, after in cases:
        if case.posix and WINDOWS:
            continue
        if after:
            done = killed(case, command, tools, work, rom, after)
        else:
            done = compare_play.run_side(case, "native", command, tools, work, rom, {})
        root = work / case.name / "native"
        folder = session_of(root)
        if folder is None:
            problems.append(f"{case.name}: no journal, status {done['status']}: {done['stderr'][-4:]}")
            continue
        lines = (folder / "native-partial.jsonl").read_bytes().split(b"\n")[:-1]
        kept[case.name] = (json.loads(lines[0]) if lines else {}), [json.loads(line) for line in lines[1:]], folder
        got = got_of[case.name] = len((root / "children.log.pad").read_bytes().splitlines())
        confirmed = kept[case.name][1][-1]["pad_count"] if kept[case.name][1] else 0
        print(f"     {case.name} native: status {done['status']}, the game got {got} pads, the journal holds "
              f"{confirmed}")
        least = got - 1 - (QUEUE if after else 0)
        # How each run ends: the game's end, SIGTERM, or the
        # kill after the game got its pads.
        if after and got < after:
            problems.append(f"{case.name}: the game got {got} pads before the kill, not {after}")
        if not WINDOWS:
            status = done["status"]
            want = (-signal.SIGKILL,) if after else (-signal.SIGTERM, 128 + signal.SIGTERM) if "term" in case.name \
                else (0,)
            if status not in want:
                problems.append(f"{case.name}: status {status}, not {want[0]}")
        if case.name != "ports-ref" and (got < 25 or not least <= confirmed <= got):
            problems.append(f"{case.name}: the journal holds {confirmed} of the {got} pads that the game got, the "
                            f"promise is {least} to {got}")
    if "ports-ref" not in kept:
        return problems
    header, rows_ref, folder_ref = kept["ports-ref"]
    identity = header.get("identity", {})
    if (identity.get("version"), identity.get("boot_ports"), identity.get("paks")) != (7, 7, 5):
        problems.append(f"ports-ref: identity version {identity.get('version')}, boot_ports "
                        f"{identity.get('boot_ports')}, paks {identity.get('paks')}, want 7, 7 and 5")
    pads = [row["previous_pad"] for row in rows_ref[1:]]
    if not pads or any(type(pad) is not list or len(pad) != 4 or pad[3] is not None for pad in pads):
        problems.append(f"ports-ref: the rows do not have four pads with port 4 null: {pads[:3]}")
    elif not all(pad[2] for pad in pads):
        problems.append("ports-ref: port 3 does not always answer")
    # Port 2's gap: the reads 12 to 15 of the script are the confirmed pads of rows 7 and 8, and
    # only those.
    gap = [row["pad_count"] for row in rows_ref[1:] if type(row["previous_pad"]) is list
           and len(row["previous_pad"]) == 4 and row["previous_pad"][1] is None]
    if gap != [7, 8]:
        problems.append(f"ports-ref: port 2 is null in rows {gap[:10]}, not in rows 7 and 8")
    if not any("device" in row for row in rows_ref):
        problems.append("ports-ref: no row has device changes")
    for name in ("ports-term-fast", "ports-term-slow", "ports-kill"):
        if name not in kept:
            continue
        mine_header, mine = kept[name][:2]
        if mine_header != header:
            problems.append(f"{name}: the header differs from ports-ref's")
        if not mine or mine != rows_ref[:len(mine)]:
            first = next((i for i, (x, y) in enumerate(zip(mine, rows_ref)) if x != y), len(mine))
            problems.append(f"{name}: the rows differ from ports-ref's from row {first} ({len(mine)} rows)")
    # The movie of ports-ref replays (version 7: four words and the paks).
    movie_ref = folder_ref / "native-movie.json"
    if not movie_ref.is_file():
        problems.append("ports-ref: no movie")
        return problems
    problem = replay_movie("ports-replay7", folder_ref, command, tools, work, rom)
    if problem:
        problems.append(problem)
    # As version 6: port 1's pads, no boot_ports and no paks (oracle/live_movie.py canonical_json and sha256).
    old = json.loads(movie_ref.read_bytes())
    del old["movie_sha256"], old["boot_ports"], old["paks"]
    old["version"] = 6
    old["samples"] = [sample[0] for sample in old["samples"]]
    canonical = lambda value: json.dumps(value, sort_keys=True, separators=(",", ":"), allow_nan=False).encode() + b"\n"
    old["movie_sha256"] = __import__("hashlib").sha256(canonical(old)).hexdigest()
    folder6 = work / "ports-v6-source"
    shutil.rmtree(folder6, ignore_errors=True)
    shutil.copytree(folder_ref, folder6, copy_function=compare_play.copy)
    (folder6 / "native-movie.json").write_bytes(canonical(old))
    problem = replay_movie("ports-replay6", folder6, command, tools, work, rom)
    if problem:
        problems.append(problem)
    else:
        words = [line.split() for line in (work / "ports-replay6" / "native" / "children.log.pad").read_text().splitlines()]
        if not words or any(len(w) != 1 for w in words):
            problems.append("ports-replay6: the game did not get one word for each read")
    # --recover of the killed session: a movie of exactly the journal's rows, with its boot_ports and paks.
    if "ports-kill" in kept:
        kill_header, kill_rows, kill_folder = kept["ports-kill"]
        recover = Case("ports-kill-recover", ["--recover", "rec", "--out", "out", "--fast"], game="frames=100000",
                       prepare=lambda target: shutil.copytree(kill_folder, target / "rec",
                                                              copy_function=compare_play.copy))
        done = compare_play.run_side(recover, "native", command, tools, work, rom, {})
        out = work / "ports-kill-recover" / "native" / "out"
        if done["status"] != 0 or not (out / "native-movie.json").is_file():
            problems.append(f"ports-kill: --recover ended with status {done['status']}: {done['stderr'][-4:]}")
        else:
            movie = json.loads((out / "native-movie.json").read_bytes())
            # The last row is the endpoint: its pad is in the movie, its state is the endpoint's.
            want = [row["previous_pad"] for row in kill_rows[1:]]
            if (movie["version"], movie["boot_ports"], movie["paks"]) != (7, 7, 5) or movie["samples"] != want:
                problems.append(f"ports-kill: the recovered movie is not the journal's {len(want)} pads with "
                                f"boot_ports 7 and paks 5: {len(movie['samples'])} samples")
            problem = replay_movie("ports-kill-replay", out, command, tools, work, rom)
            if problem:
                problems.append(problem)
    return problems


def waits(root):
    """The fake game's wait for each pad, in milliseconds."""
    path = root / "children.log.wait"
    lines = path.read_text(encoding="utf-8").split() if path.exists() else []
    return [int(us) / 1000 for us in lines[1::2]]


def journal(root):
    """The session's journal: rec/ of --record, or the dated folder of ordinary play."""
    found = sorted(root.glob("rec/native-partial.jsonl")) + sorted(root.glob("sessions/*/native-partial.jsonl"))
    return found[0] if found else None


def rows(root):
    """The journal's complete rows after the header, as play's load_prefix reads them, and whether the header is
    complete."""
    data = journal(root).read_bytes()
    lines = data.split(b"\n")[:-1]  # the last piece has no "\n": it is an incomplete row, or empty
    if not lines:
        return False, []
    return "identity" in json.loads(lines[0]), [json.loads(line) for line in lines[1:]]


def run_kill(side, command, tools, work, rom):
    """slow-kill on one side: kill the launcher after the game got KILL_AFTER pads. Returns the problems."""
    case = Case("slow-kill", ["--record", "rec", "--fast"], script=MOVING + "journal-delay 100\n",
                game="frames=100000,waits")
    root = work / case.name / side
    shutil.rmtree(root, ignore_errors=True)
    # run_side makes the folders, the settings and the environment. Its subprocess.run is replaced by a Popen that
    # this function kills.
    started = {}

    def popen(args, **options):
        options.pop("timeout", None)
        options.pop("preexec_fn", None)
        if args and args[0] == "bwrap":  # the kill must reach the launcher itself
            args = args[args.index("--") + 1:]
        process = subprocess.Popen(args, **options)
        started["process"] = process
        pads = root / "children.log.pad"
        limit = time.monotonic() + 120
        while time.monotonic() < limit and process.poll() is None:
            if pads.exists() and len(pads.read_bytes().splitlines()) >= KILL_AFTER:
                break
            time.sleep(.01)
        process.kill()
        stdout, stderr = process.communicate(timeout=60)
        return subprocess.CompletedProcess(args, process.returncode, stdout, stderr)

    real = compare_play.subprocess.run
    compare_play.subprocess.run = popen
    try:
        compare_play.run_side(case, side, command, tools, work, rom, {})
    finally:
        compare_play.subprocess.run = real
    # The fake game ends when its channel closes. Its log is complete once it ended.
    time.sleep(1)
    problems = []
    got = len((root / "children.log.pad").read_bytes().splitlines())
    header, journal = rows(root)
    confirmed = journal[-1]["pad_count"] if journal else 0
    print(f"     {side}: the game got {got} pads, the journal holds {confirmed} after the kill")
    if got < KILL_AFTER:
        problems.append(f"{side}: the game got only {got} pads before the kill")
    if not header:
        problems.append(f"{side}: the journal has no complete header")
    if [row["pad_count"] for row in journal] != list(range(len(journal))):
        problems.append(f"{side}: the journal's rows are not 0, 1, 2 ...")
    least = got - 1 - (QUEUE if side == "native" else 0)  # Python's journal is synchronous
    if not least <= confirmed <= got:
        problems.append(f"{side}: {confirmed} confirmed pads in the journal, the promise is {least} to {got}")
    # --recover: the journal's confirmed pads become a new movie.
    recover = Case("slow-kill-recover", ["--recover", "rec", "--out", "out", "--fast"], game="frames=100000",
                   prepare=lambda target: shutil.copytree(root / "rec", target / "rec", copy_function=compare_play.copy))
    target = work / recover.name / side
    done = compare_play.run_side(recover, side, command, tools, work, rom, {})
    movie = target / "out/native-movie.json"
    if done["status"] != 0 or not movie.exists():
        problems.append(f"{side}: --recover ended with status {done['status']}: {done['stderr'][-4:]}")
    elif len(json.loads(movie.read_bytes())["samples"]) != confirmed:
        problems.append(f"{side}: the recovered movie does not have the {confirmed} confirmed pads")
    return problems


def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--launcher", type=Path, required=True)
    p.add_argument("--game", type=Path, required=True)
    p.add_argument("--presenter", type=Path, required=True)
    p.add_argument("--repo", type=Path, required=True)
    p.add_argument("--work", type=Path, required=True)
    p.add_argument("--rom", type=Path, default=os.environ.get("CONKER_TEST_ROM"))
    p.add_argument("--wine", action="store_true")
    p.add_argument("--part", type=part, help=f"{TIMED}: the cases that measure a time. K/N: part K of N of the others")
    args = p.parse_args()
    if args.wine:
        print("journal_queue: under Wine the test runs with the embeddable Windows Python (-DPORT_WIN_PYTHON), as "
              "play_compare. Not run here.")
        return 77
    repo = args.repo.resolve()
    rom = (args.rom or repo / "baserom.us.z64").resolve()
    if not rom.is_file():
        print(f"journal_queue: no ROM at {rom}; skipped")
        return 77
    work = args.work.resolve()
    commands, tools = compare_play.copy_package(repo, work, args.launcher.resolve(), args.presenter.resolve(),
                                                args.game.resolve())
    # The cases with a function of their own. The parts and the loop at the end take them from here.
    others = {"ports": lambda: run_ports(commands["native"], tools, work, rom),
              "slow-kill": lambda: [problem for side in SIDES
                                    for problem in run_kill(side, commands[side], tools, work, rom)]}
    failed, outputs, run, wanted = [], {}, 0, wanted_groups(args.part, others)
    for case in CASES:
        if (case.posix and WINDOWS) or group(case.name) not in wanted:
            continue
        run += 1
        out = outputs[case.name] = {side: compare_play.run_side(case, side, commands[side], tools, work, rom, {})
                                    for side in SIDES}
        for side in SIDES:
            # stalls.log has times of the machine, and a slow journal adds lines to it: it is not compared here.
            out[side]["files"] = {name: data for name, data in out[side]["files"].items()
                                  if not name.endswith("stalls.log")}
        # The launcher's note of journal-hold: Python play has no queue and no such line.
        native = out["native"]["stderr"]
        full = [line for line in native if line.startswith("test journal full: ")]
        out["native"]["stderr"] = [line for line in native if line not in full]
        problems = [] if case.name.startswith("term-") else compare_play.compare(case, out["python"], out["native"])
        for side in SIDES:
            root = work / case.name / side
            if case.name.startswith("end-"):
                # The game got its pads and the journal has every confirmed one: an end without any pad passes
                # nothing.
                got = len((root / "children.log.pad").read_bytes().splitlines()) if (
                    root / "children.log.pad").is_file() else 0
                header, kept = rows(root) if journal(root) else (False, [])
                confirmed = kept[-1]["pad_count"] if kept else 0
                least = END_PADS[case.name.rsplit("-", 1)[0]]
                print(f"     {case.name} {side}: status {out[side]['status']}, the game got {got} pads, the journal "
                      f"holds {confirmed}")
                if got < least or not header or confirmed < got - 1:
                    problems.append(f"{side}: the game got {got} pads (at least {least}), the journal holds "
                                    f"{confirmed} (header {header})")
            if case.name.startswith("end-") and case.name.endswith("-slow"):
                mine, fast = out[side]["files"], outputs[case.name.replace("-slow", "-fast")][side]["files"]
                differ = [name for name in sorted(set(mine) | set(fast)) if mine.get(name) != fast.get(name)]
                if differ:
                    problems.append(f"{side}: files differ from the fast disk's: {', '.join(differ)}")
                continue
            if case.name.startswith("end-"):
                if journal(root) is None:
                    problems.append(f"{side}: no journal")
                continue
            if case.name.startswith("term-"):
                got = len((root / "children.log.pad").read_bytes().splitlines())
                path = journal(root)
                header, kept = rows(root) if path else (False, [])
                confirmed = kept[-1]["pad_count"] if kept else 0
                print(f"     {case.name} {side}: status {out[side]['status']}, the game got {got} pads, the journal "
                      f"holds {confirmed}")
                # The launcher ends by the SIGTERM itself: its status, or a shell's 128 + 15.
                if out[side]["status"] not in (-signal.SIGTERM, 128 + signal.SIGTERM):
                    problems.append(f"{side}: status {out[side]['status']}, not the end by SIGTERM")
                if not header or got < 25 or confirmed < got - 1:
                    problems.append(f"{side}: the journal holds {confirmed} of the {got} pads that the game got "
                                    f"(header {header})")
                if case.name.startswith("term-save-"):
                    # The player's save gets its last write at SIGTERM: the blocks that arrived. Python's handler runs
                    # on the thread that plays, so its game gets no pad after the signal. The native game can get a
                    # few more while the session's signal thread writes the journal's waiting rows and waits for the
                    # save's last write (launcher/session_signals.h): then the save also has the blocks of those pads.
                    save = root / "data/sloprano64/sloprano64-us.eep"
                    first = work / "term-save-fast/python/data/sloprano64/sloprano64-us.eep"
                    if not save.is_file():
                        problems.append(f"{side}: no player's save after SIGTERM")
                    elif first.is_file() and save.read_bytes() not in (later_blocks(first.read_bytes(), got - 1),
                                                                        later_blocks(first.read_bytes(), got)):
                        problems.append(f"{side}: the player's save differs from term-save-fast python's with the "
                                        f"blocks of the fake game up to pad {got}")
                continue
            waited = waits(root)
            if len(waited) < 2:
                problems.append(f"{side}: the fake game logged {len(waited)} waits")
                continue
            print(f"     {case.name} {side}: {len(waited)} pads, first wait {waited[0]:.1f} ms, later waits "
                  f"{min(waited[1:]):.1f} to {max(waited[1:]):.1f} ms")
            # Python play writes each row before the game goes on: its waits are the old ones.
            if side == "native" and case.name == "slow-short" and max(waited[1:]) >= 150:
                late = [(i, round(ms)) for i, ms in enumerate(waited) if i and ms >= 150]
                problems.append(f"{side}: the game waited 150 ms or more for {len(late)} pads on a slow disk: "
                                f"{late[:8]}")
            if side == "native" and case.name == "slow-full" and full != [f"test journal full: {QUEUE} rows wait"]:
                problems.append(f"{side}: no boundary waited for a queue of {QUEUE} rows on a disk that waits: "
                                f"{full or 'no boundary waited'}")
            if case.name.startswith("slow-"):
                fast = work / case.name.replace("slow-", "fast-") / side
                for name in ("rec/native-partial.jsonl", "rec/native-movie.json", "rec/final.eep"):
                    if (root / name).read_bytes() != (fast / name).read_bytes():
                        problems.append(f"{side}: {name} differs from the fast disk's")
        if problems:
            failed.append(case.name)
            print(f"FAIL {case.name}:\n  " + "\n  ".join("\n  ".join(problem.splitlines()) for problem in problems))
        else:
            print(f"ok   {case.name}")
    for name in others:
        if name not in wanted:
            continue
        run += 1
        problems = others[name]()
        if problems:
            failed.append(name)
            print(f"FAIL {name}:\n  " + "\n  ".join(problems))
        else:
            print(f"ok   {name}")
    print(f"journal_queue: {run - len(failed)} of {run} cases passed"
          + (" (Windows)" if WINDOWS else ""))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
