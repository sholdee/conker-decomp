#!/usr/bin/env python3
"""Tests of tools/devicecheck.py's expression classes (which casts count, and in which class) and of its
allow-list (tools/devicecheck_allow.tsv).

    python3 tools/test_devicecheck.py

They need no code tree: each test reads a few lines of C written here.
"""
import contextlib, io, sys, tempfile, unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import devicecheck  # noqa: E402


def classes(stmt):
    """The classes of the casts in one statement, in the order of the casts."""
    return [cls for cls, _, _ in devicecheck.expression_sites(devicecheck.tokenize(stmt))]


def file_sites(text, rel="src/game/X/x.c"):
    """[(class, path, line, where)] of a file's text, as devicecheck.scan gives them."""
    src = devicecheck.Source(rel, text, devicecheck.strip(text))
    return [(cls, rel, ln, where) for cls, ln, _, where in src.sites()]


class CastView(unittest.TestCase):
    def test_index_zero_forms_count(self):
        for stmt in ("y = *(s32 *)p;", "*(s32 *)p = 0;", "y = *((s32 *)p);", "y = *(((s32 *)(p)));",
                     "y = *(Vec3f *)pos;", "y = *(s32 *)p->q;", "f(*(u32 *)addr);", "return *(s16 *)p;"):
            self.assertEqual(classes(stmt), ["cast_view"], stmt)

    def test_older_forms_still_count(self):
        for stmt in ("y = ((s16 *)mtx)[12];", "y = *((s32 *)p + 2);", "q = &((s32 *)p)[3];", "y = ((s32 *)p)[0];"):
            self.assertEqual(classes(stmt), ["cast_view"], stmt)

    def test_variable_offset_in_the_operand_counts(self):
        # the view is read at index 0; the variable is in what the cast takes
        for stmt in ("y = *(s32 *)(timers + off);", "*(u16 *)((u8 *)tab + i * 8) = 0xFFFF;",
                     "y = ((s32 *)(timers + off))[0];"):
            self.assertEqual(classes(stmt), ["cast_view"], stmt)

    def test_array_pointer_view_counts(self):
        # `*` reads the array (index 0); the variable index after it is the array's
        self.assertEqual(classes("q = &(*(u16 (*)[])p)[i + 1];"), ["cast_view"])

    def test_not_counted(self):
        for stmt in ("q = (s32 *)p;", "y = a * (s32 *)p;", "y = ((s16 *)tab)[i * 3 + j];", "y = ((T *)p)->field;",
                     "y = *((s32 *)p + i);", "y = (s32)*p;", "y = (u8 *)p + i * 4;", "f((s32 *)p);"):
            self.assertEqual(classes(stmt), [], stmt)


class ClassOrder(unittest.TestCase):
    def test_address_is_byte_pun(self):
        for stmt in ("y = *(s32 *)&f;", "y = *(u8 *)&x;", "y = ((u8 *)&x)[3];", "y = *((u8 *)&x + 3);"):
            self.assertEqual(classes(stmt), ["byte_pun"], stmt)

    def test_byte_offset_is_raw_offset(self):
        self.assertEqual(classes("q = (u8 *)p + 0x24;"), ["raw_offset"])
        self.assertEqual(classes("y = *((u8 *)p + 8);"), ["raw_offset"])

    def test_volatile_is_only_volatile(self):
        self.assertEqual(classes("y = *(volatile u32 *)p;"), [])
        self.assertEqual(classes("y = *(volatile u8 *)&x;"), [])

    def test_outer_cast_is_a_cast_of_its_own(self):
        # master counts `((s16 *)((u8 *)p + 8))[0]` as cast_view (outer) and raw_offset (inner); the `*` form is
        # the same read (one class per access is a follow-up)
        self.assertEqual(classes("y = *(s16 *)((u8 *)p + 8);"), ["cast_view", "raw_offset"])
        self.assertEqual(classes("y = ((s16 *)((u8 *)p + 8))[0];"), ["cast_view", "raw_offset"])
        self.assertEqual(classes("*(s8 *)((u8 *)&g - 4) = 1;"), ["cast_view", "byte_pun"])


