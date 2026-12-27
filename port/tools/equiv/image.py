"""The original code and data of the hand-written routines, as words at their N64 addresses.

Two sources, which must agree:

- The committed `.s` files of `conker/src` (always there, so the check runs without the ROM). Each instruction
  line of a `.text` section carries splat's comment `/* ROM-offset address word */`: the word is the ROM's own
  word at that address. A data line has the same comment, or none (`.word` in most `.rodata`): then it is
  placed from its label: an address name (`D_8009F6E0`) or `conker/symbol_addrs.us.txt`.
- The matching build's ELF, `conker/build/conker.us.elf` (needs the ROM and the build). The matching gate makes
  it byte-identical to the ROM. `from_elf` reads the same addresses from it, and test_equal_to_the_elf checks that
  every word and byte of the `.s` image equals the ELF's.
"""
import re
import struct
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
SRC = REPO / "conker" / "src"
ELF = REPO / "conker" / "build" / "conker.us.elf"
LINE = re.compile(r"/\*\s*[0-9A-F]+\s+([0-9A-F]{8})\s+([0-9A-F]{8})\s*\*/")
LABEL = re.compile(r"^(?:glabel|dlabel|\.globl)?\s*([A-Za-z_][\w.]*)(?::)?$")


def symbol_addrs():
    out = {}
    for line in (REPO / "conker" / "symbol_addrs.us.txt").read_text().splitlines():
        m = re.match(r"\s*(\w+)\s*=\s*(0x[0-9A-Fa-f]+)\s*;", line)
        if m:
            out[m.group(1)] = int(m.group(2), 16)
    return out


class Image:
    def __init__(self):
        self.code = {}  # address -> word
        self.data = {}  # address -> byte
        self.labels = {}  # name -> address (code labels and placed data labels)
        self.entries = set()  # the addresses of the glabels of .text: where a routine (or a part) starts

    def symbol(self, name):
        if name in self.labels:
            return self.labels[name]
        m = re.fullmatch(r"(?:D|L|\.L|func|jtbl)_?([0-9A-F]{8})(?:_\w+)?", name)
        if m:
            return int(m.group(1), 16)
        raise KeyError("no address for the symbol %s" % name)


def from_sources(root=SRC):
    """Every hand-written US .s file under root."""
    img = Image()
    syms = symbol_addrs()
    img.labels.update(syms)
    later = []
    for path in sorted(root.rglob("*.s")):
        if re.search(r"_(debug|ects|eu)\.s$", path.name):
            continue  # another version's copy of a file
        section, cursor, pending, entry = None, None, [], False
        for raw in path.read_text().splitlines():
            line = re.sub(r"/\*(?!\s*[0-9A-F]+\s+[0-9A-F]{8}\s+[0-9A-F]{8}\s*\*/).*?\*/", "", raw).strip()
            m = re.match(r"\.section\s+([.\w]+)", line)
            if m:
                section, cursor, pending, entry = m.group(1), None, [], False
                continue
            if section == ".text":
                m = LINE.search(line)
                if m:
                    addr = int(m.group(1), 16)
                    img.code[addr] = int(m.group(2), 16)
                    for name in pending:
                        img.labels.setdefault(name, addr)
                    if entry:
                        img.entries.add(addr)
                    pending, entry = [], False
                    continue
                m = re.match(r"^glabel\s+(\.?\w+)$", line)
                if m:
                    pending.append(m.group(1))
                    entry = True
                m = re.match(r"^(\.?\w+):$", line)
                if m:
                    pending.append(m.group(1))
                continue
            if section not in (".rodata", ".data"):
                continue
            m = re.match(r"/\*\s*[0-9A-F]+\s+([0-9A-F]{8})(?:\s+[0-9A-F]{8})?\s*\*/\s*(.*)$", raw.strip())
            if m:  # a data line with its address
                cursor = int(m.group(1), 16)
                line = re.sub(r"/\*.*?\*/", "", m.group(2)).strip()
            m = re.match(r"^(?:glabel|dlabel)\s+(\w+)$", line)
            if m:
                name = m.group(1)
                try:
                    cursor = img.symbol(name)
                    img.labels.setdefault(name, cursor)
                except KeyError:
                    cursor = None
                continue
            m = re.match(r"^\.(word|half|short|byte)\s+(.+)$", line)
            if m and cursor is not None:
                size = {"word": 4, "half": 2, "short": 2, "byte": 1}[m.group(1)]
                for v in m.group(2).split(","):
                    v = v.strip()
                    try:
                        n = int(v, 0)
                    except ValueError:  # a pointer to a label: resolved when every file is read
                        later.append((cursor, size, v))
                        n = 0
                    for i, b in enumerate((n & ((1 << (8 * size)) - 1)).to_bytes(size, "big")):
                        img.data[cursor + i] = b
                    cursor += size
            m = re.match(r"^\.balign\s+(\d+)$", line)
            if m and cursor is not None:
                a = int(m.group(1))
                cursor = (cursor + a - 1) // a * a
    for cursor, size, name in later:
        for i, b in enumerate(img.symbol(name).to_bytes(size, "big")):
            img.data[cursor + i] = b
    return img


class Elf:
    """The allocated sections of a big-endian ELF32 file."""

    def __init__(self, path):
        d = Path(path).read_bytes()
        if d[:4] != b"\x7fELF" or d[4] != 1 or d[5] != 2:
            raise ValueError("%s is not a big-endian ELF32 file" % path)
        shoff, = struct.unpack_from(">I", d, 0x20)
        shentsize, shnum = struct.unpack_from(">HH", d, 0x2E)
        self.sections = []
        for i in range(shnum):
            _, typ, flags, addr, off, size = struct.unpack_from(">IIIIII", d, shoff + i * shentsize)
            if flags & 2 and typ == 1 and size:  # SHF_ALLOC, SHT_PROGBITS
                self.sections.append((addr, d[off:off + size]))

    def byte(self, addr):
        for base, data in self.sections:
            if base <= addr < base + len(data):
                return data[addr - base]
        raise KeyError("%08X is not in the ELF" % addr)

    def word(self, addr):
        return int.from_bytes(bytes(self.byte(addr + i) for i in range(4)), "big")


def from_elf(path=ELF, sources=None):
    """The image of the .s files, with each word and byte read from the ELF instead."""
    src = sources or from_sources()
    elf = Elf(path)
    img = Image()
    img.labels = dict(src.labels)
    img.entries = set(src.entries)
    img.code = {a: elf.word(a) for a in src.code}
    img.data = {a: elf.byte(a) for a in src.data}
    return img


def default_image():
    """The ELF's words when the build exists (CONKER_EQUIV_SOURCE=s forces the .s files), else the .s files'."""
    import os
    if os.environ.get("CONKER_EQUIV_SOURCE") != "s" and ELF.exists():
        return from_elf(), "elf"
    return from_sources(), "s"
