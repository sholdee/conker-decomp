#!/usr/bin/env python3
"""Tests of tools/objdiff_report_check.py: a small valid report passes, and each way of putting other data
into the uploaded report is refused.

    python3 tools/test_objdiff_report_check.py

They need no build and no ROM. The refused cases include the review's reproductions: ROM bytes packed into a
huge `address` or section `size`, a negative number, and a name or a path with a trailing newline.
"""
import copy, json, os, subprocess, sys, tempfile, unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import objdiff_report_check as rc  # noqa: E402

M = {"total_code": "24", "matched_code": "24", "matched_code_percent": 100.0, "total_functions": 2,
     "matched_functions": 2, "total_units": 1, "complete_units": 1, "fuzzy_match_percent": 100.0}
REPORT = {
    "version": 2,
    "measures": M,
    "units": [{
        "name": "game/A/a.c",
        "measures": M,
        "sections": [{"name": ".text", "size": "32", "fuzzy_match_percent": 100.0, "metadata": {}}],
        "functions": [
            {"name": "a_one", "size": "16", "fuzzy_match_percent": 100.0, "metadata": {}, "address": "0"},
            {"name": "a_two", "size": "8", "fuzzy_match_percent": 100.0, "metadata": {}, "address": "16"},
        ],
        "metadata": {"complete": True, "source_path": "conker/src/game/A/a.c", "progress_categories": ["game"]},
    }],
    "categories": [{"id": "game", "name": "Game segment", "measures": M}],
}
BYTES = bytes(range(256)) * 6  # 1,536 bytes, like the review's 1,500 ROM bytes


def changed(edit):
    r = copy.deepcopy(REPORT)
    edit(r)
    return r


class Report(unittest.TestCase):
    def refused(self, report, text):
        with self.assertRaises(rc.Bad) as e:
            rc.check(report)
        self.assertIn(text, str(e.exception))

    def test_valid(self):
        out = rc.check(copy.deepcopy(REPORT))
        self.assertEqual(out["measures"]["total_code"], "24")
        self.assertEqual([f["name"] for f in out["units"][0]["functions"]], ["a_one", "a_two"])

    def test_huge_int(self):
        big = int.from_bytes(BYTES, "big")
        self.refused(changed(lambda r: r["units"][0]["functions"][0].update(address=big)), "out of range")
        self.refused(changed(lambda r: r["units"][0]["sections"][0].update(size=big)), "out of range")
        self.refused(changed(lambda r: r["units"][0]["functions"][0].update(address=str(big))), "not a count")
        self.refused(changed(lambda r: r["units"][0]["functions"][0].update(address=2 ** 64)), "out of range")
        self.refused(changed(lambda r: r["units"][0]["functions"][0].update(address="1" * 21)), "not a count")

    def test_largest_count(self):
        # 2**64 - 1 passes the count check; it is then refused only because the function leaves the .text
        self.refused(changed(lambda r: r["units"][0]["functions"][0].update(address=str(2 ** 64 - 1))),
                     "not inside the unit's .text")

    def test_negative(self):
        self.refused(changed(lambda r: r["units"][0]["functions"][0].update(address=-1)), "out of range")
        self.refused(changed(lambda r: r["units"][0]["sections"][0].update(size="-32")), "not a count")
        self.refused(changed(lambda r: r["measures"].update(total_units=-1)), "out of range")

    def test_trailing_newline(self):
        self.refused(changed(lambda r: r["units"][0]["functions"][0].update(name="a_one\n")), "not an allowed name")
        self.refused(changed(lambda r: r["units"][0].update(name="game/A/a.c\n")), "not an allowed name")
        self.refused(changed(lambda r: r["units"][0]["metadata"].update(source_path="conker/src/game/A/a.c\n")),
                     "not an allowed name")
        self.refused(changed(lambda r: r["units"][0]["sections"][0].update(name=".text\n")), "not an allowed name")

    def test_section_too_large(self):
        self.refused(changed(lambda r: r["units"][0]["sections"][0].update(size=str(rc.MAX_SECTION + 1))),
                     "out of range")

    def test_function_outside_text(self):
        self.refused(changed(lambda r: r["units"][0]["functions"][1].update(address="30")),
                     "not inside the unit's .text")

    def test_other_fields_and_types(self):
        self.refused(changed(lambda r: r["units"][0].update(blob=BYTES.hex())), "unexpected fields")
        self.refused(changed(lambda r: r["units"][0]["functions"][0]["metadata"].update(x="y")), "unexpected fields")
        self.refused(changed(lambda r: r["units"][0]["functions"][0].update(address=1.5)), "not a count")
        self.refused(changed(lambda r: r["units"][0]["functions"][0].update(address=True)), "not a count")
        self.refused(changed(lambda r: r["units"][0]["metadata"].update(progress_categories=["other"])),
                     "progress_categories")

    def test_figures_add_up(self):
        self.refused(changed(lambda r: r["measures"].update(total_code="25")), "not the sum")
        self.refused(changed(lambda r: r["units"][0]["functions"][1].update(size="4")), "not the sum")

    def test_writes_only_checked_fields(self):
        with tempfile.TemporaryDirectory() as d:
            src, out = os.path.join(d, "in.json"), os.path.join(d, "out.json")
            Path(src).write_text(json.dumps(REPORT))
            subprocess.run([sys.executable, "-I", str(Path(__file__).resolve().parent / "objdiff_report_check.py"),
                            src, out], check=True, capture_output=True)
            self.assertEqual(json.loads(Path(out).read_text()), rc.check(copy.deepcopy(REPORT)))


if __name__ == "__main__":
    unittest.main()
