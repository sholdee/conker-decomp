#!/usr/bin/env python3
"""Take the ROM-equal runs out of a release program, or search a program for them (ADR 0025).

    python3 port/package/romtables.py --rom ROM --extracted DIR PROGRAM --out FILE --game-elf CONKER --game-map MAP
        [--check] [--report TSV] [--map MAP] [--scan-report TXT] [--variables-report TSV]
    python3 port/package/romtables.py --rom ROM --extracted DIR PROGRAM --search --game-elf CONKER --game-map MAP
        [--map MAP]

PROGRAM is a 64-bit game program built with the CMake option PORT_ROM_TABLES: an ELF file of Linux or a PE file of
Windows, conker or the RT64 game program conker-play. MAP is the lld link map of a PE program (conker.map or
conker-play.map in its build folder); an ELF program has its own symbol table. CONKER is the Linux conker of the same
tree with the option, and --game-map its GNU ld map (conker.map in its build folder): the variable pass takes from them
which variables come from a game object, and their sizes (romvars.py). Each program needs them, also conker-play and
the PE programs.

The tool runs the copy search of romequal.py, the search of the package checks, on the program at a window of 16
bytes, with overlaps (romequal.ProgramIndex). So it finds each run of 31 bytes or more that equals bytes of the ROM
or of the unpacked files of `make extract`, also a run that overlaps another one. The limit: a run is found only if it
holds a whole window that a source indexes, that is a window at a multiple of 16 in that source with 4 or more different
byte values. So a run whose windows at such places all have fewer than 4 values (zero fill, a table of small flags) is
not found, even with up to 15 other bytes at each end. Each run becomes an entry of the program's map
(port/include/port/romtables.h): its address and length, its source (the ROM file, or a packed stream of the game
segment that the loader unpacks), the order of its bytes, and a hash. Then the tool sets the run's bytes to zero and
writes FILE. At start-up port/src/data/romtables.c makes each run again from the player's ROM.

The string pass then takes each string of 8 printable bytes or more, with at least 4 different byte values and a zero
byte after it in the program, whose text the ROM file, game_data or a code page holds: the tool takes no run shorter
than 31 bytes from the copy search. Only the text becomes zero. A string of fewer than 4 different byte values (a row
of one letter, of dashes) stays.

The variable pass (romvars.py) runs last. It takes each named data variable of a game object
(conker/src) of 31 bytes or more, with at least 8 bytes that differ from its most common byte, that has one place in
the ROM file, game_data or a code page where each naturally aligned 1-, 2- or 4-byte element equals the source in its
own byte order: a table of structs with fields of several sizes, which the copy search cannot find. It takes only the
bytes that no run or string holds, so those entries do not change. Each piece of one byte order is one entry. A
variable that a refusal rule touches stays whole (the section, L1, a place of the system loader, a .refptr slot).

The refusal rule: code that runs before the loader returns reads the program's bytes as they are
in the file. romrefs.py finds that code with objdump (the reference scan: the entry point, the initializers, what the
program exports, main of src/data/romtables_main.c, the loader and its stop, and what they call or name) and the bytes
that it can read. The tool leaves those bytes of a run or a string as they are (rule L1) and lists them. A string that
the linker shares with code outside the game is no exception: if only code after the loader reads it, the tool takes
it. The tool stops if the code before the loader makes an indirect call that the scan cannot follow and that
romrefs.REVIEWED does not list, and if the scan does not find on its own that the loader names the tables that KEEP
lists.

With --check the bytes stay, and the program compares each run that it makes with them (the check program). With
--search the tool changes nothing: it lists each run of 31 bytes or more outside the allow list that the search finds
(the limit above holds), each string that the string pass would take, and each variable that the variable pass
would take from the program as the loader makes it from its map, and exits with 1 if there is one. It also
lists the bytes of strings that it leaves under L1 (the reference scan runs too), which do not fail it. The allow
list is the five tables of the port's inflate (ALLOW), which the loader needs before it has written anything. Only
a maintainer extends it.

The tool stops instead of guessing: on a run in code, in a section that the system reads before main, outside the
loaded sections or over the map; on a run over a place that the system loader or the C runtime reads or writes before
main (ELF dynamic relocations, PE data directories and what they point to, the low half of a relocated pointer); on
a PE program whose list of mingw pseudo-relocations is not empty, or that has a delay import descriptor of the old form
(Attributes not 1); on a program that can load away from its link address; on a source that does not equal the ROM,
and on a program without the five tables. It leaves out the zero high half of a relocated 8-byte pointer. The map
holds its own link address, and the loader checks it before it writes anything. The map and the report hold no game
bytes.
"""
import argparse
import bisect
import hashlib
from pathlib import Path
import re
import struct
import sys
import zlib

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import romequal  # noqa: E402
import romrefs  # noqa: E402
import romvars  # noqa: E402

MAGIC = b"S64-ROMTABLES-v1"
VERSION = 1
HEADER = struct.Struct("<16sIIIII4xQ")  # ..., streams, pad, the link address of the map
STREAM = struct.Struct("<IIII")
ENTRY = struct.Struct("<QIIBBBBI")
STREAMS = 16
FILLED, ZEROED, READONLY = 1, 2, 1
WINDOW = 16  # runs of 2 * 16 - 1 = 31 bytes or more
STRING = 8  # the string pass: strings of 8 printable bytes or more
STRAY = 3  # the most printable bytes before a string that the string pass leaves out (find_strings)
ROM_START = 0x1000  # romequal.game_index: "ROM start" is the ROM from 0x1000
MAX_RUN = 0x10000  # the loader's buffer
# The allow list: the tables of the port's inflate, the constants of the DEFLATE format (RFC 1951). The
# game has its own copy in the ROM. The loader unpacks with them before it has written any run.
ALLOW = ("kMask", "kLenBase", "kLenExtra", "kDistBase", "kDistExtra")
# Bytes that the program reads before the loader has written anything stay, also below the threshold: kOrder of the
# inflate, and the count of data stubs that host_win32.c reads when the main of romtables_main.c maps the trap range
# (on Windows through its .refptr slot). The data stub count and its slot are optional: they are weak.
KEEP = ALLOW + ("kOrder", "port_dataStubCount", ".refptr.port_dataStubCount")
# Their sizes (the inflate tables as in src/data/inflate.c). An ELF symbol must have this size. A PE map gives each symbol up
# to the next one, so there the size is cut to this.
SIZES = {"kMask": 34, "kLenBase": 62, "kLenExtra": 31, "kDistBase": 60, "kDistExtra": 30, "kOrder": 19,
         "port_dataStubCount": 4, ".refptr.port_dataStubCount": 8}
