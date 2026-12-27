#!/usr/bin/env python3
"""The picture check: the 32-bit and the 64-bit game draw the same software pictures.

`run` replays each segment in the 32-bit and the 64-bit Clang Release game with PORT_PICTURE_HASH (one hash of each
framebuffer after each graphics task, port/src/replay/picturehash.h), then compares the two runs. `compare` compares two
run folders that `run` made. Each segment gives one line: PASS, or FAIL with the first differing picture, the
range of differing pictures around it, and the listed cause from piccompare-known.tsv if there is one.

A task's picture differs when a framebuffer's hash differs between the widths and that framebuffer changed in the
task in at least one run. A listed row covers such pictures only if it is at most MARGIN tasks wider than the
pictures that differ in it. A task that stops at one width with another reason than at the other always fails
(the "picture task N:" lines of the game logs). An incomplete run, a run without pictures (screen size 0, a missing
framebuffer, too few different hashes), and two runs of other builds never pass."""
import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import csv
import fcntl
import gzip
import hashlib
import json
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

from rt64compare import ROOT, die_with_parent, stop
from rt64gate import PS, REFERENCES, game_cap, game_count, read_jobs, replay_environment

BUILDS = {32: ROOT / "port/build/cmake-clang-release", 64: ROOT / "port/build/cmake-clang-release-64"}
ROM = ROOT / "baserom.us.z64"
SHORT = ("brt", "b1", "w3")  # the longest first, because the starts are START_GAP seconds apart
KNOWN = Path(__file__).with_name("piccompare-known.tsv")
HEADER = struct.Struct("<4sIII")
RECORD = struct.Struct("<IIIIQQ")
GAP = 3  # differing tasks at most this far apart form one range
MARGIN = 2  # a listed row may reach this many tasks past the first and the last picture that differs in it
DISTINCT = 4  # a run needs at least one different framebuffer hash for each DISTINCT tasks
BUILD_JOBS = 6  # the machine's limit for one build
START_GAP = 20  # seconds between two game starts of this tool, so that the count sees the last start
TASK_LINE = re.compile(r"conker: picture task (\d+): (.+?) at [0-9a-f]{8} ")


class RunError(Exception):
    pass


def read_hashes(path):
    """The records of a hash file: (task, state, size, hash0, hash1). Raises RunError if the file is not whole."""
    try:
        data = Path(path).read_bytes()
    except OSError as exc:
        raise RunError(f"cannot read {path}: {exc.strerror}") from None
    if len(data) < HEADER.size:
        raise RunError(f"{path} has no header")
    magic, size, bits, _ = HEADER.unpack_from(data)
    if magic != b"NPH1" or size != RECORD.size or bits not in (32, 64):
        raise RunError(f"{path} has a wrong header")
    body = len(data) - HEADER.size
    if body == 0:
        raise RunError(f"{path} has no records")
    if body % RECORD.size:
        raise RunError(f"{path} ends inside a record")
    records = []
    for i, (task, state, screen, _, hash0, hash1) in enumerate(RECORD.iter_unpack(data[HEADER.size:])):
        if task != i + 1:
            raise RunError(f"{path} record {i} has task {task}")
        records.append((task, state, screen, hash0, hash1))
    return bits, records


def read_log(path):
    """The stop reason of each picture task ("end" for a complete list) and the log's STATE line."""
    reasons, state = {}, None
    if not path.exists():
        path = path.with_name(path.name + ".gz")
    if not path.exists():
        raise RunError(f"no game log {path}")
    opener = gzip.open if path.suffix == ".gz" else open
    with opener(path, "rt", errors="replace") as file:
        for line in file:
            match = TASK_LINE.match(line)
            if match:
                reasons[int(match[1])] = match[2]
            elif state is None and line.startswith("conker: oracle: ") and " STATE records," in line:
                state = line[len("conker: oracle: "):].split()[0]
    return reasons, state


