#!/usr/bin/env python3
"""Checks that the result of the equivalence harness does not depend on the number of worker processes.

    equiv_jobs_check.py RUNNER EXPECTED BUILD

It runs port/tools/equiv/harness.py on SPECS with --jobs 1 (one process), with --jobs 3 and with one worker for each
CPU, each with --save, and fails if the printed output or the --save file of a run differs in one byte from those of
the run with --jobs 1. The specs have several chunks each, known differences (the fop specs and mathasm), routines
that divide by zero (groundquery) and large regions. Each run writes in a temporary directory of its own, so the
test shares no file with another test.
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

HARNESS = Path(__file__).resolve().parent.parent / "tools" / "equiv" / "harness.py"
SPECS = ["fop", "mathasm", "rand64", "groundquery"]


def run(runner, expected, build, jobs, tmp):
    save = Path(tmp) / ("cases-%d.jsonl" % jobs)
    p = subprocess.run([sys.executable, str(HARNESS), runner, *SPECS, "--expect", expected, "--build", build,
                        "--save", str(save), "--jobs", str(jobs)], capture_output=True, text=True, timeout=280)
    if p.stderr:
        sys.exit("--jobs %d wrote to stderr:\n%s" % (jobs, p.stderr[-2000:]))
    return p.stdout, save.read_bytes(), p.returncode


def main():
    runner, expected, build = sys.argv[1:4]
    with tempfile.TemporaryDirectory(prefix="equiv-jobs-") as tmp:
        base = run(runner, expected, build, 1, tmp)
        failed = False
        for jobs in (3, os.cpu_count() or 1):
            other = run(runner, expected, build, jobs, tmp)
            for what, a, b in (("output", base[0], other[0]), ("--save file", base[1], other[1]),
                               ("exit status", base[2], other[2])):
                if a != b:
                    print("equiv_jobs: the %s of --jobs %d differs from --jobs 1" % (what, jobs))
                    failed = True
        lines = base[0].count("\n")
        print("equiv_jobs: %s, %d lines of output, %d bytes of cases, --jobs 1, 3 and %d" % (
            "FAIL" if failed else "PASS", lines, len(base[1]), os.cpu_count() or 1))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
