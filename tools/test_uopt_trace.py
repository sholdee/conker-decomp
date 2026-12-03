#!/usr/bin/env python3
"""Tests of tools/uopt-trace (uoptlist.py, lr5.py, col.py, table.py): the listing reader and the three reports.

    python3 -I tools/test_uopt_trace.py

They need no build and no uopt: the listing below is a small hand-made one in the form that uopt prints with
-zdbug:5 and -zdbug:6 (tools/MATCHING.md, "Register allocation trace").
"""
import contextlib, io, sys, tempfile, unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "uopt-trace"))
import col  # noqa: E402
import lr5  # noqa: E402
import table  # noqa: E402
import uoptlist  # noqa: E402

# Two functions: g2 first, so that a search for g must not stop at g2. In g: bit 0 is a parameter (P0), bit 2 a
# local (M-8), bit 4 an expression of both, bit 6 a load through the parameter with a constant (no table entry).
LISTING = """\
 * *    0.010 SECONDS IN LOCAL OPTIMIZATION OF g2
 index      bit kind    op      l      r
{ 900|0}      0 isvar   M 7    -4vreg
>>>active<<<{900|0}           0           1
adjsave, hasstore: 9.00000000e+00  true
forbidden: []
:::interfere with:::
- live bb -   0  0  1  0
firstisstr deadout needreglod needregsave   true false false false
 * *    0.010 SECONDS IN REEMISSION OF g2
 * *    0.020 SECONDS IN LOCAL OPTIMIZATION OF g
   flow graph for g:
 index      bit kind    op      l      r
{ 477|0}      0 isvar   P 3     0vreg
\"\"\"           1
{1008|0}      2 isvar   M 3    -8vreg
{ 739|0}      4 isop    uadd{ 477|0} {1008|0}
{ 948|0}      6 isop    uilod{ 739|0} {  12|0}
 * *    0.001 SECONDS IN global coloring of g
>>>active<<<{477|0}           0           3
adjsave, hasstore: 7.50000000e-01 false
forbidden: [  1  2]
:::interfere with:::    2    4
- live bb -   0  1  0  3
firstisstr deadout needreglod needregsave  false false false false
- live bb -   4  2  0  0
firstisstr deadout needreglod needregsave  false  true false false
- live bb (default) (  1) [   1..   3,   5]
>>>active<<<{1008|0}           2          14
adjsave, hasstore: 7.50000000e-01  true
forbidden: [  1  2  3]
:::interfere with:::    0
- live bb -   1  0  1  0
firstisstr deadout needreglod needregsave   true false false  true
- live bb -   2  2  0  0
firstisstr deadout needreglod needregsave  false false  true false
- live bb (default) (  1) [   3..   6, 8]
>>>active<<<{739|0}           4          -1
adjsave, hasstore: -5.00000000e-01 false
forbidden: []
:::interfere with:::    0
- live bb -   2  1  0  0
firstisstr deadout needreglod needregsave  false false  true false
>>>active<<<{1485|0}           9           0
adjsave, hasstore: 3.05359322e-29  true
forbidden: []
:::interfere with:::
   4:    4 not colored (-ve save)
   0:    0 assigned (constrained)   3
live range   2:    2 split out   10
   2:    2 assigned (constrained)  14
   2:   10 not colored, not splittable
   6:    6 assigned (unconstrained)  24
  11:   11 impossible to color
 * *    0.020 SECONDS IN REEMISSION OF g
"""


def run(main, argv):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        main(argv)
    return out.getvalue().splitlines()


