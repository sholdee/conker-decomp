#!/usr/bin/env python3
"""Check the picture and sound of a strict campaign replay against a segment's reference, which campaign_av.py makes.

    check_campaign.py COUNTS REFERENCE REFS ROM [--builds clang-release clang-debug]

COUNTS is the segment's counts file (port/oracle/campaign/*.json). REFERENCE is the directory that
`campaign_av.py reference` wrote from the original captures (vi-clock.bin, output.gz, and with playback captures
played.bin and ai.tsv). REFS holds the segment's strict references (reference-prefix.orc, audio.bin, calls.bin,
seed.eep). Every file must have the digest that COUNTS gives.

Each build runs the strict software replay of COUNTS["logic_frames"] STATE records with the picture and the mixer,
the measured audio timing and calls, a private copy of the EEPROM seed, and the AV journal (with the audio task rows
of PORT_ORACLE_AV_PLAYED), then the PORT_ORACLE_FINAL_VI fields of the last logic frame. Then the native drains to
the clock's count of graphics completions (PORT_ORACLE_FINAL_GFX): it runs its threads, RSP,
timers and retraces until the count, and nothing after the drained completion is compared. The replay runs the
build's binary on the host, as the strict campaign replays do, not in port/toolchain/run.sh.

The check first compares the STATE records (orccompare.py: a prefix recording has more STATE records than the
replay, and that is its only allowed difference) and the log's count of STATE records and equal VALUE reads. Then
it clocks the native journal with the original VI clock (viclock.run; the AI buffers of the drain come after the
last field and are not compared). Then three comparisons, each with its own verdict line, all through the last
field of logic frame N:

- VI fields: a completed display list for each graphics task, every field of the reference (avcapture.compare),
  and the counts file's field counts and digest.
- Queued audio: every AI buffer accepted before the last field, before the same field as in the reference, and the
  counts file's buffer counts and digest.
- Played audio (ADR 0015): native_played.py places the native's spans at the reference's measured times (ai.tsv)
  and playback.compare compares them with the reference's played.bin, span by span; the spans played before the
  last field and the ranges still queued there must have the counts file's counts and digest.

The two Clang builds are the gate (ADR 0019). Each build has its own log and outputs in a new directory under
build/."""
import argparse
from itertools import zip_longest
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

import avcapture
import campaign_av
import check_attract
import native_played
import orc
import playback
import viclock

ROOT = Path(__file__).resolve().parents[2]
REFS = ("reference-prefix.orc", "audio.bin", "calls.bin", "seed.eep")
# The reference files whose decompressed content the counts file pins (campaign_av.content_sha256).
CONTENT = ("output.gz",)


def check_inputs(counts, reference, refs):
    for name in REFS:
        if campaign_av.sha256(refs / name) != counts["refs"][name]:
            raise ValueError(f"{refs / name} is not the strict reference of the counts file")
    if campaign_av.sha256(reference / "vi-clock.bin") != counts["vi_clock_sha256"]:
        raise ValueError(f"{reference / 'vi-clock.bin'} is not the VI clock of the counts file")
    for name in CONTENT:
        if campaign_av.content_sha256(reference / name) != counts["content_sha256"][name]:
            raise ValueError(f"{reference / name} is not the reference output of the counts file")


