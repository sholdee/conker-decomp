"""port/package/romtables.py on small ELF and PE files that the tests build, with a made-up ROM (no game bytes)."""
import contextlib
import io
from pathlib import Path
import random
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import zlib

PORT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(PORT / "package"), str(PORT / "tools")]
import romtables  # noqa: E402
import romequal  # noqa: E402
import romrefs  # noqa: E402
import romvars  # noqa: E402

BASE = 0x30000  # the made-up game_us_rzip_ROM_START
PAGES = {3: 0x1000, 5: 0x1000}
# Made-up printable texts for the string pass, shorter than a run (31 bytes): one in the ROM file, one in game_data.
TEXT_ROM = b"A made-up text, ROM"
TEXT_DATA = b"made-up words, 0123"
FUNCS = ("_start", "main", "port_loadRomTables", "port_romTablesMain", "port_romTablesFail", "f5", "f6", "f7", "f8",
         "f9", "f10", "f11", "f12", "f13", "f14", "filler")
SLOT = 0x40


def assemble(base, bodies):
    """Hand-made x86-64 code: each function of FUNCS in a slot of SLOT bytes from base, filled with int3. bodies:
    {name: [(op, target)]} with targets as addresses or names of FUNCS. RIP-relative operands make the same bytes at
    any base. The ops: call, jmp, lea (rax), load (8 bytes into rax), loadss (movss into xmm0), callslot (call through
    a slot), callreg (call rax), jmpreg (jmp rax: a dispatcher), imm (mov $target, eax), store (8 bytes of rax), xchg
    (xchg %ax,%ax: 2 bytes of padding), ret."""
    at = {n: base + i * SLOT for i, n in enumerate(FUNCS)}
    out = bytearray(b"\xCC" * SLOT * len(FUNCS))
    forms = {"call": b"\xE8", "jmp": b"\xE9", "lea": b"\x48\x8D\x05", "load": b"\x48\x8B\x05",
             "loadss": b"\xF3\x0F\x10\x05", "callslot": b"\xFF\x15", "store": b"\x48\x89\x05"}
    for name, ops in bodies.items():
        code = bytearray()
        for op, *arg in ops:
            pc = at[name] + len(code)
            if op in forms:
                target = at.get(arg[0], arg[0])
                code += forms[op] + struct.pack("<i", target - (pc + len(forms[op]) + 4))
            elif op == "imm":
                code += b"\xB8" + struct.pack("<I", arg[0])
            else:
                code += {"callreg": b"\xFF\xD0", "jmpreg": b"\xFF\xE0", "ret": b"\xC3", "xchg": b"\x66\x90"}[op]
        assert len(code) <= SLOT, name
        off = at[name] - base
        out[off:off + len(code)] = code
    return out, [(n, a, SLOT) for n, a in at.items()]


def standard_code(extra=None):
    """The code of a program with PORT_ROM_TABLES: _start calls main, main calls the loader and then
    port_romTablesMain, the loader names the tables of the inflate and calls its stop, and port_romTablesMain names the
    game_data run at .rodata 0x100 (after the loader). Addresses are those of the ELF fixture; the PE fixture has the
    same layout from its own base."""
    bodies = {"_start": [("call", "main"), ("ret",)],
              "main": [("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")],
              "port_loadRomTables": [("lea", a) for a in (0x402330, 0x402370, 0x402390, 0x4023D0, 0x4023F0, 0x402420)]
              + [("call", "port_romTablesFail"), ("ret",)],
              "port_romTablesMain": [("lea", 0x402100), ("ret",)],
              "port_romTablesFail": [("ret",)]}
    bodies.update(extra or {})
    return bodies


def build_index(rom, segments, assets, window):
    """The sources of romequal.game_index, with its names, from made-up bytes (game_index takes only the US ROM)."""
    index = romequal.new_index(window, overlaps=True)
    index.add("ROM", rom)
    for name, raw in segments + assets:
        index.add(name, raw)
    for name, raw in [("ROM start", rom[0x1000:0x2D4B0])] + segments:
        for width in (2, 4):
            index.add(f"{name} in {width}-byte words", romequal.swapped(raw, width))
    return index


def compressible(rng, n):
    """Random bytes of 16 values: DEFLATE packs them, so the ROM does not hold them as they are."""
    return bytes(0x80 + rng.randrange(16) for _ in range(n))


def made_up_rom(rng):
    """(rom, segments): a ROM with the layout that Sources reads, and its unpacked game segments."""
    rom = bytearray(rng.randbytes(0x40000))
    rom[0:4] = struct.pack(">I", 0x80371240)
    rom[0x2D000:0x2D100] = bytes(0x100)  # zero bytes in the ROM start, for the second search round
    data = bytearray(compressible(rng, 0x3000))
    data[0x2800:0x2800 + len(TEXT_DATA)] = TEXT_DATA
    rom[0xB000:0xB000 + len(TEXT_ROM)] = TEXT_ROM
    segments = [("game/rzip/data/0000.bin", bytes(data))]
    packed = {}
    for page in PAGES:
        segments.append((f"game/rzip/code/{page:04d}.bin", compressible(rng, PAGES[page])))
    at = 0x100  # the packed streams, after the table of words at BASE
    for name, raw in segments:
        c = zlib.compressobj(9, zlib.DEFLATED, -15)
        stream = struct.pack(">I", len(raw)) + c.compress(raw) + c.flush()
        rom[BASE + at:BASE + at + len(stream)] = stream
        packed[name] = at
        at += len(stream) + 3 & ~3
    struct.pack_into(">I", rom, BASE, packed["game/rzip/data/0000.bin"])
    for page in PAGES:
        struct.pack_into(">I", rom, BASE + 4 + 4 * page, packed[f"game/rzip/code/{page:04d}.bin"] ^ 0x8039CCCA)
    return bytes(rom), segments


def empty_map(capacity):
    return (romtables.HEADER.pack(romtables.MAGIC, romtables.VERSION, capacity, 0, 0, 0, 0)
            + bytes(romtables.STREAMS * romtables.STREAM.size + capacity * romtables.ENTRY.size))


def elf(sections, symbols, loads, relro=None, kind=2):
    """A 64-bit ELF file. sections: [(name, type, flags, address, bytes)], laid out at file offset address - 0x400000;
    symbols: [(name, address, size)], or (name, address, size, file) for a local symbol after an STT_FILE entry of
    file; loads: [(address, size, flags)] for PT_LOAD."""
    names = b"\0" + b"".join(s[0].encode() + b"\0" for s in sections) + b".symtab\0.strtab\0.shstrtab\0"
    end = max(a - 0x400000 + len(d) for _, _, _, a, d in sections)
    out = bytearray(end)
    for _, _, _, a, d in sections:
        out[a - 0x400000:a - 0x400000 + len(d)] = d
    symtab, strtab = bytes(24), b"\0"
    for n, a, size, *file in symbols:
        shndx = next(i + 1 for i, s in enumerate(sections) if s[3] <= a < s[3] + len(s[4]))
        # STT_FUNC in code (a label of size 0: STT_NOTYPE, local, as `as` makes it), else STT_OBJECT
        info = (0x12 if size else 0x00) if sections[shndx - 1][2] & 4 else 0x11
        if file:  # STT_FILE (SHN_ABS), then the symbol as a local
            symtab += struct.pack("<IBBHQQ", len(strtab), 0x04, 0, 0xFFF1, 0, 0)
            strtab += file[0].encode() + b"\0"
            info &= 0x0F
        symtab += struct.pack("<IBBHQQ", len(strtab), info, 0, shndx, a, size)
        strtab += n.encode() + b"\0"
    tables = {}
    for name, blob in ((".symtab", symtab), (".strtab", strtab), (".shstrtab", names)):
        tables[name] = len(out)
        out += blob
    phdrs = [(1, f, a - 0x400000, a, a, s, s, 0x1000) for a, s, f in loads]
    if relro:
        phdrs.append((0x6474E552, 4, relro[0] - 0x400000, relro[0], relro[0], relro[1], relro[1], 1))
    phoff = len(out)
    for p in phdrs:
        out += struct.pack("<IIQQQQQQ", *p)
    shoff = len(out)

    def name_at(n):
        return names.index(n.encode() + b"\0")

    out += bytes(64)
    for name, typ, flags, a, d in sections:
        link = next(i + 1 for i, s in enumerate(sections) if s[0] == ".dynstr") if typ == 11 else 0
        out += struct.pack("<IIQQQQIIQQ", name_at(name), typ, flags, a, a - 0x400000, len(d), link, 0, 16,
                           {11: 24, 4: 24, 9: 16}.get(typ, 0))  # objdump refuses a relocation section without it
    n = len(sections)
    out += struct.pack("<IIQQQQIIQQ", name_at(".symtab"), 2, 0, 0, tables[".symtab"], len(symtab), n + 2, 1, 8, 24)
    out += struct.pack("<IIQQQQIIQQ", name_at(".strtab"), 3, 0, 0, tables[".strtab"], len(strtab), 0, 0, 1, 0)
    out += struct.pack("<IIQQQQIIQQ", name_at(".shstrtab"), 3, 0, 0, tables[".shstrtab"], len(names), 0, 0, 1, 0)
    out[0:64] = (b"\x7fELF\x02\x01\x01" + bytes(9) + struct.pack("<HHIQQQIHHHHHH", kind, 0x3E, 1, 0x401000, phoff,
                                                                     shoff, 0, 64, 56, len(phdrs), 64, n + 4, n + 3))
    return bytearray(out)


def dynamic_symbols(symbols):
    """The sections .dynsym and .dynstr (not loaded) of [(name, address, size, STT type)]: what the program exports."""
    names, table = b"\0", bytes(24)
    for name, a, size, kind in symbols:
        table += struct.pack("<IBBHQQ", len(names), 0x10 | kind, 0, 1, a, size)
        names += name.encode() + b"\0"
    return [(".dynsym", 11, 0, 0x406800, bytearray(table)), (".dynstr", 3, 0, 0x406A00, bytearray(names))]


def pe(sections, image_base=0x80800000, dirs=None, dll=0, functions=()):
    """A 64-bit PE file. sections: [(name, rva, characteristics, bytes)], each at file offset rva - 0x800; dirs:
    {index: (rva, size)} of the data directories; dll: the DllCharacteristics; functions: [(name, rva)] for the COFF
    symbol table after the sections (type 0x20), which the reference scan needs, or [(name, rva, type)]."""
    out = bytearray(0x400)
    out[0:2] = b"MZ"
    struct.pack_into("<I", out, 0x3C, 0x40)
    out[0x40:0x44] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", out, 0x44, 0x8664, len(sections), 0, 0, 0, 240, 0x22)
    struct.pack_into("<H", out, 0x58, 0x20B)
    struct.pack_into("<QII", out, 0x58 + 24, image_base, 0x1000, 0x200)
    struct.pack_into("<I", out, 0x58 + 16, 0x1000)  # the entry point: the first function of .text
    struct.pack_into("<H", out, 0x58 + 70, dll)
    struct.pack_into("<I", out, 0x58 + 108, 16)
    for i, (rva, size) in (dirs or {}).items():
        struct.pack_into("<II", out, 0x58 + 112 + 8 * i, rva, size)
    for i, (name, rva, chars, d) in enumerate(sections):
        struct.pack_into("<8sIIIIIIHHI", out, 0x58 + 240 + 40 * i, name.encode(), len(d), rva, len(d), rva - 0x800,
                         0, 0, 0, 0, chars)
    for _, rva, _, d in sections:
        out[len(out):rva - 0x800] = bytes(rva - 0x800 - len(out))
        out[rva - 0x800:rva - 0x800 + len(d)] = d
    table, names = bytearray(), bytearray(4)
    for name, rva, *kind in functions:
        number = next(i + 1 for i, s in enumerate(sections) if s[1] <= rva < s[1] + len(s[3]))
        table += struct.pack("<IIIhHBB", 0, len(names), rva - sections[number - 1][1], number, (kind or [0x20])[0],
                             2, 0)
        names += name.encode() + b"\0"
    struct.pack_into("<I", names, 0, len(names))
    struct.pack_into("<II", out, 0x4C, len(out), len(functions))
    out += table + names
    return out


def load(data, program, rom):
    """port/src/data/romtables.c in Python: makes each run of the map from the ROM and writes it back."""
    at = romtables.find_map(data)
    _, _, capacity, count, flags, nstreams, home = romtables.HEADER.unpack_from(data, at)
    # the loader stops before it writes anything if the map is not at its link address
    assert next(r for r in program.regions if r.lo <= at < r.hi).address_of(at) == home
    streams = []
    for i in range(nstreams):
        off, packed, size, h = romtables.STREAM.unpack_from(data, at + romtables.HEADER.size + i * 16)
        assert romtables.fnv(rom[off:off + packed]) == h
        raw = zlib.decompress(rom[off:off + packed], -15)
        assert len(raw) == size
        streams.append(raw)
    base = at + romtables.HEADER.size + romtables.STREAMS * romtables.STREAM.size
    for i in range(count):
        addr, size, off, source, width, _, _, h = romtables.ENTRY.unpack_from(data, base + i * 24)
        raw = rom if source == 0 else streams[source - 1]
        run = bytes(raw[o - o % width + (width - 1 - o % width)] for o in range(off, off + size))
        assert romtables.fnv(run) == h
        lo = program.offset_of(addr)
        if flags & romtables.ZEROED:
            assert data[lo:lo + size] == bytes(size)
        data[lo:lo + size] = run
    return count


