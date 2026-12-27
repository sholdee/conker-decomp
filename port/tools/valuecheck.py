#!/usr/bin/env python3
"""Check converted game data in the port's memory against N64 RAM, field by field (ADR 0013).

    valuecheck.py --types DWARF --ref-ram REF.bin --ref-elf REF.elf --port-dump PORT.pdmp --port-elf PORT LIST

The two sides:
- the reference: a RAM dump of the reference build (`ORARUN_ARGS="--dump F:/out/rF.bin" port/oracle/record.sh
  attract`: the lower 4 MB of RDRAM from 0x80000000, big-endian) and its ELF (`build/oracle/build/tree/conker/
  build/conker.us.elf`) for the symbols;
- the port: the dump that the program writes at its stop when `PORT_DUMP=FILE` is set (port/src/platform/host.c; host
  order) and the program itself for the symbols.
The two must be taken at points where the objects of the list are loaded and not changed since.

DWARF is the `readelf --debug-dump=info --wide` text of the unit of the game's types (`types/dwarf.txt` in the
build directory), which port/tools/gentypes.py also reads. So a field is read at the width and offset that the
game's own declaration gives on the host, little-endian in the port and big-endian on the N64.

Each line of LIST is `name<TAB>type<TAB>address<TAB>count`, or with a fifth column, the port's address when it
differs from the reference's. `#` starts a comment.
- type: a struct or typedef name of the game's headers, or a layout written out for a type that no header
  declares: `fields:NAME:KIND,NAME:KIND,...` where KIND is u8, s8, u16, s16, u32, s32, f32 or ptr, with an
  optional `*N` for N of them (`pad:u8*3`).
- address: a symbol, a number, `*EXPR` (the pointer at EXPR, read on that side) and `EXPR+N` (N bytes on).
  `*gModelDefs+4` is the pointer in gModelDefs[1]; `*(*gModelAnimTables+4)` the word that its first entry
  points at.
- count: the number of objects of the type, one after the other.
- `events:TYPE`, a walk of an animation table's event lists: the address is the table's ActorAnim entries
  (u16 assetId, u16, then the pointer to the entry's event list) and count is their number. For each entry it
  follows the pointer as event_runTimedEvents does, up to the first event whose time (an f32 at its start) is
  900 or more, and compares each event that it reaches once, at the layout TYPE. So the result counts only the
  events that the game can read through the table.
- `heap`, the heap's own bookkeeping (init/Heap/Allocator/allocator.c): the address is `gHeapFirstBlock` and
  count is the number of blocks to compare, from the first (0: every block of the port's chain). It compares the
  heap's bounds (`gHeapFirstBlock`, `gHeapFreeHead`, `gHeapFreeTail`, `gHeapLargestFree`, `gHeapLargestFreeSize`)
  and, block by block along the `next` chain, each block's tag, its start and its end (the start, the 12-byte
  header and the size in `taggedSize`), and its `prev`.
A pointer field is compared as an offset from the line's address (a relocated offset in the same file), and 0
equals 0. Pointers elsewhere differ by design and show as differences.

Heap addresses. The reference build is not laid out as the US game: the oracle's hooks make its init code 0x460
bytes longer, so its init data, `.bss` and heap start (`D_800E9D10`) are 0x470 bytes later (16-byte alignment);
the heap's end (`gHeapEnd`, 0x803F5000) is the same. The port has the US layout. (The 64-bit port's heap ends
PORT_HEAP_SHIFT bytes later, PR/ultratypes.h, but this tool reads only 32-bit executables and 12-byte heap headers,
so it does not support the 64-bit build yet.) So a field of kind `heap`, and
every address of a `heap` line, is equal if it is the same number, or if it has the same place in the heap arena
of its own side (so a word that is not an address, in a field that can hold one, is still compared as it is): an address in a
block that the heap gave from its front is an offset from `D_800E9D10`, and one in the blocks that it gave from
its end (`fromEnd`: the blocks after the last free block of the chain, up to `gHeapEnd`) is an offset from
`gHeapEnd`. An address outside the arena is compared as it is.

It prints, for each line, the fields compared and the fields equal, then each differing field with both
values. Exit status: 0 when every field is equal, 1 on a difference, 2 on bad input.
"""
import argparse
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import gentypes  # noqa: E402