SIZES_INFLATE = ALLOW + ("kOrder",)
PAD = 15  # the zero bytes beside a kept table that no symbol holds (the alignment gaps between the tables)
# The sections whose runs the tool takes: the program's constant and initialized data. A run elsewhere stops the tool:
# the system reads .got, .data.rel.ro, .eh_frame, .tls, the import and the relocation tables before main.
TAKE = re.compile(r"\.(rodata|rdata|data)(\..*)?|\.port_\w+")
NOT_TAKEN = re.compile(r"\.data\.rel\.ro(\..*)?")


Stop = romrefs.Stop  # a stop of the tool or of its reference scan


class Region:
    """A part of a loaded section in which every page has the same protection: "rw", "r" or "x"."""

    def __init__(self, section, lo, hi, address, prot):
        self.section, self.lo, self.hi, self.address, self.prot = section, lo, hi, address, prot

    def address_of(self, off):
        return self.address + off - self.lo


class Program:
    """The loaded sections (as regions), and the symbols [(address, size, name)] of an ELF or PE program.

    refused: [(file offset, end, what)], the bytes that the system loader or the C runtime reads or writes before main
    (dynamic relocations, the import, TLS, load configuration and other PE data directories, and the places they
    point to). A run over them stops the tool. trimmed: [(file offset, end)], the zero high halves of the 8-byte
    pointers that Windows relocates when it loads the program away from its link address. A run leaves them out."""

    def __init__(self, data, mapfile=None):
        self.data = data
        self.trimmed = []
        if data[:4] == b"\x7fELF":
            self.kind = "ELF"
            self.regions, self.symbols = elf_regions(data), elf_symbols(data)
            self.refused = [(lo, hi, what) for a, size, what in elf_loader_places(data)
                            for lo, hi in [self.file_range(a, size)] if lo is not None]
        elif data[:2] == b"MZ":
            self.kind = "PE"
            self.regions, base = pe_regions(data)
            self.base = base  # the image base: an lld map holds addresses relative to it
            if mapfile is None:
                raise Stop("a PE program needs its link map (--map)")
            self.symbols = pe_symbols(mapfile, base, self.regions)
            self.mapfile = mapfile
            places, high = pe_loader_places(data, self)
            self.refused = [(lo, hi, what) for rva, size, what in places
                            for lo, hi in [self.file_range(base + rva, size)] if lo is not None]
            self.trimmed = [r for rva in high for r in [self.file_range(base + rva, 4)] if r[0] is not None]
            pe_pseudo_relocations(self)
        else:
            raise Stop("the program is not an ELF or a PE file")

    def offset_of(self, address):
        for r in self.regions:
            if r.address <= address < r.address + r.hi - r.lo:
                return r.lo + address - r.address
        return None

    def symbol_ranges(self, names):
        """{name: [(file offset, end)]} of the named symbols with a size, in the loaded sections."""
        out = {}
        for address, size, name in self.symbols:
            if name in names and size:
                lo = self.offset_of(address)
                if lo is not None:
                    out.setdefault(name, []).append((lo, lo + size))
        return out

    def file_range(self, address, size):
        lo = self.offset_of(address)
        return (None, None) if lo is None else (lo, lo + size)

    def symbols_at(self, address, end):
        return sorted({n for a, s, n in self.symbols if a < end and a + max(s, 1) > address})


def elf_regions(data):
    if data[4] != 2 or data[5] != 1:
        raise Stop("the ELF program is not 64-bit little-endian")
    phoff, shoff = struct.unpack_from("<QQ", data, 0x20)
    phentsize, phnum, shentsize, shnum, shstrndx = struct.unpack_from("<HHHHH", data, 0x36)
    loads, relro = [], []
    for i in range(phnum):
        typ, flags, _, vaddr, _, _, memsz, _ = struct.unpack_from("<IIQQQQQQ", data, phoff + i * phentsize)
        if typ == 1:  # PT_LOAD
            loads.append((vaddr & ~0xFFF, (vaddr + memsz + 0xFFF) & ~0xFFF, flags))
        elif typ == 0x6474E552:  # PT_GNU_RELRO: ld.so makes its whole pages read-only before main
            relro.append((vaddr & ~0xFFF, (vaddr + memsz) & ~0xFFF))

    def prot(page):
        flags = [f for lo, hi, f in loads if lo <= page < hi]
        if any(f & 1 for f in flags):  # PF_X
            return "x"
        writable = {bool(f & 2) for f in flags}
        if len(writable) != 1:
            return "?"  # no segment loads the page, or two segments with other rights share it
        if writable == {True} and not any(lo <= page < hi for lo, hi in relro):
            return "rw"
        return "r"

    raw = [struct.unpack_from("<IIQQQQIIQQ", data, shoff + i * shentsize) for i in range(shnum)]
    names = raw[shstrndx][4]
    out = []
    for name, typ, flags, addr, off, size, *_ in raw:
        if not flags & 2 or typ == 8 or not size:  # not SHF_ALLOC, or SHT_NOBITS
            continue
        name = data[names + name:data.index(b"\0", names + name)].decode()
        page = addr & ~0xFFF
        start = addr
        while start < addr + size:
            p = prot(page)
            end = min(addr + size, page + 0x1000)
            while end < addr + size and prot(end) == p:
                end = min(addr + size, end + 0x1000)
            if flags & 4:  # SHF_EXECINSTR
                p = "x"
            if out and out[-1].section == name and out[-1].prot == p and out[-1].hi == off + start - addr:
                out[-1].hi = off + end - addr
            else:
                out.append(Region(name, off + start - addr, off + end - addr, start, p))
            start, page = end, end & ~0xFFF
    return out


def elf_loader_places(data):
    """[(address, size, what)] that ld.so writes before main: the targets of the dynamic relocations. The program must
    be ET_EXEC, linked at fixed addresses, since the map holds addresses."""
    if struct.unpack_from("<H", data, 0x10)[0] != 2:
        raise Stop("the ELF program is not ET_EXEC (a position-independent program moves, and the map holds addresses)")
    shoff, = struct.unpack_from("<Q", data, 0x28)
    shentsize, shnum = struct.unpack_from("<HH", data, 0x3A)
    out = []
    for i in range(shnum):
        _, typ, flags, _, off, size, _, _, _, entsize = struct.unpack_from("<IIQQQQIIQQ", data, shoff + i * shentsize)
        if typ in (4, 9) and flags & 2:  # SHT_RELA, SHT_REL, loaded: dynamic relocations
            step = entsize or (24 if typ == 4 else 16)
            for at in range(off, off + size, step):
                out.append((struct.unpack_from("<Q", data, at)[0], 8, "a dynamic relocation"))
    return out