class Fixture(unittest.TestCase):
    def setUp(self):
        rng = random.Random(86)
        self.rom, self.segments = made_up_rom(rng)
        self.game_data = self.segments[0][1]
        self.page5 = self.segments[2][1]
        self.asset = rng.randbytes(0x800)
        self.index = build_index(self.rom, self.segments, [("rzip/0001/0000.bin", self.asset)], 16)
        self.sources = romtables.Sources(self.rom, BASE, self.index)
        self.filler = random.Random(7)

    def noise(self, n):
        return self.filler.randbytes(n)

    def rodata(self):
        """.rodata: a raw run from game_data, a run of the ROM start in 2-byte words, a run that goes on into .data,
        and the tables of the inflate at their sizes. kLenBase equals the ROM, and its 2 bytes of padding equal the
        zero bytes after it in the ROM."""
        d = bytearray(self.noise(0x1000))
        d[0x100:0x150] = self.game_data[0x200:0x250]
        d[0x200:0x240] = romequal.swapped(self.rom[0x1000:0x2D4B0], 2)[0x400:0x440]
        d[0x300:0x328] = self.rom[0x5000:0x5028]
        d[0x328:0x440] = bytes(0x118)
        tables = [("kLenBase", 0x330), ("kLenExtra", 0x370), ("kDistBase", 0x390), ("kDistExtra", 0x3D0),
                  ("kMask", 0x3F0), ("kOrder", 0x420)]
        rom = bytearray(self.rom)
        rom[0x6000 + 62:0x6000 + 66] = bytes(4)
        self.rom = bytes(rom)
        self.index = build_index(self.rom, self.segments, [("rzip/0001/0000.bin", self.asset)], 16)
        self.sources = romtables.Sources(self.rom, BASE, self.index)
        d[0x330:0x36E] = self.rom[0x6000:0x603E]
        for name, off in tables[1:]:
            d[off:off + romtables.SIZES[name]] = self.noise(romtables.SIZES[name])
        d[0xFD8:0x1000] = self.rom[0x7000:0x7028]
        return d, [(n, 0x402000 + o, romtables.SIZES[n]) for n, o in tables]

    def data(self, capacity=64):
        """.data: the map, a run of code page 5 in 4-byte words, the second part of the run from .rodata, and a short
        run of the ROM start after a run of game_data (the second search round)."""
        d = bytearray(self.noise(0x1000))
        d[0:0x28] = self.rom[0x7028:0x7050]
        m = empty_map(capacity)
        d[0x40:0x40 + len(m)] = m
        at = 0x40 + len(m) + 0x40 & ~0xF
        d[at:at + 0x60] = romequal.swapped(self.page5, 4)[0x100:0x160]
        self.second = at + 0x100
        # 48 bytes of game_data, then 25 bytes of the ROM start whose 256 bytes before are zero in the ROM: only 25
        # bytes in the first round, more after the first round has set the game_data run to zero
        d[self.second:self.second + 48] = self.game_data[0x900:0x930]
        d[self.second + 48:self.second + 73] = self.rom[0x2D100:0x2D119]
        return d

    def program(self, extra=(), capacity=64, relro_run=False, text_run=False, kind=2, code=None, symbols=(),
                patch=None):
        """The ELF fixture. code: more function bodies (assemble); symbols: more (name, address, size); patch:
        {address: bytes} written over the loaded sections."""
        rodata, tables = self.rodata()
        text, funcs = assemble(0x401000, standard_code(code))
        symbols = tables + funcs + list(symbols)
        if text_run:
            at = FUNCS.index("filler") * SLOT
            text[at:at + 0x40] = self.game_data[0x1000:0x1040]
        relro = bytearray(self.noise(0x1000))
        if relro_run:
            relro[0x20:0x60] = self.game_data[0x1100:0x1140]
        comment = bytearray(self.noise(0x100))
        sections = [(".text", 1, 6, 0x401000, text), (".rodata", 1, 2, 0x402000, rodata),
                    (".data", 1, 3, 0x403000, self.data(capacity)), (".data.rel.ro", 1, 3, 0x404000, relro),
                    (".comment", 1, 0, 0x405000, comment)] + list(extra)
        out = elf(sections, symbols, [(0x401000, len(text), 5), (0x402000, 0x1000, 4), (0x403000, 0x2000, 6)],
                  relro=(0x404000, 0x1000), kind=kind)
        for a, b in (patch or {}).items():
            out[a - 0x400000:a - 0x400000 + len(b)] = b
        return out

    def take(self, data, check=False):
        program = romtables.Program(data)
        return program, romtables.take(data, program, self.index, self.sources, check)


class TakeElf(Fixture):
    def test_release_program_loads_back_to_the_built_one(self):
        built = self.program()
        data = bytearray(built)
        program, (entries, streams, rounds, other, left, strings) = self.take(data)
        self.assertEqual(streams, ["game/rzip/code/0005.bin", "game/rzip/data/0000.bin"])
        self.assertEqual(other, [])
        self.assertEqual(rounds, 2)
        self.assertNotEqual(data, built)
        self.assertEqual(load(data, program, self.rom), len(entries))
        at = romtables.find_map(data)
        size = romtables.HEADER.size + romtables.STREAMS * romtables.STREAM.size + 64 * romtables.ENTRY.size
        self.assertEqual(data[:at] + data[at + size:], built[:at] + built[at + size:])

    def test_widths_sources_and_flags(self):
        data = self.program()
        program, (entries, *_) = self.take(data)
        rows = {(r.address_of(lo), size): (r.section, stream, width, r.prot)
                for lo, size, r, stream, off, width in entries}
        self.assertEqual(rows[(0x402100, 0x50)], (".rodata", "game/rzip/data/0000.bin", 1, "r"))
        self.assertEqual(rows[(0x402200, 0x40)], (".rodata", None, 2, "r"))
        self.assertEqual(rows[(0x403000 + 0x40 + len(empty_map(64)) + 0x40 & ~0xF, 0x60)][1:],
                         ("game/rzip/code/0005.bin", 4, "rw"))

    def test_a_run_is_split_at_the_section_end(self):
        data = self.program()
        program, (entries, *_) = self.take(data)
        rows = {r.address_of(lo): (size, r.section, r.prot) for lo, size, r, *_ in entries}
        self.assertEqual(rows[0x402FD8], (0x28, ".rodata", "r"))
        self.assertEqual(rows[0x403000], (0x28, ".data", "rw"))
        e = romtables.ENTRY.unpack_from
        at = romtables.find_map(data) + romtables.HEADER.size + romtables.STREAMS * romtables.STREAM.size
        flags = {e(data, at + 24 * i)[0]: e(data, at + 24 * i)[5] for i in range(len(entries))}
        self.assertEqual((flags[0x402FD8], flags[0x403000]), (romtables.READONLY, 0))

    def test_the_second_round_takes_the_short_run(self):
        data = self.program()
        program, (entries, _, rounds, *_) = self.take(data)
        rows = {r.address_of(lo): (size, stream) for lo, size, r, stream, *_ in entries}
        self.assertEqual(rows[0x403000 + self.second], (48, "game/rzip/data/0000.bin"))
        self.assertEqual(rows[0x403000 + self.second + 48], (25, None))
        self.assertEqual(rounds, 2)

    def test_the_inflate_tables_and_their_padding_stay(self):
        data = self.program()
        program, (entries, *_) = self.take(data)
        self.assertFalse([e for e in entries if 0x402330 <= e[2].address_of(e[0]) < 0x402440])
        self.assertEqual(data[0x2330:0x236E], self.rom[0x6000:0x603E])

    def test_check_keeps_the_bytes(self):
        built = self.program()
        data = bytearray(built)
        program, (entries, *_) = self.take(data, check=True)
        at = romtables.find_map(data)
        _, _, _, count, flags, _, _ = romtables.HEADER.unpack_from(data, at)
        self.assertEqual((count, flags), (len(entries), romtables.FILLED))
        size = romtables.HEADER.size + romtables.STREAMS * romtables.STREAM.size + 64 * romtables.ENTRY.size
        self.assertEqual(data[:at] + data[at + size:], built[:at] + built[at + size:])
        self.assertEqual(load(bytearray(data), program, self.rom), count)

    def test_an_asset_match_is_left_and_listed(self):
        data = self.program()
        data[0x3F00:0x3F40] = self.asset[0x100:0x140]
        program, (entries, _, _, other, *_) = self.take(data)
        self.assertEqual([(at, size) for at, size, _ in other], [(0x3F00, 0x40)])
        self.assertEqual(data[0x3F00:0x3F40], self.asset[0x100:0x140])

    def test_the_map_holds_its_link_address(self):
        data = self.program()
        self.take(data)
        self.assertEqual(romtables.HEADER.unpack_from(data, romtables.find_map(data))[6], 0x403040)

    def test_overlapping_runs_are_both_taken(self):
        """Two runs of the ROM that overlap: the search goes on after the first one ends, so the second one stays
        hidden unless the search looks for runs that overlap (sPowersOfTen at 0x251B71)."""
        rom = bytearray(self.rom)
        x = self.noise(60)
        rom[0x8000:0x8028], rom[0x9000:0x9028] = x[0:40], x[20:60]
        self.rom = bytes(rom)
        built = self.program()
        built[0x2500:0x253C] = x
        data = bytearray(built)
        program, (entries, *_) = self.take(data)
        rows = {r.address_of(lo): (size, stream, off) for lo, size, r, stream, off, width in entries}
        self.assertEqual(rows[0x402500], (40, None, 0x8000))
        self.assertEqual(rows[0x402528], (20, None, 0x9014))
        self.assertEqual(data[0x2500:0x253C], bytes(60))
        self.assertEqual(romtables.search(data, program, self.index)[1], [])
        self.assertEqual(load(data, program, self.rom), len(entries))
        self.assertEqual(data[0x2500:0x253C], x)

    def test_a_wrong_rom_fails_the_hash(self):
        data = self.program()
        program, _ = self.take(data)
        rom = bytearray(self.rom)
        rom[0x1000 + 0x401] ^= 1
        with self.assertRaises(AssertionError):
            load(data, program, bytes(rom))


class Refusals(Fixture):
    def refused(self, data, pattern):
        with self.assertRaisesRegex(romtables.Stop, pattern):
            self.take(data)

    def test_a_run_in_code(self):
        self.refused(self.program(text_run=True), r"\.text, in a page that can execute")

    def test_a_run_in_relro(self):
        self.refused(self.program(relro_run=True), r"\.data\.rel\.ro, which the tool does not change")

    def test_a_run_outside_the_loaded_sections(self):
        data = self.program()
        data[0x5010:0x5050] = self.game_data[0x1200:0x1240]
        self.refused(data, "outside the loaded sections")

    def test_a_run_over_the_map(self):
        data = self.program()
        at = romtables.find_map(data)
        data[at + 0x100:at + 0x140] = self.game_data[0x1300:0x1340]
        self.refused(data, "overlaps the map")

    def test_a_filled_map(self):
        data = self.program()
        self.take(data)
        self.refused(data, "not empty")

    def test_a_full_map(self):
        self.refused(self.program(capacity=4), "room for 4")

    def test_no_map_or_two(self):
        data = self.program()
        data[romtables.find_map(data)] ^= 1
        self.refused(data, "no map")
        data = self.program()
        data[0x3E00:0x3E10] = romtables.MAGIC
        self.refused(data, "more than one")

    def test_no_inflate_tables(self):
        data = self.program()
        program = romtables.Program(data)
        program.symbols = [s for s in program.symbols if s[2] != "kDistBase"]
        with self.assertRaisesRegex(romtables.Stop, "no symbol for kDistBase"):
            romtables.take(data, program, self.index, self.sources)

    def test_an_inflate_table_of_another_size(self):
        data = self.program()
        program = romtables.Program(data)
        program.symbols = [(a, 64 if n == "kLenBase" else s, n) for a, s, n in program.symbols]
        with self.assertRaisesRegex(romtables.Stop, "kLenBase has 64 bytes, src/data/inflate.c has 62"):
            romtables.take(data, program, self.index, self.sources)

    def test_a_dynamic_relocation_in_a_run(self):
        rela = struct.pack("<QQq", 0x402110, 8, 0)  # R_X86_64_RELATIVE into the game_data run at 0x402100
        self.refused(self.program(extra=[(".rela.dyn", 4, 2, 0x406000, rela)]), "overlaps a dynamic relocation")

    def test_a_program_that_moves(self):
        self.refused(self.program(kind=3), "not ET_EXEC")

    def test_a_second_symbol_of_a_kept_name(self):
        """A second kMask or kLenBase in another object must not become a kept or allowed table."""
        for name in "kMask", "kLenBase":
            with self.subTest(name):
                data = self.program()
                program = romtables.Program(data)
                program.symbols = sorted(program.symbols + [(0x402800, romtables.SIZES[name], name)])
                with self.assertRaisesRegex(romtables.Stop, f"more than one symbol {name} "):
                    romtables.take(data, program, self.index, self.sources)
                with self.assertRaisesRegex(romtables.Stop, f"more than one symbol {name} "):
                    romtables.search(data, program, self.index)

    def test_the_data_stub_count_stays(self):
        """host_win32.c reads port_dataStubCount before the loader (the trap range): a run over it leaves it."""
        data = self.program()
        built = bytes(data)
        program = romtables.Program(data)
        program.symbols = sorted(program.symbols + [(0x402110, 4, "port_dataStubCount")])
        entries, *_ = romtables.take(data, program, self.index, self.sources)
        self.assertFalse([e for e in entries if e[0] < 0x2114 and e[0] + e[1] > 0x2110])
        self.assertEqual(data[0x2110:0x2114], built[0x2110:0x2114])
        self.assertEqual(data[0x2100:0x2110], bytes(16))

    def test_an_extract_that_is_not_the_rom(self):
        data = self.program()
        segments = [(n, d if "0005" not in n else bytes(len(d))) for n, d in self.segments]
        self.sources = romtables.Sources(self.rom, BASE, build_index(self.rom, segments, [], 16))
        self.refused(data, "does not unpack to the extracted game/rzip/code/0005.bin")


class Search(Fixture):
    def test_the_release_program_has_only_the_allowed_tables(self):
        data = self.program()
        built = bytes(data)
        program, _ = self.take(data)
        good, bad = romtables.search(data, program, self.index)
        self.assertEqual(bad, [])
        self.assertEqual([(at, size) for at, size, _ in good], [(0x2330, 64)])
        good, bad = romtables.search(bytearray(built), romtables.Program(bytearray(built)), self.index)
        self.assertGreater(len(bad), 5)

    def test_a_zero_byte_of_another_symbol_beside_a_table_is_allowed(self):
        """The ROM has a zero byte before its copy of kLenBase, and the program has the last byte of another table
        there, a zero byte (kBankDepth in the Windows program)."""
        rom = bytearray(self.rom)
        rom[0x5FFF] = 0
        self.rom = bytes(rom)
        data = self.program()
        program = romtables.Program(data)
        program.symbols = sorted(program.symbols + [(0x402320, 0x10, "kBankDepth")])
        romtables.take(data, program, self.index, self.sources)
        self.assertEqual(romtables.keep_ranges(program, data)["kLenBase"], [(0x2330, 0x2370)])
        good, bad = romtables.search(data, program, self.index)
        self.assertEqual(bad, [])
        self.assertIn(0x232F, [at for at, _, _ in good])

    def test_a_run_beside_an_allowed_table_is_not_allowed(self):
        data = self.program()
        program, _ = self.take(data)
        data[0x236E:0x2370] = b"\1\2"  # the padding after kLenBase is no longer zero
        rom = bytearray(self.rom)
        rom[0x6000 + 62:0x6000 + 64] = b"\1\2"
        index = build_index(bytes(rom), self.segments, [], 16)
        good, bad = romtables.search(data, program, index)
        self.assertEqual([(at, size) for at, size, _ in bad], [(0x2330, 64)])


