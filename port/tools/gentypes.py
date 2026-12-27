#!/usr/bin/env python3
"""Generate the descriptions of the game's C types for the generic byte-order converter (ADR 0013).

    gentypes.py unit OUT_C                write the translation unit that includes every game header
    gentypes.py table READELF_TXT OUT_C   write the type table from `readelf --debug-dump=info --wide UNIT.o`

The unit is compiled with the game's ABI switches and with debug information that keeps unused types. So the
DWARF describes each type with the size and the field offsets that game code uses on the host. The table has
one entry for each named struct (its tag or its typedef name) and a list of operations:

- SWAP: `count` scalars of `width` bytes (2, 4 or 8) at `offset`. A 4-byte pointer is a SWAP of width 4 with
  the POINTER flag: the file holds an offset or an N64 address, which the game or the loader relocates.
- STRUCT: `count` elements of another table entry at `offset`, each `stride` bytes.

Bytes (u8, s8, char arrays) need no operation. A struct that the types cannot describe gets a flag, and the
converter refuses it: a union whose members swap different bytes (NEEDS_RULE), a bit-field (BITFIELD: the bit
order of a big-endian word differs from the host's), or a member whose type is incomplete. A flexible array
member at the end is flagged FLEXIBLE: the converter covers the fixed part, and a hand-written rule gives the
count. The table and the unit are build outputs, not tracked files.
"""
import re
import sys
from pathlib import Path

SWAP, STRUCT = 1, 2
F_NEEDS_RULE, F_BITFIELD, F_FLEXIBLE, F_INCOMPLETE = 1, 2, 4, 8
F_POINTER = 0x100  # on an operation

DIE = re.compile(r"^\s*<(\d+)><([0-9a-f]+)>: Abbrev Number: \d+ \((DW_TAG_\w+)\)")
ATTR = re.compile(r"^\s*<[0-9a-f]+>\s+(DW_AT_\w+)\s*:\s*(.*)$")


def value(raw):
    """The value of a readelf attribute: a reference, a number or a name."""
    m = re.match(r"\(ref[^)]*\)\s*<0x([0-9a-f]+)>", raw)
    if m:
        return int(m.group(1), 16)
    m = re.match(r"\((?:strp|line_strp|strx\d?)\)\s*\(offset: 0x[0-9a-f]+\):\s*(.*)$", raw)
    if m:
        return m.group(1).strip()
    m = re.match(r"\(string\)\s*(.*)$", raw)
    if m:
        return m.group(1).strip()
    m = re.match(r"\((?:data\d|sdata|udata|implicit_const)\)\s*(-?(?:0x[0-9a-f]+|\d+))", raw)
    if m:
        return int(m.group(1), 0)
    m = re.match(r"\(flag_present\)", raw)
    if m:
        return 1
    return raw


def parse(text):
    dies, stack = {}, []
    cur = None
    for line in text.splitlines():
        m = DIE.match(line)
        if m:
            depth, off, tag = int(m.group(1)), int(m.group(2), 16), m.group(3)
            cur = {"tag": tag, "attrs": {}, "children": [], "off": off}
            dies[off] = cur
            del stack[depth:]
            if stack:
                stack[-1]["children"].append(cur)
            stack.append(cur)
            continue
        m = ATTR.match(line)
        if m and cur is not None:
            cur["attrs"][m.group(1)] = value(m.group(2))
    return dies


