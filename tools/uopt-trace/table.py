#!/usr/bin/env python3
"""Usage: python3 -I tools/uopt-trace/table.py UOPTLIST FUNC [NAME=VARIABLE ...] [--grep TEXT]

The expression table of FUNC in a mode-5 or mode-6 listing (ut.sh), in bit order: one line per entry, the bit,
the kind and the expression written out. A store is an entry too: str(VARIABLE,VALUE), or istr(ADDRESS,VALUE)
for a store through a pointer. NAME=VARIABLE names a variable of the listing, for example k=M-80 or start=P0.
--grep TEXT keeps the lines whose expression holds TEXT (after the names are put in).

The bit is the entry's place in the table. uopt writes hoisted code, gives out spill temporaries and breaks ties
of the colouring in this order (tools/MATCHING.md, "Expression table order").
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import uoptlist  # noqa: E402


def rows(table, names, grep=None):
    """(bit, kind, expression) for each entry of the table, lowest bit first."""
    out = []
    for bit in sorted(table.bits):
        entry = table.entries[table.bits[bit]]
        what = table.describe(table.bits[bit], names)
        if grep is None or grep in what:
            kind = (entry[1].split() or ["?"])[0] if entry[0] == "raw" else entry[0]
            out.append((bit, kind, what))
    return out


def main(argv):
    grep = None
    if "--grep" in argv:
        at = argv.index("--grep")
        if at + 1 >= len(argv):
            sys.exit(__doc__)
        grep = argv[at + 1]
        argv = argv[:at] + argv[at + 2:]
    if len(argv) < 2 or any(a.startswith("-") for a in argv):
        sys.exit(__doc__)
    section = uoptlist.function_section(Path(argv[0]).read_text(encoding="latin-1"), argv[1])
    table = uoptlist.Table(section)
    if not table.bits:
        sys.exit("%s: no expression table in this listing" % argv[1])
    for bit, kind, what in rows(table, uoptlist.parse_names(argv[2:]), grep):
        print("%5d %-9s %s" % (bit, kind, what))


if __name__ == "__main__":
    main(sys.argv[1:])
