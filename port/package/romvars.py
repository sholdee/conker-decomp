"""The variable pass of the ROM table tool (ADR 0025).

romtables.py takes the runs of 31 bytes or more that the copy search finds, then the strings of the string pass. The
copy search cannot find a table whose elements have more than one size: an array of structs of u8, u16 and u32 fields
equals the ROM only field by field, each field in its own byte order. This pass takes such a variable whole. A named
data variable of a game object (an object of conker/src) is set to zero, and the loader makes it again at start, when
all of these hold:
- it has 31 bytes or more (MINIMUM);
- at least 8 of its bytes differ from its most common byte (DIFFER);
- there is one place in the ROM file, or in one packed stream of the game segment (game_data or a code page), where
  each naturally aligned 1-, 2- or 4-byte element of the variable equals the source in its own byte order;
- no refusal rule applies: the variable is in a section that the tool takes (not in a page that can execute, not
  .data.rel.ro), no byte of it is a place of the system loader or the C runtime, a trimmed pointer half, a .refptr
  slot or the map, and code before the loader cannot read it (rule L1 of the reference scan, romrefs.py). The S5 and
  canary stops of the scan stop the whole tool before this pass.
The pass runs after the runs and the strings, so that their entries do not change. It takes only the bytes of a
variable that no earlier entry holds. Each piece of one byte order is one map entry.

A place is a source offset s. The 4-byte groups of the source (from offset 0, as the loader reads it) cut the variable
into units. A unit equals the source at width 1 (as it is), 2 (each 2-byte group reversed) or 4 (each 4-byte group
reversed); a group that equals at none of them is cut into its two halves, each at width 1 or 2. A variable whose
units all equal has a place. A 2- or 4-byte piece counts only where the place and the variable's address are equal
modulo its width, so that each element sits on the variable's own grid (naturally aligned). The pieces are cut
greedily from the units, each piece of one width as long as it can be. The pass chooses the place whose cut has the
fewest entries, then the ROM file, game_data and the code pages in that order, then the lowest offset.

The search: each source offset s of a place is in one of 8 phases s % 8. For each phase, the variable's 8 bytes at a
source offset that is a multiple of 8 lie inside every place of that phase, and each of their two 4-byte groups is in
the source in one of 5 orders (as it is, reversed, or one or both halves reversed). So the pass indexes the 25 forms of
one such window for each phase, scans each source once at a step of 8, and checks each base that a form hits. No
place is missed.

Which object a variable comes from: the Linux conker of the same tree and its GNU ld map (conker.map). The map gives
the object of each input section. A merged constant section is given to its first object, so for a local symbol the
STT_FILE name before it corrects the object. The other programs take the objects and the sizes from
that conker: an ELF conker-play its own symbols with each object by name (globals by name, locals by file and name), a
PE program the symbols and objects of its own lld map with each size from the Linux symbol of that object and name. A
symbol whose object or size is not known for certain is not a game variable here; so is a global in a merged constant
section, which the map gives to the section's first object. Names stops if the map lists a symbol of a game object
that the ELF does not hold at that address, or if the ELF has no local symbols of game objects (stripped); the pass
stops if more than UNKNOWN_FLOOR data symbols of a program, and more than UNKNOWN_SHARE of them, have no certain
object or size. A local of a source that only port/src has (port_sources) is certainly not a game variable.
"""
import bisect
import collections
import functools
from pathlib import Path
import re
import struct