def load_run(folder):
    folder = Path(folder)
    try:
        meta = json.loads((folder / "run.json").read_text())
    except (OSError, ValueError) as exc:
        raise RunError(f"cannot read {folder / 'run.json'}: {exc}") from None
    if meta.get("rc") != 0:
        raise RunError(f"{folder.name}: the game ended with status {meta.get('rc')}")
    if not meta.get("replay_ok"):
        raise RunError(f"{folder.name}: the replay does not match its recording: {meta.get('replay', '?')}")
    bits, records = read_hashes(folder / "hash.bin")
    if bits != meta.get("width"):
        raise RunError(f"{folder.name}: hash file of {bits} bits in a run of {meta.get('width')} bits")
    reasons, state = read_log(folder / "game.log")
    if state != str(meta.get("frames")):
        raise RunError(f"{folder.name}: the log has {state} STATE records, expected {meta.get('frames')}")
    if not reasons or max(reasons) != len(records):
        raise RunError(f"{folder.name}: {len(records)} hash records, but the log's last picture task is "
                       f"{max(reasons) if reasons else 'missing'}")
    for task, _, screen, hash0, hash1 in records:
        if not screen >> 16 or not screen & 0xffff:
            raise RunError(f"{folder.name}: task {task} has screen size 0")
        if not hash0 or not hash1:
            raise RunError(f"{folder.name}: task {task} has no framebuffer")
    distinct = len({r[3] for r in records} | {r[4] for r in records})
    if distinct * DISTINCT < len(records):
        raise RunError(f"{folder.name}: only {distinct} different framebuffer hashes in {len(records)} tasks")
    return meta, records, reasons


def ranges(tasks, gap=GAP):
    out = []
    for task in tasks:
        if out and task - out[-1][1] <= gap:
            out[-1][1] = task
            out[-1][2] += 1
        else:
            out.append([task, task, 1])
    return out


def read_known(path, segment, recording):
    rows = []
    with Path(path).open(newline="") as file:
        for row in csv.DictReader(file, delimiter="\t"):
            if row["segment"] == segment and row["recording"] == recording:
                first, last = int(row["first"]), int(row["last"])
                if first < 1 or last < first or not row["group"].isdigit() or not row["proof"]:
                    raise ValueError(f"invalid row {row}")
                rows.append((first, last, row["group"], row["proof"]))
    return rows


def differences(records32, records64, reasons32, reasons64):
    """Differing pictures {task: (state, what)} and differing stops {task: (state, what)}. Raises RunError when the
    runs do not fit together."""
    if len(records32) != len(records64):
        raise RunError(f"the runs have {len(records32)} and {len(records64)} picture tasks")
    found, stops = {}, {}
    previous = None
    for a, b in zip(records32, records64):
        task = a[0]
        if a[1] != b[1]:
            raise RunError(f"task {task}: STATE {a[1]} at 32 bits, {b[1]} at 64 bits")
        if a[2] != b[2]:
            raise RunError(f"task {task}: screen size {a[2]:08x} at 32 bits, {b[2]:08x} at 64 bits")
        what = []
        for slot in (0, 1):
            changed = previous is None or a[3 + slot] != previous[0][3 + slot] or b[3 + slot] != previous[1][3 + slot]
            if a[3 + slot] != b[3 + slot] and changed:
                what.append(f"framebuffer {slot}")
        r32, r64 = reasons32.get(task), reasons64.get(task)
        if r32 != r64:
            stops[task] = (a[1], f"stop: {r32!r} at 32 bits, {r64!r} at 64 bits")
        if what:
            found[task] = (a[1], ", ".join(what))
        previous = a, b
    return found, stops


def compare(run32, run64, known_path=KNOWN):
    """Returns (ok, line)."""
    try:
        meta32, records32, reasons32 = load_run(run32)
        meta64, records64, reasons64 = load_run(run64)
        if (meta32["width"], meta64["width"]) != (32, 64):
            raise RunError(f"expected a 32-bit and a 64-bit run, got {meta32['width']} and {meta64['width']}")
        for key in ("segment", "recording", "frames", "commit", "build_commit"):
            if meta32.get(key) != meta64.get(key):
                raise RunError(f"the runs have other {key}: {meta32.get(key)} and {meta64.get(key)}")
        if not meta32.get("build_commit") or meta32["build_commit"] != meta32.get("commit"):
            raise RunError(f"the programs were not built from the commit of the runs ({meta32.get('build_commit')})")
        segment = meta32["segment"]
        known = read_known(known_path, segment, meta32["recording"])
        found, stops = differences(records32, records64, reasons32, reasons64)
    except (RunError, OSError, KeyError, ValueError) as exc:
        return False, f"FAIL: {exc}"
    listed = {task: row for task in found for row in known if row[0] <= task <= row[1]}
    new = sorted(task for task in found if task not in listed)
    notes, wide = [], []
    for first, last, group, _ in known:
        inside = [task for task in found if first <= task <= last]
        if not inside:
            notes.append(f"note: listed group {group} tasks {first} to {last} no longer differ")
        elif min(inside) - first > MARGIN or last - max(inside) > MARGIN:
            wide.append(f"listed group {group} tasks {first} to {last} is wider than its pictures "
                        f"{min(inside)} to {max(inside)} (margin {MARGIN})")
        elif len(ranges(sorted(inside))) > 1:
            gaps = ", ".join(f"{a} to {b}" for a, b, _ in ranges(sorted(inside)))
            wide.append(f"listed group {group} tasks {first} to {last} holds pictures with gaps over {GAP} tasks "
                        f"({gaps})")
    pictures = len(records32)
    if not new and not stops and not wide:
        line = f"PASS: {pictures} pictures compared, {len(found)} differ, all listed"
        groups = sorted({listed[task][2] for task in found}, key=int)
        if groups:
            line += f" (group {', '.join(groups)})"
    else:
        line = f"FAIL: {pictures} pictures compared, {len(found)} differ, {len(new)} not listed"
        if stops:
            task = min(stops)
            line += f", {len(stops)} stops differ. First stop: task {task} (STATE {stops[task][0]}), {stops[task][1]}"
        if new:
            first = new[0]
            state, what = found[first]
            line += f". First not listed: task {first} (STATE {state}), {what}"
        if wide:
            line += ". " + "; ".join(wide)
        parts = []
        for start, end, count in ranges(sorted(found))[:12]:
            tasks = [t for t in found if start <= t <= end]
            rows = {listed[t] for t in tasks if t in listed}
            groups = sorted({row[2] for row in rows}, key=int)
            cause = f"listed: group {', '.join(groups)}" if all(t in listed for t in tasks) else "not listed"
            parts.append(f"tasks {start} to {end} ({count}): {cause}")
        if parts:
            line += ". Ranges: " + "; ".join(parts)
    if notes:
        line += ". " + "; ".join(notes)
    return line.startswith("PASS"), line


