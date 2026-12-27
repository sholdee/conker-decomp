#!/usr/bin/env python3
"""Check the order in which the Clang builds draw random numbers at the sites where the order matters (ADR 0019).

    argorder.py [--builds NAME...] [--sites TSV] [--write] [--jobs N]

C does not fix the order of evaluation of a call's arguments or of the operands of most operators. IDO, the
compiler of the original, and Clang go from left to right; GCC goes from right to left. A scan of the game found
the expressions with two or more random calls where the order changes which value goes where
(port/docs/questions.md, question 65). SITES (default port/tools/argorder_sites.tsv) lists
them, with the order that IDO draws in. This check reads the order from the machine code that each build's
compiler makes, so a compiler update that changes the order fails.

For each file with sites, the check writes a copy in which each random call of a site gets a name of its own,
`eo_<N>`, with the prototype of the routine. It compiles the copy with the build's own command
(compile_commands.json of port/build/cmake-NAME) and reads the relocations of the object: their order is the order
of the calls. The copy changes only the names, so the code is the build's code. The macro sites
(PARTICLE_RANDOM_FLIPS, kind `macro`) read the order of the two draws in the port's definition of the macro, from a
copy of effects.h with named calls.

Columns of SITES: file, function, anchor, occurrence, kind, calls, expected.
- The site starts at the line that holds the anchor text (stripped of indentation), the occurrence-th such
  line in the function. It ends at the `;` of its statement, at a `{` outside parentheses, or at the `)` that
  closes a parenthesis opened before it. Each call of math_random, math_randomU8 or math_randomFloat in it is a
  call of the site, numbered from 0 in the order of the text.
- kind is `call` for the scanned sites. For `macro`, the calls are the two draws of PARTICLE_RANDOM_FLIPS, T
  then S.
- calls is the number of random calls. A different number fails: the source changed.
- expected lists the calls in the order IDO makes them, as numbers or as T and S.

--write fills the expected column from the first build of --builds, after it checks that every build agrees. The
scan found that Clang 18 draws as IDO does at each `call` site, so write only with that Clang. Default builds:
clang-debug and clang-release.
"""
import argparse
import concurrent.futures
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SITES = ROOT / "port/tools/argorder_sites.tsv"
COLUMNS = ["file", "function", "anchor", "occurrence", "kind", "calls", "expected"]
TYPES = {"math_random": "u32", "math_randomU8": "u8", "math_randomFloat": "f32"}
CALL = re.compile(r"\b(math_random(?:U8|Float)?)\s*\(")
FLIPS = ("eo_flipT", "eo_flipS")


def read_sites(path):
    rows = []
    for line in open(path):
        if line.startswith("#") or not line.strip():
            continue
        fields = line.rstrip("\n").split("\t")
        if fields == COLUMNS:
            continue
        if len(fields) != len(COLUMNS):
            raise ValueError(f"{path}: a row needs {len(COLUMNS)} columns: {line!r}")
        row = dict(zip(COLUMNS, fields))
        row["occurrence"], row["calls"] = int(row["occurrence"]), int(row["calls"])
        rows.append(row)
    if not rows:
        raise ValueError(f"{path}: no sites, so the check would prove nothing")
    return rows


def blank(text):
    """TEXT with its comments and string and character literals replaced by spaces (newlines kept), so the offsets
    stay the same and only code is read."""
    pattern = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)
    return pattern.sub(lambda m: re.sub(r"[^\n]", " ", m.group(0)), text)


def function_body(text, name):
    """The start and end offsets of the body of the function definition NAME: a line that starts the definition,
    its `{`, and the first `}` at the start of a line after it (the game's C closes each function so)."""
    for m in re.finditer(r"^[A-Za-z_][^;{}\n]*\b" + re.escape(name) + r"\s*\(", text, re.M):
        close, depth = m.end(), 1
        while depth:
            depth += {"(": 1, ")": -1}.get(text[close], 0)
            close += 1
        brace = text.find("{", close)
        # a prototype ends with `;`; a K&R definition declares its parameters between `)` and `{`
        if brace < 0 or text[close:].lstrip().startswith((";", ",")) or "}" in text[close:brace]:
            continue
        end = text.find("\n}", brace)
        if end >= 0:
            return brace, end + 1
    raise ValueError(f"no definition of {name}")