KINDS = {"u8": (1, "B"), "s8": (1, "b"), "u16": (2, "H"), "s16": (2, "h"), "u32": (4, "I"), "s32": (4, "i"),
         "f32": (4, "f"), "ptr": (4, "I"), "heap": (4, "I")}
HEADER = 12  # sizeof(AllocatorBlock): next, prev, taggedSize


class Heap:
    """The heap arena of one side, from its bookkeeping: rel() gives an address's place in it (module text)."""

    def __init__(self, mem, syms):
        self.mem = mem
        self.start, self.end = syms["D_800E9D10"], mem.value(syms["gHeapEnd"], "I")
        self.blocks, b = [], mem.value(syms["gHeapFirstBlock"], "I")
        while b and len(self.blocks) < 100000:
            nx, pv, ts = mem.value(b, "I"), mem.value(b + 4, "I"), mem.value(b + 8, "I")
            self.blocks.append((b, nx, pv, ts >> 24, ts & 0xFFFFFF))
            b = nx
        free = [i for i, blk in enumerate(self.blocks) if blk[3] == 0]
        self.back = self.blocks[free[-1] + 1][0] if free and free[-1] + 1 < len(self.blocks) else self.end

    def rel(self, a):
        if self.back <= a <= self.end:
            return ("end", a - self.end)
        if self.start <= a < self.back:
            return ("start", a - self.start)
        return ("abs", a)


def show_rel(r):
    if not isinstance(r, tuple):
        return "0x%X" % r
    return {"end": "gHeapEnd%+#x", "start": "D_800E9D10%+#x", "abs": "%#x"}[r[0]] % r[1]


class Mem:
    """Memory of one side: ranges of (base, bytes), and the byte order."""

    def __init__(self, ranges, order):
        self.ranges, self.order = ranges, order

    def read(self, addr, n):
        for base, data in self.ranges:
            if base <= addr and addr + n <= base + len(data):
                return data[addr - base:addr + n - base]
        raise ValueError("0x%08X (%d bytes) is not in the dump" % (addr, n))

    def value(self, addr, code):
        size = struct.calcsize(code)
        return struct.unpack(self.order + code, self.read(addr, size))[0]


def ref_ram(path):
    return Mem([(0x80000000, Path(path).read_bytes())], ">")


def port_dump(path):
    data = Path(path).read_bytes()
    if data[:4] != b"PDMP":
        raise ValueError("%s is not a port dump (PORT_DUMP)" % path)
    ranges, at = [], 4
    while at + 8 <= len(data):
        base, size = struct.unpack_from("<II", data, at)
        ranges.append((base, data[at + 8:at + 8 + size]))
        at += 8 + size
    return Mem(ranges, "<")