MINIMUM = 31  # a variable of 31 bytes or more
DIFFER = 8  # at least 8 bytes differ from the variable's most common byte
GAME = "/conker/src/"
WIDTHS = (1, 2, 4)
# The most data symbols of a program whose object or size the Linux conker does not give for certain: 1% of them, or
# 16 (measured without the locals of port_sources, in the four programs of one release: 3 of 3,679 in the Linux
# conker, 8 of 3,901 in the Linux conker-play, 1 of about 2,140 in each Windows program). More
# means that the conker is not the unstripped one of the same tree (a conker after objcopy --discard-all leaves about
# 1,400 unknown in the Linux conker), and the tool stops.
UNKNOWN_SHARE, UNKNOWN_FLOOR = 0.01, 16
UNKNOWN = ("object unknown", "object ambiguous", "size differs from conker", "no size from conker")
MERGED = re.compile(r"\.rodata\.(cst\d+|str\d+\.\d+)")
STREAM = re.compile(r"game/rzip/(data/0000|code/\d{4})\.bin")
PE_DATA = re.compile(r"\.(rdata|data)(\$.*)?")


@functools.lru_cache(maxsize=None)
def port_sources():
    """The names of the C files that port/src has and conker/src does not. conker-play has many that conker does not."""
    root = Path(__file__).resolve().parents[2]
    game = {p.name for p in (root / "conker/src").rglob("*") if p.is_file()}
    if not game:
        import romtables
        raise romtables.Stop(f"{root}/conker/src holds no file: the names of the game's sources are not known")
    return frozenset(p.name for p in (root / "port/src").rglob("*.c")) - game


class Variable:
    def __init__(self, name, address, lo, size, obj):
        self.name, self.address, self.lo, self.size, self.obj = name, address, lo, size, obj


class Variables:
    """The game variables of a program, for romtables.take, and what the pass did with them.

    items: [Variable] in file order. dropped: {why: count} of the data symbols that are not game variables here.
    After take: rows, one per game variable of MINIMUM bytes or more (variable, verdict, bytes taken, entries, place);
    offsets, the file offsets of the pass's entries; after, the file offsets of the runs of the rounds after the
    pass."""

    def __init__(self, items, dropped):
        self.items, self.dropped = items, dropped
        self.rows, self.offsets = [], set()
        self.after = set()  # the file offsets of the runs that the rounds after the pass take

    def report(self, program):
        out = ["# name\taddress\tbytes\tobject\tverdict\tbytes taken\tentries\tsource\tsource offset\n"]
        for v, verdict, taken, count, place in self.rows:
            src = ("-", "-") if place is None else (place[0] or "ROM", f"{place[1]:#x}")
            out.append(f"{v.name}\t{v.address:#x}\t{v.size}\t{relsrc(v.obj)}\t{verdict}\t{taken}\t{count}\t"
                       f"{src[0]}\t{src[1]}\n")
        return "".join(out)


def relsrc(obj):
    """The source of a game object below conker/src (game/Text/TextQueue/textqueue.c), or None."""
    if GAME not in obj:
        return None
    return re.sub(r"\.(o|obj)$", "", re.sub(r":\(.*\)$", "", obj).split(GAME, 1)[1])


def srcbase(obj):
    """The file name of an object's source as STT_FILE names it (textqueue.c)."""
    return re.sub(r"\.(o|obj)$", "", re.sub(r"\)$", "", re.sub(r":\(.*\)$", "", obj)).split("/")[-1].split("(")[-1])


def elf_symtab(data):
    """[(value, size, name, type, bind, file)] of the ELF symbol table. file: the STT_FILE name before a local."""
    shoff, = struct.unpack_from("<Q", data, 0x28)
    shentsize, shnum = struct.unpack_from("<HH", data, 0x3A)
    raw = [struct.unpack_from("<IIQQQQIIQQ", data, shoff + i * shentsize) for i in range(shnum)]
    out = []
    for _, typ, _, _, off, size, link, _, _, entsize in raw:
        if typ != 2:  # SHT_SYMTAB
            continue
        strings, file = raw[link][4], None
        for at in range(off, off + size, entsize or 24):
            nm, info, _, shndx, value, symsize = struct.unpack_from("<IBBHQQ", data, at)
            name = bytes(data[strings + nm:data.index(b"\0", strings + nm)]).decode()
            kind, bind = info & 15, info >> 4
            if kind == 4:  # STT_FILE
                file = name
            elif shndx and name:
                out.append((value, symsize, name, kind, bind, file if bind == 0 else None))
    return out


