#!/usr/bin/env python3
"""Tests of tools/objdiff_config.py: which extracted data objects it leaves out of the objdiff report, and the
sections of the link map that it reads.

    python3 tools/test_objdiff_config.py

They need no build and no ROM. An extracted asset or piece of padding gets no unit, by the rule of the data
figures (progress.set_aside, tested here too); the data that no object owns keeps its unit, as do C and
hand-written asm. A section that the link discards is emptied in the copies.
"""
import contextlib
import io
import struct
import sys
import unittest
from pathlib import Path
from unittest import mock

import yaml

sys.path.insert(0, str(Path(__file__).resolve().parent))
import objdiff_config as oc  # noqa: E402
import progress  # noqa: E402

REPO = Path(__file__).resolve().parent.parent


def size(ver, key):
    """The listed size of an asset or padding key."""
    return {**progress.ASSET_DATA[ver], **progress.PADDING_DATA[ver]}[key][0]


class LeftOut(unittest.TestCase):
    def test_us(self):
        cases = {
            "build/asm/data/2293F0.data.s.o": (0x1000, "asset"),          # font texture
            "build/asm/data/242F30.rodata.s.o": (0xC60, "asset"),         # resource manifest lists and names
            "build/asm/data/24CAC8.rodata.s.o": (8, "padding"),           # end of the actoremitter unit's .rodata
            "build/asm/data/bss_8003BC28.bss.s.o": (8, "padding"),        # the scheduler unit's .bss
            "build/asm/data/22CFF0.rodata.s.o": (0x10, None),             # no object owns it: stays, unmatched
            "build/asm/data/bss_80035510.bss.s.o": (0x400, None),
            "build/src/game/Effects/PipeExplode/pipeexplode.c.o": (0x1000, None),
            "build/asm/header.s.o": (0x40, None),
        }
        for obj, (n, kind) in cases.items():
            self.assertEqual(oc.left_out(obj, "build", "us", n), kind, obj)

    def test_eu_uses_its_own_positions(self):
        # EU's extracted data is in asm/eu/data
        self.assertEqual(oc.left_out("build/eu/asm/eu/data/229F40.data.s.o", "build/eu", "eu", 0x1000), "asset")
        self.assertEqual(oc.left_out("build/eu/asm/eu/data/bss_8003BFC8.bss.s.o", "build/eu", "eu", 8), "padding")
        self.assertIsNone(oc.left_out("build/eu/asm/eu/data/22DB50.rodata.s.o", "build/eu", "eu", 0x10))
        self.assertIsNone(oc.left_out("build/eu/asm/eu/data/2293F0.data.s.o", "build/eu", "eu", 0x1000))  # US position

    def test_debug_uses_its_own_positions(self):
        # debug's extracted data is in asm/debug/data; its manifest slice is 0xC44 bytes, not US's 0xC60
        d = ("build/debug", "debug")
        self.assertEqual(oc.left_out("build/debug/asm/debug/data/21AFC0.data.s.o", *d, 0x1000), "asset")
        self.assertEqual(oc.left_out("build/debug/asm/debug/data/23553C.rodata.s.o", *d, 0xC44), "asset")
        self.assertEqual(oc.left_out("build/debug/asm/debug/data/23F1F8.rodata.s.o", *d, 8), "padding")
        self.assertIsNone(oc.left_out("build/debug/asm/debug/data/21EBE0.rodata.s.o", *d, 0x10))  # no owner: stays
        self.assertIsNone(oc.left_out("build/debug/asm/debug/data/2293F0.data.s.o", *d, 0x1000))  # US position

    def test_bss_address_is_not_a_rom_start(self):
        # an asset is .data/.rodata by ROM start; a .bss file with that number is not one
        self.assertIsNone(oc.left_out("build/asm/data/bss_2293F0.bss.s.o", "build", "us", 0x1000))

    def test_bss_prefix_exactly_with_bss_suffix(self):
        # bss_ goes with .bss and only with it: any other mix is no extracted data name, so it keeps its unit
        # (and keep_units then fails for the key that no object has)
        for obj in ("build/asm/data/bss_24CAC8.rodata.s.o", "build/asm/data/bss_2293F0.data.s.o",
                    "build/asm/data/8003BC28.bss.s.o", "build/asm/data/bss_8003BC28.rodata.s.o"):
            self.assertIsNone(oc.extracted_key(obj, "build"), obj)
            self.assertIsNone(oc.left_out(obj, "build", "us", 8), obj)
        self.assertEqual(oc.extracted_key("build/asm/data/bss_8003BC28.bss.s.o", "build"), (0x8003BC28, True))
        self.assertEqual(oc.extracted_key("build/asm/data/24CAC8.rodata.s.o", "build"), (0x24CAC8, False))
        self.assertEqual(oc.extracted_key("build/asm/data/2293F0.data.s.o", "build"), (0x2293F0, False))

    def test_size_must_be_the_listed_one(self):
        # a yaml that splits or merges a piece changes its size: the figures would count the wrong bytes
        with self.assertRaises(SystemExit) as e:
            oc.left_out("build/asm/data/2293F0.data.s.o", "build", "us", 0x800)
        self.assertIn("0x800 bytes, not 0x1000", str(e.exception))
        with self.assertRaises(SystemExit):
            oc.left_out("build/asm/data/bss_8003BC28.bss.s.o", "build", "us", 0x10)
        with self.assertRaises(ValueError):
            progress.set_aside("eu", 0x25ADB0, 0x10)
        self.assertIsNone(progress.set_aside("us", 0x22CFF0, 0x12345))  # not listed: any size

    def test_every_key_names_an_extracted_entry(self):
        """Each asset and padding position of progress.py is an unnamed data entry of the committed yaml (the
        file name that objdiff_config.py reads), so no left-out piece is missed by a stale position."""
        for ver in ("us", "eu", "debug"):
            y = yaml.safe_load((REPO / "conker" / f"conker.{ver}.yaml").read_text())
            starts, vrams = set(), set()
            for s in y["segments"]:
                for e in (s.get("subsegments", []) if isinstance(s, dict) else []):
                    if isinstance(e, dict) and e.get("type") == "bss" and str(e.get("name", "")).startswith("bss_"):
                        vrams.add(e["vram"])
                    elif isinstance(e, list) and len(e) == 2 and e[1] in ("data", "rodata"):
                        starts.add(e[0])
            for key in progress.ASSET_DATA[ver]:
                self.assertIn(key, starts, f"{ver} asset 0x{key:X}")
            for key in progress.PADDING_DATA[ver]:
                self.assertIn(key, vrams if key >= 0x80000000 else starts, f"{ver} padding 0x{key:X}")


