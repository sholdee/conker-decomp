"""ADR 0023 step 6. Run a hidden free-play pair at each aspect on the same display."""
from collections import defaultdict
import math
import os
from pathlib import Path
import re
import shutil
import socket
import struct
import subprocess
import sys
import threading
from typing import NamedTuple

from wide_capacity import PORT, gate, orc
from oracle import read_state
from rt64compare import READ, compare_reads


def recount():
    games = gate.game_count(subprocess.check_output(gate.PS, text=True).splitlines())
    print(f"20 seconds after start, {games} games", flush=True)


class Picture(NamedTuple):
    digest: str
    black: bool


def presentations(lines):
    shown = defaultdict(dict)
    updates = []
    for line in lines:
        if "Conker cpu-update " in line:
            match = re.search(r"Conker cpu-update after-field=(\d+) gpu=([0-9a-f]{16}) black=([01])", line)
            if not match:
                raise ValueError(f"missing CPU update readback in {line}")
            updates.append(match.groups())
            continue
        if "Conker present " not in line:
            continue
        match = re.search(r"Conker present task=(\d+) weight=(\S+) scratch=([01]) gpu=([0-9a-f]{16}) black=([01])", line)
        if not match:
            raise ValueError(f"missing GPU readback in {line}")
        task, weight, scratch, digest, black = match.groups()
        sequence = shown[int(task)]
        weight = float(weight)
        if not next(reversed(sequence), 0) < weight <= 1 or (weight < 1) != bool(int(scratch)):
            raise ValueError(f"unordered presents in {line}")
        sequence[weight] = Picture(digest, bool(int(black)))
    return shown, updates


class LatePictures(ValueError):
    """The run showed samples in place of some original pictures (SampleRun::skipEndpoint)."""


MAX_ENTERING = 4  # Tasks per run whose samples can enter from a black picture.
# A camera line gives the eye, which moves in a straight line, and how far the
# view has turned (turn=, 0 at the previous view, 1 at the current one) along
# a whole turn of deg= degrees. The translation row of a view is the eye turned
# by the view, so it need not lie between its ends. RT64 interpolates the turn.
# Its order is checked only for turns of at least this size: for turns of
# 0.0001 to 0.0005 degrees, RT64's middle view can pass the end and come back.
# turn= and deg= come from the sine of the turn, so they keep their order
# only below 90 degrees. Play bounds the turn of each view axis to 72 degrees
# (viewJump tests each column against turnLimit in port/src/play/play_groups.c).
# With an oblique turn axis the whole turn can reach about 92.1 degrees. There
# the fraction, sin(w * turn) / sin(turn), passes 1 from a weight of about
# 0.954, but it turns back only above a weight of about 0.977. The check tests
# the order, so only that turn back can fail it, and the worst case is a false
# failure. An eye that moves less than MIN_EYE_MOTION is still: its line gives
# the turn, and its middle eye stays within MIN_EYE_MOTION of its ends.
MIN_TURN_DEGREES = 0.01
MIN_EYE_MOTION = 0.01
# The kinds of "Conker <kind>" trace lines. A line of another kind is an
# error, so that a changed trace cannot pass unread. Messages such as
# "Conker GBI:" and "Conker:" are not trace lines.
TRACE_KINDS = {"cpu-update", "hold", "latch", "pose", "present", "resize", "skip", "sprites", "unlatched", "workers"}