def site_span(text, row, code=None):
    """The offsets of the site of ROW in TEXT. CODE is TEXT through blank(); the anchor is matched in TEXT."""
    code = blank(text) if code is None else code
    start, end = function_body(code, row["function"])
    seen = 0
    pos = start
    while True:
        line_start = text.find("\n", pos) + 1
        if line_start <= 0 or line_start >= end:
            raise ValueError(f"{row['file']}: {row['function']} has {seen} lines with {row['anchor']!r}, "
                             f"not {row['occurrence']}")
        line_end = text.find("\n", line_start)
        if text[line_start:line_end].strip() == row["anchor"]:
            seen += 1
            if seen == row["occurrence"]:
                break
        pos = line_start
    depth = 0
    for i in range(line_start, end):
        c = code[i]
        if c in "([":
            depth += 1
        elif c in ")]":
            depth -= 1
            if depth < 0:
                return line_start, i
        elif c == ";" or (c == "{" and depth == 0):
            return line_start, i
    raise ValueError(f"{row['file']}: the site of {row['anchor']!r} has no end")


def mark(path, rows):
    """The text of the marked copy of PATH and, for each row, the names of its calls in text order."""
    text = (ROOT / path).read_text()
    code = blank(text)
    positions = {}
    per_row = []
    for row in rows:
        if row["kind"] == "macro":
            a, b = site_span(text, row, code)
            if code[a:b].count("PARTICLE_RANDOM_FLIPS()") != 1:
                raise ValueError(f"{path}: the site of {row['anchor']!r} has no single PARTICLE_RANDOM_FLIPS()")
            per_row.append(list(FLIPS))
            continue
        a, b = site_span(text, row, code)
        calls = [(m.start(1), m.group(1)) for m in CALL.finditer(code, a, b)]
        if len(calls) != row["calls"]:
            raise ValueError(f"{path}: the site of {row['anchor']!r} in {row['function']} has {len(calls)} random "
                             f"calls, not {row['calls']}")
        for at, routine in calls:
            positions.setdefault(at, routine)
        per_row.append(calls)
    names = {at: f"eo_{i}" for i, at in enumerate(sorted(positions))}
    for at in sorted(positions, reverse=True):
        text = text[:at] + names[at] + text[at + len(positions[at]):]
    protos = [f"extern {TYPES[r]} {names[at]}(void);" for at, r in sorted(positions.items())]
    if any(row["kind"] == "macro" for row in rows):
        protos += [f"extern u32 {name}(void);" for name in FLIPS]
    lines = text.split("\n")
    last = max(i for i, line in enumerate(lines) if line.startswith("#include"))
    lines.insert(last + 1, " ".join(protos))
    return "\n".join(lines), [names_of if isinstance(names_of[0], str) else [names[at] for at, _ in names_of]
                              for names_of in per_row]


def marked_effects_h():
    """effects.h with the two draws of the port's PARTICLE_RANDOM_FLIPS named: T, then S in the text."""
    text = (ROOT / "conker/include/effects.h").read_text()
    lines = text.split("\n")
    port = [i for i, line in enumerate(lines) if line.startswith("#define PARTICLE_RANDOM_FLIPS()")]
    if len(port) != 2:
        raise ValueError("effects.h: expected the base and the port definitions of PARTICLE_RANDOM_FLIPS")
    body = lines[port[1]]
    t, s = body.find("PARTICLE_FLIP_T"), body.find("PARTICLE_FLIP_S")
    calls = [m.start(1) for m in CALL.finditer(body)]
    if len(calls) != 2 or not (calls[0] < t < calls[1] < s):
        raise ValueError("effects.h: the port's PARTICLE_RANDOM_FLIPS is not `T draw ... S draw`")
    for at, name in sorted(zip(calls, FLIPS), reverse=True):
        body = body[:at] + name + body[at + len("math_random"):]
    lines[port[1]] = body
    return "\n".join(lines)


def compile_command(build, path):
    db = ROOT / "port/build" / f"cmake-{build}" / "compile_commands.json"
    entries = json.loads(db.read_text())
    want = (ROOT / path).resolve()
    for e in entries:
        if Path(e["directory"], e["file"]).resolve() == want:
            return e["directory"], (shlex.split(e["command"]) if "command" in e else e["arguments"])
    raise ValueError(f"{db}: no command for {path}")


