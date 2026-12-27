"""port/tools/windowld.py: the copy of src/data/layout.ld at the 4 GB window base H (the macOS layout)."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1] / "tools"
sys.path.insert(0, str(TOOLS))
import windowld  # noqa: E402

H = 0x100100000000


class WindowLdTest(unittest.TestCase):
    def test_addresses_move_and_numbers_stay(self):
        text = ("/* RAM 0x80043B40 in a comment stays */\n"
                "gPageSlots = 0x80043B40;\n"
                "osMemSize = 0x80000318;\n"
                "ucode_ROM_START = 0x2D4B0;\n"
                "D_89470 = gIdentityMtx - 0x80000000;\n"
                "D_151FA130 = music_init + 0x1FA130;\n")
        out = windowld.shift(text, H).splitlines()
        self.assertEqual(out[0], "/* RAM 0x80043B40 in a comment stays */")
        self.assertEqual(out[1], "gPageSlots = 0x100180043B40;")
        self.assertEqual(out[2], "osMemSize = 0x100180000318;")
        self.assertEqual(out[3:], ["ucode_ROM_START = 0x2D4B0;", "D_89470 = gIdentityMtx - 0x80000000;",
                                   "D_151FA130 = music_init + 0x1FA130;"])

    def test_base_zero_copies_the_file(self):
        text = (TOOLS.parent / "src" / "data" / "layout.ld").read_text()
        self.assertEqual(windowld.shift(text, 0), text)

    def test_layout_ld_ram_symbols(self):
        """Every symbol of src/data/layout.ld that names an address in the window: the 15 RAM symbols."""
        text = (TOOLS.parent / "src" / "data" / "layout.ld").read_text()
        moved = [a for a, b in zip(text.splitlines(), windowld.shift(text, H).splitlines()) if a != b]
        self.assertEqual(len(moved), 15)

    def test_refuses_a_base_that_is_not_a_multiple_of_4gb(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "in.ld"
            src.write_text("a = 0x80000000;\n")
            run = subprocess.run([sys.executable, TOOLS / "windowld.py", src, Path(tmp) / "out.ld", "--base", "0x1000"],
                                 capture_output=True, text=True)
            self.assertNotEqual(run.returncode, 0)


if __name__ == "__main__":
    unittest.main()