def elf_symbols(data):
    shoff, = struct.unpack_from("<Q", data, 0x28)
    shentsize, shnum = struct.unpack_from("<HH", data, 0x3A)
    raw = [struct.unpack_from("<IIQQQQIIQQ", data, shoff + i * shentsize) for i in range(shnum)]
    out = []
    for _, typ, _, _, off, size, link, _, _, entsize in raw:
        if typ != 2:  # SHT_SYMTAB
            continue
        strings = raw[link][4]
        for at in range(off, off + size, entsize or 24):
            name, _, _, shndx, value, symsize = struct.unpack_from("<IBBHQQ", data, at)
            if shndx and name:
                out.append((value, symsize, data[strings + name:data.index(b"\0", strings + name)].decode()))
    return sorted(out)


def pe_regions(data):
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0" or struct.unpack_from("<H", data, pe + 4)[0] != 0x8664 or \
            struct.unpack_from("<H", data, pe + 24)[0] != 0x20B:
        raise Stop("the PE program is not a 64-bit x86-64 image")
    count, optional = struct.unpack_from("<H12xH", data, pe + 6)
    base, alignment = struct.unpack_from("<QI", data, pe + 24 + 24)
    if alignment % 0x1000:
        raise Stop(f"the PE sections are aligned to {alignment:#x}, not to whole pages")
    out = []
    for i in range(count):
        name, vsize, rva, rawsize, rawoff, _, _, _, _, chars = struct.unpack_from("<8sIIIIIIHHI",
                                                                                 data, pe + 24 + optional + 40 * i)
        if rawsize and not chars & 0x02000000:  # not discardable (the debug sections are not loaded)
            prot = "x" if chars & 0x20000020 else "rw" if chars & 0x80000000 else "r"
            out.append(Region(name.rstrip(b"\0").decode(), rawoff, rawoff + min(vsize, rawsize), base + rva, prot))
    return out, base


DIRECTORIES = {0: "export", 1: "import", 2: "resource", 3: "exception", 5: "base relocation", 6: "debug",
               7: "architecture", 8: "global pointer", 9: "TLS", 10: "load configuration", 11: "bound import",
               12: "IAT", 13: "delay import", 14: "CLR"}  # 4, the certificates, is not loaded


def pe_loader_places(data, program):
    """([(RVA, size, what)], [RVA]): the places that Windows and the C runtime read or write before main, and the
    high halves of the relocated 8-byte pointers. Each data directory, and what the import, delay import, TLS, debug
    and load configuration directories point to. A program with DYNAMIC_BASE stops: the map holds addresses."""
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    opt = pe + 24
    base, = struct.unpack_from("<Q", data, opt + 24)
    if struct.unpack_from("<H", data, opt + 70)[0] & 0x40:
        raise Stop("the PE program has DYNAMIC_BASE (it moves, and the map holds addresses)")
    count, = struct.unpack_from("<I", data, opt + 108)
    dirs = [struct.unpack_from("<II", data, opt + 112 + 8 * i) for i in range(min(count, 16))]
    nsections, optional = struct.unpack_from("<H12xH", data, pe + 6)
    # Every section with file bytes, also the discardable .reloc, which Windows reads at load time.
    sections = [struct.unpack_from("<IIII", data, opt + optional + 40 * i + 8) for i in range(nsections)]
    out, high = [], []

    def at(rva, size):
        for vsize, start, rawsize, rawoff in sections:
            if start <= rva and rva + size <= start + min(vsize, rawsize):
                return rawoff + rva - start
        return None

    def u(fmt, rva):
        lo = at(rva, struct.calcsize(fmt))
        if lo is None:
            raise Stop(f"a PE data directory points to RVA {rva:#x}, outside the loaded sections")
        return struct.unpack_from(fmt, data, lo)

    def string(rva, what):
        lo = at(rva, 1)
        if lo is None:
            raise Stop(f"a PE data directory points to RVA {rva:#x}, outside the loaded sections")
        out.append((rva, data.index(b"\0", lo) + 1 - lo, what))

    def thunks(rva, what, names=True):
        """An 8-byte array up to its zero entry. With names, it is a lookup array: each entry without the ordinal bit
        names a hint and name entry. Without, it holds addresses (an IAT, a bound or unload array)."""
        n = 0
        while True:
            entry, = u("<Q", rva + 8 * n)
            n += 1
            if not entry:
                break
            if names and not entry >> 63:
                string((entry & 0x7FFFFFFF) + 2, what)
                out.append((entry & 0x7FFFFFFF, 2, what))
        out.append((rva, 8 * n, what))

    for i, (rva, size) in enumerate(dirs):
        if not rva or not size or i not in DIRECTORIES:
            continue
        what = f"the PE {DIRECTORIES[i]} directory"
        out.append((rva, size, what))
        if i == 1:
            for d in range(rva, rva + size, 20):
                lookup, _, _, name, iat = u("<IIIII", d)
                if not (lookup or name or iat):
                    break
                string(name, "a DLL name of the imports")
                # The file's IAT holds the lookup entries until Windows binds it, so without a lookup array it names
                # the hint and name entries itself.
                if lookup:
                    thunks(lookup, "the imports")
                if iat:
                    thunks(iat, "the imports", names=not lookup)
        elif i == 13:
            for d in range(rva, rva + size, 32):
                attributes, name, handle, iat, names, bound, unload, _ = u("<8I", d)
                if not (name or iat):
                    break
                if attributes != 1:  # dlattrRva: the fields are RVAs. The old form holds addresses.
                    raise Stop(f"a delay import descriptor has Attributes {attributes:#x}, not 1 (RVAs): the tool "
                               "reads its fields as RVAs")
                string(name, "a DLL name of the delay imports")
                out.append((handle, 8, "the delay imports"))
                if names:
                    thunks(names, "the delay imports")
                for table in {iat, bound, unload} - {0}:
                    thunks(table, "the delay imports", names=False)
        elif i == 9:
            start, end, index, callbacks = u("<QQQQ", rva)
            out.append((start - base, end - start, "the TLS template"))
            out.append((index - base, 4, "the TLS index"))
            if callbacks:
                n = 0
                while u("<Q", callbacks - base + 8 * n)[0]:
                    n += 1
                out.append((callbacks - base, 8 * (n + 1), "the TLS callbacks"))
        elif i == 6:
            for d in range(rva, rva + size, 28):
                raw_size, raw_rva = u("<II", d + 16)
                if raw_rva and raw_size:
                    out.append((raw_rva, raw_size, "the debug data"))
        elif i == 10:
            out.append((rva, max(size, u("<I", rva)[0]), what))
            if size >= 0x60:
                cookie, = u("<Q", rva + 0x58)
                if cookie:
                    out.append((cookie - base, 8, "the security cookie"))
            if size >= 0x80:
                for slot in u("<QQ", rva + 0x70):
                    if slot:
                        out.append((slot - base, 8, "a control flow guard pointer"))
        elif i == 5:
            block = rva
            while block < rva + size:
                page, length = u("<II", block)
                if length < 8:
                    break
                for k in range(8, length, 2):
                    word, = u("<H", block + k)
                    kind, place = word >> 12, page + (word & 0xFFF)
                    if kind == 10:  # DIR64: Windows adds the load offset to all 8 bytes
                        out.append((place, 4, "the low half of a relocated pointer"))
                        if u("<I", place + 4)[0]:
                            out.append((place + 4, 4, "the high half of a relocated pointer"))
                        else:
                            high.append(place + 4)
                    elif kind == 3:  # HIGHLOW
                        out.append((place, 4, "a relocated 4-byte address"))
                    elif kind:
                        out.append((place, 8, f"a base relocation of type {kind}"))
                block += length
    return out, high