class Types:
    def __init__(self, dies):
        self.dies = dies
        self.index = {}   # struct DIE offset -> table index
        self.entries = []  # [name, size, ops, flags]
        self.names = {}

    def strip(self, off):
        d = self.dies[off]
        while d["tag"] in ("DW_TAG_typedef", "DW_TAG_const_type", "DW_TAG_volatile_type"):
            if "DW_AT_type" not in d["attrs"]:
                return None
            d = self.dies[d["attrs"]["DW_AT_type"]]
        return d

    def size(self, d):
        if d is None:
            return None
        t = d["tag"]
        if t in ("DW_TAG_base_type", "DW_TAG_enumeration_type", "DW_TAG_structure_type", "DW_TAG_union_type"):
            return d["attrs"].get("DW_AT_byte_size")
        if t == "DW_TAG_pointer_type":
            return 4
        if t == "DW_TAG_array_type":
            n = self.elements(d)
            e = self.size(self.strip(d["attrs"]["DW_AT_type"]))
            return None if n is None or e is None else n * e
        return None

    def elements(self, d):
        n = 1
        for sub in d["children"]:
            if sub["tag"] != "DW_TAG_subrange_type":
                continue
            a = sub["attrs"]
            if "DW_AT_count" in a:
                n *= a["DW_AT_count"]
            elif "DW_AT_upper_bound" in a and isinstance(a["DW_AT_upper_bound"], int):
                n *= a["DW_AT_upper_bound"] + 1
            else:
                return None  # a flexible or unknown bound
        return n

    def ops_of(self, d, offset, out):
        """Appends the operations of one object of type d at offset. Returns the flags it raises."""
        t = d["tag"] if d else None
        if d is None:
            return F_INCOMPLETE
        if t in ("DW_TAG_base_type", "DW_TAG_enumeration_type"):
            w = d["attrs"].get("DW_AT_byte_size", 0)
            if w in (2, 4, 8):
                out.append((offset, SWAP, w, 1, w, -1))
            return 0
        if t == "DW_TAG_pointer_type":
            out.append((offset, SWAP | F_POINTER, 4, 1, 4, -1))
            return 0
        if t == "DW_TAG_structure_type":
            if d["attrs"].get("DW_AT_declaration"):
                return F_INCOMPLETE
            i = self.struct(d)
            if self.entries[i][2] or self.entries[i][3]:
                out.append((offset, STRUCT, 0, 1, self.entries[i][1], i))
            return self.entries[i][3] & ~F_FLEXIBLE
        if t == "DW_TAG_union_type":
            pats = []
            flags = 0
            for m in d["children"]:
                if m["tag"] != "DW_TAG_member":
                    continue
                ops = []
                flags |= self.ops_of(self.strip(m["attrs"]["DW_AT_type"]), 0, ops)
                pats.append(sorted(self.flatten(ops)))
            if any(p != pats[0] for p in pats):
                return flags | F_NEEDS_RULE
            if pats:
                for off, w in pats[0]:
                    out.append((offset + off, SWAP, w, 1, w, -1))
            return flags
        if t == "DW_TAG_array_type":
            n = self.elements(d)
            e = self.strip(d["attrs"]["DW_AT_type"])
            es = self.size(e)
            if n is None:
                return F_FLEXIBLE
            if n == 0 or es is None:
                return 0 if n == 0 else F_INCOMPLETE
            inner = []
            flags = self.ops_of(e, 0, inner)
            if len(inner) == 1 and inner[0][0] == 0 and inner[0][3] == 1:
                o = inner[0]
                out.append((offset, o[1], o[2], n, es, o[5]))
            elif inner:
                for k in range(n) if len(inner) * n <= 64 else []:
                    out.extend((offset + k * es + o[0],) + o[1:] for o in inner)
                if len(inner) * n > 64:  # a long array of a compound element: describe it as a struct-like run
                    if e["tag"] == "DW_TAG_structure_type":
                        out.append((offset, STRUCT, 0, n, es, self.struct(e)))
                    else:
                        flags |= F_NEEDS_RULE
            return flags
        return 0  # subroutine types and the like: nothing to swap

    def flatten(self, ops):
        """The (offset, width) of every scalar that ops swap."""
        res = []
        for off, kind, w, count, stride, ti in ops:
            for k in range(count):
                if kind & 3 == SWAP:
                    res.append((off + k * stride, w))
                else:
                    res.extend((off + k * stride + o, ww) for o, ww in self.flatten(self.entries[ti][2]))
        return res

    def struct(self, d):
        if d["off"] in self.index:
            return self.index[d["off"]]
        i = len(self.entries)
        self.index[d["off"]] = i
        self.entries.append([d["attrs"].get("DW_AT_name"), d["attrs"].get("DW_AT_byte_size", 0), [], 0])
        ops, flags = [], 0
        for m in d["children"]:
            if m["tag"] != "DW_TAG_member":
                continue
            a = m["attrs"]
            if "DW_AT_bit_size" in a:
                flags |= F_BITFIELD
                continue
            flags |= self.ops_of(self.strip(a["DW_AT_type"]), a.get("DW_AT_data_member_location", 0), ops)
        self.entries[i][2] = ops
        self.entries[i][3] = flags
        return i

    def build(self):
        for off, d in self.dies.items():
            if d["tag"] == "DW_TAG_structure_type" and not d["attrs"].get("DW_AT_declaration"):
                i = self.struct(d)
                if d["attrs"].get("DW_AT_name"):
                    self.names.setdefault(d["attrs"]["DW_AT_name"], i)
        for off, d in self.dies.items():
            if d["tag"] == "DW_TAG_typedef" and "DW_AT_type" in d["attrs"]:
                t = self.strip(d["attrs"]["DW_AT_type"])
                if t is not None and t["tag"] == "DW_TAG_structure_type" and t["off"] in self.index:
                    self.names.setdefault(d["attrs"]["DW_AT_name"], self.index[t["off"]])


