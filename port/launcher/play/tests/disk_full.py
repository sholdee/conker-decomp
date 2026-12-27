#!/usr/bin/env python3
"""A full disk during a session of play.

    disk_full.py --launcher PROGRAM --game FAKEGAME --presenter FAKEPRESENTER --work DIR --shim SHIM [--rom ROM]
                 [--wine] [--part K/N] [CASE...]

Ordinary play records by default. When that recording cannot be written, only the recording ends: the game gets every
pad as before, from the same controllers, the player's save keeps its tries, and after the game one window tells the
player what is not complete. A recording that the player asked for (--record), and a run that nobody plays (--fast,
--stop-after-pads), end with the error, as before.

The disk is full by disk_full_shim.cpp (LD_PRELOAD), for the recording, for the save or for both, while a folder
exists that the fake game makes at a chosen pad (mkdir=N:PATH) and removes again (rmdir=N:PATH). Each case runs the
start role and the play role as a package does (start_play.Run). The checks of a case:

  - the game got the same words, for each pad and each port, as in the case "control" (or "control-ports") on a disk
    with space: no stop, no lost controller;
  - the exit status, the message windows (whole texts) and the lines of the start log;
  - the player's save has every block of the game, or it is the image before the game if no write could work;
  - quota-*: the recording and the save share the last free block: the save gets it;
  - the journal is rows 0, 1, 2 ... of the control's journal, and nothing is written after the failure.

recover: --recover makes a movie of exactly the rows of an incomplete journal, also with a part of a row at its end,
and --replay plays that movie. The cases that are named keep-* had this behavior before: they guard it.

--wine: Windows programs. The shim is a Linux library there too, because Wine writes files with write(). Without the
ROM the test ends with 77 (skipped).
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
import sys
import threading
import time

sys.path.insert(0, str(Path(__file__).resolve().parent))
import parts  # noqa: E402
import start_play  # noqa: E402
from journal_queue import later_blocks  # noqa: E402

FRAMES = 400
# The disk is full from this pad on. The journal takes a new block of 4 KiB at pads 144 and 167. A row that takes one at
# the moment when the small disk of DISK_QUOTA starts would use the save's block. The 1 MiB that the launcher keeps free
# prevents that on a real disk, so the writer gets 20 rows of room here.
AT = 165
QUEUE = 32  # JOURNAL_QUEUE_ROWS of launcher/movie.h
MOVING = """controller Scripted Pad
button 0 3 4
button 11 12 3
axis 0 32767 5 6
axis 1 -20000 280 50
button 1 298 6
button 2 320 200
axis 0 -12345 400 180
button 0 700 150
"""
PORTS = MOVING + ("rumble\ncontroller Second Pad\nguid 03000000000000000000000000000002\nbutton 0 2 6\n"
                  "button 1 290 80\n"
                  "axis 1 20000 340 180\ncontroller Third Pad\nguid 03000000000000000000000000000003\nbutton 2 4 9\n"
                  "axis 0 20000 302 140\nrumble\n")
BLANK = b"\xff" * 2048
JOURNAL, MOVIE = "native-partial.jsonl", ".native-movie.tmp"
SESSIONS, SAVE = "/sessions/", "sloprano64-us.eep.tmp"
EARLY = r"The recording of this session stopped early: the disk is full\. The game went on without it\."
END = r"The recording of this session is not complete: the disk is full\."
NONE = r"This session has no recording: the disk is full\. The game went on without it\."
FREE = r" Free some space\."
RECOVER = r"\n\nTo get back what was recorded, start the game again with these options:\n" \
          r"--recover \S.* --out NEW_FOLDER"
LOST = r"The last save is lost\. Cannot write \S.*sloprano64-us\.eep: the disk is full\. Free some space\."
NEXT = r"\n\nAt the next start, the game uses the last save that was written\.\n\n"
TODAY = r"\n\nYour recording is not complete\. To get it back, start the game again with these options:\n" \
        r"--recover \S.* --out NEW_FOLDER"


class Test:
    def __init__(self, args):
        self.args, self.wine = args, args.wine
        self.run = start_play.Run(args)
        self.failed, self.done, self.names = [], 0, set()
        self.words = {}

    def folder(self, name):
        return self.args.work / name

    def play(self, name, words=(), *, full=(), game="", script=MOVING, before=(), frames=FRAMES, again=False,
             quota=None, sessions="sessions", env=None, beside=None):
        """quota: the bytes that still fit on the small disk of the recording and the save together, from the flag a on.
        sessions: the folder of the recordings, "sessions" or a relative path. env: more variables.
        beside: a function that a thread runs with the case's folder while the game plays.
        One run. full: (flag, pattern, room, left) rules of the shim. before: the flags that exist at the start."""
        flags = self.folder("flags")
        flags.mkdir(parents=True, exist_ok=True)
        for old in flags.iterdir():
            old.rmdir()
        for flag in before:
            (flags / flag).mkdir()
        # In the game's choices, {a} stands for the flag a.
        game = re.sub(r"\{(\w+)\}", lambda found: self.run.p(flags / found[1]), game)
        rules = "\n".join(f"{flags / flag}|{pattern}|{room}|{left}" for flag, pattern, room, left in full)
        log = self.folder("writes.txt")
        log.unlink(missing_ok=True)
        added = {"DISK_FULL": rules or "-", "DISK_LOG": str(log), "LD_PRELOAD": str(self.args.shim)}
        if quota is not None:
            limit = self.folder("limit.bin")
            limit.unlink(missing_ok=True)
            root = self.folder(name)
            added["DISK_QUOTA"] = "|".join(map(str, (flags / "a", limit, quota, root / sessions,
                                                    root / ("roaming" if self.wine else "data") / "sloprano64")))
        saved = {key: os.environ.get(key) for key in added}
        os.environ.update(added)
        if beside:
            shutil.rmtree(self.folder(name), ignore_errors=True)
            threading.Thread(target=beside, args=(self.folder(name),), daemon=True).start()
        try:
            result = self.run.case(name, list(words), game=f"frames={frames},saveevery=4" + (game and "," + game),
                                   script=script, again=again, env_more={
                                       **(env or {}), **({} if sessions == "sessions" else {"CONKER_SESSIONS": sessions})})
        finally:
            for key, value in saved.items():
                os.environ.pop(key, None) if value is None else os.environ.update({key: value})
        root = self.folder(name)
        if "close=" in game:
            # Wine: the console closes for the start role too, and the play role can end after it. It keeps the save's
            # lock file open until its end, but the test only sees the files: it waits until they do not change.
            self.settle(root)
            result["files"] = {file: text for file, text in result["files"].items() if not file.endswith(".stop")}
        pads = root / "children.log.pad"
        result["words"] = pads.read_text().splitlines() if pads.exists() else []
        result["writes"] = log.read_text().splitlines() if log.exists() else []
        result["session"] = sorted(path for path in (root / "sessions").iterdir())
        save = root / ("roaming" if self.wine else "data") / "sloprano64/sloprano64-us.eep"
        result["save"] = save.read_bytes() if save.is_file() else None
        return result

    @staticmethod
    def settle(root):
        before, quiet, limit = None, time.monotonic(), time.monotonic() + 30
        while time.monotonic() < min(limit, quiet + 3):
            now = [(str(path), path.stat().st_mtime_ns, path.stat().st_size)
                   for folder in ("sessions", "roaming/sloprano64") for path in sorted((root / folder).rglob("*"))
                   if path.exists()]
            if now != before:
                before, quiet = now, time.monotonic()
            time.sleep(.1)

    def check(self, name, result, status, *, messages=(), log=(), no_log=(), like="control", save="all",
              journal=None, pads=FRAMES, movie=False, more=()):
        """like: the control case of the words. save: "all" blocks, "signal" (all, after a signal), "none" (no file),
        the bytes themselves, or None (not checked).
        journal: (lowest, highest) confirmed pads, or None for no session folder. movie: the session has its movie."""
        problems = list(more)
        self.names.add(name)
        if like and result["words"][:pads] != self.words[like][0][:len(result["words"])][:pads]:
            at = next((i for i, (a, b) in enumerate(zip(result["words"], self.words[like][0])) if a != b),
                      len(result["words"]))
            problems.append(f"the game got {len(result['words'])} pads, and pad {at} differs from {like}")
        if len(result["words"]) != pads:
            problems.append(f"the game got {len(result['words'])} pads, not {pads}")
        # After a signal the game can have sent the block of its next step too.
        steps = (len(result["words"]) - 1, len(result["words"]))[:2 if save == "signal" else 1]
        if save in ("all", "signal") and result["save"] not in [later_blocks(BLANK, k, first=0) for k in steps]:
            problems.append("the save does not have every block of the game")
        if isinstance(save, bytes) and result["save"] != save:
            problems.append("the save does not have the last block")
        if save == "none" and result["save"] is not None:
            problems.append("a save was written")
        for pattern in no_log:
            if any(re.search(pattern, text) for text in result["logs"]):
                problems.append(f"the start log has {pattern!r}")
        if journal is None:
            if result["session"]:
                problems.append(f"session folders {result['session']}")
        elif len(result["session"]) != 1:
            problems.append(f"{len(result['session'])} session folders")
        else:
            data = (result["session"][0] / JOURNAL).read_bytes()
            lines = data.split(b"\n")[:-1]
            confirmed = len(lines) - 2
            if not journal[0] <= confirmed <= journal[1]:
                problems.append(f"the journal has {confirmed} pads, not {journal[0]} to {journal[1]}")
            if like and lines != self.words[like][1][:len(lines)]:
                problems.append(f"the journal's rows differ from {like}'s")
            if (result["session"][0] / "native-movie.json").exists() != movie:
                problems.append("the session has a movie" if not movie else "the session has no movie")
            if (result["session"][0] / MOVIE).exists():
                problems.append(f"{MOVIE} is left")
        good = start_play.check(name, result, status, messages=messages, log=log, starts=len(result["logs"]) or 1)
        for problem in problems:
            print(f"FAIL {name}: {problem}")
        self.done += 1
        if problems or not good:
            self.failed.append(name)


# At a signal the launcher waits at most 10 s for the game and the journal (signals::END_WAIT_SECONDS), then the save
# has its last step. A recording that failed must end that wait at once. The fake game waits 0.5 s at the signal, so
# the step comes after about 0.5 s, and after 10 s if the wait goes on. The time of the whole run does not count: the
# programs start slowly on a busy computer, and the rows of the pads before the signal take 6 s.
SOON = 5


def save_time(test, name, tries):
    """The seconds from the fake game's SIGTERM to the save's last step (DISK_TRIES), and the problems with it."""
    mark = test.folder(name) / "children.log.term"
    if not mark.exists():
        return ["the game sent no signal"]
    sent = mark.stat().st_mtime
    lines = [line.split() for line in tries.read_text().splitlines()] if tries.exists() else []
    # The clock of the files is up to 10 ms behind.
    ends = [float(when) - sent for what, when in lines if what == "last" and float(when) >= sent - .02]
    print(f"     {name}: the save's last step started {f'{ends[0]:.1f} s' if ends else 'never'} after the signal")
    return [] if ends and ends[0] < SOON else [f"the save's last step is not within {SOON} s after the signal"]


def rows(result):
    return (result["session"][0] / JOURNAL).read_bytes().split(b"\n")[:-1] if result["session"] else []


def recover(test, name, result, source_name):
    """--recover of the journal of `result`, then --replay of the movie."""
    problems = []
    lines = rows(result)
    source, out = result["session"][0], test.folder(source_name) / "recovered"
    env = ["--no-save", "--recover", test.run.p(source), "--out", test.run.p(out)]
    done = test.play(source_name, env, frames=100000, again=True)
    if done["status"] != 0 or not (out / "native-movie.json").is_file():
        problems.append(f"--recover: status {done['status']}: {''.join(done['logs'])[-600:]}")
    else:
        movie = json.loads((out / "native-movie.json").read_bytes())
        if movie["samples"] != [json.loads(line)["previous_pad"] for line in lines[2:]]:
            problems.append(f"the recovered movie has {len(movie['samples'])} samples, the journal {len(lines) - 2}")
        done = test.play(source_name, ["--replay", test.run.p(out)], frames=100000, again=True)
        if done["status"] != 0 or "Replay matched all" not in done["logs"][-1]:
            problems.append(f"--replay: status {done['status']}: {done['logs'][-1][-600:]}")
    test.done += 1
    print(f"ok   {name}" if not problems else f"FAIL {name}: {problems}")
    if problems:
        test.failed.append(name)


# The cases that take much longer than the others (parts.py), in seconds. Most of it is the wait that they test.
SECONDS = {"quota-crash-late": 34, "last-rows": 24, "quota-hidden": 24, "quota-term-late": 18, "hang-write": 12,
           "hang-statvfs": 12, "hang-ftruncate": 12, "hang-close": 12, "hang-crash": 12, "leave-at": 12,
           "slow-space": 7, "term": 7, "term-both": 7}
GROUPS = ("quota", "hang")  # each name runs several cases
CONTROLS = {"control": None, "control-ports": "ports"}  # a run to compare with, and the case that needs it (None: all)


def names_of_cases(test):
    """Every name that cases() asks for, in its order. Nothing runs. A case of a group asks for its own name first,
    which has the group's name in it. A case that asks only for its group would run in no part, so that is an error."""
    asked = []

    def wanted(name):
        if name in GROUPS and (not asked or name not in asked[-1] or asked[-1] in GROUPS):
            raise SystemExit(f"disk_full: a case asks for the group {name} without a name of its own before it")
        asked.append(name)
        return False

    cases(test, wanted)
    return [name for name in dict.fromkeys(asked) if name not in GROUPS and name not in CONTROLS]


