#!/usr/bin/env python3
"""A signal at each step of the start and the end of a session of play.

    session_signals.py --launcher PROGRAM --game FAKEGAME --presenter FAKEPRESENTER --repo REPO --work DIR

SIGINT (Ctrl+C), SIGTERM and SIGHUP (the terminal closes, the desktop session ends) can come at any time. The native
launcher has one owner of SIGTERM and SIGHUP for the whole session (launcher/session_signals.h). It is in place before
the player's save, the journal and the controllers, and it goes after the last of them is closed. This test sends each
of the three signals at each step of ordinary play, which records by default and has the player's save. The script line
"signal-at STEP SIGNAL MS" makes the launcher send the signal to itself at the step STEP and then wait MS milliseconds,
as a slow step. At "save-rename" the wait is in the rename of the save's last write. Play
with --no-record has the same owner of the signals without a journal: its cases are the steps from "connected" on.
Each case requires:

  - the step came (the launcher writes "test step STEP");
  - SIGTERM and SIGHUP end the launcher by the signal;
  - the journal, where the game got a pad, has a complete header, rows 0, 1, 2 ... and every pad but the last one that
    the game got (P - 1 of P);
  - the player's save, which the player had before the session, is always there and complete: the player's image
    with the blocks that the fake game (saveevery=4) sent up to some pad. After the game ended (the steps from
    "game-ended" on) it has every block of the game.

term-overlap: the fake game sends SIGTERM at pad 25 (term=25), each journal write waits 35 ms
(journal-delay) and each rename of the save 750 ms (save-stall), with the save's own quiet interval.
Play must stop taking steps first, then the journal ends, then the save is written from the last step:
the save has the game's blocks up to the last pad that the game got, or the one before (once it stopped at
pad 50 of 69), and the journal has a row for every pad that the game got. term-no-record: the
same with --no-record (no journal), where play asks the game for each pad (poll mode). answer-row:
SIGTERM just after the game answered pad 20 ("signal-at answer"), after the blocks 0 to 3 that the save
holds back until all four came: the journal still has that boundary's row. answer-row-nosave: the same
with --record and no player's save, so that the signal's end does not wait for a save's last write.

slow-row: each journal write takes 3 s, and the signal comes while the game has not answered pad 20 yet ("signal-at
pad-sent"). The boundary of that answer waits for its own row. The wait for the answer and the wait for the journal
share one time limit: the save's last write ("test end save") starts at most 10 s after the signal, on Windows 3 s (20 s
on Linux before the repair).

One more case, save-stalled: each rename of the save waits 20 s, as a disk that does not answer, and SIGTERM comes at
"game-ended", while the save's last write waits, before play gives the recording's Ctrl+C handler back. After 5 s
the save says that the disk does not answer and that Ctrl+C ends the wait. The test then sends a second SIGTERM, which
changes nothing, and Ctrl+C: the launcher must end by SIGTERM within 4 s, not after the 20 s (before the repair,
the recording's Ctrl+C handler came back over the save's).

output-open tests this script: a launcher that hangs with its output open must end at the script's time limit.


Windows (the Windows Python under Wine, as play_compare) has no such signals. There the end of the session is the close
of the console (CLOSE: CtrlRoutine runs in a new thread of the launcher, as Windows starts it) and a logoff (LOGOFF:
WM_QUERYENDSESSION and WM_ENDSESSION to the session's hidden window, see wine_window.py). Both end the launcher with
0xC000013A. The cases of the end's order have a logoff. save-stalled has no such signal, because Windows ends the launcher after 5 s then: the game ends as
usual, and Ctrl+C ends the wait for the save.

The packages and the fake children are those of compare_play.py. Without the ROM the test ends with 77 (skipped).
"""
import argparse
import os
from pathlib import Path
import signal
import subprocess
import sys
import threading
import time

sys.path.insert(0, str(Path(__file__).resolve().parent))
import compare_play  # noqa: E402
from compare_play import Case, NO_SOUND, STEADY, WINDOWS  # noqa: E402
from journal_queue import journal, later_blocks, rows  # noqa: E402

# The steps of play (signals::test_step) in their order. A signal before "first-boundary" comes before the game got a pad.
STEPS = ["start", "save-opened", "journal-opened", "controllers", "connect", "connected", "first-boundary",
         "game-ended", "journal-closed", "save-rename", "save-closed"]