class TakePe(Fixture):
    # The ends of the list of mingw pseudo-relocations, through their .refptr slots at .rdata 0x900 and 0x908, as lld
    # names them in a map. Both slots hold the same address: the list is empty.
    PSEUDO_ROWS = ("00002900 00000000     0                 .refptr.__RUNTIME_PSEUDO_RELOC_LIST_END__\n"
                   "00002908 00000000     0                 .refptr.__RUNTIME_PSEUDO_RELOC_LIST__\n")

    def pseudo(self, rodata, start=0x80809000, end=0x80809000):
        rodata[0x900:0x910] = struct.pack("<QQ", end, start)
        return self.PSEUDO_ROWS

    def pe_program(self, chars_rdata=0x40000040, code=None):
        rodata, tables = self.rodata()
        text, funcs = assemble(0x401000, standard_code(code))
        symbols = tables + funcs
        pseudo = self.pseudo(rodata)
        sections = [(".text", 0x1000, 0x60000020, text),
                    (".rdata", 0x2000, chars_rdata, rodata),
                    (".data", 0x3000, 0xC0000040, self.data()),
                    (".debug_x", 0x4000, 0x42000040, bytearray(self.noise(0x200)))]
        data = pe(sections, functions=[(n, a - 0x400000) for n, a, _ in funcs])
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        mapfile = Path(folder.name) / "conker.map"
        rows = [f"{a - 0x400000 + 0x0:08x} 00000000     0                 {n}\n" for n, a, _ in symbols]
        mapfile.write_text("Address  Size     Align Out     In      Symbol\n" + "".join(rows)
                           + "00002440 00000000     0                 after\n" + pseudo)
        return data, mapfile

    def test_a_pe_program(self):
        data, mapfile = self.pe_program()
        built = bytes(data)
        program = romtables.Program(data, mapfile)
        self.assertEqual(program.offset_of(0x80802100), 0x1900)
        entries, streams, rounds, *_ = romtables.take(data, program, self.index, self.sources)
        rows = {r.address_of(lo): (size, r.section, r.prot) for lo, size, r, *_ in entries}
        self.assertEqual(rows[0x80802100], (0x50, ".rdata", "r"))
        self.assertEqual(rows[0x80803000], (0x28, ".data", "rw"))
        self.assertEqual(romtables.search(data, program, self.index)[1], [])
        self.assertEqual(load(data, program, self.rom), len(entries))
        at = romtables.find_map(data)
        size = romtables.HEADER.size + romtables.STREAMS * romtables.STREAM.size + 64 * romtables.ENTRY.size
        self.assertEqual(data[:at] + data[at + size:], built[:at] + built[at + size:])

    def test_the_map_must_be_relative_to_the_image_base(self):
        data, mapfile = self.pe_program()
        rows = re.sub(r"^0000(?!.*PSEUDO)", "8080", mapfile.read_text(), flags=re.M)
        mapfile.write_text(rows)
        with self.assertRaisesRegex(romtables.Stop, "no symbol for kMask, kLenBase, kLenExtra, kDistBase, kDistExtra,"):
            romtables.take(data, romtables.Program(data, mapfile), self.index, self.sources)

    def test_a_pe_table_is_cut_to_its_size(self):
        data, mapfile = self.pe_program()
        program = romtables.Program(data, mapfile)
        self.assertEqual([s for a, s, n in program.symbols if n == "kOrder"], [0x20])
        kept = romtables.keep_ranges(program, data)
        self.assertEqual(kept["kOrder"], [(0x1C12, 0x1C40)])  # 19 bytes, not 32, and the zero bytes beside them
        self.assertEqual(kept["kLenBase"], [(0x1B28, 0x1B70)])  # 62 bytes and the zero bytes beside them

    def test_a_pe_map_smaller_than_a_table(self):
        data, mapfile = self.pe_program()
        mapfile.write_text(mapfile.read_text().replace("00002390 00000000     0                 kDistBase\n",
                                                       "00002380 00000000     0                 kDistBase\n"))
        with self.assertRaisesRegex(romtables.Stop, "kLenExtra has 16 bytes, src/data/inflate.c has 31"):
            romtables.take(data, romtables.Program(data, mapfile), self.index, self.sources)

    def test_a_pe_program_needs_its_map(self):
        data, _ = self.pe_program()
        with self.assertRaisesRegex(romtables.Stop, "needs its link map"):
            romtables.Program(data)

    def pe_with(self, dirs=None, dll=0, reloc=b"", rdata_at=None, pseudo=(0x80809000, 0x80809000), code=None,
                symbols=(), coff=()):
        """A PE program with data directories; rdata_at: {offset in .rdata: bytes} written first; pseudo: the start and
        the end of the list of pseudo-relocations (None: the map does not name them); code: more function bodies
        (assemble, ELF fixture addresses); symbols: more (name, ELF fixture address, size) for the map; coff: more
        (name, rva, type) for the COFF symbol table only."""
        rodata, tables = self.rodata()
        text, funcs = assemble(0x401000, standard_code(code))
        symbols = tables + funcs + list(symbols)
        rows = self.pseudo(rodata, *pseudo) if pseudo else ""
        for off, raw in (rdata_at or {}).items():
            rodata[off:off + len(raw)] = raw
        sections = [(".text", 0x1000, 0x60000020, text),
                    (".rdata", 0x2000, 0x40000040, rodata),
                    (".data", 0x3000, 0xC0000040, self.data())]
        if reloc:
            sections.append((".reloc", 0x5000, 0x42000040, bytearray(reloc)))
        data = pe(sections, dirs=dirs, dll=dll, functions=[(n, a - 0x400000) for n, a, size in symbols
                                                           if size and 0x401000 <= a < 0x401000 + len(text)]
                  + list(coff))
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        mapfile = Path(folder.name) / "conker.map"
        mapfile.write_text("Address  Size     Align Out     In      Symbol\n" + "".join(
            f"{a - 0x400000:08x} 00000000     0                 {n}\n" for n, a, _ in symbols)
            + "00002440 00000000     0                 after\n" + rows)
        return data, mapfile

    def pe_take(self, data, mapfile, scan=None):
        program = romtables.Program(data, mapfile)
        return program, romtables.take(data, program, self.index, self.sources, scan=scan)

    def plain_scan(self):
        """The reference scan of the plain PE program: for a program whose bytes the scan cannot read (an export
        directory over game data), so that the tool reaches the stop that the test is for. The file offsets are the
        same."""
        data, mapfile = self.pe_program()
        return romtables.reference_scan(romtables.Program(data, mapfile), data)

    def test_a_run_over_the_iat_in_rdata(self):
        data, mapfile = self.pe_with(dirs={12: (0x2120, 0x10)})  # inside the game_data run at .rdata 0x100
        with self.assertRaisesRegex(romtables.Stop, "overlaps the PE IAT directory"):
            self.pe_take(data, mapfile)

    def test_a_run_over_a_name_that_the_imports_point_to(self):
        # an import descriptor at .rdata 0x600, its lookup table at 0x700, its DLL name at 0x780; the entry names the
        # hint and name at 0x2226, in the run of the ROM start at .rdata 0x200
        table = struct.pack("<IIIII", 0x2700, 0, 0, 0x2780, 0x2700) + bytes(20)
        data, mapfile = self.pe_with(dirs={1: (0x2600, 40)},
                                     rdata_at={0x600: table, 0x700: struct.pack("<QQ", 0x2226, 0), 0x780: b"a.dll\0"})
        with self.assertRaisesRegex(romtables.Stop, "overlaps the imports"):
            self.pe_take(data, mapfile)

    def test_a_run_over_a_delay_import(self):
        # a delay import descriptor at .rdata 0x600: its DLL name at 0x680, its module handle at 0x690, its IAT at
        # 0x6A0 (addresses, here a made-up one that names nothing) and its name array at 0x6C0, whose entry names the
        # hint and name at 0x2226, in the run of the ROM start at .rdata 0x200
        table = struct.pack("<8I", 1, 0x2680, 0x2690, 0x26A0, 0x26C0, 0, 0, 0) + bytes(32)
        data, mapfile = self.pe_with(dirs={13: (0x2600, 64)}, rdata_at={
            0x600: table, 0x680: b"b.dll\0", 0x690: bytes(8), 0x6A0: struct.pack("<QQ", 0x80801234, 0),
            0x6C0: struct.pack("<QQ", 0x2226, 0)})
        with self.assertRaisesRegex(romtables.Stop, "overlaps the delay imports"):
            self.pe_take(data, mapfile)
        program = romtables.Program(data, mapfile)
        places = {(lo, hi) for lo, hi, what in program.refused if what == "the delay imports"}
        self.assertLessEqual({(0x1E90, 0x1E98), (0x1EA0, 0x1EB0), (0x1EC0, 0x1ED0), (0x1A26, 0x1A28)}, places)
        self.assertFalse([p for p in places if p[0] in (0xA34, 0xA36)])  # the IAT entry names nothing

    def test_a_delay_import_descriptor_of_the_old_form(self):
        """Attributes 1 (dlattrRva) says that the fields are RVAs. The old form (0) holds addresses, which the tool
        would read as RVAs."""
        table = struct.pack("<8I", 0, 0x2680, 0x2690, 0x26A0, 0x26C0, 0, 0, 0) + bytes(32)
        data, mapfile = self.pe_with(dirs={13: (0x2600, 64)}, rdata_at={
            0x600: table, 0x680: b"b.dll\0", 0x690: bytes(8), 0x6A0: struct.pack("<QQ", 0x80801234, 0),
            0x6C0: struct.pack("<QQ", 0x2A00, 0)})
        with self.assertRaisesRegex(romtables.Stop, "delay import descriptor has Attributes 0x0, not 1"):
            romtables.Program(data, mapfile)
        data[0x1E00] = 1  # the same descriptor with the RVA form
        romtables.Program(data, mapfile)

    def test_pseudo_relocations_stop(self):
        """The C runtime writes the targets of mingw pseudo-relocations before main: a list that is not empty stops
        the tool, and so does a map that does not name the list."""
        data, mapfile = self.pe_with()
        self.pe_take(data, mapfile)
        data, mapfile = self.pe_with(pseudo=(0x80809000, 0x8080900C))
        with self.assertRaisesRegex(romtables.Stop, "pseudo-relocations is not empty \\(0x80809000 to 0x8080900c\\)"):
            romtables.Program(data, mapfile)
        data, mapfile = self.pe_with(pseudo=None)
        with self.assertRaisesRegex(romtables.Stop, "names neither __RUNTIME_PSEUDO_RELOC_LIST__ nor"):
            romtables.Program(data, mapfile)
        # A map that names the two ends themselves.
        mapfile.write_text(mapfile.read_text()
                           + "00009000 00000000     0                 __RUNTIME_PSEUDO_RELOC_LIST__\n"
                           + "0000900c 00000000     0                 __RUNTIME_PSEUDO_RELOC_LIST_END__\n")
        with self.assertRaisesRegex(romtables.Stop, "is not empty"):
            romtables.Program(data, mapfile)

    def test_a_run_over_a_slot_of_the_pseudo_relocation_list(self):
        """The C runtime reads the two .refptr slots before main. In a program without base relocations no other
        refusal covers them, so a run over a slot stops the tool: zeroed, the list would not be empty."""
        data, mapfile = self.pe_with()
        rom = bytearray(self.rom)
        rom[0x8000:0x8028] = data[0x2108:0x2130]  # the slot of __RUNTIME_PSEUDO_RELOC_LIST__ and the bytes after it
        self.rom = bytes(rom)
        self.index = build_index(self.rom, self.segments, [("rzip/0001/0000.bin", self.asset)], 16)
        self.sources = romtables.Sources(self.rom, BASE, self.index)
        with self.assertRaisesRegex(romtables.Stop, r"overlaps the slot \.refptr\.__RUNTIME_PSEUDO_RELOC_LIST__,"):
            self.pe_take(data, mapfile)

    def test_a_slot_of_the_list_when_the_map_also_names_its_end(self):
        """The map names __RUNTIME_PSEUDO_RELOC_LIST__ itself and its .refptr slot: a run over the slot still stops
        the tool."""
        data, mapfile = self.pe_with()
        mapfile.write_text(mapfile.read_text() + "00009000 00000000     0                 __RUNTIME_PSEUDO_RELOC_LIST__\n")
        rom = bytearray(self.rom)
        rom[0x8000:0x8028] = data[0x2108:0x2130]
        self.rom = bytes(rom)
        self.index = build_index(self.rom, self.segments, [("rzip/0001/0000.bin", self.asset)], 16)
        self.sources = romtables.Sources(self.rom, BASE, self.index)
        with self.assertRaisesRegex(romtables.Stop, r"overlaps the slot \.refptr\.__RUNTIME_PSEUDO_RELOC_LIST__,"):
            self.pe_take(data, mapfile)

    def test_a_run_over_other_directories(self):
        for index, name in (3, "exception"), (2, "resource"), (6, "debug"), (0, "export"):
            with self.subTest(name):
                data, mapfile = self.pe_with(dirs={index: (0x2108, 0x10)})  # in the game_data run at .rdata 0x100
                with self.assertRaisesRegex(romtables.Stop, f"overlaps the PE {name} directory"):
                    self.pe_take(data, mapfile, self.plain_scan() if name == "export" else None)
        with self.assertRaisesRegex(romtables.Stop, "the export directory of the PE program is not valid"):
            self.pe_take(*self.pe_with(dirs={0: (0x2108, 0x10)}))

    def test_a_run_over_the_tls_template(self):
        tls = struct.pack("<QQQQII", 0x80803010, 0x80803020, 0x80802800, 0, 0, 0)
        data, mapfile = self.pe_with(dirs={9: (0x2600, 40)}, rdata_at={0x600: tls})
        with self.assertRaisesRegex(romtables.Stop, "overlaps the TLS template"):
            self.pe_take(data, mapfile)

    def test_a_run_over_the_security_cookie(self):
        config = struct.pack("<I", 0x94) + bytes(0x54) + struct.pack("<Q", 0x80802110) + bytes(0x34)
        data, mapfile = self.pe_with(dirs={10: (0x2600, 0x94)}, rdata_at={0x600: config})
        with self.assertRaisesRegex(romtables.Stop, "overlaps the security cookie"):
            self.pe_take(data, mapfile)

    def test_dynamic_base(self):
        data, mapfile = self.pe_with(dll=0x40)
        with self.assertRaisesRegex(romtables.Stop, "DYNAMIC_BASE"):
            romtables.Program(data, mapfile)

    def relocated(self, slot):
        """A program with a run of the ROM at .rdata 0x504, after 4 zero bytes that equal the ROM too, and a DIR64
        base relocation at .rdata `slot`."""
        rom = bytearray(self.rom)
        rom[0xA000:0xA004] = bytes(4)
        self.rom = bytes(rom)
        block = struct.pack("<IIHH", 0x2000, 12, 0xA000 | slot, 0)
        data, mapfile = self.pe_with(dirs={5: (0x5000, 12)}, reloc=block,
                                     rdata_at={0x4FC: b"\x11\x22\x33\x44", 0x500: self.rom[0xA000:0xA040]})
        return data, mapfile

    def test_a_run_over_the_high_half_of_a_relocated_pointer_is_trimmed(self):
        data, mapfile = self.relocated(0x4FC)
        built = bytes(data)
        program, (entries, *_) = self.pe_take(data, mapfile)
        rows = {r.address_of(lo): (size, off) for lo, size, r, stream, off, width in entries}
        self.assertNotIn(0x80802500, rows)
        self.assertEqual(rows[0x80802504], (0x3C, 0xA004))
        self.assertEqual(data[0x1CFC:0x1D04], built[0x1CFC:0x1D04])
        self.assertEqual(load(data, program, self.rom), len(entries))

    def test_a_run_over_the_low_half_of_a_relocated_pointer(self):
        data, mapfile = self.relocated(0x508)
        with self.assertRaisesRegex(romtables.Stop, "overlaps the low half of a relocated pointer"):
            self.pe_take(data, mapfile)

    def test_a_cpp_constructor(self):
        """Case 8 on PE: __main runs the constructors of __CTOR_LIST__, which lld's map does not name: its .refptr slot
        points to it. A constructor reads the game_data run at .rdata 0x100: the run stays."""
        f5 = 0x80801000 + FUNCS.index("f5") * SLOT
        ctors = {0x700: struct.pack("<qQq", -1, f5, 0), 0x720: struct.pack("<Q", 0x80802700)}
        code = {"f5": [("lea", 0x402100), ("ret",)]}
        data, mapfile = self.pe_with(rdata_at=ctors, code=code, symbols=[(".refptr.__CTOR_LIST__", 0x402720, 8)])
        program, (entries, _, _, _, left, _) = self.pe_take(data, mapfile)
        self.assertFalse([e for e in entries if e[0] < 0x1950 and e[0] + e[1] > 0x1900])
        self.assertTrue([w for a, n, w in left if a == 0x1900 and n == 0x50 and "named by f5" in w])
        self.assertEqual(romtables.reference_scan(program, data).closure[f5], "a C++ constructor (__CTOR_LIST__)")
        data, mapfile = self.pe_with(rdata_at={0x700: struct.pack("<qq", -1, 0), 0x720: ctors[0x720]}, code=code,
                                     symbols=[(".refptr.__CTOR_LIST__", 0x402720, 8)])
        program, (entries, *_) = self.pe_take(data, mapfile)  # without the constructor, the run is taken
        self.assertIn((0x1900, 0x50), [(e[0], e[1]) for e in entries])
        data, mapfile = self.pe_with(symbols=[("__main", 0x401000 + FUNCS.index("f7") * SLOT, SLOT)])
        with self.assertRaisesRegex(romtables.Stop, "no .refptr.__CTOR_LIST__"):
            self.pe_take(data, mapfile)

    def test_the_initializer_tables_through_their_slots(self):
        """_initterm runs __xi_a to __xi_z, and crtexe.c reads the two ends through .refptr slots. The scan reads the
        table from the slots, also when the map does not name its ends. One end alone stops the tool."""
        f5 = 0x80801000 + FUNCS.index("f5") * SLOT
        code = {"f5": [("lea", 0x402100), ("ret",)]}
        table = {0x700: struct.pack("<QQ", f5, 0), 0x720: struct.pack("<QQ", 0x80802700, 0x80802710)}
        slots = [(".refptr.__xi_a", 0x402720, 8), (".refptr.__xi_z", 0x402728, 8)]
        data, mapfile = self.pe_with(rdata_at=table, code=code, symbols=slots)
        program, (entries, _, _, _, left, _) = self.pe_take(data, mapfile)
        self.assertTrue([w for a, n, w in left if a == 0x1900 and "named by f5" in w])
        self.assertEqual(romtables.reference_scan(program, data).closure[f5], "a C initializer (__xi)")
        data, mapfile = self.pe_with(rdata_at=table, code=code, symbols=slots[:1])
        with self.assertRaisesRegex(romtables.Stop, "one end of __xi_a to __xi_z but not the other"):
            self.pe_take(data, mapfile)

    def test_a_tls_callback(self):
        """Windows runs each callback of the TLS directory's list before the entry point."""
        f5 = 0x80801000 + FUNCS.index("f5") * SLOT
        tls = struct.pack("<QQQQII", 0x80803F00, 0x80803F10, 0x80802800, 0x80802700, 0, 0)
        data, mapfile = self.pe_with(dirs={9: (0x2600, 40)}, rdata_at={0x600: tls, 0x700: struct.pack("<QQ", f5, 0)},
                                     code={"f5": [("lea", 0x402100), ("ret",)]})
        program, (entries, _, _, _, left, _) = self.pe_take(data, mapfile)
        self.assertTrue([w for a, n, w in left if a == 0x1900 and "named by f5" in w])
        self.assertEqual(romtables.reference_scan(program, data).closure[f5], "a TLS callback")

    def test_a_call_through_the_control_flow_guard(self):
        """Code before the loader calls through __guard_dispatch_icall_fptr, whose dispatcher jumps to rax: each such
        call is an indirect call of the caller, which S5 counts."""
        f6 = 0x80801000 + FUNCS.index("f6") * SLOT
        for n in 1, 2:
            code = {"main": [("call", "f5"), ("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")],
                    "f5": [("callslot", 0x402700)] * n + [("ret",)], "f6": [("jmpreg",)]}
            data, mapfile = self.pe_with(code=code, rdata_at={0x700: struct.pack("<Q", f6)},
                                         symbols=[("__guard_dispatch_icall_fptr", 0x402700, 8)])
            mapfile.write_text(mapfile.read_text().replace(" f6\n", " __guard_dispatch_icall_dummy\n"))
            with self.assertRaisesRegex(romtables.Stop, rf"REVIEWED\): f5 {n} \(reviewed: 0\)$"):
                self.pe_take(data, mapfile)

    def test_the_destructors_are_roots(self):
        """__do_global_dtors calls the destructors of __DTOR_LIST__ from __do_global_dtors.p, through the dispatcher
        (a reviewed call): each destructor is a root, as each constructor is."""
        f5 = 0x80801000 + FUNCS.index("f5") * SLOT
        dtors = 0x401000 + FUNCS.index("f7") * SLOT
        code = {"f5": [("lea", 0x402100), ("ret",)]}
        rows = {0x700: struct.pack("<qQq", -1, f5, 0), 0x720: struct.pack("<Q", 0x80802708)}
        names = [("__do_global_dtors", dtors, SLOT), ("__do_global_dtors.p", 0x402720, 8)]
        data, mapfile = self.pe_with(rdata_at=rows, code=code, symbols=names)
        program, (entries, _, _, _, left, _) = self.pe_take(data, mapfile)
        self.assertTrue([w for a, n, w in left if a == 0x1900 and "named by f5" in w])
        self.assertEqual(romtables.reference_scan(program, data).closure[f5], "a C++ destructor (__DTOR_LIST__)")
        data, mapfile = self.pe_with(rdata_at={0x700: struct.pack("<qq", -1, 0), 0x720: rows[0x720]}, code=code,
                                     symbols=names)
        program, (entries, *_) = self.pe_take(data, mapfile)  # without the destructor, the run is taken
        self.assertIn((0x1900, 0x50), [(e[0], e[1]) for e in entries])
        data, mapfile = self.pe_with(rdata_at=rows, code=code, symbols=names[:1])
        with self.assertRaisesRegex(romtables.Stop, "names no __do_global_dtors.p"):
            self.pe_take(data, mapfile)

    def test_a_key_destructor_stops(self):
        """__mingw_TLScallback calls the destructors of the keys that ___w64_mingwthr_add_key_dtor adds (a reviewed
        call): code that names that function, even code after the loader, or a word that holds its address, stops the
        tool."""
        f6 = 0x401000 + FUNCS.index("f6") * SLOT
        names = [("___w64_mingwthr_add_key_dtor", f6, SLOT)]
        data, mapfile = self.pe_with(symbols=names)
        self.pe_take(data, mapfile)  # the function alone is no stop
        for how, kw in (("f5", {"code": {"f5": [("call", "f6"), ("ret",)]}}),
                        ("port_romTablesMain", {"code": {"port_romTablesMain": [("lea", "f6"), ("ret",)]}}),
                        ("the word at 0x80802700", {"rdata_at": {0x700: struct.pack("<Q", f6 + 0x80400000)}})):
            with self.subTest(how):
                data, mapfile = self.pe_with(symbols=names, **kw)
                with self.assertRaisesRegex(romtables.Stop, f"^{how}.* names ___w64_mingwthr_add_key_dtor"):
                    self.pe_take(data, mapfile)

    def test_only_the_exception_handler_calls_signal(self):
        """_gnu_exception_handler calls the handler that signal() returns (a reviewed call): any other caller of the
        signal thunk, or any other user of __imp_signal, stops the tool."""
        at = {n: 0x401000 + FUNCS.index(n) * SLOT for n in ("f5", "f6", "f7")}
        names = [("signal", at["f6"], SLOT), ("_gnu_exception_handler", at["f7"], SLOT), ("__imp_signal", 0x402700, 8)]
        code = {"f6": [("callslot", 0x402700), ("ret",)], "f7": [("call", "f6"), ("ret",)]}
        data, mapfile = self.pe_with(symbols=names, code=code)
        self.pe_take(data, mapfile)
        for how, name in ((("call", "f6"), "signal"), (("callslot", 0x402700), "__imp_signal"),
                              (("lea", 0x402700), "__imp_signal")):
            with self.subTest(how):
                data, mapfile = self.pe_with(symbols=names, code={**code, "f5": [how, ("ret",)]})
                with self.assertRaisesRegex(romtables.Stop, f"^f5 names {name}:"):
                    self.pe_take(data, mapfile)

    def test_signal_from_the_coff_symbols(self):
        """lld's map does not name the import thunk signal or its slot __imp_signal: the COFF symbol table does."""
        f6 = FUNCS.index("f6") * SLOT + 0x1000
        coff = [("signal", f6, 0x20), ("__imp_signal", 0x2700, 0)]
        code = {"f6": [("callslot", 0x402700), ("ret",)]}
        data, mapfile = self.pe_with(code=code, coff=coff)
        self.pe_take(data, mapfile)
        for how, name in ((("call", "f6"), "signal"), (("callslot", 0x402700), "__imp_signal")):
            with self.subTest(name):
                data, mapfile = self.pe_with(code={**code, "f5": [how, ("ret",)]}, coff=coff)
                with self.assertRaisesRegex(romtables.Stop, f"^f5 names {name}:"):
                    self.pe_take(data, mapfile)

    def test_the_old_exception_handler(self):
        """_gnu_exception_handler jumps to __mingw_oldexcpt_handler (in .bss, outside the file) through the dispatcher
        (a reviewed call). Only it may name the variable, only __tmainCRTStartup may name the .refptr slot that holds
        its address, and no other word may hold it."""
        at = {n: 0x401000 + FUNCS.index(n) * SLOT for n in ("f7", "f8")}
        names = [("_gnu_exception_handler", at["f7"], SLOT), ("__tmainCRTStartup", at["f8"], SLOT),
                 ("__mingw_oldexcpt_handler", 0x406000, 8), (".refptr.__mingw_oldexcpt_handler", 0x402730, 8),
                 ("__xi_a", 0x402780, 0), ("__xi_z", 0x402780, 0), ("__xc_a", 0x402780, 0), ("__xc_z", 0x402780, 0)]
        code = {"f7": [("load", 0x406000), ("ret",)], "f8": [("load", 0x402730), ("ret",)]}
        slot = {0x730: struct.pack("<Q", 0x80806000)}
        data, mapfile = self.pe_with(symbols=names, code=code, rdata_at=slot)
        self.pe_take(data, mapfile)
        for what, kw, name in (
                ("f5", {"code": {**code, "f5": [("load", 0x406000), ("ret",)]}}, "__mingw_oldexcpt_handler"),
                ("f5", {"code": {**code, "f5": [("store", 0x406000), ("ret",)]}}, "__mingw_oldexcpt_handler"),
                ("port_romTablesMain", {"code": {**code, "port_romTablesMain": [("lea", 0x402730), ("ret",)]}},
                 ".refptr.__mingw_oldexcpt_handler"),
                ("the word at 0x80802740", {"code": code, "rdata_at": {**slot, 0x740: slot[0x730]}},
                 "__mingw_oldexcpt_handler")):
            with self.subTest(what=what, name=name, kw=sorted(kw)):
                data, mapfile = self.pe_with(symbols=names, **{"rdata_at": slot, **kw})
                with self.assertRaisesRegex(romtables.Stop, f"^{what}.* names {re.escape(name)}:"):
                    self.pe_take(data, mapfile)

    def test_the_names_that_the_reviewed_calls_need(self):
        """When _gnu_exception_handler or __mingw_TLScallback runs before the loader, the program must name what their
        rules check: renamed, a rule would switch itself off."""
        main = [("call", "f7"), ("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")]
        f7 = 0x401000 + FUNCS.index("f7") * SLOT
        for name, needs in (("_gnu_exception_handler", "signal, __imp_signal, __mingw_oldexcpt_handler, "
                                                       ".refptr.__mingw_oldexcpt_handler"),
                            ("__mingw_TLScallback", "___w64_mingwthr_add_key_dtor")):
            with self.subTest(name):
                data, mapfile = self.pe_with(code={"main": main, "f7": [("ret",)]}, symbols=[(name, f7, SLOT)])
                with self.assertRaisesRegex(romtables.Stop, f"^{name} runs before the loader returns, but the program "
                                                            f"names no {re.escape(needs)}:"):
                    self.pe_take(data, mapfile)
        data, mapfile = self.pe_with(code={"main": main, "f7": [("ret",)]},
                                     symbols=[("__mingw_TLScallback", f7, SLOT),
                                              ("___w64_mingwthr_add_key_dtor", f7 + SLOT, SLOT)])
        self.pe_take(data, mapfile)

    def test_the_reviewed_calls_are_by_format(self):
        """REVIEWED has one list for ELF and one for PE: a PE function with the name of an ELF entry (_init) is not
        reviewed."""
        code = {"main": [("call", "f5"), ("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")],
                "f5": [("callreg",), ("ret",)]}
        data, mapfile = self.pe_with(code=code)
        mapfile.write_text(mapfile.read_text().replace(" f5\n", " _init\n"))
        with self.assertRaisesRegex(romtables.Stop, r"REVIEWED\): _init 1 \(reviewed: 0\)$"):
            self.pe_take(data, mapfile)

    def test_a_pe_extent_ends_with_its_input_section(self):
        """main names a string after a .refptr slot, in the next object's input section. The map gives the slot no
        size, so without the map's object lines the slot would hold the string, and the scan would follow its word to
        the run. With them, the slot ends after its 8 bytes, and the 64 bytes from the string do not hold it: the run
        is taken."""
        main = [("lea", 0x402710), ("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")]
        data, mapfile = self.pe_with(code={"main": main}, rdata_at={0x700: struct.pack("<Q", 0x80802200)},
                                     symbols=[(".refptr.x", 0x402700, 8)])
        program, (entries, _, _, _, left, _) = self.pe_take(data, mapfile)
        self.assertTrue([w for a, n, w in left if a == 0x1A00 and "through the word at 0x80802700" in w])
        data, mapfile = self.pe_with(code={"main": main}, rdata_at={0x700: struct.pack("<Q", 0x80802200)},
                                     symbols=[(".refptr.x", 0x402700, 8)])
        mapfile.write_text(mapfile.read_text() + "00002700 00000008     8         a.o:(.rdata$.refptr.x)\n"
                           "00002708 00000010     8         b.o:(.rdata)\n")
        program, (entries, _, _, _, left, _) = self.pe_take(data, mapfile)
        self.assertIn((0x1A00, 0x40), [(e[0], e[1]) for e in entries])
        # The 64 bytes from an address without a symbol end with its input section: a table of pointers of the next
        # object (here at .rdata 0x720) is not followed.
        rows = ("00002440 00000010     8         a.o:(.rdata)\n00002708 00000010     8         b.o:(.rdata)\n"
                "00002718 00000040     8         c.o:(.rdata)\n")
        for with_rows in False, True:
            data, mapfile = self.pe_with(code={"main": main}, rdata_at={0x720: struct.pack("<Q", 0x80802200)})
            if with_rows:
                mapfile.write_text(mapfile.read_text() + rows)
            program, (entries, _, _, _, left, _) = self.pe_take(data, mapfile)
            self.assertEqual((0x1A00, 0x40) in [(e[0], e[1]) for e in entries], with_rows)

    def test_a_pe_program_without_coff_symbols(self):
        """The scan tells a function from a label by the COFF symbol table: without it the tool stops."""
        data, mapfile = self.pe_program()
        struct.pack_into("<II", data, 0x4C, 0, 0)
        with self.assertRaisesRegex(romtables.Stop, "has no COFF symbol table"):
            self.pe_take(data, mapfile)

    def test_a_run_in_pe_code(self):
        data, mapfile = self.pe_program(chars_rdata=0x60000020)
        program = romtables.Program(data, mapfile)
        with self.assertRaisesRegex(romtables.Stop, r"\.rdata, in a page that can execute"):
            romtables.take(data, program, self.index, self.sources, scan=self.plain_scan())


