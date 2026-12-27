"""The table of texture names (port/textures/names.txt) and the parts of its script that need no ROM."""
import hashlib
from pathlib import Path
import re
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/texnames"))
import texnames  # noqa: E402

# The table that texnames.py made. After a change, run texnames.py without --check and put the output of
# `sha256sum port/textures/names.txt` here.
SHA256 = "6cbbf86f355223c15a961221dd27286bb024e421f2aecaa7d902310b4fb0a444"
ROW = re.compile(r"[0-9a-f]{16} (tex/\d+|t/0/\d+|letter/\d+) (2d|flat|3d) (list|table|code|sky|particle|letter|seen)"
                 r"( [0-9a-f]{16})+( \+( [0-9a-f]{16})+)?")


class Table(unittest.TestCase):
    def setUp(self):
        text = (ROOT / "textures/names.txt").read_text()
        self.rows = [line for line in text.splitlines() if not line.startswith("#")]

    def test_the_table_is_the_one_that_the_script_made(self):
        self.assertEqual(hashlib.sha256((ROOT / "textures/names.txt").read_bytes()).hexdigest(), SHA256)

    def test_no_name_is_zero(self):
        """The old checksum gives zero for a texture whose rows have no length."""
        self.assertNotIn("0" * 16, " ".join(self.rows).split())

    def test_rows(self):
        self.assertGreater(len(self.rows), 7000)
        self.assertEqual([row for row in self.rows if not ROW.fullmatch(row)], [])
        self.assertEqual(self.rows, sorted(self.rows))
        keys = [tuple(row.split()[:3]) for row in self.rows]
        self.assertEqual(len(keys), len(set(keys)))

    def test_an_rt64_name_has_one_old_name(self):
        """Only the texture of ALIAS has two old names for one RT64 name."""
        owners = {}
        for row in self.rows:
            old, texture, _, _, *names = row.split()
            for name in names:
                if name != "+":
                    owners.setdefault(name, []).append((old, texture))
        twice = {texture for of in owners.values() if len(of) > 1 for _, texture in of}
        self.assertEqual(twice, {id for id, *_ in texnames.ALIAS})


class Drawers(unittest.TestCase):
    def test_every_file_that_draws_on_the_screen_is_in_a_list(self):
        self.assertEqual(texnames.unknown_drawers(), ([], [], []))


class Memory(unittest.TestCase):
    def test_a_row_takes_whole_words_of_64_bits(self):
        self.assertEqual([texnames.row_bytes(siz, 9) for siz in range(4)], [8, 16, 24, 40])

    def test_a_block_load_exchanges_the_words_of_odd_rows(self):
        rows = b"aaaabbbb" * 2 + b"ccccdddd" * 2 + b"eeeeffff"
        self.assertEqual(texnames.swap_odd_rows(rows, 16), b"aaaabbbb" * 2 + b"ddddcccc" * 2 + b"eeeeffff")

    def test_bytes_of_the_words_are_in_the_order_of_a_pc(self):
        self.assertEqual(texnames.words(bytes(range(8))), bytes([3, 2, 1, 0, 7, 6, 5, 4]))


if __name__ == "__main__":
    unittest.main()