PSEUDO = ("__RUNTIME_PSEUDO_RELOC_LIST__", "__RUNTIME_PSEUDO_RELOC_LIST_END__")


def pe_pseudo_relocations(program):
    """Stop unless the list of mingw pseudo-relocations is empty. The C runtime (pseudo-reloc.c) writes each target of
    the list before main, and the tool does not refuse a run over those targets. lld defines the two ends of the list.
    Its map names them through their .refptr slots, which hold their addresses (the program does not move). The C
    runtime reads the slots before main, so a run over a slot stops the tool (refused), also in a program without base
    relocations and also when the map names the end itself."""
    by_name = {n: a for a, _, n in program.symbols}
    ends = []
    for name in PSEUDO:
        slot = None
        if ".refptr." + name in by_name:
            lo = program.offset_of(by_name[".refptr." + name])
            if lo is None or lo + 8 > len(program.data):
                raise Stop(f"the slot .refptr.{name} is outside the loaded sections")
            slot = struct.unpack_from("<Q", program.data, lo)[0]
            program.refused.append((lo, lo + 8, f"the slot .refptr.{name}"))  # also when the map names the end
        if name in by_name:
            ends.append(by_name[name])
        elif slot is not None:
            ends.append(slot)
        else:
            raise Stop(f"the map names neither {name} nor its .refptr slot, so the tool cannot tell whether the C "
                       "runtime writes pseudo-relocations before main")
    if ends[1] != ends[0]:
        raise Stop(f"the list of mingw pseudo-relocations is not empty ({ends[0]:#x} to {ends[1]:#x}): the C runtime "
                   "writes their targets before main")


def pe_symbols(mapfile, base, regions=()):
    """The symbols of an lld map (addresses relative to the image base), each up to the next one, but not past the end
    of its section in the file (the last function of .text does not hold the start of .rdata)."""
    import tables
    _, syms = tables.read_map(Path(mapfile))
    ends = sorted((r.address, r.address + r.hi - r.lo) for r in regions)

    def size(i, a):
        n = (syms[i + 1][0] - a) if i + 1 < len(syms) else 0
        k = bisect.bisect_right(ends, (base + a, 1 << 64)) - 1
        return min(n, ends[k][1] - base - a) if k >= 0 and base + a < ends[k][1] else n
    return sorted((base + a, size(i, a), n) for i, (a, n) in enumerate(syms))


def layout_base(path=HERE.parent / "src/data/layout.ld"):
    """The ROM offset of the packed game segment (game_us_rzip_ROM_START)."""
    m = re.search(r"^game_us_rzip_ROM_START = (0x[0-9A-Fa-f]+);", Path(path).read_text(), re.M)
    if not m:
        raise Stop(f"{path} does not set game_us_rzip_ROM_START")
    return int(m[1], 16)


class Sources:
    """The ROM file and the packed streams of the game segment, unpacked as boot_entry and the page fault handler
    unpack them: game_data at base + word 0, code page i at base + (word 1 + i ^ 0x8039CCCA)."""

    def __init__(self, rom, base, index):
        self.rom, self.base, self.index = rom, base, dict(index.sources)
        self.streams = {}  # name: (ROM offset of the DEFLATE stream, packed length, unpacked bytes)

    def word(self, off):
        if off + 4 > len(self.rom):
            raise Stop(f"ROM offset {off:#x} is outside the ROM")
        return struct.unpack_from(">I", self.rom, off)[0]

    def start(self, name):
        """The ROM offset of the size word before the DEFLATE stream of name."""
        page = re.fullmatch(r"game/rzip/code/(\d{4})\.bin", name)
        return self.base + (self.word(self.base + 4 + 4 * int(page[1])) ^ 0x8039CCCA if page else self.word(self.base))

    def stream(self, name):
        if name not in self.streams:
            at = self.start(name)
            size = self.word(at)
            d = zlib.decompressobj(-15)
            out = d.decompress(self.rom[at + 4:at + 4 + 0x400000], size + 1)
            if not d.eof or len(out) != size or out != self.index.get(name):
                raise Stop(f"the stream at ROM {at:#x} does not unpack to the extracted {name}")
            packed = len(self.rom[at + 4:at + 4 + 0x400000]) - len(d.unused_data)
            self.streams[name] = (at + 4, packed, out)
        return self.streams[name]

    def run(self, name, off, size, width):
        """The run as port/src/data/romtables.c makes it from its source (name None: the ROM file)."""
        raw = self.rom if name is None else self.stream(name)[2]
        if (off + size + width - 1) // width * width > len(raw):
            raise Stop(f"a run of {size} bytes at {off:#x} is outside its source")
        return bytes(raw[o - o % width + (width - 1 - o % width)] for o in range(off, off + size))


def source_of(name, where):
    """(stream name or None for the ROM file, offset, width) of a run that the search found at `where` in the source
    `name`, or None for an asset file (a chance match, which the tool leaves and lists)."""
    m = re.fullmatch(r"(.*?)(?: in ([24])-byte words)?", name)
    base, width = m[1], int(m[2] or 1)
    if base == "ROM":
        return None, where, width
    if base == "ROM start":
        return None, ROM_START + where, width
    if base == "game/rzip/data/0000.bin" or re.fullmatch(r"game/rzip/code/\d{4}\.bin", base):
        return base, where, width
    return None


def outside(lo, hi, covered):
    """The parts of [lo, hi) that no range of covered holds."""
    parts = [(lo, hi)] if lo < hi else []
    for a, b in covered:
        parts = [p for x, y in parts for p in ((x, min(y, a)), (max(x, b), y)) if p[0] < p[1]]
    return parts


