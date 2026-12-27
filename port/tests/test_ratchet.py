"""Tests of the shared ratchet rules (port/tools/ratchet.py)."""
import tempfile
import unittest
from pathlib import Path

from checkutil import git, repo_with_base
import ratchet


class Compare(unittest.TestCase):
    """Rows are (limit, pending); a bare number is (limit, 0)."""

    def test_equal_counts_pass(self):
        failures, notes, _ = ratchet.compare({"a": 2}, {"a": 2})
        self.assertEqual((failures, notes), ([], []))

    def test_count_above_the_base_limit_fails(self):
        failures, _, _ = ratchet.compare({"a": 3}, {"a": 3}, {"a": 2})
        self.assertTrue(any("3 is 1 above the base limit 2" in f for f in failures))

    def test_invariant_count_plus_pending_is_the_limit(self):
        failures, _, _ = ratchet.compare({"a": 1}, {"a": 2})
        self.assertTrue(any("Write `a 1`" in f for f in failures))
        failures, _, _ = ratchet.compare({"a": 2}, {"a": 1}, {"a": 2})
        self.assertTrue(any("is not the limit 1" in f for f in failures))
        self.assertEqual(ratchet.compare({"a": 1}, {"a": (3, 2)}, {"a": (3, 2)})[0], [])

    def test_removed_site_lowers_the_limit_and_keeps_pending(self):
        failures, _, _ = ratchet.compare({"a": 3}, {"a": (6, 2)}, {"a": (6, 2)})
        self.assertTrue(any("Write `a 5 pending=2`" in f for f in failures))
        self.assertEqual(ratchet.compare({"a": 3}, {"a": (5, 2)}, {"a": (6, 2)})[0], [])
        # the removed site must not become pending: that is a raise of pending alone
        failures, _, _ = ratchet.compare({"a": 3}, {"a": (6, 3)}, {"a": (6, 2)}, other_paths=[])
        self.assertTrue(any("by the same amount" in f for f in failures))

    def test_raise_only_change_passes_with_a_note(self):
        failures, notes, _ = ratchet.compare({"a": 2, "b": 1}, {"a": (5, 3), "b": 1}, {"a": 2, "b": 1},
                                             other_paths=[])
        self.assertEqual(failures, [])
        self.assertTrue(any("raise-only" in n for n in notes))

    def test_raise_with_other_changes_fails(self):
        # a raise that also changes a check script or the census flags
        failures, _, _ = ratchet.compare({"a": 0}, {"a": (3, 3)}, {"a": 0},
                                         other_paths=["port/tools/porteditcheck.py"])
        self.assertTrue(any("also changes 1 other files (port/tools/porteditcheck.py)" in f for f in failures))
        failures, _, _ = ratchet.compare({"a": 0}, {"a": (3, 3)}, {"a": 0})
        self.assertTrue(any("cannot tell" in f for f in failures))

    def test_raise_of_the_limit_alone_fails(self):
        failures, _, _ = ratchet.compare({"a": 0}, {"a": (3, 0)}, {"a": 0}, other_paths=[])
        self.assertTrue(failures)

    def test_raise_with_new_sites_fails(self):
        failures, _, _ = ratchet.compare({"a": 4}, {"a": 4}, {"a": 0}, other_paths=[])
        self.assertTrue(any("4 is 4 above the base limit 0" in f for f in failures))

    def test_raise_then_sites_passes(self):
        # 1. the raise-only change
        self.assertEqual(ratchet.compare({"a": 0}, {"a": (4, 4)}, {"a": 0}, other_paths=[])[0], [])
        # 2. the change that adds the 4 sites uses the pending amount
        self.assertEqual(ratchet.compare({"a": 4}, {"a": 4}, {"a": (4, 4)}, other_paths=["x.c"])[0], [])
        # 2'. a change that adds 3 of them keeps 1 pending
        self.assertEqual(ratchet.compare({"a": 3}, {"a": (4, 1)}, {"a": (4, 4)}, other_paths=["x.c"])[0], [])
        failures, _, _ = ratchet.compare({"a": 3}, {"a": (4, 4)}, {"a": (4, 4)}, other_paths=["x.c"])
        self.assertTrue(any("Write `a 4 pending=1`" in f for f in failures))

    def test_unrelated_lowering_after_a_raise_keeps_the_pending_amount(self):
        failures, _, _ = ratchet.compare({"a": 0, "b": 2}, {"a": (4, 4), "b": 2}, {"a": (4, 4), "b": 3},
                                         other_paths=["x.c"])
        self.assertEqual(failures, [])

    def test_stale_warning_room_fails_on_the_merge_result(self):
        # two merged lowerings leave 3 warnings with a limit of 4 on port. ci.sh on the merge result (merge base
        # == HEAD, so the base rows are the own rows) finds it; a later change that uses the room is then never
        # merged
        failures, _, _ = ratchet.compare({"gcc game -Wa": 3}, {"gcc game -Wa": 4}, None, open_keys=True,
                                         other_paths=[])
        self.assertTrue(any("the count 3 + pending 0 is not the limit 4" in f for f in failures))

    def test_pending_below_zero_fails(self):
        failures, _, _ = ratchet.compare({"a": 5}, {"a": (4, -1)}, {"a": (4, 4)}, other_paths=["x.c"])
        self.assertTrue(any("never below 0" in f for f in failures))
        failures, _, _ = ratchet.compare({"a": 5}, {"a": (5, 0)}, {"a": (4, 4)}, other_paths=["x.c"])
        self.assertTrue(any("above the base limit 4" in f for f in failures))

    def test_headroom_that_no_raise_gave_fails(self):
        # two merged changes each lowered 5 to 4 for one removed site; the base has 3
        failures, _, _ = ratchet.compare({"a": 3}, {"a": 4}, {"a": 4}, other_paths=[])
        self.assertTrue(any("Write `a 3`" in f for f in failures))
        failures, _, _ = ratchet.compare({"a": 4}, {"a": 4}, {"a": 4}, other_paths=["x.c"], base_counts={"a": 3})
        self.assertTrue(any("headroom that no raise gave" in f for f in failures))

    def test_closed_keys_need_a_limit(self):
        failures, _, _ = ratchet.compare({"a": 0}, {})
        self.assertTrue(failures)
        failures, _, _ = ratchet.compare({"a": 0}, {"a": 0, "zz": 1})
        self.assertTrue(any("does not exist" in f for f in failures))

    def test_open_keys_default_to_zero(self):
        failures, _, _ = ratchet.compare({"new": 1}, {}, open_keys=True)
        self.assertTrue(any("above the base limit 0" in f for f in failures))
        failures, _, _ = ratchet.compare({"gone": 0}, {}, open_keys=True)
        self.assertEqual(failures, [])

    def test_parse_rejects_bad_lines(self):
        with self.assertRaises(ValueError):
            ratchet.parse_limits("gcc game -Wx many\n")
        with self.assertRaises(ValueError):
            ratchet.parse_limits("a 1\na 2\n")
        with self.assertRaises(ValueError):
            ratchet.parse_limits("a pending=2\n")
        self.assertEqual(ratchet.parse_limits("# c\ngcc game -Wx 3  # note\nb 4 pending=1\n"),
                         {"gcc game -Wx": (3, 0), "b": (4, 1)})


