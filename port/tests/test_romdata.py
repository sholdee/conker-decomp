"""Tests of port/tools/romdata.py: the ROM offset, N64 address, size and declared type of game data, from the
files that git does not ignore."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import romdata  # noqa: E402

# init_data is stored as it is; game_data is packed, so its objects are found by their offset in it
YAML = """options:
  basename: conker
segments:
  - name:  init_data
    type:  code
    start: 0x00000000
    vram:  0x80000000
    subsegments:
      - [0x0, .data, init/Foo/foo]
      - [0x10, data] # an extracted table
      - [0x30, .data, init/Bar/bar]
      - {start: 0x40, type: .bss, vram: 0x80000040, name: init/Foo/foo}
  - name:  game_data
    type:  code
    start: 0x00242000
    vram:  0x8009D540
    subsegments:
      - [0x242000, .data, game/Foo/foo]
      - {start: 0x242F00, type: .data, name: game/Bar/bar, linker_section_order: .rodata}
      - [0x242F30, rodata]   # names (extracted)
      - [0x242F60, .rodata, game/Baz/baz]
  - name:  debugger
    start: 0x00250000
    vram:  0x16000000
    subsegments:
      - [0x250000, rodata]
  - [0x250100] # end of file
"""

SYMBOLS = """gTable = 0x80000010; // a table of words
gAfter = 0x80000020;
"""

SOURCE = """
extern const u16 D_8009E470[], D_8009E474[]; // two arrays in one declaration
extern const char D_8009E47C[];
extern s32 D_8009E48C;
extern s32 D_8009E498[4];
extern char D_16000010[];
extern OSMesg gTable[];
extern u32 gAfter[2];
/* D_8009E478 in a comment is not an address */
"""

# A planted extract file: git ignores it, so the table must not read it.
DECOY = """.section .rodata, "a"

glabel D_8009E470
    /* 242F30 8009E470 FFFF0000 */ .word 0xFFFF0000, 0x00000000, 0x00000000
glabel D_8009E480
    /* 242F3C 8009E47C 41424300 */ .asciz "AB"
"""


def make_tree(root, decoy=True):
    (root / "src").mkdir()
    (root / "src" / "cmd.c").write_text(SOURCE)
    (root / "include").mkdir()
    (root / "conker.us.yaml").write_text(YAML)
    (root / "symbol_addrs.us.txt").write_text(SYMBOLS)
    (root / ".gitignore").write_text("asm/\n")
    if decoy:
        (root / "asm" / "data").mkdir(parents=True)
        (root / "asm" / "data" / "242F30.rodata.s").write_text(DECOY)
    git = ["git", "-C", str(root), "-c", "init.defaultBranch=main"]
    subprocess.run(git + ["init", "-q"], check=True)
    subprocess.run(git + ["add", "conker.us.yaml", ".gitignore"], check=True)  # the others are new files


NAMES = ["D_8009E470", "D_8009E474", "D_8009E47C", "D_8009E48C", "D_16000010", "gTable", "gAfter", "D_80000034",
         "D_8009E478", "D_8009E498"]


class RomDataTest(unittest.TestCase):
    def classify(self, decoy=True):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            make_tree(root, decoy)
            return romdata.classify(NAMES, root)

    def test_classify(self):
        loadable, notes, gamedata = self.classify()
        got = {x[0]: x[1:] for x in loadable}
        self.assertEqual(gamedata, (0x8009D540, 0xE000))
        # offsets in the unpacked game_data, read-only (rodata); the size is the extent up to the next address
        # that the committed files know (a D_ name or the end of the subsegment), not the decoy's values
        self.assertEqual(got["D_8009E470"], (0xF30, 0x8009E470, 4, "", 2, 0, 1, 1, "extent"))
        self.assertEqual(got["D_8009E474"], (0xF34, 0x8009E474, 8, "", 2, 0, 1, 1, "extent"))
        self.assertEqual(got["D_8009E47C"], (0xF3C, 0x8009E47C, 0x10, "", 1, 0, 1, 1, "extent"))
        self.assertEqual(got["D_8009E48C"], (0xF4C, 0x8009E48C, 4, "", 4, 0, 1, 1, "declared"))
        # init_data: a ROM offset, .data; a pointer type; a declared complete type gives the size
        self.assertEqual(got["gTable"], (0x10, 0x80000010, 0x10, "", 4, 1, 0, 0, "extent"))
        self.assertEqual(got["gAfter"], (0x20, 0x80000020, 8, "", 4, 0, 0, 0, "declared"))
        self.assertIn("not one that the port loads", notes["D_16000010"])
        self.assertIn("not in a subsegment", notes["D_80000034"])     # in the .data of a C file
        self.assertIn("no extern declaration", notes["D_8009E478"])  # a name in a comment only
        self.assertIn("larger than", notes["D_8009E498"])            # 16 bytes declared, 8 up to the end
        self.assertEqual(set(got) | set(notes), set(NAMES))

    def test_no_extract_same_table(self):
        self.assertEqual(self.classify(decoy=True), self.classify(decoy=False))

    def test_declared_size(self):
        self.assertEqual(romdata.declared_size(4, ""), 4)
        self.assertEqual(romdata.declared_size(2, "[3][0x2]"), 12)
        self.assertIsNone(romdata.declared_size(1, "[]"))
        self.assertIsNone(romdata.declared_size(1, "[COUNT]"))

    def test_needs_git(self):
        with tempfile.TemporaryDirectory() as d:
            with self.assertRaises(SystemExit):
                romdata.tracked_files(Path(d) / "missing")


if __name__ == "__main__":
    unittest.main()