def find_map(data):
    at = data.find(MAGIC)
    if at < 0 or data.find(MAGIC, at + 1) >= 0:
        raise Stop("the program has no map, or more than one (build it with PORT_ROM_TABLES=ON)")
    return at


def keep_ranges(program, data, any_holder=False):
    """{name: [(file offset, end)]} of the KEEP tables, each at its size in SIZES, with the zero bytes beside it that no
    other symbol holds (up to PAD on each side). With any_holder, also the zero bytes that another symbol holds. Each
    name must have one place: a second symbol of that name, in another object, would become a kept or allowed table."""
    found, near = {}, []
    for address, size, name in program.symbols:
        lo = program.offset_of(address) if size else None
        if lo is None:
            continue
        if name in SIZES:
            if size != SIZES[name] if program.kind == "ELF" else size < SIZES[name]:
                raise Stop(f"{name} has {size} bytes, {'src/data/inflate.c' if name in SIZES_INFLATE else 'the tool'} has "
                           f"{SIZES[name]}: change SIZES of romtables.py")
            if (lo, lo + SIZES[name]) not in found.setdefault(name, []):  # a PE map can list a symbol twice
                found[name].append((lo, lo + SIZES[name]))
            if len(found[name]) > 1:
                raise Stop(f"the program has more than one symbol {name} (file offsets "
                           f"{', '.join(hex(r[0]) for r in found[name])}): the tool keeps only one")
        else:
            near.append((lo, lo + size))
    missing = [n for n in ALLOW if n not in found]
    if missing:
        raise Stop(f"the program has no symbol for {', '.join(missing)}, so the tables of the inflate are unknown "
                   "(a PE program needs the map of its own link)")
    held = [(lo, hi) for lo, hi in near if any(lo < y + PAD and hi > x - PAD for r in found.values() for x, y in r)]
    held += [r for ranges in found.values() for r in ranges]

    def free(i):
        return data[i] == 0 and (any_holder or not any(lo <= i < hi for lo, hi in held))

    out = {}
    for name, ranges in found.items():
        for lo, hi in ranges:
            a, b = lo, hi
            while a > lo - PAD and free(a - 1):
                a -= 1
            while b < hi + PAD and free(b):
                b += 1
            out.setdefault(name, []).append((a, b))
    return out


def check_piece(program, r, lo, hi, mapped):
    """Stop on a piece of a run or string [lo, hi) in region r that the tool must not change."""
    if r.prot == "x":
        raise Stop(f"a run at file offset {lo:#x} is in {r.section}, in a page that can execute")
    if r.prot == "?":
        raise Stop(f"a run at file offset {lo:#x} is in {r.section}, in a page without one protection")
    if not TAKE.fullmatch(r.section) or NOT_TAKEN.fullmatch(r.section):
        raise Stop(f"a run at file offset {lo:#x} is in {r.section}, which the tool does not change")
    if lo < mapped[1] and hi > mapped[0]:
        raise Stop("a run overlaps the map")
    for x, y, what in program.refused:
        if lo < y and hi > x:
            raise Stop(f"a run at file offset {lo:#x} overlaps {what}, which the system reads or writes before main")


def leave(scan, lo, hi, left):
    """The parts of [lo, hi) that the tool takes: the bytes that code before the loader can read stay (rule L1 of the
    reference scan, romrefs.py), and each of them goes to left as (file offset, size, why)."""
    hits = [(max(lo, s), min(hi, e), why) for s, e, why in scan.why(lo, hi)]
    merged = []
    for s, e, why in sorted(hits):
        if merged and s <= merged[-1][1]:
            merged[-1][1] = max(merged[-1][1], e)
        else:
            merged.append([s, e, why])
    left += [(s, e - s, why) for s, e, why in merged]
    return outside(lo, hi, [(s, e) for s, e, _ in merged])


def find_runs(program, data, index, sources, minimum, mapped, covered, other, scan, left):
    """The entries of each run in a data region, split at region ends and at the runs of earlier rounds. The bytes
    that code before the loader can read stay, and go to left."""
    entries = []
    for at, name, where, size in index.find(bytes(data)):
        if size < minimum:
            continue
        src = source_of(name, where)
        if src is None:
            other.add((at, size, name))
            continue
        stream, off, width = src
        rest = outside(at, at + size, covered + program.trimmed)
        loaded = [(r.lo, r.hi) for r in program.regions]
        for lo, hi in rest:
            if outside(lo, hi, loaded):
                raise Stop(f"a run at file offset {lo:#x} is outside the loaded sections")
        for r in program.regions:
            for lo, hi in rest:
                lo, hi = max(lo, r.lo), min(hi, r.hi)
                if lo >= hi:
                    continue
                check_piece(program, r, lo, hi, mapped)
                covered.append((lo, hi))  # a later hit of the same search can start inside this one
                for a, b in leave(scan, lo, hi, left):
                    if sources.run(stream, off + a - at, b - a, width) != bytes(data[a:b]):
                        raise Stop(f"the run at file offset {a:#x} does not equal its source {name}")
                    entries.append((a, b - a, r, stream, off + a - at, width))
    return entries


PRINTABLE = rb"[\x20-\x7e\t\n]"


class Texts:
    """The printable runs of STRING bytes or more of the ROM file, game_data and the code pages, for the string
    pass: [(source, stream name or None, joined runs, [(offset in joined, offset in the source)])]."""

    def __init__(self, sources):
        pattern = re.compile(PRINTABLE + rb"{%d,}" % STRING)
        self.parts = []
        names = [None, "game/rzip/data/0000.bin"] + sorted(n for n in sources.index
                                                           if re.fullmatch(r"game/rzip/code/\d{4}\.bin", n))
        for name in names:
            raw = sources.rom if name is None else sources.index[name]
            joined, places = bytearray(), []
            for m in pattern.finditer(raw):
                places.append((len(joined), m.start()))
                joined += m.group() + b"\0"
            self.parts.append((name, bytes(joined), places))

    def find(self, text):
        """(stream name or None, offset in the source) of the first copy of text, or None."""
        for name, joined, places in self.parts:
            at = joined.find(text)
            if at >= 0:
                k = bisect.bisect_right(places, (at, 1 << 62)) - 1
                return name, places[k][1] + at - places[k][0]
        return None