class ReferenceScan(Fixture):
    """The refusal rule of romrefs.py: the tool leaves the bytes that code before the loader can
    read (L1) and stops on what the scan cannot follow (S5)."""

    RUN = 0x2200  # the file offset of the run of the ROM in 2-byte words at .rodata 0x200 (0x402200), 0x40 bytes
    AT = 0x402200
    F5 = 0x401000 + FUNCS.index("f5") * SLOT
    F6 = 0x401000 + FUNCS.index("f6") * SLOT

    def result(self, **kw):
        data = self.program(**kw)
        program, (entries, _, _, _, left, strings) = self.take(data)
        return data, entries, left, strings

    def assertTaken(self, **kw):
        data, entries, left, _ = self.result(**kw)
        self.assertIn((self.RUN, 0x40), [(e[0], e[1]) for e in entries])
        self.assertEqual(data[self.RUN:self.RUN + 0x40], bytes(0x40))

    def assertLeft(self, why, lo=RUN, **kw):
        data, entries, left, _ = self.result(**kw)
        self.assertFalse([e for e in entries if e[0] < self.RUN + 0x40 and e[0] + e[1] > lo])
        hits = [w for a, n, w in left if a <= lo < a + n]
        self.assertTrue(hits, left)
        self.assertIn(why, hits[0])
        self.assertNotEqual(data[lo:self.RUN + 0x40], bytes(self.RUN + 0x40 - lo))
        return entries, left

    def closure(self, **kw):
        data = self.program(**kw)
        return romtables.reference_scan(romtables.Program(data), data).closure

    def test_code_after_the_loader(self):
        """port_romTablesMain names a run: it runs after the loader, so the run is taken."""
        self.assertTaken(code={"port_romTablesMain": [("lea", self.AT), ("ret",)]})

    def test_a_constructor(self):
        """Case 8: a C constructor (.init_array) reads the run."""
        extra = [(".init_array", 14, 3, 0x406100, bytearray(struct.pack("<Q", self.F5)))]
        self.assertLeft("named by f5", code={"f5": [("lea", self.AT), ("ret",)]}, extra=extra)
        self.assertEqual(self.closure(code={"f5": [("lea", self.AT), ("ret",)]}, extra=extra)[self.F5], ".init_array")

    def test_an_exported_function(self):
        """Case 9: a function that the program exports to its shared libraries reads the run."""
        extra = dynamic_symbols([("f5", self.F5, SLOT, 2)])
        self.assertLeft("named by f5", code={"f5": [("lea", self.AT), ("ret",)]}, extra=extra)
        self.assertEqual(self.closure(code={"f5": [("lea", self.AT), ("ret",)]}, extra=extra)[self.F5], "exported f5")

    def test_an_exported_object(self):
        """A shared library can read an object that the program exports: its bytes stay."""
        self.assertLeft("exported object obj", extra=dynamic_symbols([("obj", self.AT, 0x40, 1)]))

    def test_main_before_the_loader(self):
        """Case 10: main reads the run before its call of the loader."""
        self.assertLeft("named by main", code={"main": [("lea", self.AT), ("call", "port_loadRomTables"),
                                                        ("jmp", "port_romTablesMain")]})

    def test_the_failure_path(self):
        """Case 11: the loader's stop reads the run."""
        self.assertLeft("named by port_romTablesFail", code={"port_romTablesFail": [("lea", self.AT), ("ret",)]})

    def test_a_pointer_that_the_code_loads(self):
        """Case 12: main loads a pointer to the run from .data.rel.ro and can follow it."""
        self.assertLeft("through the word at 0x404100", code={"main": [
            ("load", 0x404100), ("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")]},
            patch={0x404100: struct.pack("<Q", self.AT)})

    def test_a_call_through_a_slot(self):
        """Case 12: main calls through a slot; the function in the slot reads the run."""
        self.assertLeft("named by f6", code={"main": [("callslot", 0x404108), ("call", "port_loadRomTables"),
                                                      ("jmp", "port_romTablesMain")],
                                             "f6": [("lea", self.AT), ("ret",)]},
                        patch={0x404108: struct.pack("<Q", self.F6)})

    def test_a_handler(self):
        """Case 13: main registers a handler by its address, and only the handler reads the run."""
        self.assertLeft("named by f5", code={"main": [("lea", "f5"), ("call", "port_loadRomTables"),
                                                      ("jmp", "port_romTablesMain")],
                                             "f5": [("lea", self.AT), ("ret",)]})

    def test_a_local_label(self):
        """A label that is not a function (.l_start of the mingw mainCRTStartup, or any local label of hand-written
        code: STT_NOTYPE) splits a function: the code before it runs on into it when its last instruction does not
        end the flow. Before a function (STT_FUNC) there is no such edge."""
        main = [("call", "f5"), ("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")]
        for label in ".l_start", "local_body":
            with self.subTest(label):
                self.assertLeft(f"named by {label}", code={"main": main, "f5": [("imm", 1), ("lea", self.AT),
                                                                               ("ret",)]},
                                symbols=[(label, self.F5 + 5, 0)])
                self.assertTaken(code={"main": main, "f5": [("imm", 1), ("ret",), ("lea", self.AT), ("ret",)]},
                                 symbols=[(label, self.F5 + 6, 0)])

    def test_padding_before_a_label(self):
        """xchg %ax,%ax (66 90) is padding, as nop is: after a ret it does not make the code run on into the label
        after it."""
        main = [("call", "f5"), ("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")]
        self.assertTaken(code={"main": main, "f5": [("ret",), ("xchg",), ("lea", self.AT), ("ret",)]},
                         symbols=[("local_body", self.F5 + 3, 0)])
        self.assertLeft("named by local_body", code={"main": main, "f5": [("imm", 1), ("xchg",), ("lea", self.AT),
                                                                          ("ret",)]},
                        symbols=[("local_body", self.F5 + 7, 0)])

    def test_code_that_runs_into_a_function(self):
        """The scan does not follow code into the next function (STT_FUNC). Code before the loader whose last
        instruction is not a jump, a return or a call of a function that does not return (romrefs.NO_RETURN) stops the
        tool. So does a body of padding only. After a call of port_romTablesFail, the
        next function is not followed."""
        main = [("call", "f5"), ("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")]
        f6 = [("lea", self.AT), ("ret",)]
        for f5, what in (([("imm", 1)], "its last instruction is mov"),
                         ([("call", "f7")], "its last instruction calls f7, which is not on the list of functions "
                                            "that do not return"),
                         ([], "it has only padding")):
            with self.subTest(what):
                with self.assertRaisesRegex(romtables.Stop, "f5 runs before the loader returns and its code goes on "
                                                            f"into the function f6 \\({what}\\)"):
                    self.result(code={"main": main, "f5": f5, "f6": f6, "f7": [("ret",)]})
        self.assertTaken(code={"main": main, "f5": [("call", "port_romTablesFail")], "f6": f6})
        self.assertTaken(code={"main": [("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")],
                               "f5": [("imm", 1)], "f6": [("lea", self.AT), ("ret",)]})  # f5 is not in the closure

    def test_an_irelative_relocation_stops(self):
        """The dynamic loader runs the resolver of an R_X86_64_IRELATIVE relocation before the program: the scan does
        not read it."""
        for kind, stops in ((37, True), (8, False)):  # R_X86_64_IRELATIVE, R_X86_64_RELATIVE
            rela = bytearray(struct.pack("<QQq", 0x404800, kind, self.F5))
            extra = [(".rela.dyn", 4, 2, 0x406000, rela)]
            if stops:
                with self.assertRaisesRegex(romtables.Stop, "R_X86_64_IRELATIVE relocation \\(.rela.dyn\\)"):
                    self.result(extra=extra)
            else:
                self.assertTaken(extra=extra)

    def test_dt_init_and_the_init_arrays_from_the_dynamic_tags(self):
        """ld -init can make any function DT_INIT, and DT_INIT_ARRAY can name a table in any section: the scan reads
        the dynamic tags."""
        code = {"f5": [("lea", self.AT), ("ret",)]}
        extra = [(".dynamic", 6, 3, 0x406000, bytearray(struct.pack("<qQqQ", 12, self.F5, 0, 0)))]
        self.assertLeft("named by f5", code=code, extra=extra)
        self.assertEqual(self.closure(code=code, extra=extra)[self.F5], "DT_INIT")
        extra = [(".dynamic", 6, 3, 0x406000, bytearray(struct.pack("<qQqQqQ", 25, 0x406100, 27, 8, 0, 0))),
                 (".early", 1, 3, 0x406100, bytearray(struct.pack("<Q", self.F5)))]
        self.assertLeft("named by f5", code=code, extra=extra)
        self.assertEqual(self.closure(code=code, extra=extra)[self.F5], "DT_INIT_ARRAY")
        extra = [(".dynamic", 6, 3, 0x406000, bytearray(struct.pack("<qQqQqQ", 32, 0x407000, 33, 8, 0, 0)))]
        with self.assertRaisesRegex(romtables.Stop, "DT_PREINIT_ARRAY of the ELF program .* is outside the loaded"):
            self.result(extra=extra)

    def test_a_table_of_pointers(self):
        """main names a table (a symbol) that holds a pointer to the run: the scan follows its words."""
        self.assertLeft("through the word at 0x404110", code={"main": [
            ("lea", 0x404110), ("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")]},
            symbols=[("table", 0x404110, 16)], patch={0x404110: struct.pack("<Q", self.AT)})

    def test_the_second_element_of_a_table(self):
        """The code names the second element of a table of pointers (lea table+8): the scan follows the words of the
        whole table, and of the 64 bytes from the address when no symbol holds it."""
        code = {"main": [("lea", 0x404118), ("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")]}
        for symbols in [("table", 0x404110, 16)], []:
            with self.subTest(symbols=symbols):
                self.assertLeft("through the word at 0x404118", code=code, symbols=symbols,
                                patch={0x404118: struct.pack("<Q", self.AT)})

    def test_an_unaligned_pointer(self):
        """A pointer at an address that is not a multiple of 8: the scan follows the 8 bytes at every offset."""
        self.assertLeft("through the word at 0x404101", code={"main": [
            ("load", 0x404101), ("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")]},
            patch={0x404101: struct.pack("<Q", self.AT)})

    def test_a_pointer_in_data_that_nothing_follows(self):
        """Case 20: a word that points to the run, in bytes that no code before the loader names: the run is
        taken."""
        self.assertTaken(patch={0x404120: struct.pack("<Q", self.AT)})

    def test_the_middle_of_a_run(self):
        """The code names the middle of a run (a string that the linker merged into
        the end of another). The part before stays a run of its own."""
        entries, left = self.assertLeft("named by main", lo=self.RUN + 0x20, code={"main": [
            ("lea", self.AT + 0x20), ("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")]})
        self.assertIn((self.RUN, 0x20), [(e[0], e[1]) for e in entries])

    def test_a_load_reads_its_width(self):
        """A load from a register of 16 bytes (xmm) holds 16 bytes, not the 64 of an address that the code takes."""
        self.assertTaken(code={"main": [("loadss", self.AT - 16), ("call", "port_loadRomTables"),
                                        ("jmp", "port_romTablesMain")]})
        _, entries, left, _ = self.result(code={"main": [
            ("loadss", self.AT - 8), ("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")]})
        self.assertIn((self.RUN + 8, 0x38), [(e[0], e[1]) for e in entries])
        self.assertEqual([(a, n) for a, n, w in left if "named by main" in w], [(self.RUN, 8)])

    def test_an_indirect_call_stops(self):
        """Case 14: code before the loader calls through a register: the scan cannot follow it."""
        code = {"main": [("call", "f5"), ("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")],
                "f5": [("callreg",), ("ret",)]}
        with self.assertRaisesRegex(romtables.Stop, r"not on the reviewed list \(romrefs.REVIEWED\): f5 1 "):
            self.result(code=code)
        with mock.patch.dict(romrefs.REVIEWED["ELF"], {"f5": 2}):
            with self.assertRaisesRegex(romtables.Stop, r"f5 1 \(reviewed: 2\)"):
                self.result(code=code)
        with mock.patch.dict(romrefs.REVIEWED["ELF"], {"f5": 1}):  # case 15
            self.assertTaken(code=code)

    def test_a_call_of_a_dispatcher(self):
        """A dispatcher jumps to the address in a register (the control flow guard's __guard_dispatch_icall_dummy):
        each call of it, direct or through a slot, is an indirect call of the caller."""
        for f5 in ([("callslot", 0x404108)] * 2 + [("ret",)], [("call", "f6"), ("call", "f6"), ("ret",)]):
            code = {"main": [("call", "f5"), ("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")],
                    "f5": f5, "f6": [("jmpreg",)]}
            patch = {0x404108: struct.pack("<Q", self.F6)}
            with mock.patch.dict(romrefs.REVIEWED["ELF"], {"f6": 1}):
                with self.assertRaisesRegex(romtables.Stop, r": f5 2 \(reviewed: 0\)$"):
                    self.result(code=code, patch=patch)
            with mock.patch.dict(romrefs.REVIEWED["ELF"], {"f5": 2}):
                with self.assertRaisesRegex(romtables.Stop, r": f6 1 \(reviewed: 0\)$"):
                    self.result(code=code, patch=patch)
            with mock.patch.dict(romrefs.REVIEWED["ELF"], {"f5": 2, "f6": 1}):
                self.assertTaken(code=code, patch=patch)

    def test_the_reviewed_calls_have_reasons(self):
        """Each entry of romrefs.REVIEWED says why its calls cannot reach a run."""
        text = (PORT / "package/romrefs.py").read_text()
        self.assertEqual(set(romrefs.REVIEWED), {"ELF", "PE"})
        for name, count in [e for kind in romrefs.REVIEWED.values() for e in kind.items()]:
            self.assertRegex(text, rf'(\n    "{re.escape(name)}": {count},  # \w|  # [^\n]*\n    "{re.escape(name)}": '
                                   rf'{count},\n)')

    def test_main_must_call_port_romtablesmain(self):
        with self.assertRaisesRegex(romtables.Stop, "main does not call port_romTablesMain"):
            self.result(code={"main": [("call", "port_loadRomTables"), ("ret",)]})

    def test_the_scan_must_find_the_tables(self):
        """The canary: the loader names the tables of the inflate. A scan that does not see that is not complete. A
        read that only overlaps a table (16 bytes of movss, 15 bytes before kOrder) does not name it."""
        loader = [("lea", a) for a in (0x402330, 0x402370, 0x402390, 0x4023D0, 0x4023F0)] + [("ret",)]
        for main in ([], [("loadss", 0x402411)]):
            with self.subTest(main=main):
                with self.assertRaisesRegex(romtables.Stop,
                                            "names kOrder, which the loader reads: the scan is not complete"):
                    self.result(code={"port_loadRomTables": loader, "main": main + [
                        ("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")]})

    def test_objdump_is_needed(self):
        data = self.program()
        program = romtables.Program(data)
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "program"
            path.write_bytes(data)
            with self.assertRaisesRegex(romtables.Stop, "needs GNU objdump"):
                romrefs.Scan(program, data, path, objdump="no-such-objdump")
            with self.assertRaisesRegex(romtables.Stop, "objdump did not disassemble"):
                romrefs.Scan(program, data, Path(folder) / "missing", objdump="objdump")

    def test_the_strings(self):
        """The string pass: a string shorter than a run whose text the ROM file or game_data holds. Only its text
        becomes zero, the zero byte after it stays. A string that code before the loader names stays."""
        texts = {0x4025A0: b"\0" + TEXT_ROM + b"\0", 0x4025C0: b"\0" + TEXT_DATA + b"\0",
                 0x4025E0: b"\0" + b"Short\0", 0x402600: b"\0" + b"not in any source\0"}
        data, entries, left, strings = self.result(patch=texts)
        rows = {e[0]: (e[1], e[3], e[5]) for e in entries if e[0] in strings}
        self.assertEqual(rows, {0x25A1: (len(TEXT_ROM), None, 1),
                                0x25C1: (len(TEXT_DATA), "game/rzip/data/0000.bin", 1)})
        self.assertEqual(data[0x25A1:0x25A2 + len(TEXT_ROM)], bytes(len(TEXT_ROM) + 1))
        self.assertEqual(data[0x25E1:0x25E7], b"Short\0")
        _, entries, left, strings = self.result(patch=texts, code={"main": [
            ("lea", 0x4025C1), ("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")]})
        self.assertEqual(sorted(strings), [0x25A1])
        self.assertTrue([w for a, n, w in left if a == 0x25C1 and "named by main" in w])
        # A run that ends with a printable byte just before a string: the part after the run is the string.
        end = next(i for i in range(0x8000, 0xA000) if 0x41 <= self.rom[i] <= 0x5A)
        run = self.rom[end - 39:end + 1]
        _, entries, _, strings = self.result(patch={0x402640: b"\0" + run + TEXT_DATA + b"\0"})
        rows = {e[0]: (e[1], e[4]) for e in entries}
        self.assertEqual(rows[0x2641], (40, end - 39))
        self.assertEqual(rows[0x2669], (len(TEXT_DATA), 0x2800))
        self.assertIn(0x2669, strings)
        # Up to 3 printable bytes before the text belong to the datum before it; with 4 the string stays.
        _, entries, _, strings = self.result(patch={0x402680: b"\0" + b"Q=" + TEXT_ROM + b"\0",
                                                    0x4026A0: b"\0" + b"Q=Q=" + TEXT_ROM + b"\0"})
        self.assertEqual(sorted((e[0], e[1], e[4]) for e in entries if e[0] in strings),
                         [(0x2683, len(TEXT_ROM), 0xB000)])
        built = self.program(patch=texts)
        data = bytearray(built)
        program = romtables.Program(data)
        entries, *_ = romtables.take(data, program, self.index, self.sources)
        self.assertEqual(load(data, program, self.rom), len(entries))
        at = romtables.find_map(data)
        size = romtables.HEADER.size + romtables.STREAMS * romtables.STREAM.size + 64 * romtables.ENTRY.size
        self.assertEqual(data[:at] + data[at + size:], built[:at] + built[at + size:])


    def test_a_stray_byte_after_a_run(self):
        """A run that ends with 4 printable bytes, then 1 stray byte and the text of a string: the part after the run
        is looked up after up to STRAY bytes too, and the stray byte stays."""
        end = next(i for i in range(0x8000, 0xA000) if re.fullmatch(rb"[A-Z][a-zA-Z0-9]{3}", self.rom[i - 3:i + 1]))
        run = self.rom[end - 39:end + 1]
        data, entries, _, strings = self.result(patch={0x402640: b"\0" + run + b"=" + TEXT_DATA + b"\0"})
        rows = {e[0]: (e[1], e[4]) for e in entries}
        self.assertEqual(rows[0x2641], (40, end - 39))
        self.assertEqual(rows[0x266A], (len(TEXT_DATA), 0x2800))
        self.assertIn(0x266A, strings)
        self.assertEqual(data[0x2669:0x266A], b"=")

    def test_the_scan_of_a_release_program(self):
        """The loader names its map. In a release program the map holds the addresses of the runs: the scan does not
        follow them, so it gives the same protected bytes and code as on the program that the tool read. The search
        of the string pass scans the release program."""
        loader = [("lea", a) for a in (0x402330, 0x402370, 0x402390, 0x4023D0, 0x4023F0, 0x402420, 0x403040)] + [
            ("ret",)]
        size = len(empty_map(64))
        data = self.program(code={"port_loadRomTables": loader}, symbols=[("port_romTables", 0x403040, size)])
        program = romtables.Program(data)
        before = romtables.reference_scan(program, data)
        entries, *_ = romtables.take(data, program, self.index, self.sources)
        self.assertIn((self.RUN, 0x40), [(e[0], e[1]) for e in entries])
        after = romtables.reference_scan(program, data)
        self.assertEqual((after.protected, after.closure), (before.protected, before.closure))

    def test_the_search_finds_strings(self):
        """--search also runs the string pass: it lists each string that take would take, and the strings
        that stay under L1, which do not fail it."""
        texts = {0x4025A0: b"\0" + TEXT_ROM + b"\0", 0x4025C0: b"\0" + TEXT_DATA + b"\0"}
        data = self.program(patch=texts)
        program = romtables.Program(data)
        scan = romtables.reference_scan(program, data)
        strings, left = romtables.search_strings(data, program, self.sources, scan)
        self.assertEqual([s for s in strings if s[0] >= 0x25A0], [(0x25A1, len(TEXT_ROM)), (0x25C1, len(TEXT_DATA))])
        romtables.take(data, program, self.index, self.sources)
        self.assertEqual(romtables.search_strings(data, program, self.sources, scan), ([], []))
        code = {"main": [("lea", 0x4025C1), ("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")]}
        data = self.program(patch=texts, code=code)
        program = romtables.Program(data)
        romtables.take(data, program, self.index, self.sources)
        strings, left = romtables.search_strings(data, program, self.sources, romtables.reference_scan(program, data))
        self.assertEqual(strings, [])
        self.assertEqual([(a, n) for a, n, w in left], [(0x25C1, len(TEXT_DATA))])


