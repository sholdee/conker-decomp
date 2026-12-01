#!/usr/bin/env python3
"""Fail if the build has more IDO warnings than tools/warnings_max.txt allows (a ratchet), or if a
source file includes one of the removed umbrella headers.

    warncheck.py BUILD_LOG LIMIT_FILE [CODE_DIR] [--us-log US_LOG]

BUILD_LOG is the output of a clean `make -C conker` (CI writes it with tee). LIMIT_FILE holds one
number, the most warnings that the build may have. CI reads the limit from the trusted base branch,
so a pull request can lower the limit but not raise it.

--us-log: BUILD_LOG is another version's build (EU: `make -C conker VERSION=eu`) and US_LOG is the
US build of the same tree. Then only the warnings that US does not have count: a warning is the same
when its file, line, number and message are the same (the preprocessor drops the other version's
#if code but keeps the line numbers). A line that warns more times in BUILD_LOG than in US_LOG counts
the difference, so a line that warns only in EU counts. The US limit already counts the shared
warnings; this limit (tools/warnings_max.eu.txt) is for the code of the version's own #if branches
and layouts, so a change that makes an object shared does not raise it.

CODE_DIR is the code tree (conker/). With it, every .c and .h file under its src/ and include/ must
include the headers that it uses: functions.h, variables.h and subsystems.h, which included every
subsystem header, are gone (tools/HEADERS.md). And a file that tests the version macro (`#if VERSION
...`, VERSION_US...) must include version.h itself: without it every VERSION_ name is 0 to the
preprocessor, and the test is quietly the same in every version (CONTRIBUTING.md, "Versions").

Most remaining warnings are intended. They show the original source's form, for example handler
tables whose entries take their own object types (see the comment at ObjType in include/structs.h),
K&R definitions with a prototype (642) and the short stack views of tools/PERFILE.md.
"""
import argparse
import collections
import re
import sys
from pathlib import Path

# cfe: Warning 709: src/game/x.c, line 637: Incompatible pointer type assignment
WARNING = re.compile(r"cfe: Warning (\d+): (\S+), line (\d+): (.*)")
ANY_WARNING = re.compile(r"cfe: Warning (\d+):")
UMBRELLA = re.compile(r'^\s*#\s*include\s*[<"](?:[^>"]*/)?(functions|variables|subsystems)\.h[>"]', re.M)


def umbrella_includes(code_dir):
    """(file, header) for each include of an umbrella header under code_dir/src and code_dir/include."""
    hits = []
    for top in ("src", "include"):
        for path in sorted((code_dir / top).rglob("*")):
            if path.suffix not in (".c", ".h") or not path.is_file():
                continue
            # join continued lines first, as the preprocessor does (backslash-newline and its ??/ trigraph)
            text = re.sub(r"(\\|\?\?/)\r?\n", "", path.read_text(errors="replace"))
            hits += [(path.relative_to(code_dir), m.group(1) + ".h") for m in UMBRELLA.finditer(text)]
    return hits


VERSION_TEST = re.compile(r"^\s*#\s*(?:if|elif|ifdef|ifndef)\b.*\bVERSION(?:_ECTS|_DEBUG|_US|_EU)?\b", re.M)
VERSION_H = re.compile(r'^\s*#\s*include\s*"version\.h"', re.M)


def version_tests_without_header(code_dir):
    """Files under code_dir/src and code_dir/include that test VERSION but do not include version.h."""
    hits = []
    for top in ("src", "include"):
        for path in sorted((code_dir / top).rglob("*")):
            if path.suffix not in (".c", ".h") or not path.is_file() or path.name == "version.h":
                continue
            text = re.sub(r"(\\|\?\?/)\r?\n", "", path.read_text(errors="replace"))
            if VERSION_TEST.search(text) and not VERSION_H.search(text):
                hits.append(path.relative_to(code_dir))
    return hits


def warnings(log):
    """Counter of (file, line, number, message) for each IDO warning in a build log."""
    found = collections.Counter()
    for line in log.read_text(errors="replace").splitlines():
        if m := WARNING.search(line):
            # asm-processor compiles a copy under build/ or build/<v>/: name the source file
            path = re.sub(r"^build/(?:(?:us|eu|debug|ects)/)?(?:gen/)?(?=src/)", "", m.group(2))   # gen/: a C copy of unmatched.py
            found[path, int(m.group(3)), m.group(1), m.group(4).strip()] += 1
        elif m := ANY_WARNING.search(line):
            # a warning line in another form still counts (never drop one): its key is the whole line
            found["?", 0, m.group(1), line[m.start():].strip()] += 1
    return found


def main():
    parser = argparse.ArgumentParser(usage=__doc__.split("\n\n")[1].strip())
    parser.add_argument("log", type=Path)
    parser.add_argument("limit_file", type=Path)
    parser.add_argument("code_dir", type=Path, nargs="?")
    parser.add_argument("--us-log", type=Path)
    args = parser.parse_args()
    log, limit_file = args.log, args.limit_file
    if args.code_dir:
        hits = umbrella_includes(args.code_dir)
        for path, header in hits:
            print(f"{path}: includes {header}")
        if hits:
            sys.exit(f"FAIL: {len(hits)} includes of removed umbrella headers. Include the subsystem headers "
                     "that the file uses instead (tools/HEADERS.md).")
        missing = version_tests_without_header(args.code_dir)
        for path in missing:
            print(f"{path}: tests VERSION but does not include version.h")
        if missing:
            sys.exit(f"FAIL: {len(missing)} files test VERSION without including version.h (CONTRIBUTING.md, "
                     "\"Versions\").")
    found = warnings(log)
    what = "IDO warnings"
    if args.us_log:
        total = sum(found.values())
        found -= warnings(args.us_log)  # keeps the keys whose count is still above 0
        what = f"IDO warnings that US does not have ({total} in all)"
        for (path, line, number, message), n in sorted(found.items()):
            print(f"{path}, line {line}: Warning {number}: {message}" + (f" ({n} times)" if n > 1 else ""))
    codes = collections.Counter()
    for (_, _, number, _), n in found.items():
        codes[number] += n
    count = sum(codes.values())
    limit = int(next(l for l in limit_file.read_text().splitlines() if l.strip() and not l.startswith("#")))
    detail = ", ".join(f"{n} x {c}" for c, n in codes.most_common())
    print(f"{what}: {count} (limit {limit}, {limit_file.name}){': ' + detail if detail else ''}")
    if count > limit:
        sys.exit(f"FAIL: {count - limit} more warnings than the limit. Fix the types (tools/CASTS.md); "
                 "do not add casts to hide them.")
    if count < limit:
        print(f"The build has {limit - count} fewer warnings than the limit: lower tools/{limit_file.name} "
              f"to {count} in this change.")


if __name__ == "__main__":
    main()