def find_strings(program, data, sources, mapped, covered, scan, left):
    """The string pass: the tool takes no run shorter than 31 bytes from the copy search. So it also takes each string
    of STRING or more printable bytes, with at least 4 different byte values, that ends with a zero byte in the program
    and whose text the ROM file, game_data or a code page holds (with or without a zero byte after it there). Only the
    text is set to zero: the program's own zero byte stays. A part of a string that an earlier entry holds stays out,
    and each other part of STRING bytes or more is taken. Up to STRAY printable bytes before the text can belong to
    the datum before it (the high byte of a float): the text is the longest end of the match that a source holds. If
    no such end is in a source, the same holds for each part outside the earlier entries (a run took the start of
    the string, and up to STRAY bytes after the run belong to the datum before the text). The rules of the runs
    apply."""
    pattern = re.compile(PRINTABLE + rb"{%d,}\x00" % STRING)
    texts, entries = None, []

    def lookup(a, b):
        """(start, stream name or None, source offset) of the longest end of [a, b), after at most STRAY bytes, with
        4 different byte values or more, whose text a source holds; or None."""
        for lo in range(a, min(a + STRAY + 1, b - STRING + 1)):
            found = texts.find(bytes(data[lo:b])) if len(set(data[lo:b])) >= 4 else None
            if found:
                return lo, *found
        return None
    for r in program.regions:
        if r.prot == "x" or not TAKE.fullmatch(r.section) or NOT_TAKEN.fullmatch(r.section):
            continue
        for m in pattern.finditer(bytes(data[r.lo:r.hi])):
            start, hi = r.lo + m.start(), r.lo + m.end() - 1
            if len(set(data[start:hi])) < 4 or not [p for p in outside(start, hi, covered + program.trimmed)
                                                     if p[1] - p[0] >= STRING]:
                continue
            texts = texts or Texts(sources)
            # Up to STRAY printable bytes before the text can belong to the datum before it (the high byte of a
            # float, say): the string is the longest end of the match whose text a source holds.
            whole = lookup(start, hi)
            if whole:
                lo, stream, off = whole
                places = [(a, b, stream, off + a - lo) for a, b in outside(lo, hi, covered + program.trimmed)
                          if b - a >= STRING]
            else:
                # A run can end inside the string and take its first bytes: then each part that the runs leave is
                # looked up in the same way.
                places = [(lo, b, stream, off) for a, b in outside(start, hi, covered + program.trimmed)
                          if b - a >= STRING for f in [lookup(a, b)] if f for lo, stream, off in [f]]
            for a, b, stream, off in places:
                check_piece(program, r, a, b, mapped)
                covered.append((a, b))
                for x, y in leave(scan, a, b, left):
                    if sources.run(stream, off + x - a, y - x, 1) != bytes(data[x:y]):
                        raise Stop(f"the string at file offset {x:#x} does not equal its source")
                    entries.append((x, y - x, r, stream, off + x - a, 1))
    return entries


def take(data, program, index, sources, check=False, window=WINDOW, path=None, scan=None, strings=True,
         variables=None):
    """Fills the map of data (a bytearray) and sets each run to zero (not with check). Returns (entries, streams,
    rounds, other, left, strings): entries [(file offset, size, region, stream name or None, source offset, width)];
    left [(file offset, size, why)], the bytes of runs and strings that code before the loader can read (romrefs.py);
    strings, the file offsets of the entries of the string pass. path: the program file as linked, for objdump (else
    take writes a copy of data into a temporary folder). scan: a romrefs.Scan of the program, made if None. strings:
    the string pass (off only to compare with the first form of the tool). variables: the game variables of the program
    (romvars.Variables) for the variable pass, which runs after the string pass; None: no variable pass.
    It gets the pass's rows, the file offsets of its entries and the file offsets of the entries of the rounds on the
    release image after it (runs and strings, which the strings result holds too)."""
    minimum = 2 * window - 1
    at = find_map(data)
    magic, version, capacity, count, flags, nstreams, _ = HEADER.unpack_from(data, at)
    if version != VERSION or capacity < 1:
        raise Stop(f"the map has version {version}, the tool writes version {VERSION}")
    if count or flags or nstreams:
        raise Stop("the map is not empty: the tool ran on this program already")
    mapped = (at, at + HEADER.size + STREAMS * STREAM.size + capacity * ENTRY.size)
    kept_ranges = keep_ranges(program, data)
    kept = [r for ranges in kept_ranges.values() for r in ranges]
    if scan is None:
        scan = reference_scan(program, data, path)
    # The scan must see on its own what KEEP lists by hand: the tables of the inflate, and on Windows the data stub
    # count, which host_win32.c reads before the loader.
    exact = {n: [(lo, lo + SIZES[n]) for lo, _ in rs] for n, rs in program.symbol_ranges(set(SIZES)).items()
             if n in SIZES_INFLATE or program.kind == "PE"}
    scan.check_kept(exact)
    # Each round sets the runs that it found to zero, in a copy, and searches again: a run hides the runs that overlap
    # it, and the bytes beside a zeroed run can still equal a source that holds zero bytes there.
    entries, work, rounds, other, left = [], bytearray(data), 0, set(), []
    covered = list(kept)
    while True:
        new = find_runs(program, work, index, sources, minimum, mapped, covered, other, scan, left)
        if not new:
            break
        rounds += 1
        for lo, size, *_ in new:
            if data[lo:lo + size] != work[lo:lo + size]:
                raise Stop("a run of a later round holds bytes that an earlier round set to zero")
            work[lo:lo + size] = bytes(size)
        entries += new
    found = find_strings(program, data, sources, mapped, covered, scan, left) if strings else []
    entries += found
    if variables is not None:
        entries += romvars.take_variables(program, data, sources, variables, mapped, covered, scan)
    # The release image: every entry set to zero. Its zero bytes can end a new string, and with the bytes beside them
    # they can equal a source that holds zero bytes there: a new run. So the run search and the string pass run again
    # on it, each time on the image with all entries set to zero, until neither finds an entry. The entries above
    # stay as they are.
    for lo, size, *_ in entries:
        work[lo:lo + size] = bytes(size)
    after = []

    def zero(new):
        for lo, size, *_ in new:
            if data[lo:lo + size] != work[lo:lo + size]:
                raise Stop("an entry of a later round holds bytes that an earlier entry set to zero")
            work[lo:lo + size] = bytes(size)
        return new
    while True:
        new = zero(find_runs(program, work, index, sources, minimum, mapped, covered, other, scan, left))
        more = zero(find_strings(program, work, sources, mapped, covered, scan, left) if strings else [])
        if not new and not more:
            break
        rounds += bool(new)
        after += new + more
        found += more
    entries += after
    if variables is not None:
        variables.after = {e[0] for e in after}
    entries.sort(key=lambda e: e[0])
    if len(entries) > capacity:
        raise Stop(f"{len(entries)} runs, the map has room for {capacity}")
    streams = sorted({e[3] for e in entries if e[3] is not None})
    if len(streams) > STREAMS:
        raise Stop(f"{len(streams)} streams, the map has room for {STREAMS}")
    base = at + HEADER.size
    for i, name in enumerate(streams):
        romoff, packed, raw = sources.stream(name)
        STREAM.pack_into(data, base + i * STREAM.size, romoff, packed, len(raw),
                         fnv(sources.rom[romoff:romoff + packed]))
    base += STREAMS * STREAM.size
    for i, (lo, size, r, stream, off, width) in enumerate(entries):
        if size > MAX_RUN:
            raise Stop(f"a run of {size} bytes at file offset {lo:#x} is longer than the loader's {MAX_RUN}")
        ENTRY.pack_into(data, base + i * ENTRY.size, r.address_of(lo), size, off,
                        0 if stream is None else 1 + streams.index(stream), width,
                        READONLY if r.prot == "r" else 0, 0, fnv(data[lo:lo + size]))
    if not check:
        for lo, size, *_ in entries:
            data[lo:lo + size] = bytes(size)
    home = next((r for r in program.regions if r.lo <= at < r.hi), None)
    if home is None:
        raise Stop("the map is outside the loaded sections")
    HEADER.pack_into(data, at, magic, version, capacity, len(entries), FILLED | (0 if check else ZEROED),
                     len(streams), home.address_of(at))
    return entries, streams, rounds, sorted(other), sorted(left), {e[0] for e in found}