def us_objects():
    """The linked US objects of every asset and padding key, with their sizes, and two that keep a unit."""
    objs = [("build/src/game/Effects/PipeExplode/pipeexplode.c.o", "game", 0x1000),
            ("build/asm/data/22CFF0.rodata.s.o", "game", 0x10)]
    for key in progress.ASSET_DATA["us"]:
        objs.append((f"build/asm/data/{key:X}.data.s.o", "game", size("us", key)))
    for key in progress.PADDING_DATA["us"]:
        name = f"bss_{key:X}.bss" if key >= 0x80000000 else f"{key:X}.rodata"
        objs.append((f"build/asm/data/{name}.s.o", "game", size("us", key)))
    return objs


def quiet(f, *args):
    with contextlib.redirect_stdout(io.StringIO()):
        return f(*args)


class KeepUnits(unittest.TestCase):
    def test_every_key_matched(self):
        kept = quiet(oc.keep_units, us_objects(), "build", "us")
        self.assertEqual([k[0] for k in kept], ["build/src/game/Effects/PipeExplode/pipeexplode.c.o",
                                                "build/asm/data/22CFF0.rodata.s.o"])

    def test_a_key_that_no_object_has_fails(self):
        objs = [o for o in us_objects() if "24CAC8" not in o[0]]
        with self.assertRaises(SystemExit) as e:
            quiet(oc.keep_units, objs, "build", "us")
        self.assertIn("0x24CAC8", str(e.exception))
        # a misnamed object (bss_ with .rodata) is no extracted data name: its key is missing too
        objs.append(("build/asm/data/bss_24CAC8.rodata.s.o", "game", 8))
        with self.assertRaises(SystemExit):
            quiet(oc.keep_units, objs, "build", "us")

    def test_two_objects_with_one_key_fail(self):
        objs = us_objects() + [("build/asm/data/2293F0.rodata.s.o", "game", 0x1000)]
        with self.assertRaises(SystemExit) as e:
            quiet(oc.keep_units, objs, "build", "us")
        self.assertIn("both have the key 0x2293F0", str(e.exception))

    def test_version_without_tables(self):
        # ECTS lists no assets or padding: nothing is left out, nothing is required
        objs = [("build/ects/asm/ects/data/2293F0.data.s.o", "game", 0x1000)]
        self.assertEqual(quiet(oc.keep_units, objs, "build/ects", "ects"), objs)


