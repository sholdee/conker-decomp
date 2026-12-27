#!/usr/bin/env python3
"""Fail if the census of the game source has more host-compiler warnings or failed files than
port/warnings_max.txt allows (a ratchet, as tools/warncheck.py and tools/devicecheck.py).

    warnlimit.py [--census DIR] [--limits FILE] [--base-ref BRANCH] [--no-base] [--write]

DIR holds the census of port/tools/census.py (default port/build/census): <cc>/summary.json for each
compiler. FILE (default port/warnings_max.txt) has one line `CC SET CLASS COUNT` for each count:
- CC is gcc, clang or gcc64. SET is game (conker/src without libultra) or libultra (conker/src/libultra).
- CLASS is a warning option (`-Wincompatible-pointer-types`, `(no flag)` for a warning without one) or
  `failed-files`, the number of files that do not compile.
A warning count is the number of unique sites (file, line, class, message) in the set: a warning in a
header counts once, however many files include it. A class that the file does not name has the limit 0.
The file also names the compiler versions, in lines `# compiler CC: VERSION`, and the census command of a
game file, in lines `# flags CC: COMMAND`. The census must come from the same versions and flags, or the
check fails: another version gives other warnings, and a `-Wno-...` switch would hide them.

A change to the flags is a change of its own: when the flags differ from the base file's, the check fails
if the change also touches conker/, and it compares the counts with the change's own limits only.

The ratchet rules are in port/tools/ratchet.py: a row is `CC SET CLASS LIMIT pending=N`, and count +
pending must equal the limit; a count above its base limit fails; a raise (of the limit and pending by the
same amount) is a change of the limit files only, merged into the base first. --write keeps the pending
amounts of FILE.
The base limits are the file at the merge base with BRANCH (port/tools/portbase.py gives the default). If git cannot give the
merge base, the check fails; --no-base skips the base on purpose (the change's own limits are the base).
--write writes FILE from the census (the counts as they are now) and does not check.

The compilers go on after an error, so a failed file still gives most of its warnings. -O0 leaves out the
warnings that need flow analysis.
"""
import argparse
import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ratchet  # noqa: E402

PORT = Path(__file__).resolve().parent.parent
COMPILERS = ("gcc", "clang", "gcc64")
VERSION_LINE = re.compile(r"^#\s*compiler\s+(\w+):\s*(.*?)\s*$", re.M)
FLAGS_LINE = re.compile(r"^#\s*flags\s+(\w+):\s*(.*?)\s*$", re.M)

HEADER = """\
# The census counts unique warning sites and failed files for each target and source set.
# gcc and clang use 32 bits. gcc64 uses 64 bits and only compiles the files.
# Each row gives `CC SET CLASS LIMIT`. An unlisted class has a limit of 0.
# A row can end in `pending=N`. The count plus the pending amount must equal the limit.
# If a count falls, lower its limit in the same change.
# To raise a limit, add the same amount to the limit and the pending amount.
# Merge that change first. Change only the limit files in it.
# Change the flags separately. -O0 omits warnings that need flow analysis.
# See "Checks" in port/docs/testing.md, port/tools/census.py and port/tools/warnlimit.py.
"""


def counts_from(census):
    counts, versions, flags = {}, {}, {}
    for cc in COMPILERS:
        path = Path(census) / cc / "summary.json"
        if not path.exists():
            raise FileNotFoundError(f"{path} is missing: run port/tools/census.py first")
        summary = json.loads(path.read_text())
        versions[cc] = summary["compiler"]
        flags[cc] = summary["command"]
        for which in ("game", "libultra"):
            counts[f"{cc} {which} failed-files"] = summary[which]["failed"]
            for klass, n in summary[which]["warnings"].items():
                counts[f"{cc} {which} {klass}"] = n
    return counts, versions, flags


def render(counts, versions, flags, pending=None):
    """The limit file for counts, with the pending amounts of `pending` (KEY -> N) on their rows."""
    pending = pending or {}
    lines = [HEADER] + [f"# compiler {cc}: {versions[cc]}\n" for cc in COMPILERS]
    lines += [f"# flags {cc}: {flags[cc]}\n" for cc in COMPILERS]
    for cc in COMPILERS:
        for which in ("game", "libultra"):
            keys = sorted((k for k in set(counts) | set(pending) if k.startswith(f"{cc} {which} ") and
                           (counts.get(k) or pending.get(k) or k.endswith("failed-files"))),
                          key=lambda k: (not k.endswith("failed-files"), -counts.get(k, 0), k))
            lines += [ratchet.format_row(k, counts.get(k, 0) + pending.get(k, 0), pending.get(k, 0)) + "\n"
                      for k in keys]
    return "".join(lines)


