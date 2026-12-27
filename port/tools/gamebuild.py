#!/usr/bin/env python3
"""Write the CMake list of the game's C files and their flags, for the port's game build (port/CMakeLists.txt).

    gamebuild.py OUT.cmake

The file set and the flags are the census's (port/tools/census.py): every US C file under conker/src, each
with the -I and -D flags that conker/Makefile gives it, the dialect and maths switches of ADR 0010 and the
-fno-builtin list of port/nobuiltin.txt. The files that port/replaced.tsv names are left out: the port's
platform layer replaces them (the SDK's thread, message, PI, SI and VI code). Every other file is built, so a
missing piece shows as a trap stub, not as a missing file.

OUT.cmake sets:
- GAME_SOURCES: the absolute paths of the files to build,
- GAME_REPLACED: the files that port/replaced.tsv leaves out,
- GAME_COMMON_OPTIONS: the switches of every game file (without the sanitizers and without -O),
and one set_source_files_properties() for each file, with its own -I and -D flags and the rows of
port/gamebuild.tsv (build flags that the host needs, each with its reason).
"""
import shlex
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import census  # noqa: E402

PORT = census.PORT
CONKER = census.CONKER
REPLACED = PORT / "replaced.tsv"
EXTRA = PORT / "gamebuild.tsv"


def read_extra(path=EXTRA):
    """The rows of port/gamebuild.tsv: {file or *: [flags]}."""
    extra = {}
    for line in Path(path).read_text().splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        parts = line.split("\t")
        if len(parts) != 3 or not parts[2].strip():
            sys.exit(f"FAIL: {path.name}: {line[:60]}: want FILE<TAB>FLAGS<TAB>REASON")
        extra.setdefault(parts[0], []).extend(shlex.split(parts[1]))
    return extra


def read_replaced(path=REPLACED):
    """The rows of port/replaced.tsv: (path or directory under conker/, reason)."""
    rows = []
    for line in Path(path).read_text().splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        what, _, why = line.partition("\t")
        if not why.strip():
            sys.exit(f"FAIL: {path.name}: {what}: no reason")
        rows.append((what.strip(), why.strip()))
    return rows


def is_replaced(rel, rows):
    for what, _ in rows:
        if rel == what or (what.endswith("/") and rel.startswith(what)):
            return True
    return False


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__.split("\n\n")[1].strip())
    game, ultra, stems, extra = census.makefile_flags()
    builtins = census.read_nobuiltin()
    if problems := census.check_nobuiltin(builtins, census.builtin_names()):
        sys.exit("FAIL: nobuiltin.txt:\n  " + "\n  ".join(problems))
    rows = read_replaced()
    for what, _ in rows:
        if not (CONKER / what).exists():
            sys.exit(f"FAIL: {REPLACED.name}: {what} does not exist")
    common = ["-std=gnu89"] + census.DIALECT + census.SEMANTICS + [f"-fno-builtin-{n}" for n in builtins]
    added = read_extra()
    for what in added:
        if what != "*" and not (CONKER / what).exists():
            sys.exit(f"FAIL: {EXTRA.name}: {what} does not exist")
    common += ["-include", "PR/ultratypes.h", "-DNATIVE_PORT=1"] + added.get("*", [])
    q = lambda items: " ".join('"' + i.replace('"', '\\"') + '"' if any(c in i for c in ' "()') else i for i in items)
    out = ["# Written by port/tools/gamebuild.py. Do not edit.",
           f"set(GAME_COMMON_OPTIONS {q(common)})"]
    sources, replaced = [], []
    for rel in census.file_set():
        if is_replaced(rel, rows):
            replaced.append(rel)
            continue
        stem = rel[len("src/libultra/"):-2] if rel.startswith("src/libultra/") else None
        own = (ultra if stem in stems else game) + extra.get(rel, [])
        own = own + ([] if "-D_LANGUAGE_C" in own else ["-D_LANGUAGE_C"])
        incs = [str(PORT / "include")] + [str(CONKER / f[2:]) for f in own if f.startswith("-I")]
        defs = [f[2:] for f in own if f.startswith("-D")]
        path = CONKER / rel
        sources.append(str(path))
        dq = lambda d: '"' + d.replace("\\", "\\\\").replace('"', '\\"') + '"'
        # IDO's SDK aliases long double to double. In particular _Litob must see
        # the same _Pft.s offset as the game formatter that supplies its buffer.
        opts = (["-mlong-double-64"] if stem in stems else []) + added.get(rel, [])
        out.append(f"set_source_files_properties({path} PROPERTIES INCLUDE_DIRECTORIES \"{';'.join(incs)}\" "
                   f"COMPILE_DEFINITIONS {dq(';'.join(defs))} COMPILE_OPTIONS \"{';'.join(opts)}\")")
    out.insert(2, "set(GAME_SOURCES\n  " + "\n  ".join(sources) + ")")
    out.insert(3, "set(GAME_REPLACED\n  " + "\n  ".join(replaced) + ")")
    Path(sys.argv[1]).write_text("\n".join(out) + "\n")
    print(f"gamebuild: {len(sources)} game files, {len(replaced)} replaced by the port")
    return 0


if __name__ == "__main__":
    sys.exit(main())