# The run.


def recording_id(ref):
    digest = hashlib.sha256()
    with (ref / "reference-prefix.orc").open("rb") as file:
        for block in iter(lambda: file.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()[:16]


def file_sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def replay_check(env, out, frames, segment):
    """orccompare of the native recording against the reference. The short segments end 200 records before their
    recording (as in rt64gate.py)."""
    reference, native = env["PORT_ORACLE_REPLAY"], env["PORT_ORACLE_OUT"]
    if not Path(native).is_file():
        return False, "no native recording"
    cmd = [sys.executable, "-B", str(ROOT / "port/tools/orccompare.py"), reference, native]
    if "PORT_ORACLE_HEAP_REFUSALS" in env:
        cmd += ["--heap-refusals", env["PORT_ORACLE_HEAP_REFUSALS"]]
    result = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                            errors="replace")
    first = (result.stdout.splitlines() or ["no output"])[0]
    matched = result.returncode == 0 and first == f"orccompare: {frames} STATE records match"
    tail = (segment in SHORT and result.returncode == 1 and first ==
            f"first difference: STATE record {frames}: the port stopped (complete) after {frames} STATE records; "
            f"the recording has {frames + 200}")
    return matched or tail, first


def wait_for(path, cancelled, timeout):
    deadline = time.monotonic() + timeout
    while path is not None and path.exists():
        if time.monotonic() >= deadline:
            raise RuntimeError(f"timed out waiting for {path} to go")
        if cancelled.wait(10):
            raise RuntimeError("interrupted")


def count_games(command):
    """The number of running games: the output of command (a script of the reference folder) or, without it, the count
    of rt64gate.py (living processes whose names start with conker, c32 or c64)."""
    if command is not None:
        return int(subprocess.run([str(command)], stdout=subprocess.PIPE, text=True, check=True).stdout.split()[0])
    return game_count(subprocess.check_output(PS, text=True, errors="replace").splitlines())


def start_game(argv, log, env, args, cancelled):
    """Start one game when the wait file is absent and the machine runs fewer games than PORT_GAME_CAP. The lock is
    the one of rt64gate.py. It is held START_GAP seconds after the start, so that the next count sees this game."""
    deadline = time.monotonic() + args.wait_timeout
    limit = game_cap()
    while True:
        wait_for(args.wait_file, cancelled, max(0, deadline - time.monotonic()))
        with args.lock.open() as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            try:
                if (args.wait_file is None or not args.wait_file.exists()) and count_games(args.count) < limit:
                    if cancelled.is_set():
                        raise RuntimeError("interrupted")
                    game = subprocess.Popen(argv, stdout=log, stderr=log, env=env, cwd=ROOT,
                                            preexec_fn=die_with_parent)
                    cancelled.wait(START_GAP)
                    return game
            finally:
                fcntl.flock(lock, fcntl.LOCK_UN)
        if time.monotonic() >= deadline:
            raise RuntimeError(f"timed out waiting for a game slot (limit {limit})")
        if cancelled.wait(30):
            raise RuntimeError("interrupted")