def motion(lines, control):
    poses = defaultdict(list)
    turns = defaultdict(list)
    shown, updates = presentations(lines)
    original, original_updates = presentations(control)
    if updates != original_updates:
        raise ValueError("GPU pictures for CPU updates differ between play runs")
    cuts = {}
    holds = {}
    latched = {}
    unlatched = set()
    resize = set()
    for line in lines:
        if "Conker: holding task at matrix" in line or "nonfinite screen position" in line:
            raise ValueError(line)
        if match := re.search(r"Conker pose task=(\d+) weight=(\S+) (camera|actor) id=(\d+) axis=\d (\S+) (\S+) (\S+)"
                              r"(?: turn=(\S+) deg=(\S+))?$", line):
            task, weight, role, group, a, b, c, turn, degrees = match.groups()
            a, b, c = map(float, (a, b, c))
            name = "eye" if role == "camera" else "translation"
            if (role == "camera") != (turn is not None):
                raise ValueError(f"camera pose without turn, or actor pose with one, in {line}")
            still = role == "camera" and all(map(math.isfinite, (a, b, c))) and abs(c - a) < MIN_EYE_MOTION
            if not still and (not all(map(math.isfinite, (a, b, c))) or not min(a, c) < b < max(a, c)):
                raise ValueError(f"unordered {name} in {line}")
            if still and not min(a, c) - MIN_EYE_MOTION <= b <= max(a, c) + MIN_EYE_MOTION:
                raise ValueError(f"still eye moves in {line}")
            poses[int(task), role, group].append((float(weight), None if still else (b - a) / (c - a)))
            if turn is not None:
                turn, degrees = float(turn), float(degrees)
                if not math.isfinite(turn) or not math.isfinite(degrees):
                    raise ValueError(f"nonfinite turn in {line}")
                if degrees >= MIN_TURN_DEGREES:
                    turns[int(task), group].append((float(weight), turn))
        elif "Conker pose " in line:
            raise ValueError(f"unknown pose line {line}")
        if (match := re.search(r"Conker ([a-z][\w-]*)", line)) and match[1] not in TRACE_KINDS:
            raise ValueError(f"unknown Conker line {line}")
        if match := re.search(r"group-cut task=(\d+) view=\S+ reason=(\S+)", line):
            if int(match[1]):
                cuts[int(match[1])] = match[2]
        if match := re.search(r"Conker hold task=(\d+) reason=(cpu-surface|feedback)\b", line):
            holds[int(match[1])] = match[2]
        if match := re.search(r"Conker latch task=(\d+) submission=(\d+) visible=([01])", line):
            task, submission, visible = map(int, match.groups())
            latched[submission] = task if visible else None
        if match := re.search(r"Conker unlatched submission=(\d+)", line):
            unlatched.add(int(match[1]))
        if match := re.search(r"Conker resize task=(\d+)", line):
            resize.add(int(match[1]))

    # w3 has one view. The group log numbers submissions, and the renderer
    # numbers tasks. Only a visible latch has a destination to display.
    destinations = {}
    for submission, reason in cuts.items():
        if submission in unlatched and submission not in latched:
            continue
        if submission not in latched:
            raise ValueError(f"missing latch for {reason} cut at submission {submission}")
        task = latched[submission]
        if task is not None:
            destinations[task] = reason
    if not destinations or not resize:
        raise ValueError("missing visible cut or scratch resize")
    # A feedback hold uses the current task's own endpoint (ADR 0023).
    # It never licenses a second copy of the prior one.
    for task in destinations.keys() | resize | (holds.keys() & set(latched.values())):
        if list(shown[task]) != [1] or shown[task] != original[task]:
            reason = destinations.get(task, holds.get(task, "resize"))
            raise ValueError(f"missing, blended or wrong GPU destination for {reason} at task {task}")

    # Interpolation must not change any original picture.
    changed = [task for task, sequence in shown.items() if 1 in sequence and sequence[1] != original[task].get(1)]
    if changed:
        raise ValueError(f"{len(changed)} original GPU pictures differ from the control: tasks {changed[:20]}")
    expected = [task for task, sequence in original.items() if 1 in sequence]
    missing = [task for task in expected if 1 not in shown[task]]
    if missing:
        message = f"{len(missing)} of {len(expected)} original GPU pictures were not presented: tasks {missing}"
        # The renderer drops a late original only if a sample of it was shown.
        if all(shown[task] for task in missing):
            raise LatePictures(f"{message}. The renderer was too late for them, for example on a loaded machine. "
                               "Repeat the run.")
        raise ValueError(message)

    entering = []
    for task, sequence in shown.items():
        if list(original[task]) != [1]:
            raise ValueError(f"missing original GPU picture for task {task}")
        # A sample lies between the previous and current pictures. After a
        # black picture the early samples can be black: in wide play, task 546
        # shows only a model that enters at the right edge. A black sample
        # after a nonblack picture or after a nonblack sample is an error.
        start = original.get(task - 1, {}).get(1)
        black = [image.black for weight, image in sequence.items() if weight < 1]
        if original[task][1].black:
            continue
        if sequence[1].black:
            raise ValueError(f"blank GPU present for task {task}")
        if any(black):
            if start is None or not start.black or black != sorted(black, reverse=True):
                raise ValueError(f"blank GPU present for task {task}")
            entering.append(task)
    # The saved runs have at most one such task. More hints at samples that
    # are not ready, which look the same.
    if len(entering) > MAX_ENTERING:
        raise ValueError(f"{len(entering)} tasks enter from black, more than {MAX_ENTERING}: {entering}")

    moving = defaultdict(set)
    for (task, role, group), samples in poses.items():
        fractions = [v for weight, v in samples if weight in shown[task] and v is not None]
        if any(weight in shown[task] for weight, _ in samples):
            if any(x >= y for x, y in zip(fractions, fractions[1:])):
                raise ValueError(f"{role} {group} reversed in task {task}")
            turned = [v for weight, v in turns.get((task, group), []) if weight in shown[task]] if role == "camera" else []
            if any(x >= y for x, y in zip(turned, turned[1:])):
                raise ValueError(f"camera {group} turns back in task {task}")
            images = [shown[task][weight] for weight, _ in samples if weight in shown[task]]
            if any(not image.black and image != original[task][1] for image in images):
                moving[role].add(task)
    if not moving["actor"] or not moving["camera"]:
        raise ValueError("no presented motion for the camera or actor")
    return ({role: len(tasks) for role, tasks in moving.items()} |
            {"originals": len(expected),
             "cuts": len(destinations), "resize": len(resize), "entering": entering})


