#!/usr/bin/env python3
"""inputs.py: expand a dyntrace --input list into the FIRST-LAST:BUTTON items that m64run.py --hold takes.

  inputs.py LIST        print the items, separated by commas (absolute frames)
  inputs.py --list      print the scripts of inputs.tsv

LIST is a comma-separated list. Each element is
  NAME or NAME@F              a script of inputs.tsv, started at frame 1300 or at frame F
  FIRST-LAST:BUTTON           a button held from frame FIRST to LAST (absolute frames)
  FIRST-LAST:BUTTON*N/P       N presses, one every P frames
Example: --input jump,run@2000,5000-5004:B
"""
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
START = 1300
BUTTONS = {"A", "B", "Z", "START", "R", "L", "CU", "CD", "CL", "CR", "UP", "DOWN", "LEFT", "RIGHT"}
ITEM = re.compile(r"(\d+)-(\d+):([A-Za-z]+)(?:\*(\d+)/(\d+))?$")


def die(msg):
    sys.exit("inputs: " + msg)


def scripts():
    table = {}
    for line in (HERE / "inputs.tsv").read_text().splitlines():
        if line.strip() and not line.startswith("#"):
            name, items, what = (line.split("\t") + ["", ""])[:3]
            table[name] = (items, what)
    return table


def expand_item(item, offset):
    m = ITEM.match(item)
    if not m:
        die("bad item %r (FIRST-LAST:BUTTON or FIRST-LAST:BUTTON*N/P)" % item)
    first, last, button = int(m.group(1)), int(m.group(2)), m.group(3).upper()
    if button not in BUTTONS:
        die("unknown button %r in %r" % (button, item))
    if last <= first:
        die("%r: LAST must be after FIRST (the press and the release are separate frames)" % item)
    count, period = (int(m.group(4)), int(m.group(5))) if m.group(4) else (1, 0)
    if count > 1 and period <= last - first:
        die("%r: the presses overlap (the period must be longer than one press)" % item)
    return ["%d-%d:%s" % (first + offset + k * period, last + offset + k * period, button) for k in range(count)]


def expand(spec):
    table = scripts()
    out = []
    for el in spec.split(","):
        el = el.strip()
        if not el:
            continue
        name, _, at = el.partition("@")
        if name in table:
            start = int(at) if at else START
            items = table[name][0]
            if items != "-":
                for it in items.split(","):
                    out += expand_item(it, start)
        elif at:
            die("unknown script %r (see inputs.py --list)" % name)
        else:
            out += expand_item(el, 0)
    return out


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__.strip())
    if sys.argv[1] == "--list":
        for name, (items, what) in scripts().items():
            print("%-14s %s" % (name, what))
        return
    print(",".join(expand(sys.argv[1])))


if __name__ == "__main__":
    main()