GAME_OBJ = "CMakeFiles/game.dir/home/x/conker/src/game/Test/tables.c.o"
# A GNU ld map of the ELF fixture: the game object holds .rodata 0x700 to 0xD00 and .data; a port object holds the
# tables of the inflate and .rodata 0xD00; a merged constant section at 0xE00 is given to its first object (crt1.o).
GNU_MAP = f"""Archive member included to satisfy reference by file (symbol)

Linker script and memory map

 .text          0x0000000000401000      0x400 CMakeFiles/port.dir/home/x/port/src/platform/main.c.o
 .rodata        0x0000000000402000      0x700 CMakeFiles/port.dir/home/x/port/src/data/inflate.c.o
 .rodata        0x0000000000402700      0x600 {GAME_OBJ}
 .rodata        0x0000000000402d00      0x100 CMakeFiles/port.dir/home/x/port/src/port.c.o
 .rodata.cst32
                0x0000000000402e00       0x40 /lib/x86_64-linux-gnu/crt1.o
 .data          0x0000000000403000     0x1000 {GAME_OBJ}
"""
LAYOUT = (1, 1, 2, 4, 2, 2)  # a 12-byte struct: u8, u8, u16, u32, u16, u16


def mixed(src, n, layout=LAYOUT):
    """The bytes of a table of structs whose N64 copy is src (big-endian), each field in this machine's order."""
    out, o = bytearray(), 0
    while len(out) < n:
        for w in layout:
            out += src[o:o + w][::-1]
            o += w
    return bytes(out[:n])


