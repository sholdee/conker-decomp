#!/usr/bin/env python3
"""Check that Linux release programs run on the oldest Linux systems that v1 supports.

    symcheck.py check FILE...           check 64-bit ELF files against abi.tsv; status 1 on any failure
    symcheck.py record TARGET LIB...    print the abi.tsv rows of TARGET from its libraries' version definitions

The dynamic loader refuses a program that needs a symbol version that the system's library does not define, for
example GLIBC_2.38 on a system with glibc 2.35. check reads each file's needed libraries (DT_NEEDED) and its needed
versions (the GNU version needs). Each needed library must be named in abi.tsv, as bundled (it ships in the package)
or as host (each target system has it). Each needed version must be defined by that library on every target of
abi.tsv. A library without version rows in abi.tsv must not be asked for a version.
record makes the version rows of a target from copies of its libraries (the targets' libraries are listed in
abi.tsv's header). The ELF reading is done here, so the check runs without binutils.

The needs are read as the dynamic loader reads them, for files that a linker made: the dynamic array of the
PT_DYNAMIC segment, and DT_STRTAB, DT_STRSZ, DT_VERNEED, DT_VERNEEDNUM and DT_VERDEF at their addresses in the PT_LOAD
segments. The section headers are only a cross-check: the dynamic, string table and version sections must sit at the
addresses and offsets that the dynamic array names, with the same sizes and counts. A file where they disagree is
refused. The version tables are walked as the loader walks them, by their next fields up to 0, and a chain whose
length differs from its count is refused, as is a version need whose hash is not the ELF hash of its name. PT_LOAD
segments must be in ascending order, must not overlap, and must not share a page with a different file mapping.
DT_VERSYM must not appear twice, and its section must be at its address. A program's interpreter (PT_INTERP) must be
/lib64/ld-linux-x86-64.so.2.
symcheck is the fast first check. A crafted file can still show it other bytes than the loader maps. The final word
is loader.sh: the release build runs the real loader of the pinned Ubuntu 22.04 image on each program.
"""
import struct
import sys
from pathlib import Path

TABLE = Path(__file__).with_name("abi.tsv")
EM_X86_64 = 62
PT_LOAD = 1
PT_DYNAMIC = 2
PT_INTERP = 3
INTERPRETER = b"/lib64/ld-linux-x86-64.so.2\0"
SHT_STRTAB = 3
SHT_DYNAMIC = 6
SHT_NOBITS = 8
SHT_GNU_VERDEF = 0x6FFFFFFD
SHT_GNU_VERNEED = 0x6FFFFFFE
SHT_GNU_VERSYM = 0x6FFFFFFF
DT_NULL = 0
DT_NEEDED = 1
DT_STRTAB = 5
DT_STRSZ = 10
DT_VERSYM = 0x6FFFFFF0
DT_VERDEF = 0x6FFFFFFC
DT_VERDEFNUM = 0x6FFFFFFD
DT_VERNEED = 0x6FFFFFFE
DT_VERNEEDNUM = 0x6FFFFFFF
# Tags that may appear once only. A second copy could show the check one table and the loader another.
SINGLE = (DT_STRTAB, DT_STRSZ, DT_VERSYM, DT_VERDEF, DT_VERDEFNUM, DT_VERNEED, DT_VERNEEDNUM)


PAGE = 0x1000


class ElfError(Exception):
    pass


def elf_hash(name):
    """The ELF hash (System V ABI) of a name in bytes, as vna_hash holds it."""
    h = 0
    for c in name:
        h = ((h << 4) + c) & 0xFFFFFFFF
        h ^= (h & 0xF0000000) >> 24
        h &= 0x0FFFFFFF
    return h


class Section:
    def __init__(self, index, kind, addr, offset, size, link, info):
        self.index, self.kind, self.addr, self.offset, self.size, self.link, self.info = (
            index, kind, addr, offset, size, link, info)


