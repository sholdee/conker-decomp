"""The 2,048-byte save compare of a replay (port/tools/savecompare.py)."""
import contextlib
import io
from pathlib import Path
import tempfile
import unittest

import checkutil  # noqa: F401 (puts port/tools on the path)
import savecompare


class SaveCompare(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name)
        self.port = self.root / "port.eep"
        self.reference = self.root / "final.eep"

    def run_main(self, port, reference):
        self.port.write_bytes(port)
        self.reference.write_bytes(reference)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            status = savecompare.main([str(self.port), str(self.reference)])
        return status, out.getvalue()

    def test_equal_images_pass(self):
        image = bytes(range(256)) * 8
        self.assertEqual(self.run_main(image, image), (0, "save: all 2048 bytes equal\n"))

    def test_a_difference_names_the_first_byte_and_block(self):
        reference = b"\xff" * 2048
        port = bytearray(reference)
        port[0x69] = 0x12
        port[2047] = 0
        status, report = self.run_main(bytes(port), reference)
        self.assertEqual(status, 1)
        self.assertIn("2 of 2048 bytes differ; the first is byte 105 (block 13): port 0x12, original 0xFF", report)

    def test_wrong_size_or_missing_file_is_not_a_result(self):
        status, report = self.run_main(b"\xff" * 2047, b"\xff" * 2048)
        self.assertEqual(status, 2)
        self.assertIn("2047 bytes, not 2048", report)
        self.port.write_bytes(b"\xff" * 2048)
        self.reference.unlink()
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.assertEqual(savecompare.main([str(self.port), str(self.reference)]), 2)
        self.assertIn("cannot read", out.getvalue())
        with contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(savecompare.main([str(self.port)]), 2)


if __name__ == "__main__":
    unittest.main()