SIGNALS = ["CLOSE", "LOGOFF"] if WINDOWS else ["SIGINT", "SIGTERM", "SIGHUP"]
WAIT_MS = 500
FRAMES = 40
# The player's save before the session: blank, with one slot that the fake game does not write.
START = bytes(b"\xff" * 1600 + b"\x5a" * 8 + b"\xff" * 440)
ENDED = STEPS.index("game-ended")
NO_RECORD_STEPS = ["connected", "game-ended", "save-rename", "save-closed"]


def ends(name, step=None, record=True):
    """The statuses of the end by a signal. Ctrl+C at `step`: 0, because play closes the recording, or the game ended
    before. Without a recording that began, Ctrl+C ends play with 130, as in Python."""
    if name == "SIGINT":
        return (130,) if step in ("start", "save-opened") or (not record and step == "connected") else (0,)
    if WINDOWS:
        return (0xC000013A,)  # STATUS_CONTROL_C_EXIT
    number = getattr(signal, name)
    return (-number, 128 + number)


def check(root, out, step, name, record=True):
    """The problems of one case."""
    problems = []
    stderr = (root / "stderr.txt").read_text(encoding="utf-8", errors="replace")
    if f"test step {step}\n" not in stderr:
        problems.append(f"the step {step} did not come")
    status = out["status"]
    if status not in ends(name, step, record):
        problems.append(f"status {status}, not the end by {name}")
    pads = root / "children.log.pad"
    got = len(pads.read_bytes().splitlines()) if pads.is_file() else 0
    path = journal(root)
    header, kept = rows(root) if path else (False, [])
    confirmed = kept[-1]["pad_count"] if kept else 0
    print(f"     {step} {name}: status {status}, the game got {got} pads, the journal holds "
          f"{confirmed}")
    if not record:
        if path is not None:
            problems.append("a journal in play with --no-record")
    elif got and path is None:
        # Also after Ctrl+C: a recording with confirmed input keeps its journal.
        problems.append(f"no journal, and the game got {got} pads")
    if path is not None and got:
        if not header:
            problems.append("the journal has no complete header")
        if [row["pad_count"] for row in kept] != list(range(len(kept))):
            problems.append("the journal's rows are not 0, 1, 2 ...")
        if confirmed < got - 1:
            problems.append(f"the journal holds {confirmed} of the {got} pads that the game got")
    save = root / ("config" if WINDOWS else "data") / "sloprano64/sloprano64-us.eep"
    if not save.is_file():
        left = sorted(p.name for p in save.parent.iterdir()) if save.parent.is_dir() else []
        problems.append(f"the player's save is gone; its folder has {left}")
    else:
        data = save.read_bytes()
        match = [k for k in range(got + 2) if later_blocks(START, k, first=0) == data]
        if not match:
            problems.append("the player's save is not the player's image with the game's blocks up to a pad")
        elif STEPS.index(step) >= ENDED and later_blocks(START, got, first=0) != data:
            problems.append(f"the player's save has the game's blocks up to pad {match[-1]}, not all {got}")
    return problems


def ctrl_c(process):
    """Ctrl+C for the launcher alone. Windows: CtrlRoutine in a new thread of it, as Windows does it for a console."""
    if not WINDOWS:
        process.send_signal(signal.SIGINT)
        return
    import ctypes
    from ctypes import wintypes
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.GetModuleHandleW.restype = wintypes.HMODULE
    kernel.GetProcAddress.argtypes, kernel.GetProcAddress.restype = (wintypes.HMODULE, ctypes.c_char_p), ctypes.c_void_p
    kernel.CreateRemoteThread.argtypes = (wintypes.HANDLE, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p,
                                          ctypes.c_void_p, wintypes.DWORD, ctypes.c_void_p)
    kernel.CreateRemoteThread.restype = wintypes.HANDLE
    routine = kernel.GetProcAddress(kernel.GetModuleHandleW("kernelbase.dll"), b"CtrlRoutine")
    # The parameter is CTRL_C_EVENT, 0. The system's modules have the same address in every process.
    thread = kernel.CreateRemoteThread(int(process._handle), None, 0, routine, None, 0, None)
    if not thread:
        raise ctypes.WinError(ctypes.get_last_error())
    kernel.CloseHandle.argtypes = (wintypes.HANDLE,)
    kernel.CloseHandle(thread)