class Elf:
    """The dynamic linking data of a little-endian x86-64 ELF program or library, as the dynamic loader reads it."""

    def __init__(self, path):
        self.path = Path(path)
        self.data = self.path.read_bytes()
        d = self.data
        if len(d) < 64 or d[:4] != b"\x7fELF":
            raise ElfError(f"{path}: not an ELF file")
        if d[4] != 2 or d[5] != 1:
            raise ElfError(f"{path}: not a little-endian 64-bit ELF file")
        kind, machine = struct.unpack_from("<HH", d, 0x10)
        if kind not in (2, 3) or machine != EM_X86_64:
            raise ElfError(f"{path}: not an x86-64 program or library (type {kind}, machine {machine})")
        self.sections = self._read_sections()
        self.loads, segment = self._read_segments()
        self.tags = self._read_dynamic(segment)
        values = {}
        for tag, value in self.tags:
            if tag in SINGLE and tag in values:
                raise ElfError(f"{path}: dynamic tag {tag:#x} appears twice")
            values.setdefault(tag, value)
        self.values = values
        self._needed = [self.string(value) for tag, value in self.tags if tag == DT_NEEDED]
        self._needs = self._read_needs()
        self._definitions = self._read_definitions()
        self._cross_check(segment)

    def fail(self, message):
        raise ElfError(f"{self.path}: {message}")

    def _read_sections(self):
        """The section headers, or [] for a file without them. Extended numbering: with 0xFF00 sections or more,
        e_shnum is 0 and section 0's sh_size holds the count."""
        d = self.data
        shoff, = struct.unpack_from("<Q", d, 0x28)
        shentsize, shnum = struct.unpack_from("<HH", d, 0x3A)
        if shoff == 0:
            return []
        if shentsize != 64 or shoff + 64 > len(d):
            self.fail("the section headers lie outside the file")
        if shnum == 0:
            shnum, = struct.unpack_from("<Q", d, shoff + 0x20)
        if shnum == 0 or shoff + shnum * 64 > len(d):
            self.fail("the section headers lie outside the file")
        sections = []
        for i in range(shnum):
            _, kind, _, addr, offset, size, link, info, _, _ = struct.unpack_from("<IIQQQQIIQQ", d, shoff + i * 64)
            if kind != SHT_NOBITS and offset + size > len(d):
                self.fail(f"section {i} lies outside the file")
            sections.append(Section(i, kind, addr, offset, size, link, info))
        return sections

    def _read_segments(self):
        """The PT_LOAD segments as (address, offset, file size), and the one PT_DYNAMIC segment or None."""
        d = self.data
        phoff, = struct.unpack_from("<Q", d, 0x20)
        phentsize, phnum = struct.unpack_from("<HH", d, 0x36)
        if phnum == 0xFFFF:  # PN_XNUM: the count is in section 0's sh_info.
            phnum = self.sections[0].info if self.sections else 0
            if phnum == 0:
                self.fail("e_phnum is PN_XNUM, but section 0 gives no count")
        if phnum == 0:
            self.fail("no program headers")
        if phentsize != 56 or phoff + phnum * 56 > len(d):
            self.fail("the program headers lie outside the file")
        loads, dynamic = [], []
        end = 0
        previous = None
        interpreters = 0
        for i in range(phnum):
            kind, _, offset, addr, _, filesz, memsz, _ = struct.unpack_from("<IIQQQQQQ", d, phoff + i * 56)
            if kind == PT_LOAD:
                if offset + filesz > len(d) or filesz > memsz:
                    self.fail(f"program header {i} lies outside the file")
                # The loader maps the PT_LOAD segments in ascending order. Overlapping segments could show the
                # check other bytes at an address than the loader maps there.
                if addr < end:
                    self.fail(f"PT_LOAD segment {i} overlaps or is out of order")
                # The loader maps whole pages. A segment that starts in the last page of the one before, with
                # another file mapping (address minus offset), replaces that page's bytes in memory.
                if previous is not None and addr // PAGE * PAGE < -(-end // PAGE) * PAGE and addr - offset != previous:
                    self.fail(f"PT_LOAD segment {i} shares a page with the one before, with another file mapping")
                previous = addr - offset
                end = addr + memsz
                loads.append((addr, offset, filesz))
            elif kind == PT_DYNAMIC:
                dynamic.append((addr, offset, filesz))
            elif kind == PT_INTERP:
                # The program's dynamic loader. Ubuntu 22.04 and Debian 12 run x86-64 programs with this one only.
                interpreters += 1
                if interpreters > 1 or d[offset:offset + filesz] != INTERPRETER:
                    self.fail(f"program header {i} names another interpreter than {INTERPRETER[:-1].decode()}")
        if len(dynamic) > 1:
            self.fail(f"{len(dynamic)} PT_DYNAMIC segments")
        return loads, (dynamic[0] if dynamic else None)

    def offset(self, addr, size):
        """The file offset of SIZE bytes at the address ADDR, inside one PT_LOAD segment's file bytes."""
        for start, offset, filesz in self.loads:
            if start <= addr and addr + size <= start + filesz:
                return offset + addr - start
        self.fail(f"{size} bytes at address {addr:#x} are not in the file part of a PT_LOAD segment")

    def _read_dynamic(self, segment):
        """The (tag, value) pairs of the dynamic array, up to DT_NULL. A file without PT_DYNAMIC has none."""
        if segment is None:
            return []
        addr, offset, filesz = segment
        if self.offset(addr, filesz) != offset:
            self.fail("PT_DYNAMIC's offset is not the file offset of its address")
        tags = []
        for pos in range(offset, offset + filesz - 15, 16):
            tag, value = struct.unpack_from("<qQ", self.data, pos)
            if tag == DT_NULL:
                return tags
            tags.append((tag, value))
        self.fail("the dynamic array has no DT_NULL")

    def string(self, offset):
        """A string of the dynamic string table (DT_STRTAB, DT_STRSZ)."""
        if DT_STRTAB not in self.values or DT_STRSZ not in self.values:
            self.fail("no DT_STRTAB or DT_STRSZ")
        size = self.values[DT_STRSZ]
        start = self.offset(self.values[DT_STRTAB], size)
        if offset >= size:
            self.fail(f"string offset {offset} outside the dynamic string table")
        end = self.data.find(b"\0", start + offset, start + size)
        if end < 0:
            self.fail("unterminated string")
        return self.data[start + offset:end].decode()

    def _chain(self, addr, layout, count, what):
        """The records of a version chain at ADDR, as the loader walks it: by the next field (the last field of
        LAYOUT) up to a 0. The loader does not stop at the count, so a chain whose length is not COUNT is refused:
        records past the count would be needs that a check by count does not see. Yields (fields, address)."""
        size = struct.calcsize(layout)
        seen = 0
        while True:
            fields = struct.unpack_from(layout, self.data, self.offset(addr, size))
            seen += 1
            yield fields, addr
            if not fields[-1]:
                break
            addr += fields[-1]  # unsigned and not 0, so the walk moves on and ends at the segment's end
        if seen != count:
            self.fail(f"{what} has {seen} records in its chain, but its count is {count}")

    def _entries(self, tag, count_tag, layout):
        """The entries of a version table (needs or definitions) at the address of TAG."""
        if tag not in self.values:
            return
        if not self.values.get(count_tag):
            self.fail(f"dynamic tag {tag:#x} without a count")
        for fields, addr in self._chain(self.values[tag], layout, self.values[count_tag], f"dynamic tag {tag:#x}"):
            if fields[0] != 1:
                self.fail(f"version table entry of version {fields[0]}")
            yield fields, addr

    def _read_needs(self):
        needs = {}
        for (_, count, file_name, aux, _), addr in self._entries(DT_VERNEED, DT_VERNEEDNUM, "<HHIII"):
            library = needs.setdefault(self.string(file_name), set())
            if not count:
                self.fail(f"the version needs of {self.string(file_name)} have no records")
            for (hash_, _, _, name, _), _ in self._chain(addr + aux, "<IHHII", count, "a version needs entry"):
                # The loader matches a version by its hash and its name.
                if hash_ != elf_hash(self.string(name).encode()):
                    self.fail(f"the version need {self.string(name)} has a hash that is not its name's")
                library.add(self.string(name))
        return needs

    def _read_definitions(self):
        names = []
        for (_, flags, _, count, _, aux, _), addr in self._entries(DT_VERDEF, DT_VERDEFNUM, "<HHHHIII"):
            if count and not flags & 1:  # VER_FLG_BASE names the file itself.
                name, = struct.unpack_from("<I", self.data, self.offset(addr + aux, 8))
                names.append(self.string(name))
        return names

    def _cross_check(self, segment):
        """The section headers must describe the same tables as the dynamic array."""
        if not self.sections:
            return
        def of_type(kind):
            return [s for s in self.sections if s.kind == kind]
        dynamic = of_type(SHT_DYNAMIC)
        if segment is None:
            if dynamic:
                self.fail("a dynamic section without a PT_DYNAMIC segment")
            return
        if len(dynamic) != 1:
            self.fail(f"{len(dynamic)} dynamic sections for one PT_DYNAMIC segment")
        dyn = dynamic[0]
        addr, offset, _ = segment
        if (dyn.addr, dyn.offset) != (addr, offset):
            self.fail("the dynamic section is not at PT_DYNAMIC's address and offset")
        if not 0 < dyn.link < len(self.sections):
            self.fail("the dynamic section links no string table")
        strtab = self.sections[dyn.link]
        if self.values.get(DT_STRTAB) is not None and (
                strtab.kind != SHT_STRTAB or strtab.addr != self.values[DT_STRTAB]
                or strtab.offset != self.offset(self.values[DT_STRTAB], 0) or strtab.size != self.values.get(DT_STRSZ)):
            self.fail("the dynamic section's string table is not the one at DT_STRTAB with DT_STRSZ bytes")
        for kind, tag, count_tag in ((SHT_GNU_VERNEED, DT_VERNEED, DT_VERNEEDNUM),
                                     (SHT_GNU_VERDEF, DT_VERDEF, DT_VERDEFNUM), (SHT_GNU_VERSYM, DT_VERSYM, None)):
            found = of_type(kind)
            if len(found) != (tag in self.values):
                self.fail(f"{len(found)} sections of type {kind:#x}, dynamic tag {tag:#x} "
                          f"{'present' if tag in self.values else 'absent'}")
            if not found:
                continue
            section = found[0]
            where = self.values[tag]
            if (section.addr != where or section.offset != self.offset(where, 0)
                    or (count_tag and section.info != self.values.get(count_tag))
                    or (count_tag and section.link != dyn.link)):
                self.fail(f"the section of type {kind:#x} disagrees with dynamic tag {tag:#x}")

    def needed(self):
        """The DT_NEEDED names, in order."""
        return list(self._needed)

    def version_needs(self):
        """{library: set of version names} from the version needs."""
        return {library: set(names) for library, names in self._needs.items()}

    def version_definitions(self):
        """The version names that the file defines, without the file's own name (the base definition)."""
        return list(self._definitions)


