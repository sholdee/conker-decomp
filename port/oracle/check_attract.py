#!/usr/bin/env python3
"""Check the native builds against a complete US attract recording.

The two Clang builds are the gate (ADR 0019): the check fails if either of them fails. Clang evaluates call
arguments from left to right, as IDO does. GCC evaluates them from right to left, so its random effects differ
from the reference. The GCC builds still run when they are built, and their results are reported as
information only.

The builds run in parallel, up to --jobs at a time (default: default_jobs). Each build's native run has its own log,
and the summary comes in the fixed order of BUILDS, so the output does not depend on which build ends first.

--quick is the quick tier, for a contributor before a pull request. It is not a merge gate. It checks Clang Release only,
and only if the change since the base (port/tools/portbase.py; --base names its branch) can change a native run
(can_change_native_run). For a change of documents, tests or tools only, it prints the reason and passes.
The merge gate is the full check on the merge result, after a full port/ci.sh on the same tree."""
import argparse
import concurrent.futures
import multiprocessing
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import zlib

import audiocalls
import audiotiming
import avcapture
import viclock
import oracle
import orc

ROOT = Path(__file__).resolve().parents[2]
sys.path.append(str(ROOT / "port/tools"))
import portbase  # noqa: E402
GATE_BUILDS = ("clang-debug", "clang-release")
INFO_BUILDS = ("gcc-debug", "gcc-release")
BUILDS = GATE_BUILDS + INFO_BUILDS
QUICK_BUILD = "clang-release"
LOGIC_FRAMES = 2403
COMPARED_READS = 12503
# The memory of the check of one build, in GiB: the native run, its podman client, and this script's own work for
# the build (the comparison of the recordings, and of the picture and sound with --output-reference). The measured
# peak was at most 0.3 GiB, with and without --output-reference. The figure has a margin of about 3 times. Other
# programs need memory too, so the default number of builds at a time keeps the sum under MEMORY_BUDGET_GIB.
JOB_MEMORY_GIB = 1
MEMORY_BUDGET_GIB = 8
# The files of port/tools that the build of the program reads, and the comparison tool of this check. A change of
# another file of port/tools cannot change a native run. port/tests/test_check_attract.py checks this list against
# port/CMakeLists.txt.
NATIVE_TOOLS = frozenset("port/tools/" + name for name in (
    "census.py", "coffsyms.py", "gamebuild.py", "gamedefs.py", "genstate.py", "genstubs.py", "gentypes.py",
    "idorewrite.py", "orccompare.py", "romdata.py", "windowld.py"))
# Files outside port/tools that cannot change a native run.
NOT_NATIVE_FILES = frozenset(("port/ci.sh", "port/toolchain/cilock.sh", "port/portedits_max.txt",
                              "port/warnings_max.txt", "port/gamedata_allow.tsv", "port/idoconv.txt"))


def reference_counts(recording):
    header, types, records = orc.read(recording)
    if (header["mode"], header["scenario"], header["game_version"], header["input_crc"],
            header["emu_mode"], header["randomize_interrupt"], header["frames_requested"],
            header["frames_run"]) != (0, 0, 0, 0, 2, 0, 2400, 2400):
        raise ValueError("expected a complete 2,400-frame stock US attract recording")
    entries, crc = oracle.read_state(ROOT / "port/oracle/state.us.tsv")
    if header["state_crc"] != crc or types != [orc.TYPES[entry["type"]] for entry in entries]:
        raise ValueError("recording uses a different US state list")
    frames = [data[0] for kind, thread, data in records if kind == orc.STATE and thread == orc.MAIN_THREAD]
    reads = sum(kind == orc.VALUE and thread == orc.MAIN_THREAD and data[0] in audiotiming.VALUE_SOURCES
                for kind, thread, data in records)
    if frames != list(range(LOGIC_FRAMES)) or reads != COMPARED_READS:
        raise ValueError(f"expected {LOGIC_FRAMES} consecutive STATE records and {COMPARED_READS} compared VALUE reads; "
                         f"found {len(frames)} STATE records and {reads} reads")
    return len(frames), reads


def replay_environment(environ):
    """The environment of each replay: no live bridge, no realtime clock and no PORT_ORACLE_* option of the
    caller. So a development replay (PORT_ORACLE_DEVELOPMENT) never runs in this check."""
    return {name: value for name, value in environ.items()
            if not name.startswith(("PORT_LIVE_", "PORT_ORACLE_"))
            and name not in ("PORT_REALTIME", "PORT_PICTURE", "PORT_AUDIO_MIXER")}


def check_picture_tasks(content, expected_count):
    results = re.findall(r"^conker: picture task (\d+): (.+?) at [0-9a-f]+ \(", content, re.M)
    if len(results) != expected_count:
        raise ValueError(f"original completed {expected_count} graphics tasks, native reported {len(results)}")
    for expected, (index, reason) in enumerate(results, 1):
        if int(index) != expected or reason != "end":
            raise ValueError(f"expected end of graphics task {expected}, got task {index} ({reason})")


