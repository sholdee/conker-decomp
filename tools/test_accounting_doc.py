#!/usr/bin/env python3
"""Tests of tools/accounting_doc.py: the slices it finds in a yaml, the tables and totals it writes into
ACCOUNTING.md, the rows of tools/debug_slices.tsv that it requires, and the merges it repairs.

    python3 tools/test_accounting_doc.py

They need no build and no ROM: the yaml, the notes and the document are small texts written here.
"""
import sys, tempfile, unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import accounting_doc as ad  # noqa: E402

YAML = """segments:
  - name: game_data
    type: code
    start: 0x1000
    vram: 0x80001000
    bss_size: 0x100
    subsegments:
      - [0x1000, .data, game/A/a]
      - [0x1040, data]
      - [0x1050, .data, game/B/b]
      - [0x1100, .rodata, game/B/b]
      - [0x1180, rodata]
      - [0x11A0, .rodata, game/C/c]
      - {start: 0x1200, type: .bss, vram: 0x80001200, name: game/A/a}
      - {start: 0x1200, type: bss, vram: 0x80001240, name: bss_80001240}
      - {start: 0x1200, type: .bss, vram: 0x80001250, name: game/C/c}
  - [0x1200]
"""

NOTES = """# section	position	kind	note
.data	0x1040	slice	b's `.data` (`b_init` reads it)
.rodata	0x1180	piece	`00000000 3f800000`
.bss	0x80001240	unowned	section "EU"
"""

DOC = """| | US | Debug |
|---|---:|---:|
| Debug-only data that no object owns (the pieces below) | - | 0 |
| Unnamed data slices that no object has yet (below) | 0 | 0 |

Pieces:

<!-- generated: tools/accounting_doc.py debug-pieces -->
<!-- end generated: debug-pieces -->

Slices:

<!-- generated: tools/accounting_doc.py debug-slices -->
<!-- end generated: debug-slices -->
"""

PIECES = """| Piece (debug) | Size | Before | After | Bytes |
|---|---:|---|---|---|
| `.rodata` 0x1180 | 0x20 | b | c | `00000000 3f800000` |"""

SLICES = """| Slice | Size | Before | After | Owner (by its references) |
|---|---:|---|---|---|
| `.data` 0x1040 | 0x10 | a | b | b's `.data` (`b_init` reads it) |"""


def make(doc=DOC, notes=NOTES, yaml=YAML):
    out, problems = ad.render(doc, ad.tables(ad.data_slices(yaml), ad.read_notes(notes)[0])[0])
    return out, problems + ad.tables(ad.data_slices(yaml), ad.read_notes(notes)[0])[1]


class Slices(unittest.TestCase):
    def test_sizes_and_owned(self):
        s = {(x[0], x[1]): x for x in ad.data_slices(YAML)}
        self.assertEqual(s[(".data", 0x1040)][2:], (0x10, None, False))
        self.assertEqual(s[(".rodata", 0x1180)][2], 0x20)
        self.assertEqual(s[(".rodata", 0x11A0)][2], 0x60)          # to the segment's end
        self.assertEqual(s[(".bss", 0x80001240)][2:], (0x10, "bss_80001240", False))
        self.assertEqual(s[(".bss", 0x80001250)][2], 0x80001300 - 0x80001250)   # to the end of the .bss

    def test_neighbours(self):
        u = ad.unnamed(ad.data_slices(YAML))
        self.assertEqual(u[(".data", 0x1040)], (0x10, "a", "b"))
        self.assertEqual(u[(".bss", 0x80001240)], (0x10, "a", "c"))


class Render(unittest.TestCase):
    def test_tables_and_totals(self):
        out, problems = make()
        self.assertEqual(problems, [])
        self.assertIn(PIECES, out)
        self.assertIn(SLICES, out)
        self.assertIn("| Debug-only data that no object owns (the pieces below) | - | 32 |", out)
        self.assertIn("| Unnamed data slices that no object has yet (below) | 0 | 16 |", out)
        self.assertEqual(make(out)[0], out)    # written again, nothing changes

    def test_empty_table_total_is_dash(self):
        out, problems = make(notes=NOTES.replace("\tslice\t", "\tasset\t"))
        self.assertEqual(problems, [])
        self.assertIn("| Unnamed data slices that no object has yet (below) | 0 | - |", out)

    def test_slice_without_row(self):
        _, problems = make(notes=NOTES.replace(".rodata\t0x1180\tpiece\t`00000000 3f800000`\n", ""))
        self.assertEqual(len(problems), 1)
        self.assertIn("no row for the unnamed slice .rodata 0x1180 (0x20 bytes)", problems[0])

    def test_row_without_slice(self):
        # the slice got its object: the yaml names it, and the row must go
        _, problems = make(yaml=YAML.replace("[0x1040, data]", "[0x1040, .data, game/D/d]"))
        self.assertEqual(len(problems), 1)
        self.assertIn(".data 0x1040 is not an unnamed slice", problems[0])

    def test_bad_note_rows(self):
        for bad in (".data\t0x1040\tslice", ".text\t0x1040\tslice\tx", ".data\t1040\tslice\tx",
                    ".data\t0x1040\towner\tx", ".data\t0x1040\tslice\t "):
            with self.subTest(bad=bad):
                notes, problems = ad.read_notes(bad + "\n")
                self.assertEqual(len(problems), 1)
        self.assertIn("has a row already", ad.read_notes(NOTES + ".data\t0x1040\tslice\tagain\n")[1][0])

    def test_markers_needed(self):
        _, problems = make(doc=DOC.replace("<!-- end generated: debug-slices -->\n", ""))
        self.assertTrue(any("debug-slices" in p for p in problems))
        _, problems = make(doc=DOC.replace("| Unnamed data slices that no object has yet (below) | 0 | 0 |\n", ""))
        self.assertTrue(any("0 summary rows" in p for p in problems))


