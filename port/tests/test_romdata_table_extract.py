"""Check which assembly files supply the US extract comparison."""
import io
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

import romdata_table_check as check


class ExtractTableTest(unittest.TestCase):
    def test_uses_us_data_and_handwritten_assembly(self):
        with tempfile.TemporaryDirectory() as tmp:
            conker = Path(tmp)
            (conker / "conker.us.yaml").write_text(
                "segments:\n  - name: init_data\n    start: 0x1000\n    vram: 0x80001000\n"
            )
            (conker / "src").mkdir()
            (conker / "src" / "symbols.c").write_text("extern s32 usWord, handWrittenWord, regionalWord;\n")
            for directory, name, addr in (
                ("asm/data", "usWord", 0x1000),
                ("src", "handWrittenWord", 0x1004),
                ("asm/debug/data", "regionalWord", 0x1008),
                ("asm/ects/data", "handWrittenWord", 0x100C),
            ):
                part = conker / directory
                part.mkdir(parents=True, exist_ok=True)
                (part / "data.s").write_text(
                    f".section .data\nglabel {name}\n/* {addr:08X} {0x80000000 + addr:08X} 01020304 */ .word 0x01020304\n"
                )

            loaded, stubs = check.old_classify(("usWord", "handWrittenWord", "regionalWord"), conker)

            self.assertEqual(stubs, {"regionalWord"})
            self.assertEqual(set(loaded), {"usWord", "handWrittenWord"})
            self.assertEqual(loaded["handWrittenWord"][:3], (0x1004, 0x80001004, 4))

    def test_skips_when_only_a_regional_extract_exists(self):
        with tempfile.TemporaryDirectory() as tmp:
            conker = Path(tmp)
            part = conker / "asm" / "eu" / "data"
            part.mkdir(parents=True)
            (part / "data.s").write_text("glabel regionalWord\n")
            with patch.object(sys, "argv", ["romdata_table_check.py", "unused", str(conker)]):
                with redirect_stdout(io.StringIO()) as out:
                    self.assertEqual(check.main(), 77)
            self.assertIn("no US extract", out.getvalue())