def replay(segment, width, ref, frames, args, cancelled, build):
    out = args.out / segment / str(width)
    meta = dict(segment=segment, width=width, frames=frames, recording=None, commit=build["commit"],
                build_commit=build["build_commit"], binary=build["binary"][width], rc=None, replay_ok=False)
    start = time.monotonic()
    game = None
    try:
        out.mkdir(parents=True)
        if cancelled.is_set():
            raise RuntimeError("not started: the run was stopped")
        meta["recording"] = recording_id(ref)
        env = replay_environment(ref, frames, out)
        env.update(PORT_PICTURE_HASH=str(out / "hash.bin"), SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
        shutil.copyfile(ref / "seed.eep", out / "game.eep")
        with (out / "game.log").open("wb") as log:
            game = start_game([args.games[width], ROM], log, env, args, cancelled)
            deadline = time.monotonic() + 4 * 3600
            while game.poll() is None:
                if cancelled.wait(1):
                    raise RuntimeError("interrupted")
                if time.monotonic() >= deadline:
                    raise RuntimeError("game timed out")
        meta["rc"] = game.returncode
        meta["replay_ok"], meta["replay"] = replay_check(env, out, frames, segment)
        if file_sha(args.games[width]) != meta["binary"]:
            raise RuntimeError("the program changed during the run")
    except Exception as exc:  # every failure of one run stops the others: no next segment starts
        meta["error"] = f"{type(exc).__name__}: {exc}"
        cancelled.set()
    finally:
        if game is not None:
            stop([game])
        for name in ("game.eep", "game.orc"):
            (out / name).unlink(missing_ok=True)
        meta["seconds"] = round(time.monotonic() - start)
        if out.is_dir():
            (out / "run.json").write_text(json.dumps(meta, indent=1) + "\n")
            if (out / "game.log").exists():
                subprocess.run(["gzip", "-f", str(out / "game.log")], check=False)
    return segment, width, meta.get("error")


def tree_source(tree):
    """The source folder that a CMake build tree was configured for (CMAKE_HOME_DIRECTORY), or None."""
    try:
        for line in (Path(tree) / "CMakeCache.txt").read_text(errors="replace").splitlines():
            if line.startswith("CMAKE_HOME_DIRECTORY:"):
                return Path(line.split("=", 1)[1]).resolve()
    except OSError:
        pass
    return None


def build_identity(args):
    """The commit of the worktree, and the commit that both programs are built from. Each tree must be configured
    for this worktree's port folder. The tool deletes conker in both trees and builds it again: ninja then links it
    from objects that are current for the worktree. So, with no change to tracked files, the programs come from the
    commit, also when somebody copied another program into a tree."""
    git = lambda *a: subprocess.run(["git", *a], cwd=ROOT, stdout=subprocess.PIPE, text=True).stdout.strip()
    commit = git("rev-parse", "HEAD")
    # The build globs source folders (src/asm/*.c and others), so an untracked source file can enter the programs too.
    status = git("status", "--porcelain", "--untracked-files=all", "--", "port", "conker").splitlines()
    problems = []
    if git("status", "--porcelain", "--untracked-files=no"):
        problems.append("the worktree has changes to tracked files")
    if any(line.startswith("??") for line in status):
        problems.append("port/ or conker/ has untracked files: "
                        + ", ".join(line[3:] for line in status if line.startswith("??"))[:300])
    for width, tree in args.trees.items():
        if args.no_build_check or problems:
            continue
        if tree_source(tree) != (ROOT / "port").resolve():
            problems.append(f"the {width}-bit tree {tree} is configured for {tree_source(tree)}, not for {ROOT / 'port'}")
            continue
        args.games[width].unlink(missing_ok=True)
        result = subprocess.run(["nice", "-n", "10", str(ROOT / "port/toolchain/run.sh"), "cmake", "--build", str(tree),
                                 "--target", "conker", "--parallel", str(BUILD_JOBS)], cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True)
        if result.returncode != 0 or not args.games[width].is_file():
            problems.append(f"the build of conker in {tree} failed: {result.stdout.splitlines()[-1:]}")
    build_commit = None if problems or args.no_build_check else commit
    binary = {width: file_sha(game) if game.is_file() else None for width, game in args.games.items()}
    return dict(commit=commit, build_commit=build_commit, binary=binary), problems


def run(args):
    jobs = read_jobs(args.jobs, args.refs_root)
    segments = list(SHORT) if args.segments == ["short"] else list(jobs) if args.segments == ["all"] else args.segments
    for name in segments:
        if name not in jobs:
            raise SystemExit(f"unknown segment {name!r}, choose from {' '.join(jobs)}")
    for path in (ROM, args.lock):
        if not path.is_file():
            raise SystemExit(f"missing {path}" + (f" in {REFERENCES}" if path == args.lock else ""))
    for name in segments:
        if not jobs[name][0].is_dir():
            raise SystemExit(f"missing {jobs[name][0]}, the reference of {name}, in {REFERENCES}")
    if args.out.exists() and (not args.out.is_dir() or any(args.out.iterdir())):
        raise SystemExit(f"choose a new or empty output directory: {args.out}")
    build, problems = build_identity(args)
    if problems and not args.no_build_check:
        raise SystemExit("piccompare: " + "; ".join(problems))
    args.out.mkdir(parents=True, exist_ok=True)
    os.nice(10)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    cancelled = threading.Event()
    for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        signal.signal(sig, lambda *_: cancelled.set())
    done = {name: 0 for name in segments}
    passed = True
    with (args.out / "summary").open("x") as summary, ThreadPoolExecutor(args.parallel) as pool:
        try:
            print(f"commit {build['commit']}, built from {build['build_commit']}", file=summary, flush=True)
            runs = [pool.submit(replay, name, width, *jobs[name], args, cancelled, build)
                    for name in segments for width in (32, 64)]
            for future in as_completed(runs):
                name, width, error = future.result()
                if error:
                    line = f"{name} {width} bits: {error}"
                    print(line, flush=True)
                    print(line, file=summary, flush=True)
                    passed = False
                done[name] += 1
                if done[name] == 2 and not cancelled.is_set():
                    ok, line = compare(args.out / name / "32", args.out / name / "64", args.known)
                    line = f"{name} {line}"
                    print(line, flush=True)
                    print(line, file=summary, flush=True)
                    passed &= ok
        except BaseException:  # the queued replays must not start: they see cancelled and return at once
            cancelled.set()
            raise
    return int(not passed or cancelled.is_set())


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    one = sub.add_parser("compare", help="compare a 32-bit and a 64-bit run folder")
    one.add_argument("run32", type=Path)
    one.add_argument("run64", type=Path)
    one.add_argument("--known", type=Path, default=KNOWN)
    many = sub.add_parser("run", help="replay segments at both widths and compare them")
    many.add_argument("segments", nargs="+", help="segment names, short (w3 b1 brt), or all")
    many.add_argument("--jobs", type=Path, default=os.getenv("CONKER_GATE_JOBS"), help="segment list")
    many.add_argument("--refs-root", type=Path, default=os.getenv("CONKER_GATE_REFS_ROOT"),
                      help="root for relative references")
    many.add_argument("--out", type=Path, required=True, help="fresh results directory")
    many.add_argument("-j", "--parallel", type=int, choices=range(1, 17), default=2, help="games at a time")
    many.add_argument("--wait-file", type=Path,
                      help="start no game while this file exists (default: a file in the folder of --refs-root)")
    many.add_argument("--no-wait-file", action="store_true", help="start games without a wait file")
    many.add_argument("--no-build-check", action="store_true",
                      help="do not build conker in both trees first (compare then fails: no build commit)")
    many.add_argument("--wait-timeout", type=int, default=7200, metavar="SECONDS")
    many.add_argument("--known", type=Path, default=KNOWN)
    many.add_argument("--build32", type=Path, default=BUILDS[32], help="32-bit CMake tree with the conker program")
    many.add_argument("--build64", type=Path, default=BUILDS[64], help="64-bit CMake tree with the conker program")
    args = parser.parse_args(argv)
    if args.command == "compare":
        ok, line = compare(args.run32, args.run64, args.known)
        print(line)
        return int(not ok)
    if args.jobs is None or args.refs_root is None:
        parser.error(f"pass --jobs and --refs-root (or CONKER_GATE_JOBS and CONKER_GATE_REFS_ROOT): {REFERENCES}")
    args.refs_root = args.refs_root.resolve()
    args.out = args.out.resolve()
    args.trees = {32: args.build32.resolve(), 64: args.build64.resolve()}
    args.games = {width: tree / "conker" for width, tree in args.trees.items()}
    gate = args.refs_root / "gate-tools"
    if args.no_wait_file:
        args.wait_file = None
    elif args.wait_file is None:
        args.wait_file = gate / "GATE-WAITING"
    # An optional script that prints the number of running games. Without it, the count is the one of rt64gate.py.
    args.count = gate / "games.sh" if (gate / "games.sh").is_file() else None
    # The same lock file as rt64gate.py, so that the two tools take game slots one at a time.
    args.lock = args.refs_root / "strict-segments/tools/compare.py"
    return run(args)


if __name__ == "__main__":
    sys.exit(main())
