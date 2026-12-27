#!/usr/bin/env python3
"""Choose the specs of the deep run (port/docs/research/hasm-equiv.md, "Fixed cases and the deep run").

    deep.py [--base REF] [--all] [--out FILE]

The deep run is `harness.py --count 20` on some specs. port/ci.sh runs it in GCC Release and Clang Release. This
script names the specs (each a routine of port/tools/equiv/specs/<file>.py, by its name) whose spec file or whose C
version changed. A change is a difference between the base (port/tools/portbase.py; REF names its branch) and the
working tree, untracked files included. If git cannot give the base, the script fails. A change to a file that every spec runs through names every spec: the
tool's own files outside specs/ (the interpreter mips.py, fpu.py, harness.py, deep.py, expected.tsv ...), a C
header (.h) of port/ or conker/ outside port/front/ and port/launcher/ (programs apart from the game build), the
runner port/tests/equiv_runner.c, or port/CMakeLists.txt.

The spec file of a spec is its file in specs/ and each spec file that it imports. The C version of a spec is each C
file in port/src (port/src/asm included) that defines a function that the spec names: the routine, its runner
adapter (c_name) or a routine of its coverage list. It also has each C version file that defines a function that
one of these files calls (not a static one), and so on (port/src/asm/shared.c, for example). A C version file is a file of
port/src/asm or a file that defines a function that a spec names. --all names every spec. --out FILE writes the
names as a CMake list ("all" for --all; empty for none). The last line of the output is "deep run: ..." .
"""
import argparse
import importlib
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
PORT = HERE.parent.parent
REPO = PORT.parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE / "specs"))
sys.path.append(str(PORT / "tools"))
import portbase  # noqa: E402


# Words that the pattern of defined_functions can take for a name: a label at the start of a line, then "if (" on the
# next line, looks like a definition of "if".
C_KEYWORDS = {"if", "for", "while", "switch", "return", "sizeof", "do", "else", "case"}


def defined_functions(text, exported=False):
    """The names of the functions that a C file defines: a name at the start of a line, then "(", and "{" before
    the next ";". exported: only those that other files can call (not static)."""
    names = set()
    for m in re.finditer(r"^[A-Za-z_][^;{}()=#]*?\b([A-Za-z_]\w*)\s*\(", text, re.M):
        stop = re.compile(r"[;{]").search(text, m.end())
        if stop and stop.group() == "{" and not (exported and m.group().startswith("static")):
            names.add(m.group(1))
    return names - C_KEYWORDS


def spec_imports(stems):
    """{spec file stem: the stems of the spec files that it imports, directly or through another one}."""
    direct = {}
    for stem in stems:
        text = (HERE / "specs" / (stem + ".py")).read_text()
        direct[stem] = {m for m in re.findall(r"^\s*(?:from|import)\s+(?:specs\.)?(\w+)", text, re.M)
                        if m in stems and m != stem}
    out = {}
    for stem in stems:
        seen, todo = set(), list(direct[stem])
        while todo:
            m = todo.pop()
            if m not in seen:
                seen.add(m)
                todo += direct[m]
        out[stem] = seen
    return out


def spec_sources():
    """{spec name: the repository paths of its spec files and of its C version}."""
    defs, exports, calls = {}, {}, {}
    for path in sorted((PORT / "src").rglob("*.c")):
        rel = path.relative_to(REPO).as_posix()
        text = path.read_text(errors="replace")
        for name in defined_functions(text):
            defs.setdefault(name, set()).add(rel)
        for name in defined_functions(text, exported=True):
            exports.setdefault(name, set()).add(rel)
        code = re.sub(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\\n])*"', " ", text, flags=re.S)  # no comments or strings
        calls[rel] = set(re.findall(r"\b([A-Za-z_]\w*)\s*\(", code))
    stems = sorted(p.stem for p in (HERE / "specs").glob("*.py"))
    imports = spec_imports(stems)
    named = {}
    for stem in stems:
        for spec in importlib.import_module(stem).SPECS:
            direct = set()
            for name in [spec.entry, spec.c_name] + list(spec.cover):
                direct |= defs.get(name, set())
            named[spec.name] = (stem, direct)
    versions = set(calls) & ({p for p in calls if p.startswith("port/src/asm/")} |
                             {p for _, direct in named.values() for p in direct})
    out = {}
    for spec_name, (stem, direct) in named.items():
        files, todo = set(direct), list(direct)
        while todo:
            for name in calls.get(todo.pop(), ()):
                for path in exports.get(name, set()) & versions:
                    if path not in files:
                        files.add(path)
                        todo.append(path)
        files |= {"port/tools/equiv/specs/%s.py" % s for s in {stem} | imports[stem]}
        out[spec_name] = files
    return out


def touches_every_spec(path):
    """True if a change to this repository path can change the result of every spec."""
    tool = "port/tools/equiv/"
    if path.startswith(tool) and not path.startswith(tool + "specs/"):
        return True
    if path.endswith(".h") and path.startswith(("port/", "conker/")):
        return not path.startswith(("port/front/", "port/launcher/"))
    return path in ("port/tests/equiv_runner.c", "port/CMakeLists.txt")


def select(changed, sources):
    """(the chosen names, the reason) for the changed paths and the {spec: paths} of spec_sources(). ["all"] when a
    path touches every spec."""
    common = sorted(p for p in changed if touches_every_spec(p))
    if common:
        return ["all"], "every spec (%s changed)" % " ".join(common)
    chosen = [name for name, files in sources.items() if files & changed]
    return chosen, " ".join(chosen)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--base")
    ap.add_argument("--all", action="store_true", help="every spec")
    ap.add_argument("--out", help="write the names here, as a CMake list")
    a = ap.parse_args(argv)
    if a.all:
        chosen, text = ["all"], "every spec (--all)"
    else:
        try:
            base = portbase.find(REPO, a.base)
            changed = set(portbase.changed_files(base))
        except portbase.BaseError as e:
            raise SystemExit("deep.py: no base: %s" % e)
        sources = spec_sources()
        for name, files in sources.items():
            hit = sorted(files & changed)
            print("%-36s %s%s" % (name, " ".join(sorted(files)), "  CHANGED: " + " ".join(hit) if hit else ""))
        chosen, text = select(changed, sources)
        text = text or "none (no spec file, C version or common file changed since the merge base with %s)" % base.name
    if a.out:
        Path(a.out).write_text(";".join(chosen))
    print("deep run: %s" % text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