class BaseLimits(unittest.TestCase):
    def test_base_is_the_merge_base_file(self):
        with tempfile.TemporaryDirectory() as d:
            tmp = Path(d)
            repo_with_base(tmp, {"port/limits.txt": "a 5\n"})
            (tmp / "port/limits.txt").write_text("a 9\n")
            git(tmp, "commit", "-qam", "raise")
            base, note = ratchet.base_limits(tmp / "port/limits.txt", "port")
            self.assertEqual(base, {"a": (5, 0)})
            self.assertIn("base limits", note)

    def test_new_file_has_no_base(self):
        with tempfile.TemporaryDirectory() as d:
            tmp = Path(d)
            repo_with_base(tmp, {"x": "x\n"})
            (tmp / "port").mkdir()
            (tmp / "port/limits.txt").write_text("a 1\n")
            base, note = ratchet.base_limits(tmp / "port/limits.txt", "port")
            self.assertIsNone(base)
            self.assertIn("is new", note)

    def test_unreadable_base_raises(self):
        with tempfile.TemporaryDirectory() as d:
            tmp = Path(d)
            repo_with_base(tmp, {"port/limits.txt": "a 1\n"})
            with self.assertRaises(ratchet.BaseError):
                ratchet.base_limits(tmp / "port/limits.txt", "no-such-branch")
            (tmp / "outside").mkdir()
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "limits.txt").write_text("a 1\n")
            with self.assertRaises(ratchet.BaseError):
                ratchet.base_limits(Path(d) / "limits.txt", "port")


if __name__ == "__main__":
    unittest.main()
