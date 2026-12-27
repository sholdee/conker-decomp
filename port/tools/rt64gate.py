#!/usr/bin/env python3
"""Replay segments with RT64 in a hidden window, over the pipe or in the game process."""
import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
from contextlib import contextmanager
import csv
import fcntl
import os
from pathlib import Path
import re
import resource
import shutil
import signal
import struct
import subprocess
import sys
import threading
import time

from rt64compare import GRID_FLOOR, LIBRARY, ROOT, RT64, log_lines, mark, read_frames, read_grids, stop, stopped_tasks

GAME = ROOT / "port/build/cmake-clang-release/conker-rt64"
PLAY = ROOT / "port/build/rt64/conker-play"
PROBE = ROOT / "port/build/rt64/conker-gbi-probe"
PROBE_TEST = ROOT / "port/tests/test_rt64_probe.py"
ROM = ROOT / "baserom.us.z64"
SHORT = ("w3", "b1", "brt")
REFERENCES = ("the folder of your own reference recordings. The repository has none, because they hold data of the game "
              "(port/oracle/README.md says how to make one)")
KNOWN = Path(__file__).with_name("rt64gate-known.tsv")
THRESHOLD = 32
# picture.c's softwareResult stops the software draw but keeps sending commands to RT64.
SOFTWARE_STOP = re.compile(r"conker: live RT64 task \d+: software stopped at [0-9a-f]{8} \(.+\)")


def arguments(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("segments", nargs="+", help="segment names, short (w3 b1 brt), or all")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--inproc", action="store_true", default=True,
                      help="compare pictures inside the 64-bit play program (default)")
    mode.add_argument("--pipe", dest="inproc", action="store_false",
                      help="use the 32-bit game and separate presenter without comparing pictures")
    parser.add_argument("-j", "--parallel", type=int, choices=range(1, 5), default=1)
    parser.add_argument("--jobs", type=Path, default=os.getenv("CONKER_GATE_JOBS"),
                        help="segment list (default CONKER_GATE_JOBS)")
    parser.add_argument("--refs-root", type=Path, default=os.getenv("CONKER_GATE_REFS_ROOT"),
                        help="folder of the reference recordings and of the script that compares two of them "
                             "(default CONKER_GATE_REFS_ROOT)")
    parser.add_argument("--wait-timeout", type=int, default=7200, metavar="SECONDS",
                        help="maximum wait for a game slot per segment (default 7200 seconds)")
    parser.add_argument("--out", required=True, type=Path, help="fresh results directory")
    args = parser.parse_args(argv)
    if args.wait_timeout < 0:
        parser.error("--wait-timeout must be nonnegative")
    if args.jobs is None:
        parser.error("pass --jobs or set CONKER_GATE_JOBS: a text file, each line `NAME FOLDER STATES` of one reference "
                     "recording")
    if args.refs_root is None:
        parser.error(f"pass --refs-root or set CONKER_GATE_REFS_ROOT: {REFERENCES}")
    args.refs_root = args.refs_root.resolve()
    args.compare = args.refs_root / "strict-segments/tools/compare.py"
    try:
        jobs = read_jobs(args.jobs, args.refs_root)
    except (OSError, ValueError) as exc:
        parser.error(f"cannot read jobs from {args.jobs}: {exc}")
    if args.segments == ["short"]:
        args.segments = list(SHORT)
    elif args.segments == ["all"]:
        args.segments = list(jobs)
    if not args.segments or len(set(args.segments)) != len(args.segments):
        parser.error("expected a nonempty list without duplicates")
    for name in args.segments:
        if name not in jobs:
            parser.error(f"unknown segment {name!r}, choose from {' '.join(jobs)}")
    args.out = args.out.resolve()
    return args, jobs


def read_jobs(path, refs_root):
    jobs = {}
    for line in path.read_text().splitlines():
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        name, ref, frames = line.split()
        if not name.isalnum() or name in jobs or int(frames) < 1:
            raise ValueError(f"invalid job {line}")
        jobs[name] = refs_root / ref, int(frames)
    return jobs