def check(counts, versions, flags, limits_path, base_ref=None, no_base=False):
    text = Path(limits_path).read_text()
    own = ratchet.parse_limits(text, str(limits_path))
    failures, notes, other_paths = [], [], None
    pinned, pinned_flags = dict(VERSION_LINE.findall(text)), dict(FLAGS_LINE.findall(text))
    for cc in COMPILERS:
        if pinned.get(cc) != versions[cc]:
            failures.append(f"the census used {versions[cc]!r}, but {limits_path} is for {pinned.get(cc)!r}. Run "
                            "the census in the toolchain container (port/toolchain/run.sh).")
        if pinned_flags.get(cc) != flags[cc]:
            failures.append(f"the census of {cc} used other flags than {Path(limits_path).name} names. A change to "
                            "the flags is a change of its own: write the file again with --write.")
    if no_base:
        base, note = None, "--no-base: the change's own limits are the base"
    else:
        try:
            base_text, note, commit = ratchet.base_text(limits_path, base_ref)
        except ratchet.BaseError as e:
            return failures + [f"no base: {e}. Use --no-base only on purpose."], notes, []
        base = None if base_text is None else ratchet.parse_limits(base_text, f"{limits_path} of the base")
        if base_text is not None and dict(FLAGS_LINE.findall(base_text)) != pinned_flags:
            touched = ratchet.changed_paths(Path(limits_path).resolve().parent, commit, ":/conker")
            if touched:
                failures.append(f"this change sets new census flags and also changes {len(touched)} files under "
                                f"conker/ (for example {touched[0]}). A change to the flags is a change of its own.")
            notes.append("NOTE: the census flags differ from the base: the counts are compared with this change's "
                         "own limits only. A reviewer must read the new flags.")
            # the own limits, with the base's pending amounts: a flag change cannot add a pending amount
            base = {k: (limit, (base or {}).get(k, (0, 0))[1]) for k, (limit, _) in own.items()}
        other_paths = ratchet.other_changes(Path(limits_path).resolve().parent, commit)
    notes.insert(0, note)
    more, rnotes, rows = ratchet.compare(counts, own, base, open_keys=True, limit_name=Path(limits_path).name,
                                         other_paths=other_paths)
    return failures + more, notes + rnotes, rows


def main():
    ap = argparse.ArgumentParser(usage=__doc__.split("\n\n")[1].strip())
    ap.add_argument("--census", type=Path, default=PORT / "build" / "census")
    ap.add_argument("--limits", type=Path, default=PORT / "warnings_max.txt")
    ap.add_argument("--base-ref")
    ap.add_argument("--no-base", action="store_true", help="skip the base on purpose")
    ap.add_argument("--write", action="store_true")
    args = ap.parse_args()
    try:
        counts, versions, flags = counts_from(args.census)
    except FileNotFoundError as e:
        sys.exit(f"FAIL: {e}")
    if args.write:
        old = ratchet.read_limits(args.limits) if args.limits.exists() else {}
        args.limits.write_text(render(counts, versions, flags, {k: p for k, (_, p) in old.items() if p}))
        print(f"wrote {args.limits}")
        return
    failures, notes, rows = check(counts, versions, flags, args.limits, args.base_ref, args.no_base)
    for note in notes:
        print(note)
    for cc in COMPILERS:
        for which in ("game", "libultra"):
            mine = [(k, n, limit) for k, n, limit in rows if k.startswith(f"{cc} {which} ")]
            warn = sum(n for k, n, _ in mine if not k.endswith("failed-files"))
            failed = next((n for k, n, _ in mine if k.endswith("failed-files")), 0)
            print(f"{cc:5} {which:8} failed files {failed:4}  warning sites {warn:5}")
    if failures:
        sys.exit("FAIL:\n  " + "\n  ".join(failures))


if __name__ == "__main__":
    main()