class VariablePass(Fixture):
    """The variable pass (romvars.py): game variables that equal a source element by element."""

    def setUp(self):
        super().setUp()
        rom = bytearray(self.rom)
        # Sources after the ROM start, which the copy search holds only as they are (width 1): a table there whose
        # fields are reversed is not a run. 0x3C000 holds few byte values (8 or 7 that are not zero), and 0x3C200 and
        # 0x3C400 hold the same bytes.
        rom[0x3C000:0x3C100] = bytes(0x100)
        for i in range(8):
            rom[0x3C000 + 4 * i + 3] = 0x10 + i
        for i in range(7):
            rom[0x3C080 + 4 * i + 3] = 0x10 + i
        rom[0x3C400:0x3C440] = rom[0x3C200:0x3C240]
        rom[0x3C51B:0x3C540] = bytes(0x25)  # 27 bytes of the ROM and a zero byte, then zero bytes
        rom[0x3C700:0x3C720] = bytes(24) + b"\1" * 8  # each 8-byte window holds one byte value
        rom[0x3C744:0x3C764] = b"\x11\x22\x33\x44" + bytes(24) + b"\x55\x66\x77\x88"  # all windows hold zero
        self.rom = bytes(rom)

    def build(self, variables, code=None, extra=(), symbols=(), patch=None, gnu_map=None):
        """(data, program, romvars.Variables) of the ELF fixture with variables {name: (address, bytes, file or
        None)}; the Linux conker of the attribution is the fixture itself, with GNU_MAP."""
        patch = dict(patch or {}, **{hex(a): b for a, b, _ in variables.values()})
        patch = {int(a, 16) if isinstance(a, str) else a: b for a, b in patch.items()}
        syms = [(n, a, len(b)) + ((f,) if f else ()) for n, (a, b, f) in variables.items()] + list(symbols)
        syms.append(("sFixtureLocal", 0x403FF0, 4, "tables.c"))  # an unstripped conker has local game symbols
        data = self.program(code=code, extra=extra, symbols=syms, patch=patch, capacity=128)  # .data holds 128
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        elf_path, map_path = Path(folder.name) / "conker", Path(folder.name) / "conker.map"
        elf_path.write_bytes(data)
        map_path.write_text(gnu_map or GNU_MAP)
        program = romtables.Program(data)
        self.names = romvars.Names(elf_path, map_path)
        return data, program, romvars.program_variables(program, data, self.names)

    PSEUDO_ROWS, pseudo, pe_with = TakePe.PSEUDO_ROWS, TakePe.pseudo, TakePe.pe_with  # the PE fixture

    def vtake(self, data, program, variables, check=False):
        return romtables.take(data, program, self.index, self.sources, check, variables=variables)

    def verdicts(self, variables):
        return {v.name: verdict for v, verdict, *_ in variables.rows}

    def taken(self, entries, variables, lo, size):
        """The entries of the pass inside [lo, lo + size), which must hold all of it."""
        mine = sorted((e[0], e[1], e[3], e[4], e[5]) for e in entries if e[0] in variables.offsets
                      and lo <= e[0] < lo + size)
        self.assertEqual(sum(e[1] for e in mine), size)
        return mine

    def test_a_mixed_width_struct_is_found(self):
        """A table of structs of u8, u16 and u32 fields equals game_data field by field, but no 16-byte window equals
        it at one width: the run search does not find it, the pass does, with one entry for each piece of one width.
        A table of u16 at a source offset of 2 modulo 4 is one entry of width 2."""
        table, half = mixed(self.game_data[0x400:0x478], 120), romequal.swapped(self.rom[0x2E002:0x2E042], 2)
        built, program, variables = self.build({"gTable": (0x402700, table, None), "gHalf": (0x402780, half, None)})
        data = bytearray(built)
        entries, *_ = romtables.take(data, program, self.index, self.sources)
        self.assertFalse([e for e in entries if e[0] < 0x27C0 and e[0] + e[1] > 0x2700])  # not without the pass
        data = bytearray(built)
        entries, *_ = self.vtake(data, program, variables)
        self.assertEqual(self.verdicts(variables), {"gTable": "taken", "gHalf": "taken"})
        pieces = self.taken(entries, variables, 0x2700, 120)
        self.assertEqual({e[2] for e in pieces}, {"game/rzip/data/0000.bin"})
        self.assertEqual([(e[0] - 0x2700, e[1], e[4]) for e in pieces[:4]],
                         [(0, 2, 1), (2, 2, 2), (4, 4, 4), (8, 4, 2)])  # u8 u8 | u16 | u32 | u16 u16
        self.assertEqual(pieces[0][3], 0x400)
        self.assertEqual(self.taken(entries, variables, 0x2780, 64), [(0x2780, 64, None, 0x2E002, 2)])
        self.assertEqual(data[0x2700:0x2778] + data[0x2780:0x27C0], bytes(0xB8))
        self.assertEqual(load(data, program, self.rom), len(entries))
        self.assertEqual(data[0x2700:0x27C0], built[0x2700:0x27C0])

    def test_only_variables_of_game_objects(self):
        """A table of a port object stays. A local of the game in a merged constant section, which the map gives to
        its first object, is the game's by its STT_FILE name; a global there is not."""
        a, b, c = (mixed(self.rom[o:o + 64], 64) for o in (0x2E100, 0x2E200, 0x2E300))
        built, program, variables = self.build({"gPort": (0x402D00, a, None), "sLocal": (0x402E00, b[:32], "tables.c"),
                                                "gCrt": (0x402E20, c[:32], None), "gGame": (0x402800, a, None)})
        entries, *_ = self.vtake(bytearray(built), program, variables)
        self.assertEqual(self.verdicts(variables), {"sLocal": "taken", "gGame": "taken"})
        self.assertFalse([e for e in entries if 0x2D00 <= e[0] < 0x2D40 or 0x2E20 <= e[0] < 0x2E40])
        self.assertTrue(self.taken(entries, variables, 0x2E00, 32))

    def test_a_variable_under_31_bytes_is_not_taken(self):
        src = self.rom[0x2E400:0x2E440]
        built, program, variables = self.build({"g30": (0x402800, mixed(src, 30), None),
                                                "g31": (0x402840, mixed(src, 31), None)})
        entries, *_ = self.vtake(bytearray(built), program, variables)
        self.assertEqual(self.verdicts(variables), {"g31": "taken"})  # a variable under 31 bytes has no row
        self.assertFalse([e for e in entries if 0x2800 <= e[0] < 0x2820])
        self.taken(entries, variables, 0x2840, 31)

    def test_a_variable_with_fewer_than_8_differing_bytes_is_not_taken(self):
        eight, seven = mixed(self.rom[0x3C000:0x3C040], 64), mixed(self.rom[0x3C080:0x3C0C0], 64)
        self.assertEqual((64 - eight.count(0), 64 - seven.count(0)), (8, 7))
        built, program, variables = self.build({"g8": (0x402800, eight, None), "g7": (0x402880, seven, None)})
        entries, *_ = self.vtake(bytearray(built), program, variables)
        self.assertEqual(self.verdicts(variables), {"g8": "taken", "g7": "fewer than 8 bytes differ"})
        self.assertFalse([e for e in entries if 0x2880 <= e[0] < 0x28C0])
        self.taken(entries, variables, 0x2800, 64)

    def test_a_variable_with_two_places_is_taken_at_one(self):
        """The ROM holds the table at 0x3C200 and 0x3C400: the pass takes it once, from the first place."""
        table = mixed(self.rom[0x3C200:0x3C240], 64)
        built, program, variables = self.build({"gTwice": (0x402800, table, None)})
        data = bytearray(built)
        entries, *_ = self.vtake(data, program, variables)
        pieces = self.taken(entries, variables, 0x2800, 64)
        self.assertEqual({e[2] for e in pieces}, {None})
        self.assertEqual([e[3] - (e[0] - 0x2800) for e in pieces], [0x3C200] * len(pieces))
        self.assertEqual(variables.rows[0][4], (None, 0x3C200))
        self.assertEqual(load(data, program, self.rom), len(entries))
        self.assertEqual(data[0x2800:0x2840], table)

    def test_a_variable_that_code_before_the_loader_reads_is_refused(self):
        """Rule L1: main names the variable before its call of the loader, so all of it stays. Named by code after
        the loader, it is taken."""
        table = mixed(self.rom[0x2E500:0x2E540], 64)
        for name, code, verdict in (
                ("main", {"main": [("lea", 0x402810), ("call", "port_loadRomTables"), ("jmp", "port_romTablesMain")]},
                 "refused: L1: named by main"),
                ("port_romTablesMain", {"port_romTablesMain": [("lea", 0x402810), ("ret",)]}, "taken")):
            with self.subTest(name):
                built, program, variables = self.build({"gRead": (0x402800, table, None)}, code=code)
                data = bytearray(built)
                entries, *_ = self.vtake(data, program, variables)
                self.assertEqual(self.verdicts(variables), {"gRead": verdict})
                self.assertEqual(data[0x2800:0x2840] == table, verdict != "taken")

    def test_a_relocation_or_a_refptr_slot_in_a_variable_refuses_it(self):
        table = mixed(self.rom[0x2E600:0x2E640], 64)
        rela = [(".rela.dyn", 4, 2, 0x406000, struct.pack("<QQq", 0x402818, 8, 0))]  # R_X86_64_RELATIVE
        for name, kw, verdict in (("relocation", {"extra": rela}, "refused: loader place: a dynamic relocation"),
                                  ("refptr", {"symbols": [(".refptr.gOther", 0x402820, 8)]}, "refused: refptr slot"),
                                  ("neither", {}, "taken")):
            with self.subTest(name):
                built, program, variables = self.build({"gHeld": (0x402800, table, None)}, **kw)
                data = bytearray(built)
                self.vtake(data, program, variables)
                self.assertEqual(self.verdicts(variables), {"gHeld": verdict})
                self.assertEqual(data[0x2800:0x2840] == table, verdict != "taken")

    def test_the_rounds_after_the_pass_take_the_runs_that_it_makes(self):
        """28 bytes that equal the ROM at 0x3C500 are too short for a run. The pass sets the variable after them to
        zero, and the ROM holds zero bytes after its copy of them: a run of the release program. A run round after
        the pass takes the 28 bytes. The runs before the pass stay the same."""
        table = mixed(self.game_data[0x500:0x540], 64)
        built, program, variables = self.build({"gNext": (0x402800, table, None)},
                                               patch={0x4027E4: self.rom[0x3C500:0x3C51C]})
        before, *_ = romtables.take(bytearray(built), program, self.index, self.sources)
        self.assertFalse([e for e in before if 0x27E4 <= e[0] < 0x2800])
        data = bytearray(built)
        entries, *_ = self.vtake(data, program, variables)
        self.assertEqual(self.verdicts(variables), {"gNext": "taken"})
        self.taken(entries, variables, 0x2800, 64)
        late = [(e[0], e[1], e[3], e[4], e[5]) for e in entries if e[0] in variables.after]
        self.assertEqual(late, [(0x27E4, 28, None, 0x3C500, 1)])
        self.assertEqual([e[:2] for e in entries if e[0] not in variables.offsets | variables.after],
                         [e[:2] for e in before])
        self.assertEqual(data[0x27E4:0x2840], bytes(0x5C))
        self.assertEqual(load(data, program, self.rom), len(entries))
        self.assertEqual(data[0x27E4:0x2840], built[0x27E4:0x2840])

    def test_a_variable_whose_windows_each_hold_one_value_is_found(self):
        """24 zero bytes and 8 bytes of 1, at ROM 0x3C700: in the phase of that place each 8-byte window holds one
        byte value. Two windows side by side that differ are the anchor."""
        flat = self.rom[0x3C700:0x3C720]
        built, program, variables = self.build({"gFlat": (0x402800, flat, None)})
        data = bytearray(built)
        entries, *_ = self.vtake(data, program, variables)
        self.assertEqual(self.verdicts(variables), {"gFlat": "taken"})
        pieces = self.taken(entries, variables, 0x2800, 32)
        self.assertEqual({(e[2], e[3] - (e[0] - 0x2800)) for e in pieces}, {(None, 0x3C700)})
        self.assertEqual(load(data, program, self.rom), len(entries))
        self.same_outside_map(data, built)

    def test_a_variable_whose_windows_all_hold_zero_is_found(self):
        """At ROM 0x3C744 (4 modulo 8): 4 bytes, 24 zero bytes, 4 bytes. Each 8-byte window of that phase is zero; the
        anchor is the first 4-byte group, here in 4-byte order, with the zero window after it. No 31 bytes equal the ROM
        at one width."""
        src = self.rom[0x3C744:0x3C764]
        key = src[:4][::-1] + src[4:]
        built, program, variables = self.build({"gEnds": (0x402800, key, None)})
        data = bytearray(built)
        entries, *_ = self.vtake(data, program, variables)
        self.assertEqual(self.verdicts(variables), {"gEnds": "taken"})
        pieces = self.taken(entries, variables, 0x2800, 32)
        self.assertEqual({(e[2], e[3] - (e[0] - 0x2800)) for e in pieces}, {(None, 0x3C744)})
        self.assertEqual([(e[0] - 0x2800, e[1], e[4]) for e in pieces], [(0, 28, 4), (28, 4, 1)])  # zero: any order
        self.assertEqual(load(data, program, self.rom), len(entries))
        self.same_outside_map(data, built)

    def test_elements_sit_on_the_variable_grid(self):
        """A table of u32 that equals the ROM in 4-byte order at ROM 0x2E602 (2 modulo 4): the loader would reverse the
        groups of the ROM, which do not sit on the variable's grid (its address is a multiple of 4). Not taken; the
        same bytes at a variable address of 2 modulo 4 are."""
        key = romequal.swapped(self.rom, 4)[0x2E602:0x2E642]
        for address, verdict in ((0x402800, "no place"), (0x402802, "taken")):
            with self.subTest(hex(address)):
                built, program, variables = self.build({"gWords": (address, key, None)})
                data = bytearray(built)
                entries, *_ = self.vtake(data, program, variables)
                self.assertEqual(self.verdicts(variables), {"gWords": verdict})
                if verdict == "taken":
                    self.assertEqual(self.taken(entries, variables, address - 0x400000, 64),
                                     [(address - 0x400000, 64, None, 0x2E602, 4)])
                    self.assertEqual(load(data, program, self.rom), len(entries))

    def test_a_global_in_a_merged_section_has_no_object(self):
        """The map gives a merged constant section to its first object, here a game object. A global there is
        not the game's for certain: object unknown, not taken (a local is placed by its STT_FILE name)."""
        merged = GNU_MAP.replace("/lib/x86_64-linux-gnu/crt1.o", GAME_OBJ)
        c = mixed(self.rom[0x2E300:0x2E340], 64)
        built, program, variables = self.build({"gCrt": (0x402E20, c[:32], None)}, gnu_map=merged)
        self.vtake(bytearray(built), program, variables)
        self.assertEqual(self.verdicts(variables), {})
        self.assertEqual(variables.dropped.get("object unknown"), 1)

    def test_a_conker_stripped_of_its_locals_stops_the_tool(self):
        """objcopy --discard-all keeps the globals and drops each local: Names stops."""
        objcopy = shutil.which("objcopy")
        if objcopy is None:
            self.skipTest("no objcopy")
        built, *_ = self.build({"sLocal": (0x402800, mixed(self.rom[0x2E200:0x2E240], 64), "tables.c"),
                                "gTable": (0x402880, mixed(self.rom[0x2E300:0x2E340], 64), None)})
        folder = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, folder)
        (folder / "full").write_bytes(built)
        subprocess.run([objcopy, "--discard-all", folder / "full", folder / "conker"], check=True)
        (folder / "conker.map").write_text(GNU_MAP)
        with self.assertRaisesRegex(ValueError, "no local data symbols of game objects"):
            romvars.Names(folder / "conker", folder / "conker.map")

    def test_many_symbols_without_an_object_stop_the_tool(self):
        """A program whose data symbols the Linux conker does not hold (a conker of another tree, or partly stripped):
        more than 16 of them, and more than 1%, stop the tool instead of taking fewer variables. 16 do not."""
        src = self.rom[0x2E400:0x2E600]
        self.build({"sOther": (0x402A00, src[:64], "tables.c")})
        other = self.names
        for count, stops in ((16, False), (17, True)):
            with self.subTest(count):
                many = {f"sMany{i}": (0x402800 + 16 * i, src[16 * i:16 * i + 16], "tables.c") for i in range(count)}
                built, program, variables = self.build(many)
                self.assertNotIn("object unknown", variables.dropped)
                if stops:
                    with self.assertRaisesRegex(romtables.Stop, "no certain object or size"):
                        romvars.program_variables(program, built, other)
                else:
                    found = romvars.program_variables(program, built, other)
                    self.assertEqual(found.dropped["object unknown"], 16)

    def test_the_share_of_symbols_without_an_object(self):
        """With about 2,000 symbols, 1% is more than 16: 19 without an object pass, and 40 stop (5% would be 100)."""
        src = self.rom[0x2E400:0x2E600]
        self.build({"sOther": (0x402A00, src[:64], "tables.c")})
        other = self.names
        port = {f"sPort{i}": (0x402800, src[:16], "play_look.c") for i in range(1960)}
        for count, stops in ((19, False), (40, True)):
            with self.subTest(count):
                many = {f"sMany{i}": (0x402810, src[16:32], "tables.c") for i in range(count)}
                built, program, _ = self.build(port | many)
                if stops:
                    with self.assertRaisesRegex(romtables.Stop, r"^40 of \d+ data symbols .*more than 1% and 16"):
                        romvars.program_variables(program, built, other)
                else:
                    found = romvars.program_variables(program, built, other)
                    self.assertEqual(found.dropped["object unknown"], 19)

    def test_the_conker_comes_before_the_rule_of_port_sources(self):
        """The Linux conker holds port/src files too. What it knows of such a local counts first: the object, another
        size, or two objects. The rule of port_sources is only for a local that it does not hold."""
        self.build({"sOther": (0x402A00, self.rom[0x2E400:0x2E440], "tables.c")})
        names = self.names
        names.locals[("play_look.c", "sOne")] = {("a.o", 16)}
        names.locals[("play_look.c", "sTwo")] = {("a.o", 16), ("b.o", 16)}
        for name, size, answer in (("sOne", 16, ("a.o", None)), ("sOne", 8, (None, "size differs from conker")),
                                   ("sTwo", 16, (None, "object ambiguous")), ("sNone", 16, (None, "not a game object"))):
            with self.subTest(name=name, size=size):
                self.assertEqual(names.lookup(name, True, "play_look.c", size), answer)

    def test_a_tree_without_the_game_sources_stops_the_tool(self):
        """Without conker/src the tool cannot tell the port's own files. It stops with that reason."""
        folder = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, folder)
        self.addCleanup(romvars.port_sources.cache_clear)
        romvars.port_sources.cache_clear()
        with mock.patch.object(romvars, "__file__", str(folder / "port/package/romvars.py")), \
                self.assertRaisesRegex(romtables.Stop, "conker/src holds no file"):
            romvars.port_sources()

    def test_the_locals_of_port_sources_are_certain(self):
        """conker-play has locals of files that only port/src has (play_look.c). The Linux conker does not hold them, but
        they are certainly not the game's: they do not count as unknown. A name that conker/src has too does count,
        and so does a global, which has no file name."""
        names = romvars.port_sources()
        self.assertIn("play_look.c", names)
        self.assertFalse({"vi.c", "textqueue.c"} & names)
        src = self.rom[0x2E400:0x2E600]
        self.build({"sOther": (0x402A00, src[:64], "tables.c")})
        other = self.names
        for file, why in (("play_look.c", "not a game object"), ("vi.c", None), ("nowhere.c", None), (None, None)):
            with self.subTest(file):
                many = {f"sMany{i}": (0x402800 + 16 * i, src[16 * i:16 * i + 16], file) for i in range(17)}
                if why:
                    built, program, _ = self.build(many)
                    found = romvars.program_variables(program, built, other)
                    self.assertNotIn("object unknown", found.dropped)
                    self.assertGreaterEqual(found.dropped[why], 17)
                    self.assertFalse([v for v in found.items if v.name.startswith("sMany")])
                else:
                    with self.assertRaisesRegex(romtables.Stop, "no certain object or size"):
                        built, program, _ = self.build(many)
                        romvars.program_variables(program, built, other)

    def test_the_map_must_belong_to_the_conker(self):
        """A map that lists a symbol of a game object that the ELF does not hold there is of another program."""
        wrong = GNU_MAP + "                0x0000000000403010                gNotHere\n"
        with self.assertRaisesRegex(ValueError, "does not belong to"):
            self.build({"gTable": (0x402700, mixed(self.game_data[0x400:0x478], 120), None)}, gnu_map=wrong)

    def same_outside_map(self, data, built):
        lo, hi = romtables.map_range(data)
        self.assertEqual((data[:lo], data[hi:]), (built[:lo], built[hi:]))

    def release_is_clean(self, data, program):
        """The release search of the runs and of the string pass finds nothing in data."""
        good, bad = romtables.search(data, program, self.index)
        strings, _ = romtables.search_strings(data, program, self.sources, romtables.reference_scan(program, data))
        self.assertEqual((bad, strings), ([], []))

    def test_a_zeroed_string_makes_a_run_that_a_later_round_takes(self):
        """28 bytes that equal the ROM at 0x3C500, then a string that the string pass takes: set to zero, the string
        and the 28 bytes equal the ROM, which holds zero bytes there. The release image is searched again."""
        built = self.program(capacity=128, patch={0x402900: self.rom[0x3C500:0x3C51C] + TEXT_ROM + b"\0"})
        program, data = romtables.Program(built), bytearray(built)
        entries, *_, strings = romtables.take(data, program, self.index, self.sources)
        self.assertIn(0x291C, strings)
        self.assertIn((0x2900, 28, None, 0x3C500, 1), [(e[0], e[1], e[3], e[4], e[5]) for e in entries])
        self.release_is_clean(data, program)
        self.assertEqual(load(data, program, self.rom), len(entries))
        self.same_outside_map(data, built)

    def test_a_string_that_a_zeroed_variable_ends_is_taken(self):
        """A string without its own zero byte, just before a table that the variable pass takes: set to zero, the
        table ends the string. The release image is searched again, for strings too."""
        table = mixed(self.game_data[0x600:0x640], 64)
        built, program, variables = self.build({"gAfterText": (0x402A00, table, None)},
                                               patch={0x402A00 - len(TEXT_ROM) - 1: b"\0" + TEXT_ROM})
        data = bytearray(built)
        entries, *_, strings = self.vtake(data, program, variables)
        self.assertEqual(self.verdicts(variables), {"gAfterText": "taken"})
        late = [(e[0], e[1]) for e in entries if e[0] in variables.after]
        self.assertEqual(late, [(0x2A00 - len(TEXT_ROM), len(TEXT_ROM))])
        self.assertIn(late[0][0], strings)
        self.release_is_clean(data, program)
        self.assertEqual(load(data, program, self.rom), len(entries))
        self.same_outside_map(data, built)

    def test_a_stripped_conker_stops_the_tool(self):
        """A Linux conker without its symbol table (stripped) gives no game variable: the tool stops instead of taking
        none."""
        built, *_ = self.build({"gTable": (0x402700, mixed(self.game_data[0x400:0x478], 120), None)})
        folder = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, folder)
        stripped = bytearray(built)
        shoff, = struct.unpack_from("<Q", stripped, 0x28)
        shentsize, shnum = struct.unpack_from("<HH", stripped, 0x3A)
        for i in range(shnum):
            if struct.unpack_from("<I", stripped, shoff + i * shentsize + 4)[0] == 2:  # SHT_SYMTAB
                struct.pack_into("<I", stripped, shoff + i * shentsize + 4, 0)
        (folder / "conker").write_bytes(stripped)
        (folder / "conker.map").write_text(GNU_MAP)
        with self.assertRaisesRegex(ValueError, "no data symbols of game objects"):
            romvars.Names(folder / "conker", folder / "conker.map")

    def test_the_search_lists_what_the_variable_pass_would_take(self):
        """The search makes the program from its map and runs the pass on it: the built program lists the table, the
        release program nothing, and the program as the loader makes it is the built one."""
        table = mixed(self.game_data[0x400:0x478], 120)
        built, program, variables = self.build({"gTable": (0x402700, table, None)})
        scan = romtables.reference_scan(program, built)
        found, _ = romtables.search_variables(built, program, self.sources, scan, self.names)
        self.assertEqual(sum(e[1] for e in found), 120)
        data = bytearray(built)
        self.vtake(data, program, variables)
        found, rows = romtables.search_variables(data, program, self.sources, scan, self.names)
        self.assertEqual(found, [])
        self.assertEqual({v.name: verdict for v, verdict, *_ in rows.rows}, {"gTable": "earlier entries hold it"})
        made, _ = romtables.restore(data, program, self.sources)
        self.assertEqual(made[:romtables.find_map(data)], built[:romtables.find_map(data)])

    def test_the_runs_and_strings_stay_the_same(self):
        """The pass runs last: each entry of the runs and of the string pass is the same with it as without it, and
        the release program differs only in the variables' bytes and the map. The pass takes only the part of a
        variable that no run holds: gPart begins with the last 0x30 bytes of the game_data run at .rodata 0x100, then
        goes on as a table; gRun is that run."""
        texts = {0x4025A0: b"\0" + TEXT_ROM + b"\0", 0x4025C0: b"\0" + TEXT_DATA + b"\0"}
        table = mixed(self.game_data[0x400:0x478], 120)
        part = self.game_data[0x220:0x250] + mixed(self.game_data[0x250:0x280], 0x30)
        built, program, variables = self.build({"gTable": (0x402700, table, None)},
                                               symbols=[("gText", 0x4025A1, len(TEXT_ROM) + 1)],
                                               patch={0x402120: part})
        for a, b in texts.items():
            built[a - 0x400000:a - 0x400000 + len(b)] = b
        # .rodata 0x100 is of a port object in GNU_MAP: these two count as game variables here
        variables.items[:0] = [romvars.Variable("gRun", 0x402100, 0x2100, 0x50, GAME_OBJ),
                               romvars.Variable("gPart", 0x402120, 0x2120, 0x60, GAME_OBJ)]
        before, after = bytearray(built), bytearray(built)
        old, *_, old_strings = romtables.take(before, program, self.index, self.sources)
        new, *_, new_strings = self.vtake(after, program, variables)
        self.assertEqual([e for e in new if e[0] not in variables.offsets], old)
        self.assertEqual(old_strings, new_strings)
        self.assertTrue(old_strings)
        self.assertTrue(variables.offsets)
        rows = {v.name: (verdict, taken) for v, verdict, taken, *_ in variables.rows}
        end = max(e[0] + e[1] for e in old if e[0] <= 0x2120 < e[0] + e[1])
        self.assertTrue(0x2150 <= end < 0x2160)
        self.assertEqual(rows, {"gRun": ("earlier entries hold it", 0), "gPart": ("taken", 0x2180 - end),
                                "gTable": ("taken", 120)})
        self.taken(new, variables, end, 0x2180 - end)
        at = romtables.find_map(after)
        size = romtables.HEADER.size + romtables.STREAMS * romtables.STREAM.size + 128 * romtables.ENTRY.size
        mine = [(e[0], e[0] + e[1]) for e in new if e[0] in variables.offsets] + [(at, at + size)]
        for lo, hi in romtables.outside(0, len(after), mine):
            self.assertEqual(after[lo:hi], before[lo:hi])

    def test_the_check_program_and_the_release_program(self):
        table = mixed(self.game_data[0x400:0x478], 120)
        built, program, variables = self.build({"gTable": (0x402700, table, None)})
        data = bytearray(built)
        entries, *_ = self.vtake(data, program, variables, check=True)
        self.assertEqual(data[0x2700:0x2778], table)
        self.taken(entries, variables, 0x2700, 120)
        self.assertEqual(load(bytearray(data), program, self.rom), len(entries))

    def test_a_pe_program(self):
        """A PE program: the symbols and objects of its lld map, each size from the Linux conker's symbol of that
        object and name. A symbol that the Linux conker does not have is not a game variable."""
        table = mixed(self.game_data[0x400:0x478], 120)
        self.build({"gTable": (0x402700, table, None)})  # the Linux conker
        data, mapfile = self.pe_with(rdata_at={0x700: table, 0x800: table})
        mapfile.write_text(mapfile.read_text() + "".join(
            f"{a:08x} {n:08x}    16         {o}:(.rdata)\n" for a, n, o in (
                (0x2000, 0x700, "CMakeFiles/port.dir/home/x/port/src/data/inflate.c.obj"),
                (0x2700, 0x600, GAME_OBJ + "bj"))) + "00002700 00000000     0                 gTable\n"
            "00002800 00000000     0                 gUnknown\n")
        program = romtables.Program(data, mapfile)
        variables = romvars.program_variables(program, data, self.names, mapfile)
        self.assertEqual([(v.name, v.address, v.size) for v in variables.items], [("gTable", 0x80802700, 120)])
        self.assertEqual(variables.dropped["no size from conker"], 1)
        entries, *_ = self.vtake(data, program, variables)
        self.taken(entries, variables, 0x1F00, 120)
        self.assertEqual(data[0x1F00:0x1F78], bytes(120))
        self.assertEqual(data[0x2000:0x2078], table)  # gUnknown stays
        self.assertEqual(load(data, program, self.rom), len(entries))
        self.assertEqual(data[0x1F00:0x1F78], table)


