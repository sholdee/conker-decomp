#!/usr/bin/env python3
"""Write src/unicode_tables.inc: the Unicode facts of Python's str that the start role needs.

    python3 port/launcher/start/tests/make_tables.py > port/launcher/start/src/unicode_tables.inc

Run it with the Python of the packages (3.12, Unicode 15.0.0): the Windows package's embeddable Python 3.12.10 and
the toolchain container's 3.12.3 have the same Unicode database. compare_start.py checks the tables against the
Python that runs it.

The tables are small on purpose (port/tools/gamedatacheck.py limits number tables): repr() escapes the assigned
characters that are not printable (an unassigned code point, which Python also escapes, is printed as it is), and
lower() keeps its mappings as runs of one difference.
"""
import sys
import unicodedata


def ranges(test):
    out, start = [], None
    for c in range(0x110000):
        if test(c):
            if start is None:
                start = c
        elif start is not None:
            out.append((start, c - 1))
            start = None
    if start is not None:
        out.append((start, 0x10FFFF))
    return out


def lower_runs():
    """(first, count, difference, step): first + k * step lowers to first + k * step + difference, k < count."""
    runs = []
    for c in range(0x110000):
        lower = chr(c).lower()
        if len(lower) != 1 or lower == chr(c):
            continue
        difference = ord(lower) - c
        if runs:
            first, count, diff, step = runs[-1]
            last = first + (count - 1) * step
            if diff == difference and ((count == 1 and c - last in (1, 2)) or (count > 1 and c - last == step)):
                runs[-1] = (first, count + 1, diff, c - last if count == 1 else step)
                continue
        runs.append((c, 1, difference, 1))
    return runs


def main():
    print(f"// Written by port/launcher/start/tests/make_tables.py with Python {sys.version.split()[0]}, "
          f"Unicode {unicodedata.unidata_version}. Do not edit.")
    print("// Assigned code points c with not chr(c).isprintable(): Python's repr() escapes them.")
    print("static const CodeRange kNotPrintable[] = {")
    for a, b in ranges(lambda c: not chr(c).isprintable() and unicodedata.category(chr(c)) != "Cn"):
        print(f"    {{0x{a:x}, 0x{b:x}}},")
    print("};")
    print("// Code points c with chr(c).isspace(): str.strip().")
    print("static const CodeRange kSpace[] = {")
    for a, b in ranges(lambda c: chr(c).isspace()):
        print(f"    {{0x{a:x}, 0x{b:x}}},")
    print("};")
    print("// chr(c).lower() of one code point, as runs {first, count, difference, step}. U+0130 alone lowers to two.")
    print("static const LowerRun kLower[] = {")
    for first, count, difference, step in lower_runs():
        print(f"    {{0x{first:x}, {count}, {difference}, {step}}},")
    print("};")
    multi = [c for c in range(0x110000) if len(chr(c).lower()) > 1]
    assert multi == [0x130] and chr(0x130).lower() == "i\u0307", multi


if __name__ == "__main__":
    main()