def game_cap():
    """The machine's game limit: PORT_GAME_CAP from 1 to 16, else 4 (so that a person can use the machine)."""
    value = os.environ.get("PORT_GAME_CAP", "")
    if not value:
        return 4
    if re.fullmatch(r"[1-9]|1[0-6]", value):
        return int(value)
    print(f"rt64gate: PORT_GAME_CAP={value!r} is not 1 to 16; using 4", file=sys.stderr)
    return 4


PS = ["ps", "-eo", "stat=,comm="]  # game_count takes its lines


# These programs are not games. ps cuts a name after 15 characters: conker-gbi-probe.
NOT_GAMES = "conker-live", "conker-gbi-prob"


def game_count(lines):
    """The living games. A finished process stays in the list (state Z) until its parent collects it. In state Zl only
    its first thread ended: another one runs, and the process still holds its memory."""
    rows = [line.split()[:2] for line in lines]  # In state Z the word <defunct> follows the name.
    return sum(len(row) == 2 and (row[0][0] != "Z" or "l" in row[0]) and row[1].startswith(("conker", "c32", "c64"))
               and row[1] not in NOT_GAMES for row in rows)


@contextmanager
def game_slot(lock_path, timeout, cancelled):
    """Hold the lock from the count through exec, but release it between polls."""
    deadline = time.monotonic() + timeout
    limit = game_cap()
    while not cancelled.is_set():
        with lock_path.open() as lock:
            try:
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                remaining = deadline - time.monotonic()
                if remaining > 0:
                    cancelled.wait(min(0.1, remaining))
                if time.monotonic() >= deadline:
                    raise RuntimeError("timed out waiting for the game slot lock") from None
                continue
            count = game_count(subprocess.check_output(PS, text=True, errors="replace").splitlines())
            remaining = deadline - time.monotonic()
            if cancelled.is_set():
                break
            if count < limit:
                # A zero timeout allows one immediate attempt at each launch.
                if timeout > 0 and remaining <= 0:
                    raise RuntimeError("timed out waiting for a game slot")
                yield max(0, remaining)
                return
        if remaining <= 0:
            raise RuntimeError(f"timed out waiting for a game slot ({count} games running, limit {limit})")
        cancelled.wait(min(30, remaining))
    raise RuntimeError("interrupted")


def replay_environment(ref, frames, out):
    env = {k: v for k, v in os.environ.items() if not k.startswith(("PORT_", "CONKER_"))}
    env.update(PORT_PICTURE="1", PORT_AUDIO_MIXER="1", PORT_ORACLE_REPLAY=str(ref / "reference-prefix.orc"),
               PORT_ORACLE_AUDIO_TIMING=str(ref / "audio.bin"), PORT_ORACLE_AUDIO_CALLS=str(ref / "calls.bin"),
               PORT_ORACLE_FRAMES=str(frames), PORT_ORACLE_EEPROM=str(out / "game.eep"),
               PORT_ORACLE_OUT=str(out / "game.orc"))
    if (ref / "heap-refusals.bin").is_file():
        env["PORT_ORACLE_HEAP_REFUSALS"] = str(ref / "heap-refusals.bin")
    return env