# The cases of the end's order: name, the launcher's words, the script, the fake game, the least pads that the game
# gets, and whether the player's save takes part.
# Windows: a logoff in place of SIGTERM.
ANSWER = f"signal-at answer {'LOGOFF' if WINDOWS else 'SIGTERM'} {WAIT_MS}\n"
TERM = "logoff" if WINDOWS else "term"
ORDER_CASES = [
    ("term-overlap", [], "journal-delay 35\nsave-stall 750\n", f"frames=1000,{TERM}=25,saveevery=4", 25, True),
    ("term-no-record", ["--no-record"], "save-stall 750\n", f"frames=100000,{TERM}=25,saveevery=4", 25, True),
    ("answer-row", [], ANSWER, f"frames={FRAMES},saveevery=4", 20, True),
    ("answer-row-nosave", ["--record", "rec", "--fast"], ANSWER, f"frames={FRAMES}", 20, False),
]


def run_order(command, tools, work, rom, name):
    """One of ORDER_CASES. Returns the problems."""
    words, script, game, least, saved = next(case[1:] for case in ORDER_CASES if case[0] == name)
    case = Case(name, words, script=STEADY + script, game=game, settings=NO_SOUND if saved else None,
                save=START if saved else None, posix=True)
    out = compare_play.run_side(case, "native", command, tools, work, rom, {})
    root = work / case.name / "native"
    problems = []
    pads = root / "children.log.pad"
    got = len(pads.read_bytes().splitlines()) if pads.is_file() else 0
    header, kept = rows(root) if journal(root) else (False, [])
    confirmed = kept[-1]["pad_count"] if kept else 0
    save = root / ("config" if WINDOWS else "data") / "sloprano64/sloprano64-us.eep"
    data = save.read_bytes() if save.is_file() else b""
    match = [k for k in range(got + 2) if later_blocks(START, k, first=0) == data]
    print(f"     {name}: status {out['status']}, the game got {got} pads, the journal holds {confirmed}, the save "
          f"has the blocks up to {match[-1] if match else 'none'}")
    if out["status"] not in ends("SIGTERM"):
        problems.append(f"status {out['status']}, not the end by the signal")
    if got < least:
        problems.append(f"the game got {got} pads, fewer than {least}")
    elif got > least + 2:
        problems.append(f"the game got {got} pads: play went on after the signal at pad {least}")
    if "--no-record" in words:
        if journal(root):
            problems.append("a journal in play with --no-record")
    elif not header or confirmed != got:
        # Play stopped at a boundary whose row is queued: the journal has every pad that the game got.
        problems.append(f"the journal holds {confirmed} of the {got} pads that the game got (header {header})")
    if not saved:
        pass
    elif not match:
        problems.append("the player's save is not the player's image with the game's blocks up to a pad")
    elif match[-1] < got - 1:
        problems.append(f"the player's save has the blocks up to pad {match[-1]}, not up to pad {got - 1} or {got}")
    return problems


RUN_LIMIT = 120  # seconds for one launcher


def run_watched(args, options, on_line, limit=RUN_LIMIT, rest=10):
    """subprocess.run for run_side(), with on_line(process, line) for each line of stderr. It kills a launcher that did
    not end after `limit` seconds, also when the launcher or a child of it keeps its output open: both outputs have a
    reader of their own, and after the end each gets `rest` seconds more. Returns the result and the time of the end."""
    options.pop("timeout", None)
    process = subprocess.Popen(args, **options)
    outputs = bytearray(), bytearray()

    def read(stream, kept, on_line):
        for line in iter(stream.readline, b""):
            kept.extend(line)
            on_line(process, line)

    readers = [threading.Thread(target=read, args=given, daemon=True) for given in
               ((process.stdout, outputs[0], lambda process, line: None), (process.stderr, outputs[1], on_line))]
    for reader in readers:
        reader.start()
    try:
        process.wait(timeout=limit)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()
    end = time.monotonic()
    for reader in readers:
        reader.join(rest)
    return subprocess.CompletedProcess(args, process.returncode, *map(bytes, outputs)), end