def gnu_map(path):
    """[(address, size, object, section)] of the input sections of a GNU ld map, in address order."""
    return gnu_map_symbols(path)[0]


def gnu_map_symbols(path):
    """([(address, size, object, section)] of the input sections, in address order; [(address, name, object)] of the
    symbols that the map lists under them (the globals))."""
    out, symbols, pending, started = [], [], None, False
    for line in Path(path).read_text(errors="replace").splitlines():
        if line.startswith("Linker script and memory map"):
            started = True
            continue
        if not started:
            continue
        m = re.match(r"^ ([.\w$]\S*)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S.*)$", line)
        if m:
            out.append((int(m[2], 16), int(m[3], 16), m[4].strip(), m[1]))
            pending = None
            continue
        m = re.match(r"^ ([.\w$]\S*)$", line)  # a long section name: its address is on the next line
        if m:
            pending = m[1]
            continue
        m = re.match(r"^\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S.*)$", line)
        if m and pending:
            out.append((int(m[1], 16), int(m[2], 16), m[3].strip(), pending))
            pending = None
            continue
        pending = None
        m = re.match(r"^\s{16,}0x([0-9a-f]+)\s+([A-Za-z_$][\w.$]*)$", line)  # a symbol of the input section above
        if m and out:
            symbols.append((int(m[1], 16), m[2], out[-1][2]))
    if not out:
        raise ValueError(f"{path} is not a GNU ld map")
    return sorted(out), symbols


class Names:
    """The object and size of each data symbol of the Linux conker, from its symbols and its GNU ld map.
    globals: {name: {(object, size)}}; locals: {(file, name): {(object, size)}}; sizes: {(source, name): {size}}."""

    def __init__(self, elf, mapfile):
        data = Path(elf).read_bytes()
        if data[:4] != b"\x7fELF":
            raise ValueError(f"{elf} is not an ELF program (the Linux conker)")
        self.chunks, listed = gnu_map_symbols(mapfile)
        self.starts = [c[0] for c in self.chunks]
        self.by_base = collections.defaultdict(set)
        for c in self.chunks:
            self.by_base[srcbase(c[2])].add(c[2])
        self.globals, self.locals = collections.defaultdict(set), collections.defaultdict(set)
        self.sizes = collections.defaultdict(set)
        symtab = elf_symtab(data)
        # The map must belong to this ELF: each symbol that it lists for a game object is in the symbol table at the
        # same address, with a size that fits in its input section.
        at = collections.defaultdict(set)
        for value, size, name, *_ in symtab:
            at[name].add((value, size))
        ends = {(c[2], c[0]): c[0] + c[1] for c in self.chunks}
        missing = []
        for address, name, obj in listed:
            if relsrc(obj) is None:
                continue
            i = bisect.bisect_right(self.starts, address) - 1
            end = next((c[0] + c[1] for c in reversed(self.chunks[max(i - 8, 0):i + 1])
                        if c[2] == obj and c[0] <= address < c[0] + c[1]), address)
            if not any(v == address and v + s <= end for v, s in at.get(name, ())):
                missing.append(name)
        if missing:
            raise ValueError(f"{mapfile} does not belong to {elf}: {len(missing)} symbols of game objects that the map "
                             f"lists are not in its symbol table at that address (for example {missing[0]})")
        for value, size, name, kind, bind, file in symtab:
            if kind != 1 or not size:  # STT_OBJECT with a size
                continue
            obj = self.attribute(value, bind == 0, file)
            if obj is None:
                continue
            if bind:
                self.globals[name].add((obj, size))
            else:
                self.locals[(file, name)].add((obj, size))
            if relsrc(obj):
                self.sizes[(relsrc(obj), name)].add(size)
        if not self.sizes:  # a stripped program, or one of another tree: the pass would take nothing and say nothing
            raise ValueError(f"{elf} has no data symbols of game objects (a stripped program, or not the Linux conker "
                             "of this map)")
        if not any(relsrc(obj) for found in self.locals.values() for obj, _ in found):
            raise ValueError(f"{elf} has no local data symbols of game objects (stripped with --discard-all?)")

    def attribute(self, address, local, file):
        """The object of the input section at address. GNU ld lists a merged constant or string section at a made-up
        place, so a section that is not merged wins, then the smallest. The map gives a merged constant section to its
        first object: a symbol held only by one is a local whose object is the one object of its STT_FILE
        name, else unknown (a global, or a name that more objects share). A local whose STT_FILE names another source
        than its section's object gets the one object of that name too."""
        i = bisect.bisect_right(self.starts, address) - 1
        found = []
        for j in range(i, max(i - 64, -1), -1):
            a, s, obj, sec = self.chunks[j]
            if a <= address < a + s:
                found.append((bool(MERGED.fullmatch(sec)), s, obj))
        if not found:
            return None
        merged, _, obj = min(found)
        if merged:  # the map gives the section to its first object: only a local's STT_FILE name tells its own
            if not local or not file:
                return None
            objs = self.by_base.get(file, set())
            return next(iter(objs)) if len(objs) == 1 else None
        if local and file and srcbase(obj) != file:
            objs = self.by_base.get(file, set())
            return next(iter(objs)) if len(objs) == 1 else None
        return obj

    def lookup(self, name, local, file, size):
        """(object, None) of an ELF symbol of another program of the tree, or (None, why)."""
        found = self.locals.get((file, name), set()) if local else self.globals.get(name, set())
        if not found and local and file in port_sources():
            return None, "not a game object"
        if len(found) != 1:
            return None, "object unknown" if not found else "object ambiguous"
        obj, own = next(iter(found))
        if own != size:
            return None, "size differs from conker"
        return obj, None