def play(env, out, cancelled, compare_script, wait_timeout, *, inproc=True):
    # CONKER_LIVE_COMPARE selects a hidden window. Only the in-process game
    # needs this setting itself. The pipe sender still sends ordinary play packets.
    window = dict(DISPLAY=":0", SDL_VIDEODRIVER="x11", CONKER_LIVE_COMPARE=str(out))
    children = []
    try:
        with (out / "game.log").open("wb") as log:
            # The comparison script is shared across worktrees even with different jobs files.
            # Lock it read-only. Pipe launches share the segment's wait budget.
            with game_slot(compare_script, wait_timeout, cancelled) as remaining:
                if inproc:
                    game = subprocess.Popen([PLAY, ROM], stdout=log, stderr=log, env=env | window, cwd=ROOT)
                    children.append(game)
                    renderer = None
                else:
                    render = {k: v for k, v in env.items() if not k.startswith("PORT_")}
                    with (out / "rt64.log").open("wb") as gpu:
                        renderer = subprocess.Popen([RT64], stdin=subprocess.PIPE, stdout=gpu, stderr=gpu,
                                                    env=render | window, cwd=out)
                    children.append(renderer)
            if renderer is not None:
                with renderer.stdin:
                    # The companion opens this file after Vulkan setup, before reading stdin.
                    deadline = time.monotonic() + 120
                    while not (out / "frames.tsv").exists():
                        if renderer.poll() is not None:
                            return None, renderer.returncode
                        if cancelled.wait(0.1) or time.monotonic() >= deadline:
                            raise RuntimeError("interrupted or timed out waiting for the hidden window")
                    # Popen execs the game directly so ps sees its final name.
                    with game_slot(compare_script, remaining, cancelled):
                        if renderer.poll() is not None:
                            return None, renderer.returncode
                        fd = renderer.stdin.fileno()
                        game = subprocess.Popen([GAME, ROM], stdout=log, stderr=log, pass_fds=(fd,),
                                                env=dict(env, PORT_RT64_REPLAY_FD=str(fd)), cwd=ROOT)
                        children.append(game)
            deadline = time.monotonic() + 3 * 3600
            while game.poll() is None:
                if cancelled.wait(1):
                    raise RuntimeError("interrupted")
                if time.monotonic() >= deadline:
                    raise RuntimeError("game timed out")
                if renderer is not None and renderer.poll() is not None:
                    break
            if renderer is not None and game.poll() is not None and not cancelled.is_set():
                renderer.wait(timeout=60)
    finally:
        stop(children)
    return game.returncode, None if inproc else renderer.returncode


def compare(env, out, compare_script):
    native, reference = env["PORT_ORACLE_OUT"], env["PORT_ORACLE_REPLAY"]
    if not Path(native).is_file():
        return None, None
    python = [sys.executable, "-B"]
    with (out / "compare").open("w") as log:
        states = subprocess.run(python + [compare_script, native, reference], cwd=ROOT, stdout=log,
                                stderr=subprocess.STDOUT, env=dict(env, PYTHONPATH=str(ROOT / "port/oracle")))
    cmd = python + [ROOT / "port/tools/orccompare.py", reference, native]
    if "PORT_ORACLE_HEAP_REFUSALS" in env:
        cmd += ["--heap-refusals", env["PORT_ORACLE_HEAP_REFUSALS"]]
    with (out / "orccompare").open("w") as log:
        result = subprocess.run(cmd, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT)
        print(f"orccompare rc={result.returncode}", file=log)
    return states.returncode, result.returncode


def last_game_message(game):
    # port_fatal prints "conker: <reason>" before the oracle totals and stack trace.
    # Keep oracle errors too, even when the game dies before it writes any STATEs.
    last = ""
    with game.open(errors="replace") as log:
        for line in log:
            if not line.startswith("conker: ") or line.startswith("conker: picture task "):
                continue
            if SOFTWARE_STOP.fullmatch(line.rstrip("\n")):
                continue
            if re.match(r"conker: oracle: (\d+ (STATE records,|stale reads |(?:unlisted )?heap_alloc calls )"
                        r"|  unlisted call |replaying )", line):
                continue
            last = line.rstrip()
    return last


def frame_list(frames):
    return f"{len(frames)} [{','.join(map(str, sorted(frames)))}]" if frames else "0"


