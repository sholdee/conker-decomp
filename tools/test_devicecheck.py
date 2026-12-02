#!/usr/bin/env python3
"""Tests of tools/devicecheck.py's limits and ledger of pending devices (limit_problems, read_pending): a raise
ahead of the change that uses it, that change, and the ways around the ratchet that the check must refuse.

    python3 tools/test_devicecheck.py

They need no code tree: the counts, limits and ledger rows are written here. Only two classes change; the others
keep count == limit.
"""
import sys, tempfile, unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import devicecheck  # noqa: E402

C = devicecheck.CLASSES
MASTER = {c: 10 for c in C}   # counts on master, which has no pending devices: limits == counts


def counts(**d):
    out = dict(MASTER)
    out.update(d)
    return out


def row(function="actor_update", cls="empty_stmt", count=1, obj="game/Actor/Update/update"):
    return (function, obj, cls, count, "closeout device review, 2026-12-02")


RAISE = [row(), row(cls="matching_comments")]


class Ledger(unittest.TestCase):
    def check(self, n, own, base, own_rows=(), base_rows=()):
        return devicecheck.limit_problems(n, own, base, list(own_rows), list(base_rows))

    def test_master_exact(self):
        self.assertEqual(self.check(MASTER, MASTER, MASTER), ([], []))

    def test_raise_ahead(self):
        # the raise: ledger rows and limits +1 each, no code change; on master afterwards, limits == counts + pending
        raised = counts(empty_stmt=11, matching_comments=11)
        failures, notes = self.check(MASTER, raised, MASTER, RAISE, [])
        self.assertEqual(failures, [])
        self.assertIn("raises the limits (matching_comments +1, empty_stmt +1)", notes[0])
        self.assertEqual(self.check(MASTER, raised, raised, RAISE, RAISE), ([], []))   # master after the raise

    def test_user_after_raise(self):
        # the change that adds the devices removes the rows and keeps the limits
        raised = counts(empty_stmt=11, matching_comments=11)
        n = counts(empty_stmt=11, matching_comments=11)
        self.assertEqual(self.check(n, raised, raised, [], RAISE), ([], []))
        self.assertEqual(self.check(n, raised, raised, [], []), ([], []))   # master after it

    def test_user_takes_one_of_two_rows(self):
        raised = counts(empty_stmt=12)
        base_rows = [row(), row(function="actor_other")]
        self.assertEqual(self.check(counts(empty_stmt=11), raised, raised, [row(function="actor_other")], base_rows),
                         ([], []))

    def test_old_style_raise_fails(self):
        # limits raised with no ledger rows: the limit is not count + pending
        failures, _ = self.check(MASTER, counts(empty_stmt=11), MASTER)
        self.assertEqual(len(failures), 1)
        self.assertIn("Set empty_stmt to 10", failures[0])
        self.assertIn("a raise adds its devices to tools/devices_pending.tsv", failures[0])

    def test_device_without_row_fails(self):
        failures, _ = self.check(counts(empty_stmt=11), MASTER, MASTER)
        self.assertTrue(any("1 above what the base allows (10" in f for f in failures))

    def test_device_with_raise_in_the_same_change_fails(self):
        # rows, raised limits and the devices in one change: the base allows no new device
        raised = counts(empty_stmt=11, matching_comments=11)
        failures, _ = self.check(counts(empty_stmt=11, matching_comments=11), raised, MASTER, RAISE, [])
        self.assertTrue(any("above what the base allows" in f for f in failures))
        self.assertTrue(any("A raise must be a pull request of its own" in f for f in failures))

    def test_device_while_rows_pending_but_kept_fails(self):
        # the rows are on master, but the change adds the device without removing a row
        raised = counts(empty_stmt=11)
        failures, _ = self.check(counts(empty_stmt=11), raised, raised, [row()], [row()])
        self.assertTrue(any("above what the base allows (10" in f for f in failures))

    def test_row_of_another_class_fails(self):
        raised = counts(byte_pun=11)
        failures, _ = self.check(counts(empty_stmt=11), raised, raised, [], [row(cls="byte_pun")])
        self.assertTrue(any(f.startswith("empty_stmt: 1 above") for f in failures))

    def test_lower_limit_without_removing_devices_fails(self):
        failures, _ = self.check(MASTER, counts(empty_stmt=9), MASTER)
        self.assertEqual(len(failures), 1)
        self.assertIn("Set empty_stmt to 10", failures[0])

    def test_lower_pending_limit_without_removing_row_fails(self):
        raised = counts(empty_stmt=11)
        failures, _ = self.check(MASTER, MASTER, raised, [row()], [row()])
        self.assertIn("Set empty_stmt to 11", failures[0])

    def test_remove_devices_and_lower(self):
        self.assertEqual(self.check(counts(empty_stmt=8), counts(empty_stmt=8), MASTER), ([], []))

    def test_remove_devices_without_lowering_fails(self):
        failures, _ = self.check(counts(empty_stmt=8), MASTER, MASTER)
        self.assertIn("Set empty_stmt to 8", failures[0])

    def test_raise_and_remove_devices_fails(self):
        failures, _ = self.check(counts(byte_pun=9), counts(byte_pun=9, empty_stmt=11), MASTER, [row()], [])
        self.assertTrue(any("A raise must be a pull request of its own" in f for f in failures))

    def test_drop_a_row_and_lower(self):
        # an approval that is not used any more: its row goes and the limit comes down
        raised = counts(empty_stmt=11)
        self.assertEqual(self.check(MASTER, MASTER, raised, [], [row()]), ([], []))

    def test_missing_limits(self):
        own = dict(MASTER)
        del own["volatile"]
        failures, _ = self.check(MASTER, own, MASTER)
        self.assertIn("volatile: tools/devices_max.txt in this change has no limit", failures[0])
        failures, _ = self.check(MASTER, dict(MASTER, bogus=1), MASTER)
        self.assertIn("names a class that does not exist", failures[0])


class ReadPending(unittest.TestCase):
    def read(self, text):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "devices_pending.tsv"
            p.write_text(text)
            return devicecheck.read_pending(p)

    def test_rows(self):
        text = "# header\nactor_update\tgame/Actor/Update/update\tempty_stmt\t2\t#342 review\n"
        self.assertEqual(self.read(text), [("actor_update", "game/Actor/Update/update", "empty_stmt", 2, "#342 review")])
        self.assertEqual(devicecheck.read_pending(None), [])
        self.assertEqual(devicecheck.read_pending("/nonexistent/devices_pending.tsv"), [])

    def test_bad_rows(self):
        for bad in ("actor_update\tobj\tempty_stmt\t0\tv",       # count 0
                    "actor_update\tobj\tnot_a_class\t1\tv",      # unknown class
                    "actor_update\tobj\tempty_stmt\t1",          # no verdict
                    "actor_update\tobj\tempty_stmt\t1\t ",       # empty verdict
                    "1actor\tobj\tempty_stmt\t1\tv",             # not a function name
                    "actor_update obj empty_stmt 1 v"):          # spaces, not tabs
            with self.subTest(bad=bad), self.assertRaises(SystemExit):
                self.read(bad + "\n")
        with self.assertRaises(SystemExit):
            self.read("f\to\tempty_stmt\t1\tv\nf\to\tempty_stmt\t1\tv\n")


if __name__ == "__main__":
    unittest.main()