def program_variables(program, data, names, mapfile=None):
    """Variables: the game variables of program (romtables.Program) with bytes in a loaded section, by file offset.
    An ELF program: its own data symbols, each object from names. A PE program: the symbols of its lld map (mapfile)
    in .rdata and .data, each size from names."""
    found, dropped = [], collections.Counter()
    if program.kind == "ELF":
        for value, size, name, kind, bind, file in elf_symtab(data):
            if kind != 1 or not size:
                continue
            obj, why = names.lookup(name, bind == 0, file, size)
            if obj is None:
                dropped[why] += 1
                continue
            found.append((value, size, name, obj))
    else:
        import tables
        chunks, syms = tables.read_map(Path(mapfile))
        syms = sorted(set(syms))  # lld can list a symbol more than once
        base = program.base
        starts = [c[0] for c in chunks]
        addrs = sorted({a for a, _ in syms})
        for a, name in syms:
            i = bisect.bisect_right(starts, a) - 1
            chunk = next((chunks[j] for j in range(i, max(i - 8, -1), -1)
                          if chunks[j][0] <= a < chunks[j][0] + chunks[j][1]), None)
            if chunk is None or not PE_DATA.fullmatch(chunk[3]) or ".refptr." in chunk[3] or name.startswith("."):
                continue
            src = relsrc(chunk[2])
            if src is None:
                dropped["not a game object"] += 1
                continue
            sizes = names.sizes.get((src, name), set())
            k = bisect.bisect_right(addrs, a)
            gap = min(addrs[k] if k < len(addrs) else 1 << 62, chunk[0] + chunk[1]) - a
            if len(sizes) != 1 or next(iter(sizes)) > gap:
                dropped["no size from conker"] += 1
                continue
            found.append((base + a, next(iter(sizes)), name, chunk[2]))
    unknown = sum(n for why, n in dropped.items() if why in UNKNOWN)
    looked = unknown + len(found) + dropped["not a game object"]
    if unknown > max(UNKNOWN_FLOOR, UNKNOWN_SHARE * looked):
        import romtables
        raise romtables.Stop(f"{unknown} of {looked} data symbols have no certain object or size in the Linux conker "
                             f"(more than {UNKNOWN_SHARE:.0%} and {UNKNOWN_FLOOR}): is it the unstripped conker of the same tree?")
    items, seen = [], {}
    for address, size, name, obj in sorted(found, key=lambda f: (f[0], -f[1], f[2])):
        if relsrc(obj) is None:
            dropped["not a game object"] += 1
            continue
        lo = program.offset_of(address)
        if lo is None:
            dropped["no bytes in the file (.bss)"] += 1
            continue
        if address in seen:  # an alias (or a name that a map lists twice): the largest symbol at an address counts
            if name not in seen[address].name.split(","):
                seen[address].name += "," + name
            continue
        seen[address] = Variable(name, address, lo, size, obj)
        items.append(seen[address])
    return Variables(sorted(items, key=lambda v: v.lo), dict(dropped))