MAP = """\
Archive member included to satisfy reference by file (symbol)

Discarded input sections

 .text          0x00000000        0x0 build/eu/asm/eu/header.s.o
 .reginfo       0x00000000       0x18 build/eu/asm/eu/header.s.o
 .MIPS.abiflags
                0x00000000       0x18 build/eu/asm/eu/header.s.o
 .bss           0x00000000       0x10 build/eu/src/libultra/audio/n_synthesizer.c.o
 .mdebug        0x00000000    0x32bf0 build/eu/src/libultra/audio/n_synthesizer.c.o

Memory Configuration

Name             Origin             Length             Attributes
*default*        0x00000000         0xffffffff

Linker script and memory map

.init           0x80000400     0x1000
 build/eu/src/libultra/audio/n_synthesizer.c.o(.text)
 .text          0x10019150      0xc50 build/eu/src/libultra/audio/n_synthesizer.c.o
.init_data      0x8002c000      0x100
 .rodata        0x8002cab0       0x10 build/eu/src/libultra/audio/n_synthesizer.c.o
 .data          0x800290d0     0x1a00 build/eu/asm/eu/data/29400.data.s.o
 .bss           0x00000000        0x0 build/eu/asm/eu/data/29400.data.s.o
.init_data_bss  0x8003b000      0x100
 .bss           0x8003bfc8        0x8 build/eu/asm/eu/data/bss_8003BFC8.bss.s.o
.rzip           0x0                0x10
 .data          0x00000000       0x10 build/eu/asm/eu/rzip.s.o

/DISCARD/
 *(*)
"""


class Map(unittest.TestCase):
    def setUp(self):
        import tempfile
        self.tmp = tempfile.TemporaryDirectory()
        self.path = Path(self.tmp.name) / "conker.eu.map"
        self.path.write_text(MAP)

    def tearDown(self):
        self.tmp.cleanup()

    def test_linked_objects_and_sizes(self):
        # the discarded .bss is not linked: n_synthesizer's size is its .text and .rodata
        self.assertEqual(oc.linked_objects(self.path), [
            ("build/eu/src/libultra/audio/n_synthesizer.c.o", "init", 0xC50 + 0x10),
            ("build/eu/asm/eu/data/29400.data.s.o", "init", 0x1A00),
            ("build/eu/asm/eu/data/bss_8003BFC8.bss.s.o", "init", 8),
        ])

    def test_debug_basespawns_section_is_debugger(self):
        # debug's .basespawns output section follows the debugger's: its object is debugger data
        self.path.write_text("Linker script and memory map\n\n"
                             ".debugger       0x16000000     0xff70 load address 0x00248510\n"
                             " .text          0x16000000       0x40 build/debug/src/debugger/A/a.c.o\n"
                             ".basespawns     0x16010f70      0x3f0 load address 0x00258480\n"
                             " .rodata        0x16010f70      0x3f0 build/debug/src/debugger/Level/BaseSpawns/basespawns.c.o\n"
                             ".rzip           0x0                0x10\n"
                             " .data          0x00000000       0x10 build/debug/asm/debug/rzip.s.o\n")
        self.assertEqual(oc.linked_objects(self.path), [
            ("build/debug/src/debugger/A/a.c.o", "debugger", 0x40),
            ("build/debug/src/debugger/Level/BaseSpawns/basespawns.c.o", "debugger", 0x3F0),
        ])

    def test_discarded_sections(self):
        self.assertEqual(oc.discarded_sections(self.path), {
            "build/eu/asm/eu/header.s.o": {".reginfo": 0x18, ".MIPS.abiflags": 0x18},
            "build/eu/src/libultra/audio/n_synthesizer.c.o": {".bss": 0x10, ".mdebug": 0x32BF0},
        })


def elf(sections):
    """A big-endian ELF32 object with the given sections [(name, sh_type, sh_flags, size)] and a .shstrtab."""
    names = b"\0" + b"".join(n.encode() + b"\0" for n, *_ in sections) + b".shstrtab\0"
    shoff = 0x34 + len(names) + (-len(names) % 4)
    hdr = bytearray(0x34)
    hdr[:4] = b"\x7fELF"
    struct.pack_into(">I", hdr, 0x20, shoff)
    struct.pack_into(">HHH", hdr, 0x2E, 40, len(sections) + 2, len(sections) + 1)
    body = bytearray(hdr + names + bytes(shoff - 0x34 - len(names)))
    body += bytes(40)  # the null section
    pos = 1
    for name, sh_type, flags, sz in sections:
        body += struct.pack(">10I", pos, sh_type, flags, 0, 0, sz, 0, 0, 16, 0)
        pos += len(name) + 1
    body += struct.pack(">10I", pos, 3, 0, 0, 0x34, len(names), 0, 0, 1, 0)
    return body