def state_check(prefix, result, log, frames):
    """Return the messages of the STATE and VALUE comparison, or raise ValueError at a difference."""
    comparison = subprocess.run([sys.executable, "-B", ROOT / "port/tools/orccompare.py", prefix, result],
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    lines = comparison.stdout.splitlines()
    longer = (f"first difference: STATE record {frames}: the port stopped (complete) after {frames} STATE records; "
              "the recording has ")
    if comparison.returncode and not (comparison.returncode == 1 and len(lines) == 1 and lines[0].startswith(longer)):
        raise ValueError("STATE records differ: " + " / ".join(lines))
    header, _, records = orc.read(result, allow_incomplete=True)
    count = sum(kind == orc.STATE and thread == orc.MAIN_THREAD for kind, thread, _ in records)
    content = log.read_text(errors="replace")
    summary = re.findall(r"^conker: oracle: (\d+) STATE records, (\d+) equal VALUE reads$", content, re.M)
    if (count != frames or header["mode"] != 1 or len(summary) != 1 or summary[0][0] != str(frames)
            or re.search(r"oracle: message .* of the main thread differs", content)):
        raise ValueError(f"the replay did not complete {frames} STATE records. See {log}")
    return [f"{frames} STATE records match, {summary[0][1]} equal VALUE reads"]


def same_order(reference, native):
    """Raise unless the two CAV1 files have the same kind and ordinal at each position: each AI buffer is accepted
    before the same VI field. The VI and audio verdicts compare their payloads apart (avcapture.compare, kinds)."""
    with avcapture.open_capture(reference) as left, avcapture.open_capture(native) as right:
        for position, (a, b) in enumerate(zip_longest(avcapture.events(left), avcapture.events(right))):
            if a is None or b is None or (a.kind, a.ordinal) != (b.kind, b.ordinal):
                describe = lambda e: "the end" if e is None else f"event {e.kind}/{e.ordinal}"
                raise ValueError(f"position {position}: the reference has {describe(a)}, the native {describe(b)}")


def compare_part(label, function):
    """Run one comparison of the AV check. Return (passed, message)."""
    try:
        return True, f"{label}: {function()}"
    except (OSError, ValueError, EOFError) as error:
        return False, f"{label} differ: {error}"


def check_build(name, binary, counts, reference, refs, rom, out):
    """Return (passed, messages) of one build."""
    frames = counts["logic_frames"]
    result, log, native, av, cps = (out / f"{name}.{ext}" for ext in ("orc", "log", "nvo", "av", "cps"))
    seed = out / f"{name}.eep"
    shutil.copyfile(refs / "seed.eep", seed)
    env = check_attract.replay_environment(os.environ)
    env["CONKER_PORT_ROM"] = str(rom)
    variables = {"PORT_PICTURE": "1", "PORT_AUDIO_MIXER": "1", "PORT_ORACLE_REPLAY": refs / "reference-prefix.orc",
                 "PORT_ORACLE_AUDIO_TIMING": refs / "audio.bin", "PORT_ORACLE_AUDIO_CALLS": refs / "calls.bin",
                 "PORT_ORACLE_FRAMES": frames, "PORT_ORACLE_EEPROM": seed, "PORT_ORACLE_OUT": result,
                 "PORT_ORACLE_AV_OUT": native, "PORT_ORACLE_AV_PLAYED": 1,
                 "PORT_ORACLE_FINAL_VI": viclock.tail_fields(reference / "vi-clock.bin", frames),
                 "PORT_ORACLE_FINAL_GFX": viclock.graphics_completions(reference / "vi-clock.bin")}
    env.update({key: str(value) for key, value in variables.items()})
    with log.open("w") as output:
        run = subprocess.run([binary, rom], cwd=ROOT, env=env, stdout=output, stderr=subprocess.STDOUT)
    if run.returncode:
        return False, [f"{name}: the replay exited with status {run.returncode}. See {log}"]
    try:
        messages = [f"{name}: {m}" for m in state_check(refs / "reference-prefix.orc", result, log, frames)]
    except (OSError, ValueError, orc.FormatError) as error:
        return False, [f"{name}: {error}"]
    drain = {}
    try:
        tasks = viclock.run(refs / "reference-prefix.orc", reference / "vi-clock.bin", native, av, drain=drain)
        if tasks != counts["gfx_completions"]:
            raise ValueError(f"the native run completed {tasks} graphics tasks, the original "
                             f"{counts['gfx_completions']}")
    except (OSError, ValueError, EOFError) as error:
        return False, messages + [f"{name}: AV check failed: {error}"]
    if drain:
        messages.append(f"{name}: the native drained at the cut from {drain['start']} to {drain['target']} graphics "
                        f"completions; it ran {drain['audio_tasks']} audio tasks (the played audio uses them where "
                        f"the original ran them before the last field); {len(drain['audio'])} AI buffers of the drain "
                        "are after the last field, not compared")
    else:
        messages.append(f"{name}: the native had the clock's {tasks} graphics completions at the cut (no drain)")

    def fields():
        stopped = ""
        try:
            check_attract.check_picture_tasks(log.read_text(errors="replace"), tasks)
        except ValueError as error:
            stopped = f"; {error}"
        try:
            with avcapture.open_capture(reference / "output.gz") as expected, av.open("rb") as actual:
                stats = avcapture.compare(expected, actual, native=True, kinds=(avcapture.BLANK, avcapture.PICTURE))
            campaign_av.require_output(stats, counts, ("fields", "pictures", "picture_sha256"))
        except ValueError as error:
            raise ValueError(f"{error}{stopped}") from None
        if stopped:
            raise ValueError(stopped[2:])
        return f"all {stats.video} VI fields ({stats.pictures} visible) match, through the last field of logic frame {frames}"

    def queued():
        same_order(reference / "output.gz", av)
        with avcapture.open_capture(reference / "output.gz") as expected, av.open("rb") as actual:
            stats = avcapture.compare(expected, actual, native=True, kinds=(avcapture.AUDIO,))
        campaign_av.require_output(stats, counts, ("buffers", "samples", "nonzero_buffers", "pcm_sha256"))
        return (f"all {stats.buffers} AI buffers accepted before the last field ({stats.samples} stereo sample pairs) "
                "match")

    def played():
        if "played" not in counts:
            raise ValueError("the counts file has no played audio")
        native_played.write_played(native, reference / "ai.tsv", cps)
        playback.compare(reference / "played.bin", cps)
        stats = playback.verify(av, cps, reference / "ai.tsv", native=True)
        campaign_av.require_played(stats, counts)
        pending = ", ".join(f"buffer {i} from byte {o} ({s // 4} pairs)" for i, o, s in stats.pending_ranges)
        return (f"all {stats.spans} spans ({stats.played_pairs} stereo sample pairs) played before the last field "
                f"match; still queued there: {pending or 'none'}")

    passed = True
    for label, function in (("VI fields", fields), ("queued audio", queued), ("played audio", played)):
        ok, message = compare_part(label, function)
        passed &= ok
        messages.append(f"{name}: {message}")
    if passed:
        for path in (native, av, cps):
            path.unlink()
    return passed, messages


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("counts", type=Path)
    parser.add_argument("reference", type=Path)
    parser.add_argument("refs", type=Path)
    parser.add_argument("rom", type=Path)
    parser.add_argument("--builds", nargs="+", default=list(check_attract.GATE_BUILDS),
                        choices=check_attract.BUILDS)
    args = parser.parse_args()
    counts = campaign_av.read_counts(args.counts)
    reference, refs, rom = (p.resolve(strict=True) for p in (args.reference, args.refs, args.rom))
    check_inputs(counts, reference, refs)
    (ROOT / "build").mkdir(exist_ok=True)
    out = Path(tempfile.mkdtemp(prefix="campaign-check-", dir=ROOT / "build"))
    print(f"{counts['logic_frames']} logic frames, {counts['fields']} VI fields. Outputs in {out}", flush=True)
    failed = False
    for name in args.builds:
        binary = (ROOT / "port/build" / f"cmake-{name}" / "conker").resolve(strict=True)
        passed, messages = check_build(name, binary, counts, reference, refs, rom, out)
        for message in messages:
            print(message, flush=True)
        gate = name in check_attract.GATE_BUILDS
        print(f"{name}: {'passed' if passed else 'failed'}{' (gate)' if gate else ' (information only)'}", flush=True)
        failed |= gate and not passed
    missing = [name for name in check_attract.GATE_BUILDS if name not in args.builds]
    if missing:
        print(f"not checked: {', '.join(missing)}; the gate needs both Clang builds", flush=True)
        failed = True
    print(f"campaign AV check: {'FAIL' if failed else 'PASS'} (end: {counts['end']})", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, orc.FormatError) as error:
        sys.exit(f"campaign AV check failed: {error}")