def chooser(names):
    """The function wanted() of cases() for these names. Without names every case runs."""
    names = set(names)
    return lambda name: not names or name in names or name in CONTROLS and CONTROLS[name] in names | {None}


def cases(test, wanted):
    """wanted: a function of a case's name. It is true for a case that must run."""
    wine, play, check = test.wine, test.play, test.check
    kept = (AT - QUEUE - 3, AT)  # the pads in the journal of a disk that is full from pad AT on
    recording, save = ("a", SESSIONS, 0, ""), ("a", SAVE, 0, "")
    both = (recording, save)
    at = f"mkdir={AT}:{{a}}"
    stops = r"The recording stops at [0-9]+ confirmed reads: \[Errno 28\] No space left on device\. Play goes on " \
            r"without a recording\."

    def control(name, script, words=()):
        result = play(name, words, script=script)
        test.words[name] = result["words"], rows(result)
        check(name, result, 0, like=name, journal=(FRAMES, FRAMES), movie=True)

    if wanted("control"):
        control("control", MOVING)
    if wanted("control-ports"):
        control("control-ports", PORTS)
    if any(map(wanted, ("journal-n64", "start-n64", "n64-leave", "n64-leave-start", "n64-back"))):
        control("control-n64", MOVING, ["--renderer", "software"])

    # Full from the start: for the folder's first file, and for the journal's first row only.
    if wanted("start"):
        check("start", play("start", full=[recording], before="a"), 0, messages=(NONE + FREE,),
              log=(r"No recording: \[Errno 28\] No space left on device\. Play goes on without a recording\.",))
    if wanted("start-n64"):
        check("start-n64", play("start-n64", ["--renderer", "software"], full=[recording], before="a"), 0,
              messages=(NONE + FREE,), like="control-n64")
    if wanted("start-header"):
        check("start-header", play("start-header", full=[("a", JOURNAL, 0, "")], before="a"), 0,
              messages=(NONE + FREE,), log=(r"The recording stops at 0 confirmed reads: \[Errno 28\]",))
    if wanted("start-folder") and not wine and os.geteuid() != 0:
        # The other reason: the player cannot write in the folder of the recordings.
        sessions = test.folder("start-folder") / "sessions"
        shutil.rmtree(sessions.parent, ignore_errors=True)
        sessions.mkdir(parents=True)
        sessions.chmod(0o500)
        result = play("start-folder", again=True)
        sessions.chmod(0o700)
        check("start-folder", result, 0, messages=(
            r"This session has no recording: Permission denied: [0-9]{8}-[0-9]{6}\. The game went on without it\.",))

    # Full during play. A real disk first takes a part of the row: the reason must still be the full disk.
    if wanted("journal"):
        result = play("journal", full=[recording], game=at)
        check("journal", result, 0, messages=(EARLY + FREE + RECOVER,), log=(stops, r"Incomplete native movie: "),
              journal=kept)
        recover(test, "journal-recover", result, "journal")
    if wanted("journal-part"):
        result = play("journal-part", full=[("a", SESSIONS, 1100, "")], game=at)
        problems = [] if result["session"] and not (result["session"][0] / JOURNAL).read_bytes().endswith(b"\n") else \
            ["the journal does not end with a part of a row: the case tests nothing"]
        check("journal-part", result, 0, messages=(EARLY + FREE + RECOVER,), log=(stops,),
              journal=(kept[0], AT + 10), more=problems)
        recover(test, "journal-part-recover", result, "journal-part")
    if wanted("journal-n64"):
        check("journal-n64", play("journal-n64", ["--renderer", "software"], full=[recording], game=at), 0,
              messages=(EARLY + FREE + RECOVER,), log=(stops,), like="control-n64", journal=kept)
    # The last free space is for the save: the recording stops before it takes that space too.
    if wanted("journal-left"):
        check("journal-left", play("journal-left", full=[("a", SESSIONS, "", 200000)], game=at), 0,
              messages=(EARLY + FREE + RECOVER,), log=(stops,), journal=(kept[0], AT + QUEUE))

    # The save and the recording.
    if wanted("keep-save"):
        check("keep-save", play("keep-save", full=[save], game=at), 1, messages=(
            r"The last save is lost\. Cannot write \S.*sloprano64-us\.eep: the disk is full\. Free some space\. The "
            r"recording still has this save\. Copy \S.*final\.eep to \S.*sloprano64-us\.eep\.\n\n"
            r"Your recording is saved\.",), save=None, journal=(FRAMES, FRAMES), movie=True)
    if wanted("both"):
        check("both", play("both", full=both, game=at + ",nap=140:700"), 1,
              messages=(LOST + NEXT + EARLY + RECOVER,), log=(stops, r"The last save is lost"), save=None,
              journal=kept)
    if wanted("keep-start"):  # the save says it before the recording starts, and the game does not start
        check("keep-start", play("keep-start", full=both, before="a"), 1, like=None, pads=0, save="none", messages=(
            r"Cannot use the save \S.*sloprano64-us\.eep: the disk is full\. Free some space\.",))
    if wanted("start-then-save"):
        check("start-then-save", play("start-then-save", full=[("r", SESSIONS, 0, ""), save], game=at, before="r"), 1,
              messages=(LOST + NEXT + NONE,), save=None)
    # The save fails first and the recording later, and the other order.
    two = (("s", SAVE, 0, ""), ("r", SESSIONS, 0, ""))
    for name, first, second in (("save-then-journal", "s", "r"), ("journal-then-save", "r", "s")):
        if wanted(name):
            start = AT if first == "r" else AT - 60
            game = f"mkdir={start}:{{{first}}},nap={start + 20}:700,mkdir2={start + 60}:{{{second}}}"
            check(name, play(name, full=two, game=game), 1, messages=(LOST + NEXT + EARLY + RECOVER,), save=None,
                  log=(stops, r"Cannot write the save \S.*: the disk is full\. ", r"The last save is lost"),
                  journal=kept)
    # The disk gets free space again: the save is written, and the recording does not go on.
    if wanted("free-again"):
        check("free-again", play("free-again", full=both, game=at + f",nap={AT + 50}:700,rmdir={AT + 100}:{{a}}"), 0,
              messages=(EARLY + FREE + RECOVER,),
              log=(stops, r"Cannot write the save \S.*: the disk is full\. ", r"The save \S.* is written\."),
              journal=kept)

    # The error comes out at the end only: at the last flush, and at the movie.
    if wanted("last-rows"):
        result = play("last-rows", full=[recording], game=f"mkdir={FRAMES - 5}:{{a}}",
                      script=MOVING + "journal-delay 60\n")
        check("last-rows", result, 0, messages=(EARLY + FREE + RECOVER,), journal=(FRAMES - 5 - QUEUE - 3, FRAMES - 5))
    if wanted("movie"):
        result = play("movie", full=[("a", MOVIE, 1000, "")], before="a")
        check("movie", result, 0, messages=(END + FREE + RECOVER,), journal=(FRAMES, FRAMES),
              log=(r"The recording cannot be finished: \[Errno 28\] No space left on device\.",))
        recover(test, "movie-recover", result, "movie")
    if wanted("movie-left"):
        # The movie would take the last free space, and the save's last write comes after it.
        result = play("movie-left", full=[("a", SESSIONS, "", 1100000)], before="a")
        check("movie-left", result, 0, messages=(END + FREE + RECOVER,), journal=(FRAMES, FRAMES),
              more=["the movie was written"] if any(path.endswith(MOVIE) for path in result["writes"]) else [])

    # Controllers: three of them, and one that leaves and comes back, before and after the end of the recording.
    if wanted("ports"):
        result = play("ports", full=[recording], game=at, script=PORTS)
        check("ports", result, 0, messages=(EARLY + FREE + RECOVER,), log=(stops,), like="control-ports", journal=kept,
              no_log=(r"disconnected",))
    for name, leave, back, delay in (("leave-after", AT + 60, AT + 90, ""),
                                     # rows wait for the disk when the controller leaves: the flush there fails
                                     ("leave-at", AT + 3, AT + 30, "journal-delay 60\n")):
        if wanted(name):
            # The script counts reads: two for each pad of ordinary play, one of them for the menu.
            script = MOVING + f"detach {2 * leave}\nattach {2 * back}\n"
            reference = play(name + "-control", script=script)
            test.words[name] = reference["words"], rows(reference)
            check(name, play(name, full=[recording], game=at, script=script + delay), 0, like=name, journal=kept,
                  messages=(EARLY + FREE + RECOVER,), log=(r"Controller 1 disconnected\.", r"Controller 1 attached: "))

    # The game stops later: the report of the stop, with the reason of the recording.
    if wanted("crash"):
        result = play("crash", full=[recording], game=at + f",stop={AT + 100}", frames=100000)
        report = result["files"].pop(f"package/{start_play.CRASH}", "").split("\nThe last lines of the output:\n")[0]
        abort = r"status 3" if wine else r"signal 6"
        check("crash", result, 1, pads=AT + 100, save=None, journal=kept, messages=(
            rf"The game stopped unexpectedly \({abort}\)\.\n\n" + EARLY + FREE + TODAY +
            r"\n\nA crash report is saved as sloprano64-crash\.txt in this folder:\n{package}",),
            more=[] if "--recover " in report else ["the report has no --recover"])

    # The error comes only while the journal closes, after the game stopped: no later step of play meets it.
    if wanted("crash-late"):
        result = play("crash-late", full=[recording], game=f"mkdir={AT}:{{a}},nap={AT}:400,stop={AT}", frames=100000,
                      script=MOVING + "journal-delay 12\n")
        report = result["files"].pop(f"package/{start_play.CRASH}", "")
        abort = r"status 3" if wine else r"signal 6"
        early = EARLY.replace(r" The game went on without it\.", "")
        check("crash-late", result, 1, pads=AT, save=None, journal=(AT - QUEUE - 3, AT), messages=(
            rf"The game stopped unexpectedly \({abort}\)\.\n\n" + early + FREE + TODAY +
            r"\n\nA crash report is saved as sloprano64-crash\.txt in this folder:\n{package}",),
            more=[] if re.search(r"The recording stops at [0-9]+ confirmed reads: \[Errno 28\] No space left on "
                                 r"device\.\n", report) else ["the report does not have the reason of the recording"])

    # One small disk for the recording and the save, with room for one more block (or three) from a step on. The save
    # needs one: no file of the recording may take it, at the end of the game and at a signal (Wine: the console
    # closes), when files of the recording can still be there. Each has a run with --no-record that saves.
    end = "close" if wine else "term"
    for step, at_pad in (("start", None), ("header", 0), ("play", AT), ("last", FRAMES)):
        for ending in ("end", end):
            for blocks in (1, 3):
                name = f"quota-{step}-{ending}-{blocks}"
                if not wanted(name) and not wanted("quota"):
                    continue
                if ending != "end" and step == "last":
                    continue  # the game is at its end already
                game = "stalls=0" + ("" if at_pad is None else f",mkdir={at_pad}:{{a}}")
                game += "" if ending == "end" else f",{ending}={AT + 50}"
                result = play(name, quota=blocks * 4096, game=game, before="a" if at_pad is None else "",
                              frames=FRAMES if ending == "end" else 100000)
                # The game's lines in stalls.log must not take the block that the recording gave back.
                left = [path for path in test.folder(name).glob("sessions/*/stalls.log") if path.stat().st_size]
                made = [path for path in result["writes"] if SESSIONS in path] if step == "start" else []
                none = step in ("start", "header")
                # Windows locks start.eep until the game ended, so the console's close leaves the folder with it.
                if wine and step == "header" and ending == "close" and \
                        all([file.name for file in path.iterdir()] == ["start.eep"] for path in result["session"]):
                    result["session"] = []
                got = len(result["words"])
                check(name, result, {"end": 0, "close": 0, "term": 256 - signal.SIGTERM}[ending],
                      pads=FRAMES if ending == "end" else got, save="all" if ending == "end" else "signal",
                      messages=() if ending != "end" else (NONE + FREE,) if none else (EARLY + FREE + RECOVER,),
                      journal=None if none else (at_pad - QUEUE - 3, at_pad),
                      more=([f"the recording wrote {made}"] if made else []) +
                      ([f"{left[0]} takes space"] if left else []))
    # N64 mode: controller 1 leaves and comes back after the recording failed, or without a recording. The script
    # counts the controller updates, so the updates must be those of the run with a recording.
    if wanted("n64-leave"):
        script, words = MOVING + "detach 200\nattach 260\n", ["--renderer", "software"]
        reference = play("n64-leave-control", words, script=script)
        test.words["n64-leave"] = reference["words"], rows(reference)
        check("n64-leave", play("n64-leave", words, full=[recording], game="mkdir=70:{a}", script=script), 0,
              like="n64-leave", journal=(70 - QUEUE - 3, 70), messages=(EARLY + FREE + RECOVER,))
    # The rows fail while controller 1 leaves, and it comes back at the next read.
    if wanted("n64-back"):
        words = ["--renderer", "software"]
        script = MOVING + "detach 20\nattach 21\njournal-hold\n"
        reference = play("n64-back-control", words, script=script)
        test.words["n64-back"] = reference["words"], rows(reference)
        check("n64-back", play("n64-back", words, full=[recording], game="mkdir=17:{a}", script=script), 0,
              like="n64-back", journal=None, messages=(NONE + FREE,))
    if wanted("n64-leave-start"):
        script, words = MOVING + "detach 200\nattach 260\n", ["--renderer", "software"]
        reference = play("n64-leave-control", words, script=script)
        test.words["n64-leave"] = reference["words"], rows(reference)
        check("n64-leave-start", play("n64-leave-start", words, full=[recording], before="a", script=script), 0,
              like="n64-leave", messages=(NONE + FREE,))
    # The recording failed at its first row and its folder is gone. Another session of the same second takes the name:
    # this one must not touch it any more.
    if wanted("same-second"):
        files, seen, made = ("start.eep", JOURNAL, "stalls.log"), [], []

        def other(root):
            limit = time.monotonic() + 30
            while time.monotonic() < limit and not made:
                seen.extend(path for path in root.glob("sessions/*") if path not in seen)
                if seen and not seen[0].exists():
                    seen[0].mkdir()
                    for file in files:
                        (seen[0] / file).write_bytes(b"")
                    made.append(seen[0])
                time.sleep(.01)

        result = play("same-second", full=[("a", JOURNAL, 0, "")], before="a", game="nap=0:500",
                      beside=other)
        gone = [file for folder in made for file in files if not (folder / file).exists()]
        result["session"] = [path for path in result["session"] if path not in made]
        check("same-second", result, 0, messages=(NONE + FREE,),
              more=[f"this session removed {gone} of the other one"] if gone else [] if made else ["no other session"])
    # The folder cannot be written when the recording fails: its files stay, and the session is good all the same.
    if wanted("locked") and not wine and os.geteuid() != 0:
        locked = []

        def lock(root):
            limit = time.monotonic() + 30
            while time.monotonic() < limit and not locked:
                for journal in root.glob(f"sessions/*/{JOURNAL}"):
                    journal.parent.chmod(0o500)
                    locked.append(journal.parent)
                time.sleep(.01)

        result = play("locked", full=[("a", JOURNAL, 0, "")], before="a", game="nap=0:1500", beside=lock)
        for folder in locked:
            folder.chmod(0o700)
        result["session"] = [path for path in result["session"] if path not in locked]
        check("locked", result, 0, messages=(NONE + FREE,), more=[] if locked else ["no folder was locked"])
    # The drive of the recording does not answer after the failure. A signal must still write the save in time.
    if wanted("slow-drive") and not wine:
        tries = test.folder("tries.txt")
        tries.unlink(missing_ok=True)
        result = play("slow-drive", full=[recording], frames=100000,
                      game=at + f",nap={AT + 20}:700,mkdir2={AT + 30}:{{s}},term={AT + 50}", env={
                          "DISK_TRIES": str(tries), "DISK_HANG": f"{test.folder('flags') / 's'}|12|statvfs||0"})
        check("slow-drive", result, 256 - signal.SIGTERM, pads=len(result["words"]), save="signal", journal=kept,
              more=save_time(test, "slow-drive", tries))
    # A slow drive: each question for the free space takes 4 s, and the recording is over already (controller 1 left).
    # The two steps of a signal ask once each, at the same time, so the save's last step starts after about 4.5 s. One
    # after the other they take 8 s or more.
    if wanted("slow-space") and not wine:
        tries, slow = test.folder("tries.txt"), test.folder("flags") / "s"
        tries.unlink(missing_ok=True)
        result = play("slow-space", game="stalls=40,mkdir=163:{s},term=163:500", frames=100000,
                      script=MOVING + "detach 200\nattach 500\n", env={
                          "DISK_TRIES": str(tries), "DISK_HANG": f"{slow}|4|statvfs|{SESSIONS}|0"})
        lines = [line.split() for line in tries.read_text().splitlines()]
        start = next((i for i, line in enumerate(lines) if line[0] == "hang"), len(lines))
        ends = [float(when) - float(lines[start][1]) for what, when in lines[start:] if what == "last"]
        print(f"     slow-space: the save's last step started {ends[0] if ends else -1:.1f} s after the first question")
        check("slow-space", result, 256 - signal.SIGTERM, like=None, pads=163, save=later_blocks(BLANK, 163, first=0),
              journal=(98, 101), more=[] if ends and ends[0] < 7.5 else ["the save's last step is late"])
    # One call on the drive of the recording hangs for 20 s, and SIGTERM comes when it starts to wait. The end gives
    # the recording 10 s at most (signals::END_WAIT_SECONDS), then the save has its last try. The save's disk is full
    # from then on, so that each try is a write that the shim writes down. The bound of 16 s leaves room for a busy
    # computer: 10 s, 1 s of quiet that the test step gives the save's thread, and 5 s. An end that waits for the call
    # takes 20 s or more. hang-crash: the hang is in the signal's own step. hang-close: the call hangs outside the
    # signal's steps, and nothing may wait for it, so the last try comes at once.
    full_save = ("s", SAVE, 0, "")
    for name, call, pattern, rules, game in (
            ("hang-statvfs", "statvfs", "", [full_save], f"mkdir={AT}:{{s}}"),
            ("hang-write", "write", JOURNAL, [full_save], f"mkdir={AT}:{{s}}"),
            ("hang-ftruncate", "ftruncate", "stalls.log", [recording, full_save], at + f",mkdir2={AT}:{{s}}"),
            ("hang-close", "close", "stalls.log", [recording, full_save],
             at + f",nap={AT + 20}:300,mkdir2={AT + 40}:{{s}},stop={AT + 50}"),
            ("hang-crash", "ftruncate", "stalls.log", [full_save],
             at + f",mkdir2={AT}:{{s}},stalls={AT},stop={AT}")):
        if not (wanted(name) or wanted("hang")) or wine:
            continue
        tries, crash, limit = test.folder("tries.txt"), name == "hang-crash", SOON if name == "hang-close" else 16
        tries.unlink(missing_ok=True)
        result = play(name, full=rules, game=game, frames=100000, quota=4096 if crash else None,
                      script=MOVING + ("signal-at game-ended SIGTERM 30000\n" if crash else ""),
                      env={"DISK_TRIES": str(tries), "DISK_HANG": f"{test.folder('flags') / 's'}|20|{call}|{pattern}|"
                                                                  f"{0 if crash else int(signal.SIGTERM)}"})
        result["files"].pop(f"package/{start_play.CRASH}", "")
        lines = [line.split() for line in tries.read_text().splitlines()] if tries.exists() else []
        # The save tries again every 5 s too. The last try is the one after the signal's wait for it started: the first
        # "last" after the hang. finish() writes a second one when it gives SIGINT back. The order of the lines counts.
        kinds, hang, last = [what for what, _ in lines], None, None
        if "hang" in kinds:
            hang = kinds.index("hang")
            if "last" in kinds[hang:] and "save" in kinds[kinds.index("last", hang):]:
                last = float(lines[kinds.index("save", kinds.index("last", hang))][1]) - float(lines[hang][1])
        print(f"     {name}: the save's last try came {'never' if last is None else f'{last:.1f} s'} after the hang")
        check(name, result, 256 - signal.SIGTERM, pads=len(result["words"]), save=None,
              journal=(AT - QUEUE - 3, AT + QUEUE),
              more=[] if last is not None and last < limit else ["the save's last try is not in time"])
    # A folder that does not exist yet, by a relative name.
    if wanted("quota-relative") or wanted("quota"):
        result = play("quota-relative", quota=4096, before="a", sessions="new/recordings")
        check("quota-relative", result, 0, messages=(NONE + FREE,), more=["the folder of the recordings was made"]
              if (test.folder("quota-relative") / "new").exists() else [])
    # Controller 1 leaves: the recording ends without an error, and stalls.log must end with it.
    if wanted("quota-leave") or wanted("quota"):
        script = MOVING + "detach 200\nattach 500\n"
        reference = play("quota-leave-control", script=script)
        test.words["quota-leave"] = reference["words"], rows(reference)
        check("quota-leave", play("quota-leave", quota=4096, script=script, game=at + f",stalls={AT + 10}"), 0,
              like="quota-leave", journal=(98, 101))
    # The game stops with rows that wait: only the end of the journal frees the space, and the save's last try must
    # come after it. quota-crash-written: the rows are written, and the game's last line in stalls.log took the block.
    for name, more in (("quota-crash", "journal-hold\n"), ("quota-crash-written", "")):
        if wanted(name) or wanted("quota"):
            result = play(name, quota=4096, game=at + f",stalls={AT},stop={AT}", frames=100000, script=MOVING + more)
            result["files"].pop(f"package/{start_play.CRASH}", "")
            abort = r"status 3" if wine else r"signal 6"
            early = EARLY.replace(r" The game went on without it\.", "") + FREE + r"\n\n"
            check(name, result, 1, pads=AT, save="signal", journal=(AT - QUEUE - 3, AT), messages=(
                rf"The game stopped unexpectedly \({abort}\)\.\n\n" + (early if more else f"(?:{early})?") +
                TODAY.removeprefix(r"\n\n") +
                r"\n\nA crash report is saved as sloprano64-crash\.txt in this folder:\n{package}",))
    # The save must need a block of stalls.log at its last try, or the case passes without it. So the save cannot write
    # from pad 161 until the small disk starts: the block of pad 163 waits. The journal gets time for its rows before
    # that. stalls.log has its blocks before too, and the disk has none left: on a slow machine the launcher itself
    # writes a line there earlier.
    waits = f"mkdir2={AT - 4}:{{s}},rmdir={AT}:{{s}},rest={AT}:300,stalls=40"
    late_save = ("s", SAVE, 0, "")
    # The signal comes after the game's crash, before the journal ended: stalls.log must still give its block back.
    if not wine and (wanted("quota-crash-term") or wanted("quota")):
        result = play("quota-crash-term", quota=0, full=[late_save], game=at + f",{waits},stop={AT}", frames=100000,
                      script=MOVING + "signal-at game-ended SIGTERM 1500\n")
        result["files"].pop(f"package/{start_play.CRASH}", "")
        check("quota-crash-term", result, 256 - signal.SIGTERM, pads=AT, save="signal", journal=(AT - QUEUE - 3, AT))
    # The game or the journal uses up the time of a signal's end, and to empty stalls.log takes 1 s (2 s with a test
    # step, which gives the save's thread 1 s of quiet): its block must come back before the save's last try.
    # quota-hidden: the free space does not show that the disk is full. The first row that fails waits at the signal,
    # and the game is silent. quota-hidden-row: it is the row of the game's last answer.
    for name, quota, pad, game, script, more in (
            ("quota-term-late", 0, AT, f"{waits},term={AT}:16000", "", {}),
            ("quota-crash-late", 0, 28, "stalls=28,stop=28",
             "journal-delay 12000\nsignal-at game-ended SIGTERM 30000\n", {}),
            ("quota-hidden", 0, 28, "stalls=28,term=28:16000", "journal-delay 3000\n", {"DISK_HIDDEN": "1"}),
            ("quota-hidden-row", 0, AT, f"{waits},nap={AT}:100,term={AT}", "", {"DISK_HIDDEN": "1"})):
        if wine or not (wanted(name) or wanted("quota")):
            continue
        slow = 2 if "signal-at" in script else 1
        result = play(name, quota=quota, game=f"mkdir={pad}:{{a}},{game}", frames=100000, script=MOVING + script,
                      full=[("a", JOURNAL, 0, "")] * bool(more) + [late_save] * (waits in game),
                      env={
                          **more, "DISK_HANG": f"{test.folder('flags') / 'a'}|{slow}|ftruncate|stalls.log|0"})
        result["files"].pop(f"package/{start_play.CRASH}", "")
        check(name, result, 256 - signal.SIGTERM, pads=len(result["words"]), save="signal", journal=(-2, pad + 1))
    # The first question for the free space at a signal does not free stalls.log. quota-last-row: the disk fills up
    # during the write of the journal's last row, which still fits into its block. quota-no-thread: it is full, but the
    # thread that asks at the signal cannot start. The recording is over there. The game sends the save's last block
    # after the signal, so the test needs that block.
    for name, flag, script, journal in (("quota-last-row", "s", "", (160, 165)),
                                        ("quota-no-thread", "a", "detach 200\nattach 500\n", (98, 101))):
        if wine or not (wanted(name) or wanted("quota")):
            continue
        tries, flags = test.folder("tries.txt"), test.folder("flags")
        tries.unlink(missing_ok=True)

        def seen(what):
            return tries.exists() and what in tries.read_text()

        def fill(_):
            limit = time.monotonic() + 30
            while time.monotonic() < limit and not (flags / "s").exists():
                time.sleep(.002)
            time.sleep(.5)  # the rows before the last one are written
            (flags / "b").mkdir()
            while time.monotonic() < limit and not seen("hang"):
                time.sleep(.002)
            (flags / "a").mkdir()

        last = flag == "s"
        result = play(name, quota=0, game=f"stalls=40,mkdir=163:{{{flag}}},term=163:1500", frames=100000,
                      script=MOVING + script, beside=fill if last else None, env={
                          "DISK_TRIES": str(tries), **({"DISK_HANG": f"{flags / 'b'}|1|write|{JOURNAL}|0"} if last else
                                                       {"DISK_THREAD": str(flags / "a")})})
        check(name, result, 256 - signal.SIGTERM, like=None, pads=163, save=later_blocks(BLANK, 163, first=0),
              journal=journal, more=[] if seen("hang" if last else "thread") else ["the case tests nothing"])
    # The disk tells the error only when the journal closes (Linux: the shim has no close() of Wine).
    if wanted("crash-close") and not wine:
        result = play("crash-close", game=f"stop={AT}", frames=100000, env={"DISK_CLOSE": JOURNAL})
        result["files"].pop(f"package/{start_play.CRASH}", "")
        check("crash-close", result, 1, pads=AT, save=None, journal=(AT - 1, AT), messages=(
            r"The game stopped unexpectedly \(signal 6\)\.\n\n" +
            EARLY.replace(r" The game went on without it\.", "") + FREE + TODAY +
            r"\n\nA crash report is saved as sloprano64-crash\.txt in this folder:\n{package}",))
        # The movie is whole then, so nothing is lost and there is no window.
        check("end-close", play("end-close", env={"DISK_CLOSE": JOURNAL}), 0, journal=(FRAMES, FRAMES), movie=True)
    for ending in ("end", end):
        name = f"keep-quota-{ending}"
        if wanted(name) or wanted("quota"):
            result = play(name, ["--no-record"], quota=4096, before="a", frames=FRAMES if ending == "end" else 100000,
                          game="" if ending == "end" else f"{ending}={AT + 50}")
            got = len(result["words"])
            check(name, result, 0 if ending != "term" else 256 - signal.SIGTERM, like=None,
                  pads=FRAMES if ending == "end" else got, save="all" if ending == "end" else "signal")

    # A signal after the failure (Linux).
    if not wine:
        if wanted("ctrl-c"):
            result = play("ctrl-c", full=[recording], game=at + f",interrupt={AT + 100}", frames=100000)
            check("ctrl-c", result, 0, pads=AT + 100, messages=(EARLY + FREE + RECOVER,), journal=kept)
        # term: the rows fail around the signal. term-row: the row of the game's last answer fails, while the signal's
        # end waits for that answer and for the journal (at most 10 s together, launcher/session_signals.h): the failure
        # must end the wait, and then the save is written.
        for name, rules, signal_at, delay in (("term", [recording], AT + 1, 35), ("term-both", both, AT + 1, 35),
                                              ("term-row", [recording], AT, 0)):
            if wanted(name):
                tries = test.folder("tries.txt")
                tries.unlink(missing_ok=True)
                result = play(name, full=rules, game=at + f",nap=140:700,term={signal_at}", frames=100000,
                              script=MOVING + f"journal-delay {delay}\n", env={"DISK_TRIES": str(tries)})
                got = len(result["words"])
                told = any("The last save is lost" in text for text in result["logs"])
                lost = [] if told or name != "term-both" else ["the start log does not tell the lost save"]
                check(name, result, result["status"], pads=got, save="signal" if name != "term-both" else None,
                      journal=(kept[0], AT + 1), more=lost + ([] if AT - 1 <= got <= AT + 40 else [f"{got} pads"]) +
                      ([] if result["status"] == 256 - signal.SIGTERM else [f"status {result['status']}"]) +
                      save_time(test, name, tries))

    # A run without a recording, and the runs that keep the error.
    if wanted("keep-no-record"):
        result = play("keep-no-record", ["--no-record"], full=both, game=at)
        check("keep-no-record", result, 1, save=None,
              messages=(LOST + r"\n\nThis session has no recording\.",))
    mine = test.run.p(test.folder("keep-record") / "sessions/mine")
    for name, words, windows in (("keep-record", ["--record", mine], 1),
                                 ("keep-fast", ["--fast"], 0),
                                 ("keep-stop-after", ["--stop-after-pads", str(FRAMES - 10)], 0)):
        if wanted(name):
            result = play(name, words, full=[recording], game=at)
            got = len(result["words"])
            check(name, result, 1, pads=got, save=None, journal=kept, like=None,
                  messages=(r"No space left on device\." + TODAY,) * windows,
                  more=[] if got <= AT + QUEUE + 2 else [f"play went on to pad {got}"])