def elf_symbols(path):
    """The symbols of a 32-bit ELF file of either byte order: name -> value."""
    d = Path(path).read_bytes()
    if d[:4] != b"\x7fELF" or d[4] != 1:
        raise ValueError("%s is not a 32-bit ELF file" % path)
    e = "<" if d[5] == 1 else ">"
    shoff, = struct.unpack_from(e + "I", d, 0x20)
    shentsize, shnum = struct.unpack_from(e + "HH", d, 0x2E)
    secs = [struct.unpack_from(e + "IIIIIIIIII", d, shoff + i * shentsize) for i in range(shnum)]
    syms = {}
    for s in secs:
        if s[1] != 2:  # SHT_SYMTAB
            continue
        strtab = secs[s[6]]
        for k in range(s[5] // 16):
            name, value = struct.unpack_from(e + "II", d, s[4] + k * 16)
            end = d.index(b"\0", strtab[4] + name)
            n = d[strtab[4] + name:end].decode("latin-1")
            if n:
                syms.setdefault(n, value)
    return syms


def address(expr, syms, mem):
    """Evaluates an address expression on one side."""
    expr = expr.strip()
    depth, cut = 0, -1
    for i, c in enumerate(expr):  # the last '+' outside parentheses
        depth += c == "("
        depth -= c == ")"
        if c == "+" and depth == 0:
            cut = i
    if cut > 0:
        return address(expr[:cut], syms, mem) + int(expr[cut + 1:], 0)
    if expr.startswith("*"):
        return mem.value(address(expr[1:], syms, mem), "I")
    if expr.startswith("(") and expr.endswith(")"):
        return address(expr[1:-1], syms, mem)
    if expr[0].isdigit():
        return int(expr, 0)
    if expr not in syms:
        raise ValueError("no symbol %s" % expr)
    return syms[expr]


class Layouts:
    """Field lists (name, offset, kind) of the game's types, from the DWARF of the types unit."""

    def __init__(self, dwarf_text):
        self.t = gentypes.Types(gentypes.parse(dwarf_text))
        self.byname = {}
        for d in self.t.dies.values():
            name = d["attrs"].get("DW_AT_name")
            if d["tag"] in ("DW_TAG_structure_type", "DW_TAG_typedef") and isinstance(name, str):
                s = self.t.strip(d["off"]) if d["tag"] == "DW_TAG_typedef" else d
                if s is not None and s["tag"] == "DW_TAG_structure_type" and not s["attrs"].get("DW_AT_declaration"):
                    self.byname.setdefault(name, s)

    def fields(self, name):
        if name.startswith("fields:"):
            return written(name[len("fields:"):])
        if name not in self.byname:
            raise ValueError("no struct type %s in the DWARF" % name)
        s = self.byname[name]
        out = []
        self.walk(s, 0, "", out)
        return out, s["attrs"]["DW_AT_byte_size"]

    def walk(self, d, off, path, out):
        t = d["tag"] if d else None
        if t == "DW_TAG_structure_type":
            for m in d["children"]:
                if m["tag"] != "DW_TAG_member":
                    continue
                if "DW_AT_bit_size" in m["attrs"]:
                    raise ValueError("%s has a bit-field" % path)
                name = m["attrs"].get("DW_AT_name", "?")
                self.walk(self.t.strip(m["attrs"]["DW_AT_type"]), off + m["attrs"].get("DW_AT_data_member_location", 0),
                          path + "." + name if path else name, out)
        elif t == "DW_TAG_array_type":
            e = self.t.strip(d["attrs"]["DW_AT_type"])
            n, size = self.t.elements(d) or 1, self.t.size(e) or 0
            for i in range(n):
                self.walk(e, off + i * size, "%s[%d]" % (path, i), out)
        elif t == "DW_TAG_pointer_type":
            out.append((path, off, "ptr"))
        elif t in ("DW_TAG_base_type", "DW_TAG_enumeration_type"):
            w = d["attrs"].get("DW_AT_byte_size")
            enc = d["attrs"].get("DW_AT_encoding", 7)  # DW_ATE_float 4, signed 5, signed_char 6
            if w == 4 and enc == 4:
                out.append((path, off, "f32"))
            elif w in (1, 2, 4):
                out.append((path, off, ("s" if enc in (5, 6) else "u") + str(w * 8)))
            else:
                raise ValueError("%s: a %s-byte scalar" % (path, w))
        else:
            raise ValueError("%s: a member of type %s, which the check does not read" % (path, t))


def written(spec):
    """A written-out layout: NAME:KIND[*N], ... in order, with no padding between."""
    out, off = [], 0
    for item in spec.split(","):
        name, kind = item.split(":")
        n = 1
        if "*" in kind:
            kind, n = kind.split("*")[0], int(kind.split("*")[1])
        if kind not in KINDS:
            raise ValueError("unknown kind %s" % kind)
        w = KINDS[kind][0]
        if off % w:
            raise ValueError("%s is not aligned" % name)
        for i in range(n):
            out.append((name if n == 1 else "%s[%d]" % (name, i), off, kind))
            off += w
    return out, off


def compare(fields, size, count, ref, rbase, port, pbase, rheap=None, pheap=None):
    """Returns (compared, equal, differences)."""
    compared, equal, diffs = 0, 0, []
    for k in range(count):
        for name, off, kind in fields:
            code = KINDS[kind][1]
            a, b = rbase + k * size + off, pbase + k * size + off
            rv, pv = ref.value(a, code), port.value(b, code)
            if kind == "ptr":
                rv = rv - rbase if rv else 0
                pv = pv - pbase if pv else 0
            elif kind == "heap" and rheap is not None and rv != pv:
                rv, pv = rheap.rel(rv), pheap.rel(pv)  # equal as they are, or equal by their place in the heap
            compared += 1
            same = rv == pv or (kind == "f32" and struct.pack("<f", rv) == struct.pack("<f", pv))
            if same:
                equal += 1
            else:
                diffs.append(("[%d].%s" % (k, name) if count > 1 else name, off + k * size, kind, rv, pv))
    return compared, equal, diffs


def event_walk(fields, size, count, ref, rbase, port, pbase):
    """The `events:TYPE` line. Returns (compared, equal, differences) over the reachable events."""
    compared, equal, diffs, seen = 0, 0, [], set()
    for k in range(count):
        rp, pp = ref.value(rbase + k * 8 + 4, "I"), port.value(pbase + k * 8 + 4, "I")
        if rp == 0 or pp == 0:
            if rp != pp:
                diffs.append(("entry %d: events" % k, k * 8 + 4, "ptr", rp, pp))
            continue
        while rp not in seen:
            seen.add(rp)
            c, e, d = compare(fields, size, 1, ref, rp, port, pp)
            compared, equal = compared + c, equal + e
            diffs += [("entry %d: event at +0x%X: %s" % (k, rp - rbase, f), rp - rbase + off, kind, rv, pv)
                      for f, off, kind, rv, pv in d]
            if ref.value(rp, "f") >= 900.0:
                break
            rp, pp = rp + size, pp + size
    return compared, equal, diffs


def heap_walk(count, rheap, pheap):
    """The `heap` line. Returns (compared, equal, differences)."""
    compared, equal, diffs = 0, 0, []

    def one(name, rv, pv):
        nonlocal compared, equal
        compared += 1
        if rv == pv:
            equal += 1
        else:
            diffs.append((name, 0, "rel", rv, pv))

    for name in ("gHeapFirstBlock", "gHeapFreeHead", "gHeapFreeTail", "gHeapLargestFree"):
        one(name, rheap.rel(rheap.mem.value(rheap.syms[name], "I")), pheap.rel(pheap.mem.value(pheap.syms[name], "I")))
    rl, pl = (h.mem.value(h.syms["gHeapLargestFree"], "I") + HEADER + h.mem.value(h.syms["gHeapLargestFreeSize"], "I")
              for h in (rheap, pheap))
    one("gHeapLargestFreeSize (as the end of gHeapLargestFree)", rheap.rel(rl), pheap.rel(pl))
    n = count or len(pheap.blocks)
    for i in range(n):
        if i >= len(rheap.blocks) or i >= len(pheap.blocks):
            one("block %d" % i, "present" if i < len(rheap.blocks) else "absent",
                "present" if i < len(pheap.blocks) else "absent")
            continue
        (ra, _, rp, rt, rs), (pa, _, pp, pt, ps) = rheap.blocks[i], pheap.blocks[i]
        one("block %d: tag" % i, rt, pt)
        one("block %d: start" % i, rheap.rel(ra), pheap.rel(pa))
        one("block %d: end" % i, rheap.rel(ra + HEADER + rs), pheap.rel(pa + HEADER + ps))
        one("block %d: prev" % i, rheap.rel(rp) if rp else 0, pheap.rel(pp) if pp else 0)
    return compared, equal, diffs


def show(kind, v):
    if kind == "rel":
        return show_rel(v)
    if kind == "heap" and isinstance(v, tuple):
        return show_rel(v)
    if kind == "f32":
        return repr(v)
    if kind == "ptr":
        return "+0x%X" % (v & 0xFFFFFFFF)
    return "%d (0x%X)" % (v, v & 0xFFFFFFFF)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--types", required=True)
    ap.add_argument("--ref-ram", required=True)
    ap.add_argument("--ref-elf", required=True)
    ap.add_argument("--port-dump", required=True)
    ap.add_argument("--port-elf", required=True)
    ap.add_argument("--show", type=int, default=20, help="differences to print for each line (default 20)")
    ap.add_argument("list")
    a = ap.parse_args(argv)
    try:
        layouts = Layouts(Path(a.types).read_text())
        ref, port = ref_ram(a.ref_ram), port_dump(a.port_dump)
        rsyms, psyms = elf_symbols(a.ref_elf), elf_symbols(a.port_elf)
        rheap = pheap = None
        if "D_800E9D10" in rsyms and "D_800E9D10" in psyms:
            rheap, pheap = Heap(ref, rsyms), Heap(port, psyms)
            rheap.syms, pheap.syms = rsyms, psyms
        lines = [ln.split("\t") for ln in Path(a.list).read_text().splitlines() if ln.strip() and not ln.startswith("#")]
    except (OSError, ValueError) as e:
        print("valuecheck: %s" % e)
        return 2
    status = 0
    for cols in lines:
        if len(cols) not in (4, 5):
            print("valuecheck: a line needs 4 or 5 tab-separated columns: %s" % "\t".join(cols))
            return 2
        name, typ, rexpr, count = cols[:4]
        pexpr = cols[4] if len(cols) == 5 else rexpr
        try:
            if typ == "heap":
                if rheap is None:
                    raise ValueError("a heap line needs D_800E9D10 in both ELF files")
                rbase, pbase = address(rexpr, rsyms, ref), address(pexpr, psyms, port)
                compared, equal, diffs = heap_walk(int(count, 0), rheap, pheap)
            elif typ.startswith("events:"):
                fields, size = layouts.fields(typ[len("events:"):])
                rbase, pbase = address(rexpr, rsyms, ref), address(pexpr, psyms, port)
                compared, equal, diffs = event_walk(fields, size, int(count, 0), ref, rbase, port, pbase)
            else:
                fields, size = layouts.fields(typ)
                rbase, pbase = address(rexpr, rsyms, ref), address(pexpr, psyms, port)
                compared, equal, diffs = compare(fields, size, int(count, 0), ref, rbase, port, pbase, rheap, pheap)
        except ValueError as e:
            print("%s: %s" % (name, e))
            status = 2
            continue
        print("%s: %s x %s at 0x%08X (N64) and 0x%08X (port): %d fields, %d equal"
              % (name, "a written layout" if "fields:" in typ else "the heap's blocks" if typ == "heap" else typ,
                 count, rbase, pbase,
                 compared, equal))
        for field, off, kind, rv, pv in diffs[:a.show]:
            print("  %s (+0x%X, %s): N64 %s, port %s" % (field, off, kind, show(kind, rv), show(kind, pv)))
        if len(diffs) > a.show:
            print("  ... %d more" % (len(diffs) - a.show))
        if diffs and status == 0:
            status = 1
    return status


if __name__ == "__main__":
    sys.exit(main())