# ---------------------------------------------------------------- the place search

def swapped(raw, width):
    raw = raw[:len(raw) - len(raw) % width]
    out = bytearray(raw)
    for i in range(width):
        out[i::width] = raw[width - 1 - i::width]
    return bytes(out)


def group(g):
    """The 5 orders in which a source can hold a 4-byte group that starts at a multiple of 4 in it: as it is (width 1),
    reversed (4), or with one or both halves reversed (2, or 1 and 2)."""
    a, b, c, d = g
    return {bytes(g), bytes((d, c, b, a)), bytes((b, a, c, d)), bytes((a, b, d, c)), bytes((b, a, d, c))}


def forms(window):
    """The 25 orders in which a source can hold an 8-byte window that starts at a multiple of 8 in it."""
    return {x + y for x in group(window[:4]) for y in group(window[4:])}


def grid(s, address):
    """The widths whose elements sit on the variable's own grid at source offset s: the loader reverses each group of
    `width` bytes counted from source offset 0, so a 2- or 4-byte piece is naturally aligned in the program only if s
    and the variable's address are equal modulo that width (naturally aligned elements)."""
    return frozenset(w for w in WIDTHS if (s - address) % w == 0)


def units(key, s, B, allowed=frozenset(WIDTHS)):
    """[(start, end, widths)] of key at source offset s (B: {width: the source in that order}), or None if an element
    does not equal. A 4-byte group of the source is one unit if it equals at some width, else its two halves are, each
    at width 1 or 2. Only the widths in allowed count (grid)."""
    n = len(key)
    for w in WIDTHS:
        if w in allowed and B[w][s:s + n] == key:
            return [(0, n, frozenset(x for x in WIDTHS if x in allowed and B[x][s:s + n] == key))]
    out, i = [], 0
    while i < n:
        g = min(n, i + 4 - (s + i) % 4)
        ok = frozenset(w for w in WIDTHS if w in allowed and B[w][s + i:s + g] == key[i:g])
        if ok:
            out.append((i, g, ok))
        else:
            j = i
            while j < g:
                h = min(g, j + 2 - (s + j) % 2)
                ok = frozenset(w for w in (1, 2) if w in allowed and B[w][s + j:s + h] == key[j:h])
                if not ok:
                    return None
                out.append((j, h, ok))
                j = h
        i = g
    return out


def pieces(found, parts):
    """[(start, end, width)]: the fewest pieces of one width that cover parts [(start, end)] of a variable whose units
    are found."""
    out = []
    for a, b in parts:
        cur, start = None, a
        for x, y, ok in found:
            x, y = max(x, a), min(y, b)
            if x >= y:
                continue
            nxt = ok if cur is None else cur & ok
            if not nxt:
                out.append((start, x, min(cur)))
                start, nxt = x, ok
            cur = nxt
        out.append((start, b, min(cur)))
    return out