def run_output_open(command, tools, work, rom):
    """output-open: run_watched() itself, with a program in place of the launcher that hangs, and whose child keeps
    both outputs open. The limit of 2 s must end it. Returns the problems."""
    child = "import time; time.sleep(25)"
    program = ("import subprocess, sys, time\n"
               f"subprocess.Popen([sys.executable, '-c', {child!r}], stdout=sys.stdout, stderr=sys.stderr)\n"
               "print('hangs', file=sys.stderr, flush=True)\ntime.sleep(25)\n")
    lines = []
    began = time.monotonic()
    result, _ = run_watched([sys.executable, "-c", program], {"stdout": subprocess.PIPE, "stderr": subprocess.PIPE},
                            lambda process, line: lines.append(line.strip()), limit=2, rest=1)
    waited = time.monotonic() - began
    print(f"     output-open: status {result.returncode} after {waited:.1f} s")
    problems = []
    if lines != [b"hangs"] or result.stderr.strip() != b"hangs":
        problems.append(f"the lines {lines}, not the program's one line")
    if result.returncode == 0 or waited > 15:
        problems.append(f"the limit of 2 s did not end the program: status {result.returncode} after {waited:.1f} s")
    return problems


# The most time that the end gives the game's answer and the journal's rows together, before the save's last write
# (signals::END_WAIT_SECONDS). Windows ends a program 5 s after a logoff.
END_WAIT = 3 if WINDOWS else 10
# Room for a busy computer. Two limits one after the other, the error that slow-row finds, take END_WAIT s more.
ROOM = 1 if WINDOWS else 3


def run_slow_row(command, tools, work, rom):
    """slow-row: each journal write takes 3 s, and the signal comes while the game has not answered pad 20 yet. The
    boundary of that answer waits for its own row, behind the rows that wait. The answer and the journal share one
    time limit: the save's last write starts at most END_WAIT s after the signal (20 s before the repair).
    Returns the problems."""
    signal_name = "LOGOFF" if WINDOWS else "SIGTERM"
    case = Case("slow-row", [], script=STEADY + f"journal-delay 3000\nsignal-at pad-sent {signal_name} 300\n",
                game="frames=1000,saveevery=4", settings=NO_SOUND, save=START, posix=True)
    times = {}

    def on_line(process, line):
        for mark in (b"test step pad-sent", b"test end save"):
            if line.startswith(mark) and mark not in times:
                times[mark] = time.monotonic()

    def popen(args, **options):
        return run_watched(args, options, on_line)[0]

    real = compare_play.subprocess.run
    compare_play.subprocess.run = popen
    try:
        out = compare_play.run_side(case, "native", command, tools, work, rom, {})
    finally:
        compare_play.subprocess.run = real
    sent, save = times.get(b"test step pad-sent"), times.get(b"test end save")
    if sent is None or save is None:
        return [f"the step pad-sent or the end's save did not come (status {out['status']})"]
    waited = save - sent
    print(f"     slow-row: status {out['status']}, the save's last write started {waited:.1f} s after the signal")
    problems = []
    if out["status"] not in ends("SIGTERM"):
        problems.append(f"status {out['status']}, not the end by the signal")
    if waited > END_WAIT + ROOM:
        problems.append(f"the save's last write came {waited:.1f} s after the signal, not within {END_WAIT + ROOM} s")
    if not journal(root := work / case.name / "native") or not rows(root)[0]:
        problems.append("no journal with a complete header")
    return problems


