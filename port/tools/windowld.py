#!/usr/bin/env python3
"""Write a copy of a linker script that only assigns symbols, with the 4 GB window base H added to each address.

    windowld.py IN.ld OUT.ld --base H

The macOS layout (port/docs/adr/0021-phase6-64bit-plan.md, "macOS layout") puts each fixed range of
port/include/port/memory.h at H plus its 32-bit address. An assignment `NAME = 0xVALUE;` whose value is an address in
the upper 2 GB of the 32-bit space (0x80000000 to 0xFFFFFFFF: the N64 RAM, the registers, the trap stubs, the ROM) gets
H added. A smaller value is a number, such as a ROM offset, and stays. An assignment from an expression, such as
`D_89470 = gIdentityMtx - 0x80000000;`, stays too: its symbols move with the program. The comments and every other
line are copied as they are. With H = 0 the copy is the same as the input.
"""
import argparse
import re
import sys
from pathlib import Path

ASSIGN = re.compile(r"^(\s*)(\w+)(\s*=\s*)0x([0-9A-Fa-f]+)(\s*;.*)$")
WINDOW_ADDRESSES = range(0x80000000, 0x100000000)


def shift(text, base):
    out = []
    for line in text.splitlines(keepends=True):
        body = line.rstrip("\n")
        m = ASSIGN.match(body)
        if m and base and int(m.group(4), 16) in WINDOW_ADDRESSES:
            body = f"{m.group(1)}{m.group(2)}{m.group(3)}0x{base + int(m.group(4), 16):X}{m.group(5)}"
            line = body + line[len(line.rstrip("\n")):]
        out.append(line)
    return "".join(out)


def main():
    ap = argparse.ArgumentParser(usage=__doc__.split("\n\n")[1].strip())
    ap.add_argument("input", type=Path)
    ap.add_argument("output", type=Path)
    ap.add_argument("--base", type=lambda s: int(s, 0), required=True)
    args = ap.parse_args()
    if args.base % (1 << 32):
        sys.exit(f"windowld: the base 0x{args.base:X} is not a multiple of 4 GB")
    args.output.write_text(shift(args.input.read_text(), args.base))
    return 0


if __name__ == "__main__":
    sys.exit(main())