def relocations(obj):
    """The relocated symbols of each section of OBJ, in the order of their offsets."""
    out = subprocess.run(["readelf", "-rW", obj], capture_output=True, text=True, check=True).stdout
    order = []
    section = None
    for line in out.split("\n"):
        m = re.match(r"Relocation section '([^']+)'", line)
        if m:
            section = m.group(1)
            continue
        fields = line.split()
        if section and len(fields) >= 5 and re.fullmatch(r"[0-9a-f]{8,16}", fields[0]):
            order.append((section, int(fields[0], 16), fields[4]))
    return sorted(order)


def measure(build, path, text, tmp):
    directory, cmd = compile_command(build, path)
    src = Path(tmp) / build / path
    src.parent.mkdir(parents=True, exist_ok=True)
    src.write_text(text)
    obj = src.with_suffix(".o")
    args = [cmd[0], "-I", str(Path(tmp) / "include"), "-iquote", str((ROOT / path).parent)]
    skip = False
    for a in cmd[1:]:
        if skip:
            skip = False
            continue
        if a == "-o":
            skip = True
            continue
        if a.startswith("-o") and len(a) > 2:
            continue
        if Path(directory, a).resolve() == (ROOT / path).resolve():
            a = str(src)
        args.append(a)
    args += ["-o", str(obj)]
    run = subprocess.run(args, cwd=directory, capture_output=True, text=True)
    if run.returncode:
        raise ValueError(f"{build}: {path} did not compile:\n{run.stderr[-2000:]}")
    first = {}
    for section, offset, symbol in relocations(obj):
        first.setdefault(symbol, (section, offset))
    return first


def order_of(first, names, flips):
    if any(n not in first for n in names):
        return None
    ranked = sorted(names, key=lambda n: first[n])
    if flips:
        return ["T" if n == FLIPS[0] else "S" for n in ranked]
    return [str(names.index(n)) for n in ranked]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--builds", nargs="+", default=["clang-debug", "clang-release"])
    ap.add_argument("--sites", type=Path, default=SITES)
    ap.add_argument("--write", action="store_true", help="fill the expected column from the first build")
    ap.add_argument("--jobs", type=int, default=os.cpu_count())
    args = ap.parse_args()
    rows = read_sites(args.sites)
    by_file = {}
    for row in rows:
        by_file.setdefault(row["file"], []).append(row)
    marked = {path: mark(path, file_rows) for path, file_rows in by_file.items()}
    with tempfile.TemporaryDirectory(prefix="argorder-", dir=ROOT / "port/build") as tmp:
        (Path(tmp) / "include").mkdir()
        (Path(tmp) / "include/effects.h").write_text(marked_effects_h())
        with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
            jobs = {(b, p): pool.submit(measure, b, p, marked[p][0], tmp) for b in args.builds for p in marked}
            first = {key: job.result() for key, job in jobs.items()}
    failures = 0
    for path, file_rows in by_file.items():
        for row, names in zip(file_rows, marked[path][1]):
            orders = {b: order_of(first[(b, path)], names, row["kind"] == "macro") for b in args.builds}
            where = f"{path} {row['function']}: {row['anchor'][:60]!r} ({row['occurrence']})"
            if args.write:
                if len({" ".join(o) if o else None for o in orders.values()}) != 1 or orders[args.builds[0]] is None:
                    print(f"FAIL: {where}: the builds disagree or a call is missing: {orders}")
                    failures += 1
                else:
                    row["expected"] = " ".join(orders[args.builds[0]])
                continue
            for b, o in orders.items():
                if o is None or " ".join(o) != row["expected"]:
                    print(f"FAIL: {where}: {b} draws in the order {' '.join(o) if o else 'unknown'}, "
                          f"IDO in the order {row['expected']}")
                    failures += 1
    if args.write and not failures:
        header = [line for line in open(args.sites) if line.startswith("#")]
        with open(args.sites, "w") as out:
            out.writelines(header)
            out.write("\t".join(COLUMNS) + "\n")
            for row in rows:
                out.write("\t".join(str(row[c]) for c in COLUMNS) + "\n")
    checked = len(rows) * len(args.builds)
    if failures:
        print(f"argorder: {failures} of {checked} site orders differ from IDO's ({', '.join(args.builds)})")
        return 1
    print(f"argorder: {len(rows)} sites in {len(by_file)} files draw in IDO's order in {', '.join(args.builds)}")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"argorder: {error}")
