#!/usr/bin/env python3
"""Tests of tools/linkcheck.py's allow-list: the row form, and the lookup of a word by its linked address.

    python3 tools/test_linkcheck.py

They need no build and no ROM: the linker map is a small text, and the rows are written here.
"""
import sys, tempfile, unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import linkcheck  # noqa: E402

ROWS = """# a comment
us\t0x800290D4\t0x15000002\tRSP microcode (extracted ROM data), not CPU data
us\t0x1504A744\t0x80004000\tflag constant built with lui/ori, not a pointer
eu\t0x800290D4\t0x15000002\tRSP microcode (extracted ROM data), not CPU data
"""

# the lines of an inner link map that section_addresses() reads, and some that it must not
MAP = """Discarded input sections

 .rodata        0x00000000       0x40 build/src/game/Actor/Movement/movement.c.o

Memory Configuration

Linker script and memory map

 build/asm/data/290D0.data.s.o(.data)
 .data          0x800290d0     0x1a00 build/asm/data/290D0.data.s.o
 .text          0x00000000        0x0 build/asm/data/290D0.data.s.o
 build/src/game/Actor/Movement/movement.c.o(.text)
 .text          0x1504a730     0xb720 build/src/game/Actor/Movement/movement.c.o
                0x1504a730                actor_updateMovement
 .rodata        0x800990c0      0x360 build/src/game/Actor/Movement/movement.c.o
 .data          0x80086000       0xc0 build/src/game/Actor/Movement/movement.c.o
"""


class Rows(unittest.TestCase):
    def test_parse(self):
        rows = linkcheck.parse_allowed(ROWS)
        self.assertEqual(rows[("us", 0x800290D4)], (0x15000002, "RSP microcode (extracted ROM data), not CPU data"))
        self.assertEqual(len(rows), 3)

    def test_old_object_row_fails(self):
        old = "build/asm/data/290D0.data.s.o\t.data\t0x44\t0x15000002\tRSP microcode\n"
        with self.assertRaises(SystemExit) as e:
            linkcheck.parse_allowed(ROWS + old)
        self.assertIn(":5: expected VERSION", str(e.exception))

    def test_bad_rows_fail(self):
        for bad in ("xx\t0x800290D8\t0x15000002\treason",      # unknown version
                    "us\t0x800290d8\t0x15000002\treason",      # lower-case hex
                    "us\t0x800290D8\t0x15000002\t",            # no reason
                    "us\t0x800290D8\t0x15000002",              # no reason column
                    "us 0x800290D8 0x15000002 reason"):        # spaces, not tabs
            with self.subTest(bad=bad), self.assertRaises(SystemExit):
                linkcheck.parse_allowed(ROWS + bad + "\n")

    def test_twice_fails(self):
        with self.assertRaises(SystemExit) as e:
            linkcheck.parse_allowed(ROWS + "us\t0x800290D4\t0x15000002\tagain\n")
        self.assertIn("listed twice", str(e.exception))


class Lookup(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.conker = Path(self.tmp.name)
        (self.conker / "build").mkdir()
        (self.conker / "build" / "conker.us.map").write_text(MAP)
        self.old = linkcheck.VERSION
        linkcheck.VERSION = "us"

    def tearDown(self):
        linkcheck.VERSION = self.old
        self.tmp.cleanup()

    def allowed(self, rows):
        a = linkcheck.Allowed.__new__(linkcheck.Allowed)
        a.rows = {addr: v for (ver, addr), (v, _) in linkcheck.parse_allowed(rows).items() if ver == "us"}
        a.base = linkcheck.section_addresses(self.conker)
        a.used = set()
        return a

    def test_section_addresses(self):
        base = linkcheck.section_addresses(self.conker)
        self.assertEqual(base[("build/asm/data/290D0.data.s.o", ".data")], 0x800290D0)
        self.assertEqual(base[("build/src/game/Actor/Movement/movement.c.o", ".text")], 0x1504A730)
        self.assertEqual(base[("build/src/game/Actor/Movement/movement.c.o", ".rodata")], 0x800990C0)
        # an empty section at 0 is in the map too, but no word lies in it
        self.assertEqual(base[("build/asm/data/290D0.data.s.o", ".text")], 0)

    def test_same_word_in_any_object(self):
        # the row names the address: the word is covered in the extracted asm and after it moves to a C file
        a = self.allowed(ROWS)
        self.assertTrue(a.covers("build/asm/data/290D0.data.s.o", ".data", 0x4, 0x15000002))
        moved = self.allowed(ROWS)
        moved.base[("build/src/init/Audio/ucode.c.o", ".data")] = 0x800290D0
        self.assertTrue(moved.covers("build/src/init/Audio/ucode.c.o", ".data", 0x4, 0x15000002))
        self.assertEqual(a.used, {0x800290D4})

    def test_code_row(self):
        a = self.allowed(ROWS)
        self.assertTrue(a.covers("build/src/game/Actor/Movement/movement.c.o", ".text", 0x14, 0x80004000))

    def test_other_value_or_address_is_not_covered(self):
        a = self.allowed(ROWS)
        self.assertFalse(a.covers("build/asm/data/290D0.data.s.o", ".data", 0x4, 0x15000003))   # another value
        self.assertFalse(a.covers("build/asm/data/290D0.data.s.o", ".data", 0x8, 0x15000002))   # another address
        self.assertFalse(a.covers("build/src/unknown.c.o", ".data", 0x4, 0x15000002))           # not in the map
        self.assertEqual(a.used, set())
        self.assertIn("gives 0x15000002", a.describe("build/asm/data/290D0.data.s.o", ".data", 0x4, 0x15000003))
        self.assertIn("us\t0x800290D8\t0x15000002", a.describe("build/asm/data/290D0.data.s.o", ".data", 0x8, 0x15000002))

    def test_other_version_rows_do_not_apply(self):
        a = self.allowed("eu\t0x800290D4\t0x15000002\tRSP microcode\n")
        self.assertFalse(a.covers("build/asm/data/290D0.data.s.o", ".data", 0x4, 0x15000002))


if __name__ == "__main__":
    unittest.main()