class DropSections(unittest.TestCase):
    SECTIONS = [(".text", oc.SHT_PROGBITS, 0x6, 0xC50), (".bss", oc.SHT_NOBITS, 0x3, 0x10),
                (".reginfo", 0x70000006, 0x2, 0x18), (".mdebug", 0x70000005, 0, 0x100)]

    def sizes(self, data):
        return {n: sz for n, _, _, _, sz in oc.elf_sections(data) if n}

    def test_discarded_bss_emptied(self):
        data = elf(self.SECTIONS)
        cut = oc.drop_sections(data, {".bss": 0x10, ".reginfo": 0x18, ".mdebug": 0x100})
        self.assertEqual(cut, [(".bss", 0x10)])  # not .reginfo or .mdebug: the report does not count them
        self.assertEqual(self.sizes(data), {".text": 0xC50, ".bss": 0, ".reginfo": 0x18, ".mdebug": 0x100,
                                            ".shstrtab": self.sizes(elf(self.SECTIONS))[".shstrtab"]})

    def test_nothing_discarded(self):
        data = elf(self.SECTIONS)
        self.assertEqual(oc.drop_sections(data, {}), [])
        self.assertEqual(data, elf(self.SECTIONS))

    def test_size_disagrees_with_map(self):
        with self.assertRaises(SystemExit):
            oc.drop_sections(elf(self.SECTIONS), {".bss": 0x20})


def elf_with_symbols(symbols):
    """A big-endian ELF32 object: .text (0x40 bytes), .data (0x20), .rel.data (one relocation of .data), .symtab
    with `symbols` [(name, value, size, STT type, section index)] and its .strtab, and .shstrtab."""
    strtab = b"\0" + b"".join(n.encode() + b"\0" for n, *_ in symbols)
    symtab = bytes(16) + b"".join(struct.pack(">IIIBBH", 1 + sum(len(m) + 1 for m, *_ in symbols[:k]), v, sz,
                                              0x10 | typ, 0, shndx)
                                  for k, (_, v, sz, typ, shndx) in enumerate(symbols))
    rel = struct.pack(">II", 4, (1 << 8) | 2)
    names = [".text", ".data", ".rel.data", ".symtab", ".strtab", ".shstrtab"]
    shstr = b"\0" + b"".join(n.encode() + b"\0" for n in names)
    blobs = [bytes(0x40), bytes(0x20), rel, symtab, strtab, shstr]
    body = bytearray(0x34)
    body[:4] = b"\x7fELF"
    offs = []
    for b in blobs:
        offs.append(len(body))
        body += b + bytes(-len(b) % 4)
    shoff = len(body)
    struct.pack_into(">I", body, 0x20, shoff)
    struct.pack_into(">HHH", body, 0x2E, 40, len(names) + 1, len(names))
    body += bytes(40)
    types = [(oc.SHT_PROGBITS, 0x6, 0, 0), (oc.SHT_PROGBITS, 0x3, 0, 0), (oc.SHT_REL, 0, 4, 2), (oc.SHT_SYMTAB, 0, 5, 0),
             (3, 0, 0, 0), (3, 0, 0, 0)]
    for k, (n, (t, fl, link, info)) in enumerate(zip(names, types)):
        body += struct.pack(">10I", 1 + sum(len(m) + 1 for m in names[:k]), t, fl, 0, offs[k], len(blobs[k]),
                            link, info, 4, 16 if t == oc.SHT_SYMTAB else 8 if t == oc.SHT_REL else 0)
    return body


def symbols_of(data):
    """{name: (value, size, section index)} of the ELF object `data`."""
    out = {}
    secs = oc.elf_sections(data)
    sym = next(off for n, off, t, _, _ in secs if t == oc.SHT_SYMTAB)
    so, ss, link = struct.unpack_from(">III", data, sym + 16)
    strtab = struct.unpack_from(">I", data, secs[link][1] + 16)[0]
    for off in range(so + 16, so + ss, 16):
        st_name, value, size, _, _, shndx = struct.unpack_from(">IIIBBH", data, off)
        out[data[strtab + st_name:data.index(b"\0", strtab + st_name)].decode()] = (value, size, shndx)
    return out