def version_key(name):
    """GLIBC_2.35 -> ("GLIBC_", (2, 35)), for sorting. A name without a number sorts first in its prefix."""
    head = name.rstrip("0123456789.")
    tail = name[len(head):]
    numbers = tuple(int(x) for x in tail.split(".") if x) if tail else ()
    return head, numbers


def read_table(path=TABLE):
    """(bundled, host, {target: {library: set of versions}}) from abi.tsv."""
    bundled, host, targets = set(), set(), {}
    for number, line in enumerate(path.read_text().splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        fields = line.split("\t")
        if fields[0] in ("bundled", "host") and len(fields) == 2:
            (bundled if fields[0] == "bundled" else host).add(fields[1])
        elif fields[0] == "versions" and len(fields) == 4:
            targets.setdefault(fields[1], {})[fields[2]] = set(fields[3].split(","))
        else:
            raise SystemExit(f"{path}:{number}: not a row of abi.tsv")
    if not targets:
        raise SystemExit(f"{path}: no version rows")
    return bundled, host, targets


def check(paths, table):
    """Print one block for each file. Returns the number of failures."""
    bundled, host, targets = table
    failures = 0
    for path in paths:
        try:
            elf = Elf(path)
            needed, needs = elf.needed(), elf.version_needs()
        except (OSError, ElfError, struct.error, ValueError) as exc:
            print(f"{path}: FAIL: {exc}")
            failures += 1
            continue
        problems = []
        for library in needed:
            if library not in bundled and library not in host:
                problems.append(f"needs {library}, which is neither bundled nor on the host list")
        for library in sorted(needs):
            if library not in needed:
                problems.append(f"has version needs of {library}, which is not a needed library")
            for target in sorted(targets):
                defined = targets[target].get(library)
                missing = sorted(needs[library] - (defined or set()), key=version_key)
                if missing:
                    where = "has no version rows" if defined is None else "does not define"
                    problems.append(f"{target}: {library} {where} {', '.join(missing)}")
        highest = []
        for library in sorted(needs):
            groups = {}
            for name in needs[library]:
                head, numbers = version_key(name)
                groups[head] = max(groups.get(head, (numbers, name)), (numbers, name))
            highest.append(f"{library} " + " ".join(groups[h][1] for h in sorted(groups)))
        status = "FAIL" if problems else "PASS"
        print(f"{path}: {status}: needs {', '.join(needed) or 'no library'}")
        for line in highest:
            print(f"    highest {line}")
        for problem in problems:
            print(f"    {problem}")
        failures += bool(problems)
    print(f"symcheck: {len(paths) - failures} of {len(paths)} files PASS on {', '.join(sorted(targets))}")
    return failures


def record(target, libraries):
    for path in libraries:
        names = sorted(set(Elf(path).version_definitions()), key=version_key)
        print(f"versions\t{target}\t{Path(path).name}\t{','.join(names)}")


def main(argv):
    if len(argv) >= 2 and argv[0] == "check":
        return 1 if check(argv[1:], read_table()) else 0
    if len(argv) >= 3 and argv[0] == "record":
        record(argv[1], argv[2:])
        return 0
    print(__doc__.split("\n\n")[1], file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