def play_reads(off, on, frames, rendered):
    counts = compare_reads(off, on)
    if not counts.get("scan") or not counts.get("flare"):
        raise ValueError(f"incomplete observation log in {on}")

    # The streams match byte for byte. In free play port_beforeRecv exits
    # at the frame limit before the idle loop can post the last DP event.
    # port_runEventLoop finishes pending work before the next retrace.
    pending_state = None
    completed = 0
    for site, state, task, *_ in READ.iter_unpack(on.read_bytes()):
        site = site.rstrip(b"\0")
        if site == b"task":
            if pending_state is not None or task != completed + 1:
                raise ValueError(f"out-of-order task {task} after {completed} completions in {on}")
            pending_state = state
        elif site == b"done":
            if pending_state is None or task != completed + 1:
                raise ValueError(f"unexpected completion for task {task} in {on}")
            completed = task
            pending_state = None
        elif site == b"field" and pending_state is not None:
            raise ValueError(f"missing completion before field at STATE {state} in {on}")
    if pending_state is not None and pending_state != frames - 1:
        raise ValueError(f"missing completion for task {completed + 1} at STATE {pending_state} in {on}")
    if rendered != (counts["task"], counts["task"]):
        raise ValueError(f"RT64 completed {rendered} tasks off/on, expected {counts['task']} in both runs")
    return counts