class Layout(unittest.TestCase):
    def test_the_map_layout_equals_the_header(self):
        text = (PORT / "include/port/romtables.h").read_text()
        define = dict(re.findall(r"#define PORT_ROMTABLES_(\w+) (\S+)", text))
        self.assertEqual(define["MAGIC"], f'"{romtables.MAGIC.decode()}"')
        self.assertEqual(int(define["STREAMS"]), romtables.STREAMS)
        self.assertEqual(int(define["VERSION"]), romtables.VERSION)
        self.assertEqual((romtables.HEADER.size, romtables.STREAM.size, romtables.ENTRY.size), (48, 16, 24))
        self.assertEqual(romtables.MAX_RUN, 0x10000)
        self.assertIn("if (e.size == 0 || e.size > 0x10000)", (PORT / "src/data/romtables.c").read_text())

    def test_the_loader_stops_on_its_own_path(self):
        """No file of the loader calls port_fatal, and host_win32.c stops through port_romTablesFail when the option
        is on: some runs can still be zero then."""
        for name in "romtables.c", "romtables_fail.c", "romtables_main.c":
            self.assertNotIn("port_fatal(", (PORT / "src/data" / name).read_text(), name)
        text = (PORT / "src/platform/host_win32.c").read_text()
        self.assertRegex(text, r"#ifdef PORT_ROM_TABLES\n(.*\n){0,2}\s+port_romTablesFail\(\"cannot map %s")
        self.assertIn("_exit(2);", (PORT / "src/data/romtables_fail.c").read_text())

    def test_windows_maps_the_fixed_ranges_before_the_loader(self):
        """The six host_mapFixed calls of romtables_main.c come before the loader and equal those of main.c."""
        text = (PORT / "src/data/romtables_main.c").read_text()
        calls = re.findall(r"host_mapFixed\(.*\);", text)
        self.assertEqual(len(calls), 6)
        self.assertLess(text.rindex("host_mapFixed("), text.index("port_loadRomTables(rom)"))
        self.assertLess(text.index("#ifdef _WIN32"), text.index("host_mapFixed("))
        main = (PORT / "src/platform/main.c").read_text()
        block = main[main.index("#if defined(PORT_RT64_INPROC) && defined(_WIN32)"):main.index("port_gpuLoad()")]
        self.assertEqual(calls, re.findall(r"host_mapFixed\(.*\);", block))

    def test_the_rzip_base_of_the_layout(self):
        self.assertEqual(romtables.layout_base(), 0x42450)

    def test_the_window_is_16(self):
        self.assertEqual(romtables.WINDOW, 16)
        self.assertEqual(romtables.ALLOW, ("kMask", "kLenBase", "kLenExtra", "kDistBase", "kDistExtra"))

    def test_the_options(self):
        # --out and --search need the Linux conker and its map (the variable pass)
        g = ["--game-elf", "c", "--game-map", "m"]
        for args in (["--search", "--out", "o"] + g, ["--search", "--check"] + g, g, ["--out", "o"],
                     ["--out", "o", "--game-elf", "c"], ["--search"], ["--search", "--game-map", "m"],
                     ["--search", "--variables-report", "v"] + g):
            with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
                romtables.main(["p", "--rom", "r", "--extracted", "e"] + args)


if __name__ == "__main__":
    unittest.main()
