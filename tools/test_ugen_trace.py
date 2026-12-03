#!/usr/bin/env python3
"""Tests of tools/ugen-trace (ugt.py, patch_ugen.py): the trace reader and the patch of ugen's C.

    python3 -I tools/test_ugen_trace.py

They need no build and no ugen: the trace below is a small hand-made one in the form that trace.sh writes
(tools/MATCHING.md, "Code generator trace").
"""
import contextlib, io, sys, tempfile, unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "ugen-trace"))
import patch_ugen  # noqa: E402
import ugt  # noqa: E402

# Three functions. f1 has 4 nodes and leaves R (0x66) in node 3. f2 has 3 nodes and leaves M (0x26) in node 2, and
# f3's node 3 still holds f1's byte. f3 has two stores through a computed address: node 2 (old M) keeps the list,
# node 3 (old R) clears it; a plain load operand (opcode 0x52, lod) is not listed; check_vreg can clear it too.
# The names come the way ugen -v writes them: " NAME" with no line end, before the function's first line.
TRACE = """\
ugen: f1node 0 100 0 1b 20
node 1 200 0 52 26
node 2 300 0 1 26
node 3 400 0 1 66
end 4
 f2istr a00 100 52 20 0
istr-pass 0
node 0 100 20 1b 40
node 1 200 26 52 26
node 2 300 26 1 26
end 3
 f3_endistr a00 300 1 26 2
istr-pass 2
istr a00 300 1 26 3
istr-pass 3
istr b00 400 1 66 1
istr-kill
istr c00 100 52 20 2
istr-vreg 0
istr-pass 0
node 0 100 40 52 20
node 1 200 26 1b 0
node 2 300 26 1 21
node 3 400 66 1 61
end 4
"""


def run(argv):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        ugt.main(argv)
    return out.getvalue().splitlines()


class Reader(unittest.TestCase):
    def setUp(self):
        self.funcs = ugt.parse(TRACE.splitlines(True))

    def test_functions_and_names(self):
        self.assertEqual([(f["name"], len(f["nodes"])) for f in self.funcs], [("f1", 4), ("f2", 3), ("f3_end", 4)])
        self.assertEqual(self.funcs[1]["nodes"][1], (0x200, 0x26, 0x52, 0x26))

    def test_opcodes(self):
        self.assertEqual((ugt.OPCODES.index("add"), ugt.LOD, ugt.OPCODES.index("istr")), (1, 0x52, 0x3F))
        self.assertEqual(len(ugt.OPCODES), 156)
        self.assertEqual(ugt.opname(0x200), "0x200")

    def test_results(self):
        self.assertEqual([s["result"] for s in self.funcs[2]["stores"]], ["keep", "keep", "kill", "kill"])

    def test_owner(self):
        self.assertEqual(ugt.owner(self.funcs, 2, 2), 1)
        self.assertEqual(ugt.owner(self.funcs, 2, 3), 0)  # f2 is too short: f1's byte is still there
        self.assertIsNone(ugt.owner(self.funcs, 0, 0))

    def test_computed_stores(self):
        self.assertEqual(ugt.computed_stores(self.funcs, 2), [(2, "add", 1, 1, "keep"), (3, "add", 3, 0, "kill")])
        self.assertEqual(ugt.computed_stores(self.funcs, 1), [])


class Report(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = Path(self.tmp.name) / "ugen.trace"
        self.path.write_text(TRACE, encoding="latin-1")

    def tearDown(self):
        self.tmp.cleanup()

    def test_summary(self):
        lines = run([str(self.path)])
        self.assertEqual(len(lines), 3)
        self.assertTrue(lines[2].startswith("  2 f3_end"))
        self.assertTrue(lines[2].endswith("4 nodes  keep 1  kill 1"))

    def test_function(self):
        self.assertEqual(run([str(self.path), "f3_end", "1", "9"]), [
            "2 f3_end: 4 nodes",
            "stores through a computed address (node, opcode, old memory type, result):",
            "  node 2     add   old M (from 1 f2) -> keep",
            "  node 3     add   old R (from 0 f1) -> kill",
            "      1 00000200 old 26 (M, from 1 f2)  now def   00",
            "      2 00000300 old 26 (M, from 1 f2)  now add   21",
            "      3 00000400 old 66 (R, from 0 f1)  now add   61",
        ])
        self.assertEqual(run([str(self.path), "2"])[0], "2 f3_end: 4 nodes")
        with self.assertRaises(SystemExit):
            run([str(self.path), "f4"])
        with self.assertRaises(SystemExit):
            run([str(self.path), "3"])


# The patch: a small file in the form of ido-static-recomp's output, with each anchor once
UGEN_C = """\
#include "header.h"
static uint32_t f_new_tree(uint8_t *mem, uint32_t sp) {
v0 = f_alloc_new(mem, sp, a0, a1);
MEM_U32(sp + 32) = v0;
}
static uint32_t f_translate(uint8_t *mem, uint32_t sp, uint32_t a0) {
L448e40:
L448ed8:
L448ef0:
L448efc:
}
static uint32_t f_main(uint8_t *mem, uint32_t sp) {
f_alloc_release(mem, sp, a0, a1);
}
"""


class Patch(unittest.TestCase):
    def test_inserts(self):
        out = patch_ugen.patch(UGEN_C)
        self.assertIn("MEM_U32(sp + 32) = v0;\nugt_new_node(mem, v0);\n", out)
        self.assertIn("L448e40:\nugt_istr(mem, s3);\n", out)
        self.assertIn("L448efc:\nugt_kill();\n", out)
        self.assertIn("ugt_end_function(mem);\nf_alloc_release(mem, sp, a0, a1);\n", out)
        self.assertTrue(out.startswith('#include "header.h"\n' + patch_ugen.MARK))
        with self.assertRaises(SystemExit):  # twice
            patch_ugen.patch(out)

    def test_anchor_missing_or_twice(self):
        with self.assertRaises(SystemExit):
            patch_ugen.patch(UGEN_C.replace("L448ef0:\n", ""))
        with self.assertRaises(SystemExit):
            patch_ugen.patch(UGEN_C.replace("L448ef0:\n", "L448ef0:\nL448ef0:\n"))
        with self.assertRaises(SystemExit):  # the anchor is in another function
            patch_ugen.patch(UGEN_C.replace("L448e40:\n", "").replace("v0 = f_alloc", "L448e40:\nv0 = f_alloc"))


if __name__ == "__main__":
    unittest.main()