def search(keys, parts, files, addresses=None):
    """({key number: (stream name or None, source offset, units)}, {key number: phases not searched}): the best place
    of each key. keys: [bytes]; parts: [[(start, end)]] the parts of each key to take; files: [(stream name or None,
    bytes)] in order of preference; addresses: the address of each key, for the grid of its elements (grid; None: no
    grid).

    For each phase of a place (its offset modulo 8) the search needs an anchor at a known source alignment. Usually
    that is the most varied 8-byte window of the key at a source offset that is a multiple of 8, in its 25 forms. If
    each such window holds one byte value only (such a window has millions of places in the ROM), the anchor is two of
    them side by side with different values: 16 bytes, the same in every byte order. If all of them hold the same
    value v, the anchor is a whole 4-byte group of a partial window at an end of the key (in its 5 forms) with the v
    window beside it: 12 bytes. A key with 8 bytes or more that differ from v has such a group with a byte that is not
    v. A phase without an anchor is not searched; the second result counts those phases."""
    index, pairs, blind = collections.defaultdict(list), collections.defaultdict(list), collections.Counter()
    for kid, key in enumerate(keys):
        n = len(key)
        for phase in range(8):
            first = -phase % 8
            at = max(range(first, n - 7, 8), key=lambda i: (len(set(key[i:i + 8])), -i))
            if len(set(key[at:at + 8])) > 1:
                for form in forms(key[at:at + 8]):
                    index[int.from_bytes(form, "little")].append((kid, at))
                continue
            # one value in each window: two windows side by side that differ, the fewest zero bytes first
            two = [i for i in range(first, n - 15, 8) if key[i] != key[i + 8]]
            if two:
                at = min(two, key=lambda i: ((key[i] == 0) + (key[i + 8] == 0), i))
                pairs[(bytes(key[at:at + 16]), 0)].append((kid, at))
                continue
            # all windows hold v: the whole 4-byte group before the first window or after the last one, with that
            # window (a source offset of 4 or 0 modulo 8)
            v, end = bytes(key[first:first + 1]) * 8, first + (n - first) // 8 * 8
            ends = []
            if first >= 4 and key[first - 4:first] != v[:4]:
                ends.append((first - 4, 4, [g + v for g in group(key[first - 4:first])]))
            if n - end >= 4 and key[end:end + 4] != v[:4]:
                ends.append((end - 8, 0, [v + g for g in group(key[end:end + 4])]))
            if not ends:
                blind[kid] += 1
                continue
            at, mod, patterns = ends[0]
            for pattern in patterns:
                pairs[(pattern, mod)].append((kid, at))
    index = dict(index)
    best = {}
    for rank, (stream, raw) in enumerate(files):
        bases = collections.defaultdict(set)
        get, size = index.get, len(raw)
        for q, (v,) in enumerate(struct.iter_unpack("<Q", memoryview(raw)[:size - size % 8])):
            e = get(v)
            if e is not None:
                for kid, at in e:
                    s = 8 * q - at
                    if s >= 0 and s + len(keys[kid]) <= size:
                        bases[kid].add(s)
        for (pattern, mod), e in pairs.items():
            pos = raw.find(pattern)
            while pos >= 0:
                if pos % 8 == mod:
                    for kid, at in e:
                        s = pos - at
                        if s >= 0 and s + len(keys[kid]) <= size:
                            bases[kid].add(s)
                pos = raw.find(pattern, pos + 1)
        if not bases:
            continue
        B = {1: raw, 2: swapped(raw, 2), 4: swapped(raw, 4)}
        for kid, ss in bases.items():
            for s in sorted(ss):
                found = units(keys[kid], s, B, grid(s, addresses[kid]) if addresses else frozenset(WIDTHS))
                if found is None:
                    continue
                score = (len(pieces(found, parts[kid])), rank, s)
                if kid not in best or score < best[kid][0]:
                    best[kid] = (score, stream, s, found)
    return {kid: b[1:] for kid, b in best.items()}, dict(blind)


# ---------------------------------------------------------------- the pass