def map_range(data):
    """(file offset, end) of the map."""
    at = find_map(data)
    capacity = HEADER.unpack_from(data, at)[2]
    return at, at + HEADER.size + STREAMS * STREAM.size + capacity * ENTRY.size


def reference_scan(program, data, path=None):
    """romrefs.Scan of the program as linked. objdump reads a file: path, or a copy of data in a temporary folder. The
    words of the map are not followed (romrefs.Scan, opaque), so a release program gives the same scan."""
    lo, hi = map_range(data)
    home = next((r for r in program.regions if r.lo <= lo < r.hi), None)
    opaque = (home.address_of(lo), home.address_of(lo) + hi - lo) if home else (0, 0)
    if path is not None:
        return romrefs.Scan(program, data, path, opaque=opaque)
    import tempfile
    with tempfile.TemporaryDirectory() as folder:
        copy = Path(folder) / "program"
        copy.write_bytes(bytes(data))
        return romrefs.Scan(program, data, copy, opaque=opaque)


def search(data, program, index, window=WINDOW):
    """(allowed runs, other runs) of 2 * window - 1 bytes or more: [(file offset, size, source name)]. A run is
    allowed only if the tables of ALLOW and the zero bytes beside them (up to PAD on each side) hold all
    of it. Here a zero byte beside a table counts also when another symbol holds it: in a PE program the
    search found a run that starts at the last byte of kBankDepth, a zero byte, which the ROM has before its copy of
    kLenBase."""
    allowed = [r for name, ranges in keep_ranges(program, data, any_holder=True).items() if name in ALLOW
               for r in ranges]
    good, bad = [], []
    for at, name, where, size in index.find(bytes(data)):
        if size >= 2 * window - 1:
            (bad if outside(at, at + size, allowed) else good).append((at, size, name))
    return good, bad


def search_strings(data, program, sources, scan):
    """The string pass of the search: (strings, left). strings [(file offset, size)]: each string that the string pass
    of take would take from the program as it is. left [(file offset, size, why)]: the parts that code before the
    loader can read (L1), which take leaves too. In a release program only left can have rows."""
    left = []
    found = find_strings(program, bytearray(data), sources, map_range(data), [], scan, left)
    return [(e[0], e[1]) for e in found], left


def restore(data, program, sources):
    """(the program as the loader makes it, [(file offset, end)] of the entries) from the map of data: each entry from
    its source. A built program (empty map) comes back as it is. Stops if an entry does not equal its hash."""
    at = find_map(data)
    _, version, capacity, count, flags, nstreams, _ = HEADER.unpack_from(data, at)
    if version != VERSION:
        raise Stop(f"the map has version {version}, the tool reads version {VERSION}")
    names = {}
    for n in sources.index:
        if re.fullmatch(r"game/rzip/(data/0000|code/\d{4})\.bin", n):
            names[sources.start(n) + 4] = n
    streams = []
    for i in range(nstreams):
        romoff = STREAM.unpack_from(data, at + HEADER.size + i * STREAM.size)[0]
        if romoff not in names:
            raise Stop(f"stream {i} of the map is at ROM {romoff:#x}, where no game stream starts")
        streams.append(names[romoff])
    out, ranges = bytearray(data), []
    base = at + HEADER.size + STREAMS * STREAM.size
    for i in range(count):
        address, size, off, source, width, _, _, h = ENTRY.unpack_from(data, base + i * ENTRY.size)
        lo = program.offset_of(address)
        if lo is None or source > len(streams):
            raise Stop(f"entry {i} of the map is outside the program or its streams")
        run = sources.run(None if source == 0 else streams[source - 1], off, size, width)
        if fnv(run) != h:
            raise Stop(f"entry {i} of the map does not equal its hash")
        out[lo:lo + size] = run
        ranges.append((lo, lo + size))
    return out, ranges


def search_variables(data, program, sources, scan, names, mapfile=None):
    """The variable pass of the search: (entries, variables). entries: what the pass would take from the program as
    the loader makes it (restore), with the entries of the map as earlier entries. In a release program that the tool
    made, entries is empty."""
    made, covered = restore(data, program, sources)
    variables = romvars.program_variables(program, made, names, mapfile)
    found = romvars.take_variables(program, made, sources, variables, map_range(data), covered, scan)
    return found, variables


def fnv(run):
    h = 2166136261
    for b in run:
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


def describe(program, lo, size):
    r = next((r for r in program.regions if r.lo <= lo < r.hi), None)
    if r is None:
        return f"file offset {lo:#x}+{size} (outside the loaded sections)"
    a = r.address_of(lo)
    return f"{a:#x}+{size} in {r.section} ({','.join(program.symbols_at(a, a + size)) or 'no symbol'})"