def write_unit(out):
    inc = Path(__file__).resolve().parent.parent.parent / "conker" / "include" / "conker"
    lines = ["/* Written by port/tools/gentypes.py: every game header, for the type descriptions (ADR 0013). */",
             "#include <ultra64.h>", '#include "structs.h"', '#include "version.h"', "#include <PR/libaudio.h>",
             "#include <n_libaudio.h>"]
    lines += [f'#include "conker/{h.name}"' for h in sorted(inc.glob("*.h"))]
    lines += ["typedef int port_gameTypesUnit; /* a translation unit must not be empty */", ""]
    Path(out).write_text("\n".join(lines))


def write_table(txt, out):
    t = Types(parse(Path(txt).read_text()))
    t.build()
    ops, rows = [], []
    for name, size, eops, flags in t.entries:
        rows.append((len(ops), len(eops), size, flags))
        ops.extend(eops)
    c = ["/* Written by port/tools/gentypes.py from the DWARF of the game's types (ADR 0013). Do not edit. */",
         '#include "port/typeconv.h"', "",
         "const PortTypeOp port_typeOps[] = {"]
    c += [f"    {{0x{o:X}, {k}, {w}, {n}, {s}, {ti}}}," for o, k, w, n, s, ti in ops] or ["    {0, 0, 0, 0, 0, -1},"]
    c += ["};", "", "const PortTypeDesc port_typeDescs[] = {"]
    c += [f"    {{{a}, {b}, {sz}, {f}}}," for a, b, sz, f in rows]
    c += ["};", "", f"const unsigned port_typeDescCount = {len(rows)};", "",
          "/* Named types, sorted by name for port_typeFind. */", "const PortTypeName port_typeNames[] = {"]
    c += [f'    {{"{n}", {i}}},' for n, i in sorted(t.names.items())]
    c += ["};", f"const unsigned port_typeNameCount = {len(t.names)};", ""]
    Path(out).write_text("\n".join(c))
    named = set(t.names.values())
    plain = sum(1 for i in named if t.entries[i][3] & ~F_FLEXIBLE == 0)
    print(f"gentypes: {len(t.names)} named struct types: {plain} described by their types, "
          f"{len(named) - plain} need a hand-written rule")


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "unit":
        write_unit(sys.argv[2])
    elif len(sys.argv) == 4 and sys.argv[1] == "table":
        write_table(sys.argv[2], sys.argv[3])
    else:
        sys.exit(__doc__.split("\n\n")[1].strip())
    return 0


if __name__ == "__main__":
    sys.exit(main())