def refusal(program, v, mapped, scan, slots):
    """Why the variable v is refused, or None."""
    lo, hi = v.lo, v.lo + v.size
    import romtables
    held = 0
    for r in program.regions:
        x, y = max(lo, r.lo), min(hi, r.hi)
        if x >= y:
            continue
        held += y - x
        if r.prot not in ("r", "rw") or not romtables.TAKE.fullmatch(r.section) or \
                romtables.NOT_TAKEN.fullmatch(r.section):
            return f"section {r.section} ({r.prot})"
    if held != hi - lo:
        return "section: outside the loaded sections"
    if lo < mapped[1] and hi > mapped[0]:
        return "the map"
    for x, y, what in program.refused:
        if lo < y and hi > x:
            return f"loader place: {what}"
    for x, y in program.trimmed:
        if lo < y and hi > x:
            return "loader place: the high half of a relocated pointer"
    for x, y in slots:
        if lo < y and hi > x:
            return "refptr slot"
    why = scan.why(lo, hi)
    if why:
        return f"L1: {why[0][2]}"
    return None


def take_variables(program, data, sources, variables, mapped, covered, scan):
    """The entries of the pass, [(file offset, size, region, stream name or None, source offset, width)], in file
    order. data holds the program's bytes as built. covered: the file ranges of the earlier entries and of the kept
    tables; the pass adds its own. variables (Variables) gets the rows and offsets."""
    import romtables
    slots = [(lo, lo + 8) for a, s, n in program.symbols if n.startswith(".refptr.")
             for lo in [program.offset_of(a)] if lo is not None]
    keys, parts, todo = [], [], []
    for v in variables.items:
        if v.size < MINIMUM:
            continue
        key = bytes(data[v.lo:v.lo + v.size])
        if v.size - collections.Counter(key).most_common(1)[0][1] < DIFFER:
            variables.rows.append((v, f"fewer than {DIFFER} bytes differ", 0, 0, None))
            continue
        rest = romtables.outside(v.lo, v.lo + v.size, covered + program.trimmed)
        if not rest:
            variables.rows.append((v, "earlier entries hold it", 0, 0, None))
            continue
        why = refusal(program, v, mapped, scan, slots)
        if why:
            variables.rows.append((v, f"refused: {why}", 0, 0, None))
            continue
        todo.append((v, len(keys)))
        keys.append(key)
        parts.append([(a - v.lo, b - v.lo) for a, b in rest])
    # the order of preference: the ROM file, game_data, then the code pages
    files = [(None, sources.rom)] + [(n, sources.index[n]) for n in sorted(sources.index, key=lambda n: "code" in n)
                                     if STREAM.fullmatch(n)]
    places, blind = search(keys, parts, files, [v.address for v, _ in todo]) if keys else ({}, {})
    entries = []
    for v, kid in todo:
        if kid not in places:
            note = (f" ({blind[kid]} phases not searched: no anchor)"
                    if kid in blind else "")
            variables.rows.append((v, "no place" + note, 0, 0, None))
            continue
        stream, s, found = places[kid]
        rest = romtables.outside(v.lo, v.lo + v.size, covered + program.trimmed)  # an earlier variable can overlap
        made = []
        for a, b, width in pieces(found, [(x - v.lo, y - v.lo) for x, y in rest]):
            for r in program.regions:
                x, y = max(v.lo + a, r.lo), min(v.lo + b, r.hi)
                while x < y:
                    end = min(y, x + romtables.MAX_RUN)
                    romtables.check_piece(program, r, x, end, mapped)
                    off = s + x - v.lo
                    if sources.run(stream, off, end - x, width) != bytes(data[x:end]):
                        raise romtables.Stop(f"the variable {v.name} at file offset {x:#x} does not equal its source")
                    made.append((x, end - x, r, stream, off, width))
                    x = end
        covered += [(e[0], e[0] + e[1]) for e in made]
        entries += made
        variables.offsets.update(e[0] for e in made)
        variables.rows.append((v, "taken", sum(e[1] for e in made), len(made), (stream, s)))
    variables.rows.sort(key=lambda row: row[0].lo)
    return sorted(entries, key=lambda e: e[0])