C_FILE = """\
#define OPCODE(g) (*(s8 *)(g))
void f(s32 *out, u8 *buf) {
    *(void **)out = NULL;
    if (*(u16 *)buf != 0) {
        *(void **)out = buf;
    }
}

s32 g(u8 *p) {
    return *(s32 *)p;
}
"""
REL = "src/game/X/x.c"
OUT = (REL, "f", "cast_view", "*(void**)out")
BUF = (REL, "f", "cast_view", "*(u16*)buf")
MACRO = (REL, "#define OPCODE", "cast_view", "*(s8*)(g)")
G = (REL, "g", "cast_view", "*(s32*)p")


class AllowList(unittest.TestCase):
    def setUp(self):
        self.sites = file_sites(C_FILE)

    def run_allow(self, base, own):
        counted, allowed, failures, notes = devicecheck.allow(self.sites, base, own)
        return sorted(s[3][1] for s in counted), sorted(s[3][1] for s in allowed), failures, notes

    def test_keys(self):
        self.assertEqual(sorted((s[1], s[3][0], s[0], s[3][1]) for s in self.sites),
                         sorted([MACRO, OUT, OUT, BUF, G]))

    def test_rows_exempt_their_sites(self):
        rows = [OUT, OUT, MACRO]
        counted, allowed, failures, notes = self.run_allow(rows, rows)
        self.assertEqual(counted, ["*(s32*)p", "*(u16*)buf"])
        self.assertEqual(allowed, ["*(s8*)(g)", "*(void**)out", "*(void**)out"])
        self.assertEqual((failures, notes), ([], []))

    def test_one_row_for_two_equal_sites_exempts_one(self):
        counted, _, failures, _ = self.run_allow([OUT], [OUT])
        self.assertEqual(counted.count("*(void**)out"), 1)
        self.assertEqual(failures, [])

    def test_stale_row_fails(self):
        gone = (REL, "f", "cast_view", "*(s32*)gone")
        _, _, failures, _ = self.run_allow([OUT, gone], [OUT, gone])
        self.assertEqual(len(failures), 1)
        self.assertIn("1 row(s) for src/game/X/x.c, f, cast_view `*(s32*)gone`, which has 0 site(s)", failures[0])

    def test_more_rows_than_sites_fails(self):
        _, _, failures, _ = self.run_allow([G, G], [G, G])
        self.assertIn("2 row(s)", failures[0])

    def test_row_removed_with_its_site_passes(self):
        gone = (REL, "f", "cast_view", "*(s32*)gone")
        self.assertEqual(self.run_allow([OUT, gone], [OUT])[2:], ([], []))

    def test_row_removed_while_its_site_stays_fails(self):
        counted, _, failures, _ = self.run_allow([OUT, BUF], [OUT])
        self.assertNotIn("*(u16*)buf", counted)  # CI trusts the base's row ...
        self.assertIn("whose site is still there", failures[0])  # ... and fails the change

    def test_new_row_counts_until_it_merges(self):
        counted, _, failures, notes = self.run_allow([], [G])
        self.assertIn("*(s32*)p", counted)
        self.assertEqual(failures, [])
        self.assertIn("A new row changes the gate and needs the owner's approval", notes[0])

    def test_renamed_site_keeps_its_row(self):
        # the base names the function old_g; the change renamed it to g and its row with it
        old = (REL, "old_g", "cast_view", "*(s32*)p")
        counted, allowed, failures, notes = self.run_allow([old], [G])
        self.assertNotIn("*(s32*)p", counted)
        self.assertEqual(failures, [])
        self.assertIn("takes the place of a row whose site is gone", notes[0])

    def test_moved_row_needs_the_same_class(self):
        old = (REL, "old_g", "byte_pun", "*(s32*)p")
        counted, _, _, notes = self.run_allow([old], [G])
        self.assertIn("*(s32*)p", counted)
        self.assertIn("A new row changes the gate", notes[0])

    def test_read_allow(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "allow.tsv"
            p.write_text("# header\n\n" + "\t".join(OUT + ("a void * out-parameter",)) + "\n")
            self.assertEqual(devicecheck.read_allow(p), [OUT])
            self.assertEqual(devicecheck.read_allow(Path(d) / "missing.tsv"), [])
            for bad in ("\t".join(OUT) + "\n",                                       # no reason
                        "\t".join(OUT[:2] + ("volatile",) + OUT[3:] + ("r",)) + "\n"):  # not an expression class
                p.write_text(bad)
                with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
                    devicecheck.read_allow(p)


if __name__ == "__main__":
    unittest.main()