def run_stalled(command, tools, work, rom):
    """save-stalled: Ctrl+C after SIGTERM (Windows: after the usual end) while the save's last write waits for the disk.
    Returns the problems."""
    step = "none CLOSE" if WINDOWS else "game-ended SIGTERM"  # no step has the name none
    case = Case("save-stalled", [], script=STEADY + f"signal-at {step} {WAIT_MS}\nsave-stall 20000\n",
                game=f"frames={FRAMES},saveevery=4", settings=NO_SOUND, save=START, posix=True)
    times = {}

    def on_line(process, line):
        if b"The disk does not answer" in line and "ctrl_c" not in times:
            # A second SIGTERM first: the end goes on and waits; only Ctrl+C gives up.
            if not WINDOWS:
                process.send_signal(signal.SIGTERM)
                time.sleep(0.5)
            times["alive"] = process.poll() is None
            times["ctrl_c"] = time.monotonic()
            ctrl_c(process)

    def popen(args, **options):
        options.pop("preexec_fn", None)
        if args and args[0] == "bwrap":  # Ctrl+C must reach the launcher itself
            args = args[args.index("--") + 1:]
        result, times["end"] = run_watched(args, options, on_line)
        return result

    real = compare_play.subprocess.run
    compare_play.subprocess.run = popen
    try:
        out = compare_play.run_side(case, "native", command, tools, work, rom, {})
    finally:
        compare_play.subprocess.run = real
    problems = []
    if "ctrl_c" not in times:
        return [f"the save never said that the disk does not answer (status {out['status']})"]
    if not times["alive"]:
        problems.append("a second SIGTERM ended the launcher before Ctrl+C")
    waited = times["end"] - times["ctrl_c"]
    print(f"     save-stalled: status {out['status']}, the launcher ended {waited:.1f} s after Ctrl+C")
    if waited >= 8:  # usually 0.5 s; an end that waited for the disk took 35 s
        problems.append(f"the launcher ended {waited:.1f} s after Ctrl+C, not within 8 s: Ctrl+C did not end the wait")
    if WINDOWS:
        if out["status"] != 1:
            problems.append(f"status {out['status']}, not 1 for a lost save")
    elif out["status"] not in (-signal.SIGTERM, 128 + signal.SIGTERM):
        problems.append(f"status {out['status']}, not the end by SIGTERM")
    save = work / case.name / "native" / ("config" if WINDOWS else "data") / "sloprano64/sloprano64-us.eep"
    if not save.is_file() or save.read_bytes() != START:
        problems.append("the player's save is not the player's image of before the session")
    return problems


def main():
    if not WINDOWS:
        # As in compare_play.py: a shell can start this in the background with SIGINT ignored, and the launcher then
        # keeps the ignore where it has no handler of its own.
        signal.signal(signal.SIGINT, signal.default_int_handler)
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--launcher", type=Path, required=True)
    p.add_argument("--game", type=Path, required=True)
    p.add_argument("--presenter", type=Path, required=True)
    p.add_argument("--repo", type=Path, required=True)
    p.add_argument("--work", type=Path, required=True)
    p.add_argument("--rom", type=Path, default=os.environ.get("CONKER_TEST_ROM"))
    p.add_argument("--wine", action="store_true", help="a Windows launcher without the Windows Python: skip")
    p.add_argument("--only", help="run only the cases whose name has this text")
    args = p.parse_args()
    if args.wine:
        print("session_signals: needs the Windows Python (PORT_WIN_PYTHON); skipped")
        return 77
    repo = args.repo.resolve()
    rom = (args.rom or repo / "baserom.us.z64").resolve()
    if not rom.is_file():
        print(f"session_signals: no ROM at {rom}; skipped")
        return 77
    work = args.work.resolve()
    commands, tools = compare_play.copy_package(repo, work, args.launcher.resolve(), args.presenter.resolve(),
                                                args.game.resolve())
    failed, run = [], 0
    cases = [(step, number, True) for step in STEPS for number in SIGNALS]
    cases += [(step, number, False) for step in NO_RECORD_STEPS for number in SIGNALS]
    for step, number, record in cases:
        name = f"{step}-{number}" + ("" if record else "-norecord")
        if args.only and args.only not in name:
            continue
        run += 1
        case = Case(name, [] if record else ["--no-record"],
                    script=STEADY + f"signal-at {step} {number} {WAIT_MS}\n",
                    game=f"frames={FRAMES},saveevery=4", settings=NO_SOUND, save=START, posix=True)
        out = compare_play.run_side(case, "native", commands["native"], tools, work, rom, {})
        problems = check(work / name / "native", out, step, number, record)
        if problems:
            failed.append(name)
            print(f"FAIL {name}:\n  " + "\n  ".join(problems))
        else:
            print(f"ok   {name}")
    others = [("slow-row", run_slow_row), ("save-stalled", run_stalled), ("output-open", run_output_open)]
    for name, run_one in [(case[0], run_order) for case in ORDER_CASES] + others:
        if args.only and args.only not in name:
            continue
        run += 1
        problems = run_one(commands["native"], tools, work, rom, *([name] if run_one is run_order else []))
        if problems:
            failed.append(name)
            print(f"FAIL {name}:\n  " + "\n  ".join(problems))
        else:
            print(f"ok   {name}")
    print(f"session_signals: {run - len(failed)} of {run} cases passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