def picture_result(name, out, presentations=None):
    """Apply rt64compare's rule to the shown frames, independently of the STATE count."""
    try:
        rows = read_frames(out / "frames.tsv", strict=True)
        if presentations is not None and len(rows) != presentations:
            return False, f"frames.tsv has {len(rows)} rows for {presentations} presentations"
        if not rows:
            return False, "frames.tsv has no pictures to compare"
        for i, row in enumerate(rows):
            # The first presentation is the boot picture, before task 1.
            if row["frame"] != i or row["task"] != i:
                return False, f"frames.tsv expected frame and task {i}, got {row['frame']} and {row['task']}"
            if row["vi_black"]:
                return False, f"frames.tsv has no comparison for blank frame {i}"
        wanted = {row["frame"] for row in rows if row["max"] >= GRID_FLOOR}
    except (OSError, ValueError, KeyError) as exc:
        return False, f"cannot read frames.tsv: {exc}"

    # The renderer saves grids below the threshold used by mark().
    try:
        grids = read_grids(out / "grids.bin", wanted, strict=True)
    except (OSError, ValueError, struct.error) as exc:
        return False, f"cannot read grids.bin: {exc}"
    for row in rows:
        frame = row["frame"]
        if frame in wanted and (frame not in grids or max(grids[frame][3], default=-1) != row["max"]):
            return False, f"grids.bin has missing or inconsistent scores for frame {frame}"
    try:
        mark(rows, grids, THRESHOLD, min_tiles=3)
        with KNOWN.open() as file:
            known = {int(row["frame"]) for row in csv.DictReader(file, delimiter="\t") if row["segment"] == name}
    except (OSError, KeyError, ValueError, TypeError) as exc:
        return False, f"cannot compare frames.tsv with {KNOWN.name}: {exc}"
    over = {row["frame"] for row in rows if row["is_over"]}
    new = over - known
    line = (f"pictures compared={len(rows)} over{THRESHOLD}={len(over)} "
            f"known={frame_list(over & known)} new={frame_list(new)}")
    cleared = {row["frame"] for row in rows if row["frame"] in known and not row["is_over"]}
    if cleared:
        line += f" no longer over={frame_list(cleared)}"
    return not new, line


def summary(name, frames, out, game_rc, renderer_rc, compare_rc, orc_rc, *, inproc=True):
    game = out / "game.log"
    gpu = game if inproc else out / "rt64.log"
    oracle = next((line.partition("oracle: ")[2] for line in log_lines(game, "oracle: ")
                   if "STATE records," in line), "")
    stops = stopped_tasks(game)
    errors = []
    # Count the game's own messages. The oracle repeats port_fatal's reason in its totals.
    for message in log_lines(game, "conker: live RT64"):
        if SOFTWARE_STOP.fullmatch(message):
            stops.append(message)
        else:
            errors.append(message)
    errors += log_lines(game, "conker: live video pipe") + log_lines(gpu, "RT64 preview:")
    complete = log_lines(gpu, "RT64 complete tasks=")
    completion = complete[-1] if complete else "no RT64 completion"
    rendered = re.search(r"RT64 complete tasks=([1-9]\d*) presentations=([1-9]\d*) ", completion)
    exact = next(iter(log_lines(out / "compare", " exact STATEs of ")), "exact STATEs unavailable")
    first = next(iter(log_lines(out / "orccompare", "", limit=1)), "no oracle output")
    tail = (name in SHORT and orc_rc == 1 and first ==
            f"first difference: STATE record {frames}: the port stopped (complete) after {frames} STATE records; "
            f"the recording has {frames + 200}")
    matched = orc_rc == 0 and first == f"orccompare: {frames} STATE records match"
    ok = (game_rc == compare_rc == 0 and (inproc or renderer_rc == 0) and rendered is not None and not errors and
          oracle.startswith(f"{frames} STATE records,") and exact == f"{frames} exact STATEs of {frames} native"
          and (matched or tail))
    game_status = f"rc={game_rc}" if game_rc is not None else "not started"
    orc_status = f"rc={orc_rc}" if orc_rc is not None else "not run"
    program = "conker-play" if inproc else "conker-rt64"
    gpu_status = "rt64 in process" if inproc else f"rt64 rc={renderer_rc}"
    line = (f"{program} {game_status} | oracle: {oracle or 'unavailable'} | {exact} (expected {frames}) | "
            f"orccompare {orc_status} | stopped picture tasks: {len(stops)} | live RT64 errors: {len(errors)} | "
            f"{gpu_status} | {completion}")
    if not inproc:
        line += " | no pictures compared"
    elif rendered:
        tasks, presentations = map(int, rendered.groups())
        if tasks != presentations:
            ok = False
            line += f" | expected one presentation per task, got {presentations} presentations for {tasks} tasks"
        else:
            pictures_ok, pictures = picture_result(name, out, presentations)
            ok = ok and pictures_ok
            line += f" | {pictures}"
    heap = log_lines(game, "heap")
    if heap:
        line += " | heap: " + " ".join(heap)[:300]
    if tail:
        line += " | known 200-record tail"
    elif not matched:
        line += f" | {first}"
    if errors:
        line += f" | {errors[0]}"
    if game_rc is not None and (game_rc != 0 or not oracle.startswith(f"{frames} STATE records,")):
        message = last_game_message(game)
        if message and message not in line:
            line += f" | {message}"
    return ok, line


