"""Reader of IDO 5.3 uopt listings (`uopt -l FILE -zdbug:5` or `-zdbug:6`, written by ut.sh).

Usage: not a command. lr5.py and col.py import it; see tools/MATCHING.md, "Register allocation trace".

A listing holds, for each function, the part between "LOCAL OPTIMIZATION OF f" and "REEMISSION OF f":
- the expression table: one line per candidate for a register, `{key}  bit  kind  ...`. The bit number
  names the candidate in the rest of the listing. A variable (isvar) is a storage class letter and an
  offset (M = the frame, P = the parameters, R = a register); an expression (isop) is an operator and
  the keys of its operands.
- mode 5: one `>>>active<<<` record per live range (priority, forbidden registers, blocks).
- mode 6: the colouring log, one line per decision in the order uopt made them.
"""
import re

# The listing's register numbers. Checked against compiled code: 1-14 and 24-35. 15-22 follow the order.
INT_REGS = ["v0", "v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3", "t4", "t5", "ra",
            "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "fp"]                    # 1..22
FLOAT_REGS = ["f0", "f2", "f12", "f14", "f16", "f18", "f20", "f22", "f24", "f26", "f28", "f30"]  # 24..35


def reg_name(n):
    """The name of listing register number n: -1 is "no register", an unknown number stays a number."""
    if 1 <= n <= len(INT_REGS):
        return INT_REGS[n - 1]
    if 24 <= n < 24 + len(FLOAT_REGS):
        return FLOAT_REGS[n - 24]
    return "--" if n == -1 else "#%d" % n


def function_section(text, func):
    """The listing text of one function. SystemExit if the listing does not have it."""
    start = re.search(r"LOCAL OPTIMIZATION OF %s$" % re.escape(func), text, re.M)
    end = start and re.search(r"REEMISSION OF %s$" % re.escape(func), text[start.end():], re.M)
    if not end:
        raise SystemExit("%s: not in this listing (or the listing stops before its end)" % func)
    return text[start.start():start.end() + end.start()]


def parse_names(args):
    """['w1=M-16', 'start=P0'] -> {'M-16': 'w1', 'P0': 'start'}: names for the listing's variables."""
    names = {}
    for arg in args:
        name, sep, var = arg.partition("=")
        if not sep or not name or not var:
            raise SystemExit("%s: a name is NAME=VARIABLE, for example w1=M-16" % arg)
        names[var] = name
    return names


ENTRY = re.compile(r"^\{\s*(\d+)\|(\d+)\}\s+(\d+)\s+(is\w+)\s*(.*)$")
KEY = re.compile(r"\{\s*(\d+)\|(\d+)\}")


class Table:
    """The expression table of one function: key 'n|m' -> entry, and bit -> key."""

    def __init__(self, section):
        self.entries = {}
        self.bits = {}
        for line in section.split("\n"):
            m = ENTRY.match(line)
            if not m:
                continue
            key = "%s|%s" % (m.group(1), m.group(2))
            kind, rest = m.group(4), m.group(5)
            if kind == "isvar":
                v = re.match(r"(\w)\s+\d+\s+(-?\d+)", rest)
                entry = ("var", v.group(1) + v.group(2)) if v else ("raw", rest.strip())
            elif kind == "isop":
                op = re.match(r"(\w+)", rest)
                entry = ("op", op.group(1), ["%s|%s" % k for k in KEY.findall(rest[op.end():])]) if op else ("raw", rest)
            else:
                entry = ("raw", kind + " " + rest.strip())
            self.entries[key] = entry
            self.bits[int(m.group(3))] = key

    def describe(self, key, names=None, depth=0):
        """The expression of a key, written out: add(mpy(M-64,{12|0}),M-60). A key with no entry (a constant,
        for example) stays as {key}."""
        entry = self.entries.get(key)
        if entry is None:
            return "{%s}" % key
        if entry[0] == "var":
            return (names or {}).get(entry[1], entry[1])
        if entry[0] == "raw":
            return entry[1]
        op = entry[1][1:] if entry[1].startswith("u") else entry[1]  # uadd -> add
        if depth >= 4:
            return op + "(..)"
        return "%s(%s)" % (op, ",".join(self.describe(k, names, depth + 1) for k in entry[2]))

    def describe_bit(self, bit, names=None):
        """A bit's expression. A live range that uopt made itself during colouring has no entry."""
        return self.describe(self.bits[bit], names) if bit in self.bits else "(no entry)"


def expand_blocks(text):
    """'1, 3..5' -> [1, 3, 4, 5]"""
    out = []
    for part in text.replace(" ", "").split(","):
        if ".." in part:
            a, b = part.split("..")
            out.extend(range(int(a), int(b) + 1))
        elif part:
            out.append(int(part))
    return out


BLOCK = re.compile(r"- live bb -\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\n"
                   r"firstisstr deadout needreglod needregsave\s+(\w+)\s+(\w+)\s+(\w+)\s+(\w+)")


def live_ranges(section):
    """The mode-5 records of one function, in listing order. Each is a dict:
    key, bit, reg (-1: none), adjsave, hasstore, forbidden [reg numbers], interfere [bits],
    blocks [(block, loads, stores, reg, flags)], reach [blocks], where flags is a string of
    F (first is a store), D (dead out), L (needs a load), S (needs a save)."""
    out = []
    for rec in re.split(r"(?m)^(?=>>>active<<<)", section)[1:]:
        head = re.match(r">>>active<<<\{\s*(\d+)\|(\d+)\}\s+(\d+)\s+(-?\d+)", rec)
        adj = re.search(r"adjsave, hasstore:\s*(\S+)\s+(\w+)", rec)
        forb = re.search(r"forbidden: \[([^\]]*)\]", rec)
        inter = re.search(r":::interfere with:::([^\n]*)", rec)
        reach = re.search(r"- live bb \(default\) \(\s*\d+\) \[([^\]]*)\]", rec)
        blocks = [(int(b[0]), int(b[1]), int(b[2]), int(b[3]),
                   "".join(c for c, f in zip("FDLS", b[4:8]) if f == "true")) for b in BLOCK.findall(rec)]
        out.append({
            "key": "%s|%s" % (head.group(1), head.group(2)),
            "bit": int(head.group(3)),
            "reg": int(head.group(4)),
            "adjsave": float(adj.group(1)) if adj else 0.0,
            "hasstore": bool(adj) and adj.group(2) == "true",
            "forbidden": [int(x) for x in forb.group(1).split()] if forb else [],
            "interfere": [int(x) for x in inter.group(1).split()] if inter else [],
            "blocks": blocks,
            "reach": expand_blocks(reach.group(1)) if reach else [],
        })
    return out


COLOURING = [
    ("assigned", re.compile(r"^\s*(\d+):\s*(\d+) assigned \((\w+)\)\s+(-?\d+)")),
    ("split", re.compile(r"^live range\s+(\d+):\s*(\d+) split out\s+(\d+)")),
    ("not coloured", re.compile(r"^\s*(\d+):\s*(\d+) not colored(.*)$")),
    ("impossible", re.compile(r"^\s*(\d+):\s*(\d+) impossible to color(.*)$")),
]


def colouring(section):
    """The mode-6 colouring log of one function, in order: (event, bit, range, detail).
    assigned: detail = (constrained or unconstrained, register number); split: detail = the new piece's
    range number; not coloured, impossible: detail = the listing's reason."""
    out = []
    for line in section.split("\n"):
        for event, rx in COLOURING:
            m = rx.match(line)
            if not m:
                continue
            bit, rng = int(m.group(1)), int(m.group(2))
            if event == "assigned":
                detail = (m.group(3), int(m.group(4)))
            elif event == "split":
                detail = int(m.group(3))
            else:
                detail = m.group(3).strip(" ,")
            out.append((event, bit, rng, detail))
            break
    return out
