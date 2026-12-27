"""Tests of the warning limit of the census (port/tools/warnlimit.py)."""
import json
import tempfile
import unittest
from pathlib import Path

from checkutil import repo_with_base
import warnlimit


def census(root, target, warnings, failed=1, flags="-Wall"):
    by_compiler = {"gcc": {"-Wa": 3}, "clang": {"-Wa": 9}, "gcc64": {"-Wa": 7}}
    by_compiler[target] = warnings
    for cc, classes in by_compiler.items():
        (root / cc).mkdir(parents=True)
        summary = {"compiler": f"{cc} 1.0", "command": f"{cc} {flags} -c FILE.c",
                   "game": {"failed": failed, "warnings": classes},
                   "libultra": {"failed": 0, "warnings": {}}}
        (root / cc / "summary.json").write_text(json.dumps(summary))


class WarnLimit(unittest.TestCase):
    def run_check(self, base_warnings, now_warnings, own=None, failed=1, pinned=None, flags="-Wall", write=False,
                  touch=False, base_ref="port", no_base=False, pending=None, target="gcc"):
        with tempfile.TemporaryDirectory() as d:
            tmp = Path(d)
            census(tmp / "base", target, base_warnings)
            counts, versions, flag_set = warnlimit.counts_from(tmp / "base")
            (tmp / "repo").mkdir()
            repo_with_base(tmp / "repo", {"port/warnings_max.txt": warnlimit.render(counts, versions, flag_set),
                                          "conker/src/a.c": "int a;\n"})
            census(tmp / "now", target, now_warnings, failed, flags)
            counts, versions, flag_set = warnlimit.counts_from(tmp / "now")
            limits = tmp / "repo/port/warnings_max.txt"
            if write:
                limits.write_text(warnlimit.render(counts, versions, flag_set))
            if pending is not None:
                limits.write_text(warnlimit.render(counts, versions, flag_set, pending))
            if own is not None:
                census(tmp / "own", target, own, failed, flags)
                limits.write_text(warnlimit.render(*warnlimit.counts_from(tmp / "own")))
            if touch:
                (tmp / "repo/conker/src/a.c").write_text("int b;\n")
            if pinned is not None:
                versions = dict(versions, gcc=pinned)
            failures, _, _ = warnlimit.check(counts, versions, flag_set, limits, base_ref, no_base)
            return failures

    def test_same_counts_pass(self):
        self.assertEqual(self.run_check({"-Wa": 3}, {"-Wa": 3}), [])

    def test_more_warnings_fail(self):
        failures = self.run_check({"-Wa": 3}, {"-Wa": 4})
        self.assertTrue(any("gcc game -Wa" in f and "above" in f for f in failures))

    def test_gcc64_uses_its_own_warning_count(self):
        failures = self.run_check({"-Wa": 7}, {"-Wa": 8}, target="gcc64")
        self.assertIn("gcc64 game -Wa: 8 is 1 above the base limit 7", "\n".join(failures))

    def test_new_class_fails(self):
        failures = self.run_check({"-Wa": 3}, {"-Wa": 3, "-Wb": 1})
        self.assertTrue(any("-Wb" in f for f in failures))

    def test_new_gcc64_class_fails(self):
        failures = self.run_check({"-Wa": 7}, {"-Wa": 7, "-Wb": 1}, target="gcc64")
        self.assertIn("gcc64 game -Wb: 1 is 1 above the base limit 0", "\n".join(failures))

    def test_fewer_warnings_fail_until_the_limit_is_lowered(self):
        self.assertTrue(any("Write `gcc game -Wa 2`" in f for f in self.run_check({"-Wa": 3}, {"-Wa": 2}, touch=True)))
        self.assertEqual(self.run_check({"-Wa": 3}, {"-Wa": 2}, write=True, touch=True), [])

    def test_fewer_gcc64_warnings_require_a_lower_limit(self):
        failures = self.run_check({"-Wa": 7}, {"-Wa": 6}, target="gcc64", touch=True)
        self.assertIn("Write `gcc64 game -Wa 6`", "\n".join(failures))

    def test_raise_only_change_passes(self):
        self.assertEqual(self.run_check({"-Wa": 3}, {"-Wa": 3}, pending={"gcc game -Wa": 2}), [])

    def test_raise_with_a_change_to_the_game_fails(self):
        failures = self.run_check({"-Wa": 3}, {"-Wa": 4}, own={"-Wa": 5}, touch=True)
        self.assertTrue(any("above the base limit 3" in f for f in failures))
        failures = self.run_check({"-Wa": 3}, {"-Wa": 3}, pending={"gcc game -Wa": 2}, touch=True)
        self.assertTrue(any("also changes 1 other files (conker/src/a.c)" in f for f in failures))

    def test_flag_change_cannot_add_a_pending_amount(self):
        failures = self.run_check({"-Wa": 3}, {"-Wa": 3}, flags="-Wall -Wno-b", write=True, pending={"gcc game -Wa": 2})
        self.assertTrue(any("by the same amount" in f for f in failures))

    def test_write_keeps_the_pending_amounts(self):
        text = warnlimit.render({"gcc game -Wa": 3}, dict.fromkeys(warnlimit.COMPILERS, "v"),
                                dict.fromkeys(warnlimit.COMPILERS, "f"),
                                {"gcc game -Wa": 2, "gcc game -Wz": 1})
        self.assertIn("gcc game -Wa 5 pending=2\n", text)
        self.assertIn("gcc game -Wz 1 pending=1\n", text)

    def test_more_failed_files_fail(self):
        failures = self.run_check({"-Wa": 3}, {"-Wa": 3}, failed=2)
        self.assertTrue(any("failed-files" in f for f in failures))

    def test_other_compiler_version_fails(self):
        failures = self.run_check({"-Wa": 3}, {"-Wa": 3}, pinned="gcc 2.0")
        self.assertTrue(any("gcc 2.0" in f for f in failures))

    def test_other_flags_fail(self):
        # a -Wno- switch that hides a class: the census flags no longer match the file
        failures = self.run_check({"-Wa": 3}, {}, flags="-Wall -Wno-a")
        self.assertTrue(any("other flags" in f for f in failures))

    def test_new_flags_written_alone_pass_with_a_note(self):
        self.assertEqual(self.run_check({"-Wa": 3}, {}, flags="-Wall -Wno-a", write=True), [])

    def test_new_flags_with_a_source_change_fail(self):
        failures = self.run_check({"-Wa": 3}, {}, flags="-Wall -Wno-a", write=True, touch=True)
        self.assertTrue(any("change of its own" in f for f in failures))

    def test_no_base_fails_unless_skipped_on_purpose(self):
        failures = self.run_check({"-Wa": 3}, {"-Wa": 3}, base_ref="no-such-branch")
        self.assertTrue(any("no base" in f for f in failures))
        self.assertEqual(self.run_check({"-Wa": 3}, {"-Wa": 3}, base_ref="no-such-branch", no_base=True), [])

    def test_missing_census_fails(self):
        with tempfile.TemporaryDirectory() as d:
            with self.assertRaises(FileNotFoundError):
                warnlimit.counts_from(Path(d))


if __name__ == "__main__":
    unittest.main()
