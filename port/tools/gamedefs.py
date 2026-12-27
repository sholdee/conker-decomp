#!/usr/bin/env python3
"""Write the table of the game's function definitions for rules R2 and R9 of port/tools/idorewrite.py: the high mode (the
macOS layout, ADR 0021), and --zext-pointers --defs, R2 with H = 0, in every other
64-bit Clang tree.

    gamedefs.py BUILD OUT [--depfile FILE] [--jobs N]

The rewrite widens an i32 argument where the definition of the callee takes a pointer. A game object does not see
the definitions of other objects, so this first pass reads all of them. For each object of the target `game` in
BUILD/compile_commands.json, it runs the object's own compile command with `-S -emit-llvm -Xclang
-disable-llvm-passes` in place of `-c`: the front end only, as step 1 of idorewrite.py. It takes the external
definitions of the IR (idorewrite.definition_entries: not internal, private or available_externally) and writes
OUT as JSON: {"functions": {NAME: {"ret": TYPE, "params": [TYPE, ...], "variadic": BOOL}}}. If any fixed parameter
has signext or zeroext, the entry also has "extensions" in parameter order, with null for each parameter without
either attribute. R9 uses this list to narrow arguments on Apple arm64. Two objects that define one name with
different types or extensions stop the build. OUT is written only when its contents change, so that the game
objects are not built again for nothing. --depfile writes the headers and sources that the objects read, for the
build's dependency on OUT. The port's functions are not in the table, so the call rules R2 to R5 (and R2 with H = 0)
leave calls into port code unchanged. Rule R8 still widens the 32-bit tail arguments of a variadic port call, such as port_fatal.
"""
import argparse
import json
import os
import shlex
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import idorewrite  # noqa: E402

TARGET_DIR = "CMakeFiles/game.dir/"


def game_commands(build):
    """[(directory, arguments, source)] of the objects of the target game in BUILD's compile_commands.json."""
    entries = json.loads((Path(build) / "compile_commands.json").read_text())
    out = []
    for e in entries:
        args = shlex.split(e["command"]) if "command" in e else list(e["arguments"])
        if "-o" not in args or not args[args.index("-o") + 1].startswith(TARGET_DIR):
            continue
        out.append((e["directory"], args, e["file"]))
    return out


def front_end(args, ll, dep):
    """The command of args, with the front end to IR file ll in place of the compile, and its dependencies in dep."""
    cmd = []
    i = 0
    while i < len(args):
        a = args[i]
        if a == "-c":
            cmd += ["-S", "-emit-llvm", "-Xclang", "-disable-llvm-passes"]
        elif a == "-o":
            cmd += ["-o", ll]
            i += 1
        elif a in ("-MD", "-MMD"):
            pass
        elif a in ("-MT", "-MF", "-MQ"):
            i += 1
        else:
            cmd.append(a)
        i += 1
    return cmd + ["-MD", "-MF", dep, "-MT", "gamedefs"]


def read_deps(dep):
    text = Path(dep).read_text().replace("\\\n", " ")
    return text.split(":", 1)[1].split() if ":" in text else []


def merge(results):
    """The table of [(source, entries)]. Raises SystemExit on a name defined with two signatures."""
    table, where = {}, {}
    for source, entries in results:
        for name, entry in entries.items():
            if name in table and table[name] != entry:
                raise SystemExit("gamedefs.py: %s is defined as %s in %s and as %s in %s"
                                 % (name, table[name], where[name], entry, source))
            table[name] = entry
            where.setdefault(name, source)
    return {name: table[name] for name in sorted(table)}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("build")
    ap.add_argument("out")
    ap.add_argument("--depfile")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    args = ap.parse_args(argv)
    commands = game_commands(args.build)
    if not commands:
        raise SystemExit("gamedefs.py: no object of the target game in %s/compile_commands.json" % args.build)
    with tempfile.TemporaryDirectory() as tmp:
        def one(item):
            k, (directory, cmd, source) = item
            ll, dep = os.path.join(tmp, "%d.ll" % k), os.path.join(tmp, "%d.d" % k)
            r = subprocess.run(front_end(cmd, ll, dep), cwd=directory, capture_output=True, text=True)
            if r.returncode != 0:
                raise SystemExit("gamedefs.py: the front end failed on %s:\n%s" % (source, r.stderr))
            entries = idorewrite.definition_entries(Path(ll).read_text())
            deps = read_deps(dep)
            os.remove(ll)
            return source, entries, [os.path.join(directory, d) for d in deps]
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            results = list(pool.map(one, enumerate(commands)))
    table = merge([(source, entries) for source, entries, _ in results])
    text = '{"functions": {\n%s\n}}\n' % ",\n".join("%s: %s" % (json.dumps(name), json.dumps(table[name], sort_keys=True))
                                                  for name in table)
    out = Path(args.out)
    if not out.exists() or out.read_text() != text:
        out.write_text(text)
    if args.depfile:
        deps = sorted({os.path.normpath(d) for _, _, ds in results for d in ds})
        Path(args.depfile).write_text("%s: %s\n" % (args.out, " \\\n  ".join(d.replace(" ", "\\ ") for d in deps)))
    print("gamedefs.py: %d definitions from %d game objects" % (len(table), len(commands)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
