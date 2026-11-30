#!/usr/bin/env python3
"""listcheck.py — the not-yet-matched lists only shrink.

    listcheck.py BASE_CODE_DIR CODE_DIR

BASE_CODE_DIR is conker/ of the base branch (CI: the trusted checkout), CODE_DIR is conker/ of the change.
For each conker/unmatched.<v>.txt of the change, every name must already be in the base branch's list:
removing a name (the object now builds from the shared source) is always fine, adding one is not. A name
that tools/mvfile.py renamed counts as the old one: the base yaml had the old name at the same address
and the change's yaml has the new name there instead. A version whose list is new in the change is not
checked (it starts its list). There is no limit to raise: an object that has to go back to asm needs
the maintainer (CONTRIBUTING.md, "Versions").
"""
import re
import sys
from pathlib import Path

ENTRY = re.compile(r"^\s*-\s*(?:\[\s*(0x[0-9A-Fa-f]+)\s*,\s*[.\w]+\s*,\s*([\w/]+)\s*\]|\{.*\})")


def read(path):
    if path.is_symlink():
        sys.exit(f"{path}: a symlink, refusing")
    return path.read_text()


def names(text):
    return [n for n in (l.split("#", 1)[0].strip() for l in text.splitlines()) if n]


def starts(text):
    """{object name: its first entry (start, or vram for bss)} of a yaml."""
    out = {}
    for line in text.splitlines():
        m = ENTRY.match(line)
        if not m:
            continue
        if m.group(1):
            out.setdefault(m.group(2), int(m.group(1), 16))
            continue
        n = re.search(r"\bname:\s*([\w/]+)", line)
        a = re.search(r"\bvram:\s*(0x[0-9A-Fa-f]+)", line) or re.search(r"\bstart:\s*(0x[0-9A-Fa-f]+)", line)
        if n and a:
            out.setdefault(n.group(1), int(a.group(1), 16))
    return out


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    base, head = Path(sys.argv[1]), Path(sys.argv[2])
    bad = []
    for lp in sorted(head.glob("unmatched.*.txt")):
        ver = lp.name.split(".")[1]
        bp = base / lp.name
        if not bp.exists():
            print(f"{lp.name}: new in this change, not compared")
            continue
        old, new = set(names(read(bp))), names(read(lp))
        added = [n for n in new if n not in old]
        if added:
            by = base / f"conker.{ver}.yaml"
            hy = head / f"conker.{ver}.yaml"
            b_at = starts(read(by)) if by.exists() else {}
            h_at = starts(read(hy)) if hy.exists() else {}
            moved = {b_at[o] for o in old - set(new) if o in b_at and o not in h_at}
            added = [n for n in added if h_at.get(n) not in moved]
        bad += [f"{lp.name}: adds {n}" for n in added]
        print(f"{lp.name}: {len(new)} objects (base {len(old)})")
    if bad:
        print("\n".join(bad))
        sys.exit("FAIL: a not-yet-matched list may only get shorter (CONTRIBUTING.md, \"Versions\")")


if __name__ == "__main__":
    main()