class Reader(unittest.TestCase):
    def setUp(self):
        self.section = uoptlist.function_section(LISTING, "g")
        self.table = uoptlist.Table(self.section)

    def test_register_names(self):
        self.assertEqual([uoptlist.reg_name(n) for n in (1, 3, 7, 13, 14, 22, 24, 26, 35)],
                         ["v0", "a0", "t0", "ra", "s0", "fp", "f0", "f12", "f30"])
        self.assertEqual(uoptlist.reg_name(-1), "--")
        self.assertEqual(uoptlist.reg_name(23), "#23")

    def test_section_is_the_whole_function_and_only_it(self):
        self.assertIn("flow graph for g:", self.section)
        self.assertNotIn("{ 900|0}", self.section)
        self.assertIn("{ 900|0}", uoptlist.function_section(LISTING, "g2"))
        with self.assertRaises(SystemExit):
            uoptlist.function_section(LISTING, "h")
        with self.assertRaises(SystemExit):  # a listing that stops inside the function
            uoptlist.function_section(LISTING.split("REEMISSION OF g\n")[0], "g")

    def test_expressions(self):
        self.assertEqual(self.table.describe_bit(4), "add(P0,M-8)")
        self.assertEqual(self.table.describe_bit(6), "ilod(add(P0,M-8),{12|0})")
        self.assertEqual(self.table.describe_bit(6, {"P0": "p", "M-8": "n"}), "ilod(add(p,n),{12|0})")
        self.assertEqual(self.table.describe_bit(11), "(no entry)")
        self.assertEqual(uoptlist.parse_names(["w1=M-16", "start=P0"]), {"M-16": "w1", "P0": "start"})
        with self.assertRaises(SystemExit):
            uoptlist.parse_names(["M-16"])

    def test_live_ranges(self):
        ranges = uoptlist.live_ranges(self.section)
        self.assertEqual([r["bit"] for r in ranges], [0, 2, 4, 9])
        p0 = ranges[0]
        self.assertEqual((p0["reg"], p0["adjsave"], p0["hasstore"]), (3, 0.75, False))
        self.assertEqual(p0["forbidden"], [1, 2])
        self.assertEqual(p0["interfere"], [2, 4])
        self.assertEqual(p0["blocks"], [(0, 1, 0, 3, ""), (4, 2, 0, 0, "D")])
        self.assertEqual(p0["reach"], [1, 2, 3, 5])
        self.assertEqual(ranges[1]["blocks"], [(1, 0, 1, 0, "FS"), (2, 2, 0, 0, "L")])
        self.assertEqual(ranges[1]["reach"], [3, 4, 5, 6, 8])
        self.assertEqual(ranges[2]["reach"], [])
        self.assertAlmostEqual(ranges[3]["adjsave"], 3.05359322e-29)

    def test_colouring(self):
        self.assertEqual(uoptlist.colouring(self.section), [
            ("not coloured", 4, 4, "(-ve save)"),
            ("assigned", 0, 0, ("constrained", 3)),
            ("split", 2, 2, 10),
            ("assigned", 2, 2, ("constrained", 14)),
            ("not coloured", 2, 10, "not splittable"),
            ("assigned", 6, 6, ("unconstrained", 24)),
            ("impossible", 11, 11, ""),
        ])


class Reports(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = Path(self.tmp.name) / "uoptlist"
        self.path.write_text(LISTING, encoding="latin-1")

    def tearDown(self):
        self.tmp.cleanup()

    def test_lr5_priority_order(self):
        lines = run(lr5.main, [str(self.path), "g", "p=P0"])
        # adjsave high to low; the tie of bits 0 and 2 (0.75) goes to the lower bit
        self.assertEqual([int(line.split()[0]) for line in lines], [0, 2, 9, 4])
        self.assertEqual(lines[0], "   0 a0  0.75        n=6   p | 0(1,0,a0) 4(2,0,D) | reach 1..3,5 | forbidden v0 v1")
        self.assertIn(" s0  0.75        n=7   M-8 | 1(0,1,FS) 2(2,0,L) | reach 3..6,8 |", lines[1])
        self.assertIn("3.05359e-29", lines[2])  # a tiny value stays visible
        self.assertTrue(lines[3].startswith("   4 --  -0.5"))

    def test_lr5_by_bit(self):
        lines = run(lr5.main, [str(self.path), "g", "--by-bit"])
        self.assertEqual([int(line.split()[0]) for line in lines], [0, 2, 4, 9])

    def test_col(self):
        self.assertEqual(run(col.main, [str(self.path), "g", "len=M-8"]), [
            "   4/4    not coloured (-ve save)  add(P0,len)",
            "   0/0    -> a0  c  P0",
            "   2/2    split, new piece 10  len",
            "   2/2    -> s0  c  len",
            "   2/10   not coloured, not splittable  len",
            "   6/6    -> f0  u  ilod(add(P0,len),{12|0})",
            "  11/11   impossible  (no entry)",
        ])

    def test_table(self):
        self.assertEqual(run(table.main, [str(self.path), "g", "len=M-8"]), [
            "    0 var       P0",
            "    2 var       len",
            "    4 op        add(P0,len)",
            "    6 op        ilod(add(P0,len),{12|0})",
        ])
        self.assertEqual(run(table.main, [str(self.path), "g", "len=M-8", "--grep", "add(P0,len)"]), [
            "    4 op        add(P0,len)",
            "    6 op        ilod(add(P0,len),{12|0})",
        ])
        with self.assertRaises(SystemExit):
            run(table.main, [str(self.path), "g", "--grep"])

    def test_wrong_mode(self):
        with self.assertRaises(SystemExit):
            run(col.main, [str(self.path), "g2"])  # g2 has no colouring log
        with self.assertRaises(SystemExit):
            run(lr5.main, [str(self.path), "g", "--sorted"])


if __name__ == "__main__":
    unittest.main()