def capture(args, ref, frames, samples, wide, enabled):
    out = args.out / ("wide" if wide else "original") / ("on" if enabled else "off")
    out.mkdir(parents=True)
    save = out / "play.eep"
    shutil.copyfile(ref / "seed.eep", save)
    cmd = [PORT / "build/rt64/game/conker-play-probe", gate.ROM]
    if wide:
        cmd.append("--widescreen")
    if enabled:
        cmd.append("--interpolation")
    pads = iter(samples)
    reader, writer = socket.socketpair()
    env = {k: v for k, v in os.environ.items() if not k.startswith(("PORT_", "CONKER_"))}
    env.setdefault("DISPLAY", ":0")
    env.setdefault("SDL_VIDEODRIVER", "x11")
    env.update(PORT_LIVE_EEPROM=str(save), PORT_LIVE_PAD_FD=str(reader.fileno()),
               PORT_ORACLE_FRAMES=str(frames), PORT_AUDIO_MIXER="1", PORT_REALTIME="1",
               PORT_STATE_LOG=str(out / "state.bin"), PORT_READ_LOG=str(out / "reads.bin"),
               CONKER_SAMPLE_TEST="1", CONKER_SAMPLE_LOG="1", PORT_LIVE_STATE="1")
    if enabled:
        env.update(CONKER_GROUP_LOG="1", CONKER_SAMPLE_RESIZE="1")
    with (out / "play.log").open("wb") as log, writer:
        with reader, gate.game_slot(args.compare, args.wait_timeout, threading.Event()):
            process = subprocess.Popen(cmd, pass_fds=(reader.fileno(),), env=env, stdout=log, stderr=log)
        threading.Timer(20, recount).start()
        with process:
            writer.settimeout(90)
            try:
                while writer.recv(1):
                    writer.sendall(struct.pack("<I", next(pads, 0)))
                if process.wait(timeout=90):
                    raise ValueError(f"play failed, see {log.name}")
            finally:
                if process.poll() is None:
                    process.kill()
    lines = Path(log.name).read_text().splitlines()
    if any("Conker: holding task at matrix" in line for line in lines):
        raise ValueError(f"unexpected matrix fallback, see {log.name}")
    rendered = [int(m[1]) for line in lines if (m := re.search(r"RT64 complete tasks=(\d+) ", line))]
    if not any(f"completed {frames} logic frames" in line for line in lines) or len(rendered) != 1:
        raise ValueError(f"incomplete run, see {log.name}")
    if not any("level=12 frontend=0 " in line for line in lines):
        raise ValueError(f"missed gameplay, see {log.name}")
    entries, _ = read_state(PORT / "oracle/state.us.tsv")
    size = 4 * (3 + len(entries) + (len(entries) + 31) // 32)
    if (out / "state.bin").stat().st_size != frames * size:
        raise ValueError(f"incomplete STATE in {out}")
    if enabled or wide:
        options = f"RT64 play options: interpolation={int(enabled)} widescreen={int(wide)}"
        if not any(options in line for line in lines):
            raise ValueError(f"missing {options} in {log.name}")
    return out, rendered[0]


if __name__ == "__main__":
    args, jobs = gate.arguments(sys.argv[1:])
    if args.segments != ["w3"] or args.parallel != 1 or not args.inproc:
        raise SystemExit("use w3 in process, one game at a time")
    os.environ["PORT_GAME_CAP"] = str(min(gate.game_cap(), 14))
    ref, frames = jobs["w3"]
    refusals = ref / "heap-refusals.bin"
    _, _, records = orc.read(ref / "reference-prefix.orc", heap_refusals=refusals if refusals.exists() else None)
    samples = [p[0] for kind, thread, p in records if kind == orc.PADS and thread == orc.MAIN_THREAD]
    samples[1000:1000] = [0] * 260  # Same free-play timing as wide_capacity.py.
    frames += 260
    for wide in (False, True):
        off, off_tasks = capture(args, ref, frames, samples, wide, False)
        for repeat in (True, False):
            on, on_tasks = capture(args, ref, frames, samples, wide, True)
            for name in ("state.bin", "play.eep"):
                control = (off / name).read_bytes()
                if not control or control != (on / name).read_bytes():
                    raise ValueError(f"{name} differs at wide={wide}")
            counts = play_reads(off / "reads.bin", on / "reads.bin", frames, (off_tasks, on_tasks))
            if counts["task"] != counts["done"]:
                print(f"Task {counts['task']} was pending at the final STATE before the next DP event.", flush=True)
            print(f"wide={wide} matched {frames} STATE records and reads {counts}", flush=True)
            try:
                print(on, motion((on / "play.log").read_text().splitlines(),
                                 (off / "play.log").read_text().splitlines()), flush=True)
                break
            except LatePictures as late:
                if not repeat:
                    raise
                print(on, late, flush=True)
                on.rename(on.with_name("on-late"))
