#!/usr/bin/env python3
"""unmatched.py — build a version's objects that are not yet matched from that version's ROM asm.

    unmatched.py split VERSION     write conker/build/VERSION/split.yaml (what splat reads for VERSION)
    unmatched.py check VERSION     fail if conker/unmatched.VERSION.txt names an object the yaml lacks

conker/conker.VERSION.yaml is the version's final split: every object that it shares with the shared
source tree has its C or hasm entry, and its .data/.rodata/.bss entries, as in conker.us.yaml.
conker/unmatched.VERSION.txt lists the shared objects whose source does not build that version's
bytes yet. For splat, each entry of a listed object becomes the ROM's own asm: c and hasm become asm,
.data/.rodata/.bss become data/rodata/bss. The build then links splat's asm (asm/VERSION/) for them,
and the C or hasm from conker/src for every other object. An object switches to the shared source
when its line is removed from the list. There are no stubs in the C files.

The US build has no list: conker.us.yaml is read as it is.
"""
import re
import sys
from pathlib import Path

M = Path(__file__).resolve().parent.parent / "conker"
ASM_TYPE = {"c": "asm", "hasm": "asm", ".data": "data", ".rodata": "rodata", ".bss": "bss"}
LIST_RE = re.compile(r"^\s*-\s*\[\s*(0x[0-9A-Fa-f]+)\s*,\s*([.\w]+)\s*,\s*([\w/]+)\s*\]")
DICT_RE = re.compile(r"^\s*-\s*\{.*\}")


def listed(ver):
    path = M / f"unmatched.{ver}.txt"
    names = []
    for line in path.read_text().splitlines():
        line = line.split("#", 1)[0].strip()
        if line:
            names.append(line)
    return names


def convert(ver):
    """(the yaml text for splat, the listed names that the yaml does not have)"""
    names = set(listed(ver))
    seen = set()
    out = []
    for line in (M / f"conker.{ver}.yaml").read_text().splitlines():
        m = LIST_RE.match(line)
        if m and m.group(3) in names and m.group(2) in ASM_TYPE:
            seen.add(m.group(3))
            line = line[:m.start(2)] + ASM_TYPE[m.group(2)] + line[m.end(2):]
        elif DICT_RE.match(line):
            n = re.search(r"\bname:\s*([\w/]+)", line)
            t = re.search(r"\btype:\s*([.\w]+)", line)
            if n and t and n.group(1) in names and t.group(1) in ASM_TYPE:
                seen.add(n.group(1))
                line = line[:t.start(1)] + ASM_TYPE[t.group(1)] + line[t.end(1):]
        elif re.match(r"^\s*base_path:", line):
            line = "  base_path: ../.."   # the file is written to build/VERSION/
        out.append(line)
    return "\n".join(out) + "\n", sorted(names - seen)


def main():
    if len(sys.argv) != 3 or sys.argv[1] not in ("split", "check"):
        sys.exit(__doc__)
    cmd, ver = sys.argv[1:]
    if ver == "us":
        sys.exit("the US build has no unmatched list")
    text, missing = convert(ver)
    if missing:
        sys.exit(f"unmatched.{ver}.txt names objects that conker.{ver}.yaml does not have: {', '.join(missing)}")
    names = listed(ver)
    if names != sorted(set(names)):
        sys.exit(f"unmatched.{ver}.txt: keep the names sorted and unique")
    if cmd == "split":
        out = M / "build" / ver / "split.yaml"
        out.parent.mkdir(parents=True, exist_ok=True)
        if not out.exists() or out.read_text() != text:
            out.write_text(text)


if __name__ == "__main__":
    main()