def replay(name, ref, frames, args, cancelled):
    out = args.out / name
    env = replay_environment(ref, frames, out)
    start = time.monotonic()
    try:
        shutil.copyfile(ref / "seed.eep", out / "game.eep")
        codes = play(env, out, cancelled, args.compare, args.wait_timeout, inproc=args.inproc)
        if cancelled.is_set():
            raise RuntimeError("interrupted")
        ok, line = summary(name, frames, out, *codes, *compare(env, out, args.compare), inproc=args.inproc)
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as exc:
        ok, line = False, str(exc)
    finally:
        for file in ("game.eep", "game.orc"):
            (out / file).unlink(missing_ok=True)
    result = f"{name} {time.monotonic() - start:.0f}s: {line} | {'PASS' if ok else 'FAIL'}"
    (out / "result").write_text(result + "\n")
    return ok, result


def probe(out):
    """Run the interpreter cases of conker-gbi-probe. A skipped case fails, because it tests nothing."""
    log = out / "probe.log"
    with log.open("w") as file:
        # The test limits the time of each call.
        code = subprocess.run([sys.executable, "-B", PROBE_TEST], cwd=ROOT, stdin=subprocess.DEVNULL, stdout=file,
                              stderr=subprocess.STDOUT).returncode
    last = (log.read_text(errors="replace").splitlines() or ["no output"])[-1]
    ok = code == 0 and last == "OK"
    return ok, f"conker-gbi-probe: {last} | {'PASS' if ok else 'FAIL, see probe.log'}"


def main(argv=None):
    args, jobs = arguments(argv)
    binaries = (PLAY, LIBRARY) if args.inproc else (GAME, RT64)
    for path in (*binaries, PROBE, ROM, args.compare):
        if not path.is_file():
            raise SystemExit(f"missing {path}" + (f" in {REFERENCES}" if path == args.compare else ""))
    for name in args.segments:
        if not jobs[name][0].is_dir():
            raise SystemExit(f"missing {jobs[name][0]}, the reference of {name}, in {REFERENCES}")
    # nice -n 10 and ulimit -c 0, inherited by both programs and the comparison tools.
    os.nice(10)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    cancelled = threading.Event()
    for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        signal.signal(sig, lambda *_: cancelled.set())
    if args.out.exists() and (not args.out.is_dir() or any(args.out.iterdir())):
        raise SystemExit(f"choose a new or empty output directory: {args.out}")
    args.out.mkdir(parents=True, exist_ok=True)
    with (args.out / "summary").open("x") as log, ThreadPoolExecutor(args.parallel) as pool:
        passed, line = probe(args.out)
        print(line, flush=True)
        print(line, file=log, flush=True)
        for name in args.segments:
            (args.out / name).mkdir()
        runs = [pool.submit(replay, name, *jobs[name], args, cancelled) for name in args.segments]
        for run in as_completed(runs):
            ok, line = run.result()
            print(line, flush=True)
            print(line, file=log, flush=True)
            passed &= ok
    return int(not passed or cancelled.is_set())


if __name__ == "__main__":
    sys.exit(main())