def can_change_native_run(path):
    """Return False only for a file whose change cannot change a native run or the result of this check.

    These are documents (.md, docs/, port/docs/), tests (port/tests/, the test_*.py files of port/oracle), the
    decompilation's tools (tools/), the files of port/tools that are not in NATIVE_TOOLS, and NOT_NATIVE_FILES.
    Any other file can: the game source, port/src, port/include, port/oracle, CMake, the build's lists and the
    toolchain."""
    if path.endswith(".md") or path.startswith(("docs/", "port/docs/", "port/tests/", "tools/")):
        return False
    if path.startswith("port/oracle/test_") and path.endswith(".py"):
        return False
    if path.startswith("port/tools/"):
        return path in NATIVE_TOOLS
    return path not in NOT_NATIVE_FILES


def default_jobs(builds):
    """The number of builds to check at a time: as many as fit in MEMORY_BUDGET_GIB, at least 1."""
    return max(1, min(len(builds), MEMORY_BUDGET_GIB // JOB_MEMORY_GIB))


def verdict(results, quick=False):
    """Print the result of each build and return the exit status: 1 if a gate build failed or did not run."""
    failed = False
    for name in BUILDS:
        result = results.get(name)
        state = "not built" if result is None else "passed" if result else "failed"
        if quick and name != QUICK_BUILD:
            if result is not None:
                print(f"{name}: {state} (information only: the quick tier checks {QUICK_BUILD})", flush=True)
            continue
        if name in GATE_BUILDS:
            print(f"{name}: {state} (gate)", flush=True)
            failed |= result is not True
        else:
            print(f"{name}: {state} (information only: GCC's argument order differs from IDO's, ADR 0019)",
                  flush=True)
    tier = " (QUICK tier: Clang Release only, not a merge gate)" if quick else ""
    print(f"attract check{tier}: {'FAIL' if failed else 'PASS'}", flush=True)
    return 1 if failed else 0


def check_build(name, binary, job, *, runner=(ROOT / "port/toolchain/run.sh",)):
    """Run one build's replay and compare it. Return (passed, messages); print nothing, so that the caller can
    print the messages of the builds in a fixed order."""
    out, recording, timing, rom, crc, frames, reads, env, av_env, first = job
    messages = []
    passed = True
    result = out / f"{name}.orc"
    log = out / f"{name}.log"
    native = out / f"{name}.nvo"
    av_options = av_env + [f"PORT_ORACLE_AV_OUT={native}"] if av_env else []
    with log.open("w") as output:
        run = subprocess.run([*runner, "env", f"PORT_ORACLE_REPLAY={recording}",
                              f"PORT_ORACLE_OUT={result}", f"PORT_ORACLE_AUDIO_TIMING={timing}",
                              f"PORT_ORACLE_FRAMES={frames}", *av_options, "timeout", "1800" if av_env else "300", binary, rom],
                             cwd=ROOT, env=env, stdout=output, stderr=subprocess.STDOUT)
    if run.returncode:
        return False, [f"{name} exited with status {run.returncode}. See {log}"]
    messages.append(name)
    header, _, records = orc.read(result)
    count = sum(kind == orc.STATE and thread == orc.MAIN_THREAD for kind, thread, _ in records)
    comparison = subprocess.run([sys.executable, "-B", ROOT / "port/tools/orccompare.py", recording, result],
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    messages += comparison.stdout.splitlines()
    content = log.read_text()
    summaries = re.findall(r"^conker: oracle: (\d+) STATE records, (\d+) equal VALUE reads$", content, re.M)
    if (comparison.returncode or count != frames or header["mode"] != 1 or header["replay_of_crc"] != crc or
            summaries != [(str(frames), str(reads))] or
            re.search(r"oracle: message .* of the main thread differs", content)):
        messages.append(f"{name} failed the complete replay check. See {log}")
        passed = False
    if av_env:
        try:
            output = out / f"{name}.av"
            tasks = viclock.run(recording, out / "vi-clock.bin", native, output)
            check_picture_tasks(content, tasks)
            with avcapture.open_capture(first / "output.gz") as expected, output.open("rb") as actual:
                stats = avcapture.compare(expected, actual, native=True)
            avcapture.require_attract(stats)
            messages.append(f"{name}: {stats.video} VI fields, {stats.buffers} AI buffers, "
                            f"{stats.samples} stereo sample pairs match")
        except (OSError, ValueError) as error:
            messages.append(f"{name} failed the AV check: {error}")
            passed = False
    return passed, messages


def run_builds(binaries, jobs, check, job):
    """Run check(name, binary, job) for each build, up to JOBS at a time, in separate processes: the comparison of
    picture and sound is Python work. Print each build's messages in the order of BUILDS, whatever the order in
    which the builds end. Return {name: passed}."""
    results = {}
    with concurrent.futures.ProcessPoolExecutor(jobs, mp_context=multiprocessing.get_context("fork")) as pool:
        futures = {name: pool.submit(check, name, binary, job) for name, binary in binaries.items()}
        for name in BUILDS:
            if name in futures:
                results[name], messages = futures[name].result()
                for message in messages:
                    print(message, flush=True)
    return results


def audio_calls(recording, timing, first, repeat, given):
    """The audio calls of the AV check: the file `given`, which must be packed for this recording, or else the calls
    packed from the output reference's two captures."""
    if given is None:
        return audiocalls.pack(recording, timing, first, repeat)
    data = given.read_bytes()
    if len(data) < 12 or zlib.crc32(recording.read_bytes()) != int.from_bytes(data[4:8], "little"):
        raise ValueError(f"{given}: the audio calls are not packed for this recording")
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("recording", type=Path)
    parser.add_argument("audio_timing", type=Path)
    parser.add_argument("rom", type=Path)
    parser.add_argument("--output-reference", type=Path,
                        help="qualified directory from record-output.sh for the full Phase 4 AV comparison")
    parser.add_argument("--audio-calls", type=Path,
                        help="with --output-reference: the packed audio calls of the recording (for example "
                        "attract-v5/audio-calls.bin, which also pins the sequencer and sound_stop calls). Without it, "
                        "the check packs the calls from the output reference's captures")
    parser.add_argument("--jobs", type=int, help="builds to check at a time (default: as many as fit in "
                        f"{MEMORY_BUDGET_GIB} GiB, at {JOB_MEMORY_GIB} GiB a build)")
    parser.add_argument("--quick", action="store_true",
                        help=f"the quick tier: {QUICK_BUILD} only, and only for a change that can change a native run")
    parser.add_argument("--base", help="with --quick: the branch that the change is compared with (port/tools/portbase.py)")
    args = parser.parse_args()
    if args.jobs is not None and args.jobs < 1:
        parser.error("--jobs must be 1 or more")
    if args.audio_calls and not args.output_reference:
        parser.error("--audio-calls needs --output-reference")
    if args.quick:
        base = portbase.find(ROOT, args.base)
        native = [path for path in portbase.changed_files(base) if can_change_native_run(path)]
        if not native:
            print(f"attract check (QUICK tier): skipped. No change since the merge base with {base.name} can change "
                  "a native run (only documents, tests or tools)", flush=True)
            return 0
        print(f"attract check (QUICK tier): {len(native)} changed files can change a native run, for example "
              f"{native[0]}", flush=True)
    rom = args.rom.resolve(strict=True)
    frames, reads = reference_counts(args.recording)
    gates = (QUICK_BUILD,) if args.quick else GATE_BUILDS
    binaries = {name: (ROOT / "port/build" / f"cmake-{name}" / "conker").resolve(strict=True) for name in gates}
    for name in () if args.quick else INFO_BUILDS:
        binary = ROOT / "port/build" / f"cmake-{name}" / "conker"
        if binary.is_file():
            binaries[name] = binary.resolve()
    jobs = args.jobs or default_jobs(binaries)
    (ROOT / "build").mkdir(exist_ok=True)
    out = Path(tempfile.mkdtemp(prefix="attract-check-", dir=ROOT / "build"))
    print(f"{frames} logic frames, {reads} VALUE reads. Outputs in {out}", flush=True)
    print(f"{len(binaries)} builds, {min(jobs, len(binaries))} at a time", flush=True)
    recording = out / "reference.orc"
    timing = out / "audio-timing.bin"
    shutil.copyfile(args.recording, recording)
    shutil.copyfile(args.audio_timing, timing)
    crc = zlib.crc32(recording.read_bytes())
    env = replay_environment(os.environ)
    env["CONKER_PORT_ROM"] = str(rom)
    av_env = []
    first = None
    if args.output_reference:
        first, repeat = (args.output_reference / name for name in ("first", "repeat"))
        calls = out / "audio-calls.bin"
        clock = out / "vi-clock.bin"
        calls.write_bytes(audio_calls(recording, timing, first, repeat, args.audio_calls))
        viclock.pack(recording, first / "events.tsv", repeat / "events.tsv", clock)
        av_env = [f"PORT_ORACLE_AUDIO_CALLS={calls}", "PORT_AUDIO_MIXER=1", "PORT_PICTURE=1",
                  f"PORT_ORACLE_FINAL_VI={viclock.tail_fields(clock, frames)}"]
    job = (out, recording, timing, rom, crc, frames, reads, env, av_env, first)
    return verdict(run_builds(binaries, jobs, check_build, job), args.quick)

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, orc.FormatError, portbase.BaseError) as error:
        sys.exit(f"attract check failed: {error}")