def main(argv=None):
    ap = argparse.ArgumentParser(usage=__doc__.split("\n\n")[1].strip())
    ap.add_argument("program", type=Path)
    ap.add_argument("--rom", type=Path, required=True)
    ap.add_argument("--extracted", type=Path, required=True)
    ap.add_argument("--out", type=Path, help="the program to write (not with --search)")
    ap.add_argument("--check", action="store_true", help="fill the map but keep the bytes (the check program)")
    ap.add_argument("--search", action="store_true", help="change nothing; list the runs outside the allow list")
    ap.add_argument("--report", type=Path, help="a TSV of the entries (addresses, sources, hashes; no bytes)")
    ap.add_argument("--map", type=Path, help="the lld link map of a PE program")
    ap.add_argument("--scan-report", type=Path, help="the reference scan: roots, closure, reviewed calls, protected "
                    "bytes and what stays (addresses and names; no bytes)")
    ap.add_argument("--game-elf", type=Path, help="the Linux conker of the same tree: which variables come from a game "
                    "object, and their sizes (the variable pass)")
    ap.add_argument("--game-map", type=Path, help="the GNU ld map of that conker (conker.map in its build folder)")
    ap.add_argument("--variables-report", type=Path, help="a TSV of the game variables of 31 bytes or more and what the "
                    "variable pass did with each (names, addresses, sources; no bytes)")
    args = ap.parse_args(argv)
    late = args.check or args.report or args.scan_report or args.variables_report
    if args.search == bool(args.out) or (args.search and late):
        ap.error("give either --out (with --check or --report if wanted) or --search")
    if not (args.game_elf and args.game_map):
        ap.error(f"{'--out' if args.out else '--search'} needs --game-elf and --game-map: the variable pass "
                 "reads the game's variables from the Linux conker and its map")
    try:
        data = bytearray(args.program.read_bytes())
        program = Program(data, args.map)
        index = romequal.game_index(args.rom, args.extracted, WINDOW, overlaps=True)
        sources = Sources(romequal.gamedatacheck.rom_bytes(args.rom), layout_base(), index)
        try:
            names = romvars.Names(args.game_elf, args.game_map)
        except (OSError, ValueError) as e:
            raise Stop(f"the variable pass cannot read the game's variables: {e}") from None
        scan = reference_scan(program, data, args.program)
        if args.search:
            good, bad = search(data, program, index)
            for at, size, name in bad:
                print(f"romtables: {describe(program, at, size)} equals {name}")
            strings, left = search_strings(data, program, sources, scan)
            for at, size in strings:
                print(f"romtables: the string at {describe(program, at, size)} equals a source")
            for at, size, why in left:
                print(f"romtables: left {describe(program, at, size)}: code before the loader can read it ({why})")
            pieces, variables = search_variables(data, program, sources, scan, names, args.map)
            for v, verdict, taken, count, place in variables.rows:
                if verdict == "taken":
                    print(f"romtables: the variable pass would take {taken} bytes of {v.name} at {v.address:#x} "
                          f"({count} entries)")
            print(f"romtables: {args.program}: {len(bad)} runs of {2 * WINDOW - 1} bytes or more outside the allow "
                  f"list, {sum(n for _, n, _ in bad)} bytes; {len(good)} runs, {sum(n for _, n, _ in good)} bytes "
                  f"in the allowed tables ({', '.join(ALLOW)}); {len(strings)} strings of the string pass, "
                  f"{sum(n for _, n in strings)} bytes; {len(pieces)} entries of the variable pass, "
                  f"{sum(e[1] for e in pieces)} bytes; {len(left)} pieces left (L1), {sum(n for _, n, _ in left)} "
                  "bytes")
            return 1 if bad or strings or pieces else 0
        original = bytes(data)
        variables = romvars.program_variables(program, data, names, args.map)
        entries, streams, rounds, other, left, strings = take(data, program, index, sources, args.check, scan=scan,
                                                              variables=variables)
    except (Stop, romequal.Stop) as e:
        print(f"romtables: {e}", file=sys.stderr)
        return 2
    tmp = args.out.with_name(args.out.name + ".tmp")
    tmp.write_bytes(bytes(data))
    tmp.chmod(args.program.stat().st_mode)
    tmp.replace(args.out)
    total = sum(e[1] for e in entries)
    print(f"romtables: {len(entries)} runs, {total} bytes ({sum(e[1] for e in entries if e[3] is None)} from the ROM "
          f"file, the rest from {len(streams)} streams: {', '.join(streams)}), "
          f"{'kept (check program)' if args.check else 'set to zero'}; {rounds} search rounds, runs of "
          f"{2 * WINDOW - 1} bytes or more")
    print(f"romtables: of these, {len(strings)} strings of the string pass, "
          f"{sum(e[1] for e in entries if e[0] in strings)} bytes")
    verdicts = {}
    for _, verdict, *_ in variables.rows:
        verdicts[verdict.split(":")[0]] = verdicts.get(verdict.split(":")[0], 0) + 1
    print(f"romtables: and {len(variables.offsets)} entries of the variable pass, "
          f"{sum(e[1] for e in entries if e[0] in variables.offsets)} bytes, from "
          f"{verdicts.get('taken', 0)} variables; game variables of {romvars.MINIMUM} bytes or more: "
          f"{', '.join(f'{n} {v}' for v, n in sorted(verdicts.items()))}; data symbols that are not game variables: "
          f"{', '.join(f'{n} {why}' for why, n in sorted(variables.dropped.items())) or 'none'}")
    late = [e for e in entries if e[0] in variables.after]
    print(f"romtables: of all these, {len(late)} entries of the rounds on the release image (after the variable pass), "
          f"{sum(e[1] for e in late)} bytes: {sum(e[0] not in strings for e in late)} runs, "
          f"{sum(e[0] in strings for e in late)} strings")
    print(f"romtables: the reference scan: {len(scan.roots)} roots, {len(scan.closure)} functions can run before the "
          f"loader returns, {len(scan.protected)} protected ranges; reviewed indirect calls: "
          f"{', '.join(f'{n} {c}' for n, c in sorted(scan.unresolved.items())) or 'none'}")
    for at, size, why in left:
        print(f"romtables: left {describe(program, at, size)}: code before the loader can read it ({why})")
    print(f"romtables: {args.out} sha256 {hashlib.sha256(bytes(data)).hexdigest()}")
    for at, size, name in other:
        print(f"romtables: left {describe(program, at, size)}: it equals the asset file {name} (a chance match)")
    if args.report:
        rows = []
        for lo, size, r, stream, off, width in entries:
            a = r.address_of(lo)
            rows.append(f"{a:#x}\t{size}\t{r.section}\t{stream or 'ROM'}\t{off:#x}\t{width}\t"
                        f"{fnv(original[lo:lo + size]):08x}\t{','.join(program.symbols_at(a, a + size))}\t"
                        f"{'string' if lo in strings else 'variable' if lo in variables.offsets else 'run'}\n")
        args.report.write_text("# address\tbytes\tsection\tsource\tsource offset\twidth\thash\tsymbols\tkind\n"
                               + "".join(rows))
    if args.scan_report:
        args.scan_report.write_text(scan.report(program, left))
    if args.variables_report:
        args.variables_report.write_text(variables.report(program))
    return 0


if __name__ == "__main__":
    sys.exit(main())