def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    for name in ("launcher", "game", "presenter", "work", "shim"):
        p.add_argument("--" + name, type=Path, required=True)
    p.add_argument("--rom", type=Path, default=os.environ.get("CONKER_TEST_ROM"))
    p.add_argument("--wine", action="store_true")
    p.add_argument("--part", type=parts.part, help="K/N: run the cases of part K of N (parts.py)")
    p.add_argument("case", nargs="*")
    args = p.parse_args()
    here = Path(__file__).resolve()
    args.rom = (args.rom or here.parents[4] / "baserom.us.z64").resolve()
    if not args.rom.is_file():
        print(f"disk_full: no ROM at {args.rom}; skipped")
        return 77
    for name in ("launcher", "game", "presenter", "work", "shim"):
        setattr(args, name, getattr(args, name).resolve())
    args.work.mkdir(parents=True, exist_ok=True)
    args.runner = None
    if args.wine:
        args.runner = args.work / "runner.exe"
        subprocess.run(["x86_64-w64-mingw32-clang", "-std=c11", "-O2", "-municode",
                        here.parents[3] / "package/starter/test/runner.c", "-o", args.runner], check=True)
    test = Test(args)
    names = args.case
    if args.part:
        names = parts.chosen({name: SECONDS.get(name, 2.5) for name in names_of_cases(test)}, args.part)
    cases(test, chooser(names))
    for name in sorted(set(args.case) - test.names - set(GROUPS)):
        print(f"FAIL {name}: no such case here, nothing ran")
        test.done += 1
        test.failed.append(name)
    print(f"disk_full: {test.done - len(test.failed)} of {test.done} cases passed" +
          (f"; failed: {' '.join(test.failed)}" if test.failed else ""))
    return 1 if test.failed else 0


if __name__ == "__main__":
    sys.exit(main())