class DropDataOfTheRom(unittest.TestCase):
    """An object whose data is the ROM's (OBJECT:.data): its .data is discarded, with relocations and symbols."""
    SYMS = [("func_a", 0, 0x20, 2, 1), ("func_b", 0x20, 0x20, 2, 1), ("gTable", 0x10, 0, 1, 2), ("gWord", 0, 4, 1, 2)]

    def test_relocations_and_symbols_go_with_the_section(self):
        data = elf_with_symbols(self.SYMS)
        self.assertEqual(oc.drop_sections(data, {".data": 0x20}), [(".data", 0x20)])
        sizes = {n: sz for n, _, _, _, sz in oc.elf_sections(data) if n}
        self.assertEqual((sizes[".data"], sizes[".rel.data"], sizes[".text"]), (0, 0, 0x40))
        syms = symbols_of(data)
        self.assertEqual(syms["gTable"], (0, 0, 2))      # at the start of the empty section, size 0
        self.assertEqual(syms["gWord"], (0, 0, 2))
        self.assertEqual(syms["func_a"], (0, 0x20, 1))   # the code keeps its symbols
        self.assertEqual(syms["func_b"], (0x20, 0x20, 1))

    def test_text_relocations_stay(self):
        data = elf_with_symbols(self.SYMS)
        oc.drop_sections(data, {})
        self.assertEqual(data, elf_with_symbols(self.SYMS))


class ListedFunctions(unittest.TestCase):
    """An object with OBJECT:FUNCTION lines: its listed functions are the ROM's asm, so the base copy lacks them
    and the unit is not complete."""
    def test_base_copy_has_no_listed_function(self):
        data = elf_with_symbols(DropDataOfTheRom.SYMS)
        self.assertEqual(oc.undefine_functions(data, {"func_b", "gWord", "func_absent"}), ["func_b"])
        syms = symbols_of(data)
        self.assertEqual(syms["func_b"], (0, 0, 0))      # undefined
        self.assertEqual(syms["func_a"], (0, 0x20, 1))
        self.assertEqual(syms["gWord"], (0, 4, 2))       # not a function: unchanged

    def test_listed_unit_is_not_complete(self):
        objs = [("build/ects/src/game/A/a.c.o", "game", 0x40), ("build/ects/src/game/B/b.c.o", "game", 0x40),
                ("build/ects/src/game/C/c.s.o", "game", 0x10)]
        us = oc.units(objs, "build/ects", {"game/A/a": {"func_b"}})
        self.assertEqual([u["metadata"]["complete"] for u in us], [False, True, True])

    def test_list_read_from_the_tree(self):
        with mock.patch.object(Path, "is_file", return_value=True), \
                mock.patch.object(Path, "read_text", return_value="# c\ngame/A/a:func_b\ngame/A/a:.data\ngame/X/x\n"):
            self.assertEqual(oc.listed_functions(Path("conker"), "ects"), {"game/A/a": {"func_b"}})
        self.assertEqual(oc.listed_functions(Path("conker"), "us"), {})


class ProgressFigures(unittest.TestCase):
    def test_committed_yamls(self):
        # every key has its slice, at its listed size (data_figures fails otherwise)
        for ver in ("us", "eu", "debug"):
            fig = progress.data_figures(ver)
            want = sum(v[0] for v in progress.ASSET_DATA[ver].values())
            self.assertEqual(fig["data_asset_bytes"], want, ver)

    def test_stale_key_fails(self):
        table = {**progress.PADDING_DATA, "us": {**progress.PADDING_DATA["us"], 0x24CAC9: (8, "stale")}}
        with mock.patch.object(progress, "PADDING_DATA", table), self.assertRaises(SystemExit) as e:
            progress.data_figures("us")
        self.assertIn("starts at 0x24CAC9", str(e.exception))

    def test_wrong_size_fails(self):
        table = {**progress.ASSET_DATA, "us": {**progress.ASSET_DATA["us"], 0x2293F0: (0x800, "font texture")}}
        with mock.patch.object(progress, "ASSET_DATA", table), self.assertRaises(SystemExit) as e:
            progress.data_figures("us")
        self.assertIn("0x1000 bytes, not 0x800", str(e.exception))


if __name__ == "__main__":
    unittest.main()
