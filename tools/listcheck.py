#!/usr/bin/env python3
"""listcheck.py — the ratchet of the other versions: shared code never goes back to asm.

    listcheck.py BASE_CODE_DIR CODE_DIR

BASE_CODE_DIR is conker/ of the base branch (CI: the trusted checkout), CODE_DIR is conker/ of the change.
For each other version v (a conker/conker.<v>.yaml with a conker/unmatched.<v>.txt), it reads both trees'
yaml and list, without a build:

- the shared objects of v: the code entries (`c`, `hasm`) whose name is not in unmatched.<v>.txt, with
  their code bytes (from the entry's start to the next code entry, or to the segment's first data entry),
  the same figures as tools/progress.py's "versions";
- the change fails if an object that is shared in the base is not shared in the change, if one shrinks,
  if the shared code bytes of v go down, or if the list gains a name that the base list does not have.

A file that tools/mvfile.py renamed keeps its place only as a real move: the US yaml (conker.us.yaml) has
the new name at the old name's start, the old name is gone from the US yaml and from conker/src, and the
new source file exists. Any other disappearance counts as a loss. A version whose list is new in the
change is not compared (it starts its ratchet). There is no limit to raise: shared code that has to go
back to asm needs the maintainer (CONTRIBUTING.md, "Versions").

Plain Python with no third-party module: CI runs it from the base branch, outside the toolchain image.
"""
import re
import sys
from pathlib import Path

LIST_ENTRY = re.compile(r"^\s+-\s*\[\s*(0x[0-9A-Fa-f]+)\s*(?:,\s*([.\w]+)\s*)?(?:,\s*([\w/]+)\s*)?\]")
DICT_ENTRY = re.compile(r"^\s+-\s*\{(.*)\}")
SEGMENT = re.compile(r"^  - name:\s*(\w+)")
END = re.compile(r"^  - \[\s*(0x[0-9A-Fa-f]+)\s*\]")
CODE_SEGS = ("init", "game", "debugger")


def read(path):
    if path.is_symlink():
        sys.exit(f"{path}: a symlink, refusing")
    return path.read_text()


def names(text):
    return [n for n in (l.split("#", 1)[0].strip() for l in text.splitlines()) if n]


def segments(text):
    """[(segment name, start, [(start, type, name)])] and the end of the bin, from a splat yaml's lines."""
    segs, end, cur = [], None, None
    for line in text.splitlines():
        m = SEGMENT.match(line)
        if m:
            cur = [m.group(1), None, []]
            segs.append(cur)
            continue
        m = END.match(line)
        if m:
            end, cur = int(m.group(1), 16), None
            continue
        if cur is None:
            continue
        m = re.match(r"^    start:\s*(0x[0-9A-Fa-f]+)", line)
        if m:
            cur[1] = int(m.group(1), 16)
            continue
        m = LIST_ENTRY.match(line)
        if m:
            cur[2].append((int(m.group(1), 16), m.group(2) or "asm", m.group(3)))
            continue
        m = DICT_ENTRY.match(line)
        if m:
            f = dict(kv.split(":", 1) for kv in m.group(1).split(",") if ":" in kv)
            f = {k.strip(): v.strip() for k, v in f.items()}
            cur[2].append((int(f["start"], 16), f.get("type"), f.get("name")))
    return segs, end


def code_entries(text):
    """{name: (start, code bytes, type)} of the named code entries (c, hasm, asm) of a yaml."""
    segs, end = segments(text)
    starts = sorted(s[1] for s in segs if s[1] is not None) + ([end] if end is not None else [])
    out = {}
    for name, start, subs in segs:
        if name not in CODE_SEGS or start is None:
            continue
        nxt = min([x for x in starts if x > start] or [start])
        code = [s for s in subs if s[1] in ("c", "hasm", "asm")]
        stop = min([s[0] for s in subs if s[1] not in ("c", "hasm", "asm")] + [nxt])
        for (a, typ, n), b in zip(code, [s[0] for s in code[1:]] + [stop]):
            if n:
                out.setdefault(n, (a, b - a, typ))
    return out


def shared(code, listed):
    return {n: size for n, (_, size, typ) in code.items() if typ in ("c", "hasm") and n not in listed}


def moves(base, head):
    """{old: new} for the files that were really moved: the US yaml has the new name at the old one's
    start, the old name is gone from the US yaml and the source tree, and the new source exists."""
    b = {n: a for n, (a, _, _) in code_entries(read(base / "conker.us.yaml")).items()}
    h = {n: a for n, (a, _, _) in code_entries(read(head / "conker.us.yaml")).items()}
    at = {a: n for n, a in h.items()}
    out = {}
    for old, a in b.items():
        new = at.get(a)
        if old in h or not new or new in b:
            continue
        gone = not any((head / "src" / f"{old}{x}").exists() for x in (".c", ".s"))
        there = any((head / "src" / f"{new}{x}").exists() for x in (".c", ".s"))
        if gone and there:
            out[old] = new
    return out


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    base, head = Path(sys.argv[1]), Path(sys.argv[2])
    moved = moves(base, head)
    bad = []
    for lp in sorted(head.glob("unmatched.*.txt")):
        ver = lp.name.split(".")[1]
        bl, by, hy = base / lp.name, base / f"conker.{ver}.yaml", head / f"conker.{ver}.yaml"
        if not bl.exists() or not by.exists():
            print(f"{ver}: new in this change, not compared")
            continue
        old_list, new_list = set(names(read(bl))), names(read(lp))
        for n in new_list:
            if n not in old_list and not any(moved.get(o) == n for o in old_list):
                bad.append(f"{ver}: unmatched.{ver}.txt adds {n}")
        b_sh = shared(code_entries(read(by)), old_list)
        h_sh = shared(code_entries(read(hy)), set(new_list))
        for n, size in sorted(b_sh.items()):
            m = moved.get(n, n)
            if m not in h_sh:
                bad.append(f"{ver}: {n} is no longer built from the shared source")
            elif h_sh[m] < size:
                bad.append(f"{ver}: {n} shares {h_sh[m]} code bytes, the base {size}")
        bt, ht = sum(b_sh.values()), sum(h_sh.values())
        print(f"{ver}: shared objects {len(h_sh)} (base {len(b_sh)}), shared code bytes {ht:,d} (base {bt:,d}), "
              f"listed {len(new_list)} (base {len(old_list)})")
        if ht < bt:
            bad.append(f"{ver}: the shared code bytes go down")
    if bad:
        print("\n".join(bad))
        sys.exit("FAIL: shared code may not go back to a version's ROM asm (CONTRIBUTING.md, \"Versions\")")


if __name__ == "__main__":
    main()
