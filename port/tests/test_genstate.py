"""Tests of port/tools/genstate.py: the STATE record buffers grow with the state list."""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

PORT = Path(__file__).resolve().parents[1]


class GenStateTest(unittest.TestCase):
    def test_buffers_follow_the_list(self):
        # 600 entries: more than the old fixed limit of 256 values and 8 mask words
        n = 600
        with tempfile.TemporaryDirectory() as d:
            tsv = Path(d) / "state.tsv"
            tsv.write_text("".join(f"v{i}\tu32\tgWord{i}\t-\textern u32 gWord{i};\n" for i in range(n)))
            out = Path(d) / "state_tab.c"
            subprocess.run([sys.executable, str(PORT / "tools" / "genstate.py"), str(tsv), str(out)], check=True)
            c = out.read_text()
        self.assertIn(f"const unsigned port_stateCount = {n};", c)
        self.assertIn(f"u32 port_stateValues[{n}];", c)
        self.assertIn(f"u32 port_stateMasks[{(n + 31) // 32}];", c)
        self.assertIn(f"values[{n - 1}] = ", c)

    def generate(self, lines):
        with tempfile.TemporaryDirectory() as d:
            tsv = Path(d) / "state.tsv"
            tsv.write_text("".join(lines))
            out = Path(d) / "state_tab.c"
            run = subprocess.run([sys.executable, str(PORT / "tools" / "genstate.py"), str(tsv), str(out)],
                                 capture_output=True, text=True)
            return run, out.read_text() if out.exists() else ""

    def test_guarded_reads_take_the_heap_alignment(self):
        # a heap block of alignment class 0 is only 4-aligned: the read goes through the guard's type with 4 bytes
        run, c = self.generate(["a\tu8\tgRec->x\tgRec\textern Rec *gRec;\n",
                                "b\tf32\tgRec[0].y\tgRec\textern Rec *gRec;\n"])
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertIn("typedef __typeof__(*(gRec)) port_stateGuard0 __attribute__((aligned(4)));", c)
        self.assertIn("values[0] = (u32)(u8)(((const port_stateGuard0 *)(gRec))->x);", c)
        self.assertIn("values[1] = bits(((const port_stateGuard0 *)(gRec))[0].y);", c)

    def test_expression_must_start_with_its_guard(self):
        run, _ = self.generate(["a\tu8\tgOther->x\tgRec\textern Rec *gRec;\n"])
        self.assertNotEqual(run.returncode, 0)
        self.assertIn("does not start with its guard", run.stderr)

    def test_writer_has_no_fixed_limit(self):
        src = (PORT / "src" / "replay" / "oracle.c").read_text()
        body = src[src.index("static void writeState"):]
        body = body[:body.index("\n}\n")]
        self.assertIsNone(re.search(r"\[\s*\d+\s*\]", body), "writeState must not have a fixed-size buffer")


if __name__ == "__main__":
    unittest.main()
