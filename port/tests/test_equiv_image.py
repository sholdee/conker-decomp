"""The original words of the equivalence tool (port/tools/equiv/image.py): the .s files give the survey's
count, and where the matching build exists, every word and data byte of the .s files equals the ELF's."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools" / "equiv"))
import image  # noqa: E402


class ImageTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.src = image.from_sources()

    def test_counts(self):
        # port/docs/research/hasm-equiv.md, "The original words": 15,387 US instructions in the hand-written files
        self.assertEqual(len(self.src.code), 15387)
        self.assertEqual(self.src.symbol("math_random"), 0x150ADA20)
        self.assertEqual(self.src.symbol("D_8009F6E0"), 0x8009F6E0)
        self.assertEqual(bytes(self.src.data[0x8009F6E0 + i] for i in range(4)), bytes.fromhex("3BA3D70A"))

    @unittest.skipUnless(image.ELF.exists(), "no matching build (conker/build/conker.us.elf)")
    def test_equal_to_the_elf(self):
        elf = image.from_elf(sources=self.src)
        self.assertEqual([a for a in self.src.code if self.src.code[a] != elf.code[a]], [])
        self.assertEqual([a for a in self.src.data if self.src.data[a] != elf.data[a]], [])


if __name__ == "__main__":
    unittest.main()