class Merges(unittest.TestCase):
    def test_identical_edit_merge_is_caught_and_repaired(self):
        # Two pull requests give two different slices their objects. Each one alone writes the right total; a merge
        # without a conflict can keep a total that is right for neither. --check fails on it, and the script
        # writes it right.
        yaml = YAML.replace("[0x1180, rodata]", "[0x1180, rodata]\n      - [0x1190, rodata]")
        notes = NOTES + ".rodata\t0x1190\tpiece\t-\n"
        good, problems = make(notes=notes, yaml=yaml)
        self.assertEqual(problems, [])
        wrong = good.replace("| - | 32 |", "| - | 16 |")
        self.assertNotEqual(make(wrong, notes, yaml)[0], wrong)       # --check would fail
        self.assertEqual(make(wrong, notes, yaml)[0], good)

    def test_conflict_in_generated_lines_is_dropped(self):
        out, _ = make()
        conflicted = out.replace(
            "| Unnamed data slices that no object has yet (below) | 0 | 16 |\n",
            "<<<<<<< HEAD\n| Unnamed data slices that no object has yet (below) | 0 | 8 |\n=======\n"
            "| Unnamed data slices that no object has yet (below) | 0 | 4 |\n>>>>>>> master\n").replace(
            "| `.data` 0x1040 | 0x10 | a | b | b's `.data` (`b_init` reads it) |\n",
            "<<<<<<< HEAD\n| `.data` 0x1040 | 0x10 | a | b | x |\n||||||| base\n| `.data` 0x1040 | 0x10 | a | b | y |\n"
            "=======\n| `.data` 0x1050 | 0x10 | a | b | z |\n>>>>>>> master\n")
        fixed, problems = ad.render(ad.drop_conflicts(conflicted),
                                    ad.tables(ad.data_slices(YAML), ad.read_notes(NOTES)[0])[0])
        self.assertEqual(problems, [])
        self.assertEqual(fixed, out)

    def test_conflict_in_prose_stays(self):
        out, _ = make()
        conflicted = out.replace("Slices:\n", "<<<<<<< HEAD\nSlices:\n=======\nThe slices:\n>>>>>>> master\n")
        self.assertEqual(ad.drop_conflicts(conflicted), conflicted)
        _, problems = ad.render(conflicted, ad.tables(ad.data_slices(YAML), ad.read_notes(NOTES)[0])[0])
        self.assertTrue(any("merge conflict markers" in p for p in problems))


class Main(unittest.TestCase):
    def test_check_and_write(self):
        with tempfile.TemporaryDirectory() as d:
            repo = Path(d)
            (repo / "tools").mkdir()
            (repo / "conker").mkdir()
            (repo / "conker" / "conker.debug.yaml").write_text(YAML)
            (repo / "tools" / "debug_slices.tsv").write_text(NOTES)
            (repo / "ACCOUNTING.md").write_text(DOC)
            argv = sys.argv
            try:
                sys.argv = ["accounting_doc.py", "--repo", str(repo), "--check"]
                with self.assertRaises(SystemExit):
                    ad.main()
                sys.argv = ["accounting_doc.py", "--repo", str(repo)]
                ad.main()
                sys.argv = ["accounting_doc.py", "--repo", str(repo), "--check"]
                ad.main()
            finally:
                sys.argv = argv
                ad.REPO = Path(ad.__file__).resolve().parent.parent
            self.assertIn(SLICES, (repo / "ACCOUNTING.md").read_text())

    def test_write_drops_rows_of_owned_slices(self):
        with tempfile.TemporaryDirectory() as d:
            repo = Path(d)
            (repo / "tools").mkdir()
            (repo / "conker").mkdir()
            # the .data slice got its object: writing drops its row and the slice table empties
            (repo / "conker" / "conker.debug.yaml").write_text(YAML.replace("[0x1040, data]", "[0x1040, .data, game/D/d]"))
            (repo / "tools" / "debug_slices.tsv").write_text(NOTES)
            (repo / "ACCOUNTING.md").write_text(DOC)
            argv = sys.argv
            try:
                sys.argv = ["accounting_doc.py", "--repo", str(repo)]
                ad.main()
                sys.argv = ["accounting_doc.py", "--repo", str(repo), "--check"]
                ad.main()
            finally:
                sys.argv = argv
                ad.REPO = Path(ad.__file__).resolve().parent.parent
            self.assertNotIn("0x1040", (repo / "tools" / "debug_slices.tsv").read_text())
            self.assertIn("| Unnamed data slices that no object has yet (below) | 0 | - |", (repo / "ACCOUNTING.md").read_text())


if __name__ == "__main__":
    unittest.main()
