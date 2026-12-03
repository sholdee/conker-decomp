#!/usr/bin/env python3
"""Usage: python3 -I tools/uopt-trace/lr5.py UOPTLIST FUNC [NAME=VARIABLE ...] [--by-bit]

The live ranges of FUNC in a mode-5 listing (ut.sh ... 5), one line each, highest priority first (the order in
which uopt tries to colour them; --by-bit keeps the listing's order). NAME=VARIABLE names a variable of the
listing, for example w1=M-16 (a local at frame offset -16) or start=P0 (the first parameter's home).

Columns: bit, register (-- none), adjsave, n = live blocks + reached blocks (the divisor's input), expression,
then each live block as block(loads,stores[,register][,flags]), the reached blocks, the forbidden registers.
The register in a block is the listing's fourth number for that block. In our listings it is a register that
the block asks for, such as a parameter's incoming register, and a range usually takes it if it is free. Flags: F first access is a store, D dead at the block's end, L needs a load, S needs a save.
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import uoptlist  # noqa: E402


def compress(blocks):
    """[1, 3, 4, 5] -> '1,3..5'"""
    out, i = [], 0
    while i < len(blocks):
        j = i
        while j + 1 < len(blocks) and blocks[j + 1] == blocks[j] + 1:
            j += 1
        out.append(str(blocks[i]) if i == j else "%d..%d" % (blocks[i], blocks[j]))
        i = j + 1
    return ",".join(out)


def format_range(r, table, names):
    blocks = " ".join("%d(%d,%d%s%s)" % (b, loads, stores, "," + uoptlist.reg_name(reg) if reg else "",
                                         "," + flags if flags else "")
                      for b, loads, stores, reg, flags in r["blocks"])
    n = len(r["blocks"]) + len(r["reach"])
    return "%4d %-3s %-11.6g n=%-3d %s | %s | reach %s | forbidden %s" % (
        r["bit"], uoptlist.reg_name(r["reg"]), r["adjsave"], n, table.describe(r["key"], names),
        blocks, compress(r["reach"]) or "-", " ".join(uoptlist.reg_name(x) for x in r["forbidden"]) or "-")


def main(argv):
    opts = [a for a in argv if a.startswith("--")]
    args = [a for a in argv if not a.startswith("--")]
    if len(args) < 2 or set(opts) - {"--by-bit"}:
        sys.exit(__doc__)
    section = uoptlist.function_section(Path(args[0]).read_text(encoding="latin-1"), args[1])
    names = uoptlist.parse_names(args[2:])
    table = uoptlist.Table(section)
    ranges = uoptlist.live_ranges(section)
    if not ranges:
        sys.exit("%s: no live ranges in this listing (mode 5 has them: ut.sh ... 5)" % args[1])
    if "--by-bit" not in opts:
        ranges.sort(key=lambda r: (-r["adjsave"], r["bit"]))
    for r in ranges:
        print(format_range(r, table, names))


if __name__ == "__main__":
    main(sys.argv[1:])
