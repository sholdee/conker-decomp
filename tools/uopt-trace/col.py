#!/usr/bin/env python3
"""Usage: python3 -I tools/uopt-trace/col.py UOPTLIST FUNC [NAME=VARIABLE ...]

The colouring log of FUNC in a mode-6 listing (ut.sh ... 6), in uopt's order, with each live range's expression
written out. NAME=VARIABLE names a variable of the listing, for example w1=M-16 or start=P0.

Lines: `bit/range -> register` for an assignment (c = constrained, u = unconstrained), and the listing's own
words for a split, a range left in memory ("not colored") and "impossible to color". The range number differs
from the bit after a split: the new piece gets a number of its own.
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import uoptlist  # noqa: E402


def format_event(event, table, names):
    kind, bit, rng, detail = event
    what = table.describe_bit(bit, names)
    if kind == "assigned":
        return "%4d/%-4d -> %-3s %s  %s" % (bit, rng, uoptlist.reg_name(detail[1]), detail[0][0], what)
    if kind == "split":
        return "%4d/%-4d split, new piece %d  %s" % (bit, rng, detail, what)
    if detail:
        kind += (" " if detail.startswith("(") else ", ") + detail
    return "%4d/%-4d %s  %s" % (bit, rng, kind, what)


def main(argv):
    if len(argv) < 2 or any(a.startswith("-") for a in argv):
        sys.exit(__doc__)
    section = uoptlist.function_section(Path(argv[0]).read_text(encoding="latin-1"), argv[1])
    names = uoptlist.parse_names(argv[2:])
    table = uoptlist.Table(section)
    events = uoptlist.colouring(section)
    if not events:
        sys.exit("%s: no colouring log in this listing (mode 6 has it: ut.sh ... 6)" % argv[1])
    for event in events:
        print(format_event(event, table, names))


if __name__ == "__main__":
    main(sys.argv[1:])
