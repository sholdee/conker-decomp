"""The source reading of port/tools/argorder.py: sites, spans and orders."""
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import argorder  # noqa: E402

SOURCE = """\
/* f(math_random()) { */
void f(a)
    s32 a;
{
    g(math_random() & 1, "math_random() {", (math_random() % 3) + h(math_random()));
    if (x == (math_random() & 1)) {
        g(math_random(), 0);
    }
    g(math_random() & 1, "math_random() {", (math_random() % 3) + h(math_random()));
}
"""


def row(anchor, occurrence=1):
    return {"file": "t.c", "function": "f", "anchor": anchor, "occurrence": occurrence}


def calls(code, r):
    a, b = argorder.site_span(SOURCE, r, code)
    return [m.start(1) for m in argorder.CALL.finditer(code, a, b)]


class ArgorderTest(unittest.TestCase):
    def setUp(self):
        self.code = argorder.blank(SOURCE)

    def test_a_table_without_sites_fails(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "sites.tsv"
            path.write_text("# a header only\n" + "\t".join(argorder.COLUMNS) + "\n")
            with self.assertRaises(ValueError):
                argorder.read_sites(path)

    def test_blank_keeps_offsets_and_hides_comments_and_strings(self):
        self.assertEqual(len(self.code), len(SOURCE))
        self.assertEqual(self.code.count("math_random"), SOURCE.count("math_random") - 3)

    def test_function_body_of_a_k_and_r_definition(self):
        a, b = argorder.function_body(self.code, "f")
        self.assertEqual(SOURCE[a], "{")
        self.assertEqual(SOURCE[b], "}")

    def test_a_site_ends_at_its_statement(self):
        line = 'g(math_random() & 1, "math_random() {", (math_random() % 3) + h(math_random()));'
        self.assertEqual(len(calls(self.code, row(line))), 3)
        self.assertEqual(len(calls(self.code, row(line, 2))), 3)
        self.assertGreater(calls(self.code, row(line, 2))[0], calls(self.code, row(line))[-1])
        with self.assertRaises(ValueError):
            calls(self.code, row(line, 3))

    def test_a_condition_ends_at_its_brace(self):
        self.assertEqual(len(calls(self.code, row("if (x == (math_random() & 1)) {"))), 1)

    def test_order_by_first_relocation(self):
        first = {"eo_0": (".text", 0x40), "eo_1": (".text", 0x10), "eo_2": (".text", 0x20)}
        self.assertEqual(argorder.order_of(first, ["eo_0", "eo_1", "eo_2"], False), ["1", "2", "0"])
        self.assertIsNone(argorder.order_of(first, ["eo_0", "eo_3"], False))
        first = {"eo_flipS": (".text", 8), "eo_flipT": (".text", 4)}
        self.assertEqual(argorder.order_of(first, ["eo_flipT", "eo_flipS"], True), ["T", "S"])


if __name__ == "__main__":
    unittest.main()
