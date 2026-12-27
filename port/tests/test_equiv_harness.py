"""Tests of the equivalence harness (port/tools/equiv/harness.py)."""
import os
import random
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools" / "equiv"))
import harness  # noqa: E402

NS = os.readlink("/proc/self/ns/pid")


def dead_pid():
    p = subprocess.Popen(["true"])
    p.wait()
    return p.pid


class ChunkDirs(unittest.TestCase):
    def test_stale_directories_go_and_live_ones_stay(self):
        with tempfile.TemporaryDirectory() as d:
            base = Path(d)
            owners = {
                "equiv-dead": "%d 1 %s\n" % (dead_pid(), NS),  # its process exited
                "equiv-reused": "%d 0 %s\n" % (os.getpid(), NS),  # its PID now names another process
                "equiv-live": harness.owner_text(os.getpid()),
                "equiv-parent": harness.owner_text(os.getppid()),
                "equiv-otherns": "%d 1 pid:[1]\n" % dead_pid(),  # a run in another PID namespace
                "equiv-garbage": "not a pid\n",
                "equiv-nostart": "%d\n" % dead_pid(),
                "other-dead": "%d 1 %s\n" % (dead_pid(), NS),  # not a chunk directory
            }
            for name, text in owners.items():
                (base / name).mkdir()
                (base / name / harness.OWNER).write_text(text)
                (base / name / "0.0.pickle").write_bytes(b"x")
            (base / "equiv-new").mkdir()  # a run between its mkdtemp and its owner file
            (base / "equiv-file").write_text("")
            new = Path(harness.chunk_dir(d))
            left = sorted(p.name for p in base.iterdir())
            self.assertEqual(left, sorted(["equiv-live", "equiv-parent", "equiv-otherns", "equiv-garbage",
                                           "equiv-nostart", "other-dead", "equiv-new", "equiv-file", new.name]))
            self.assertTrue(new.name.startswith("equiv-"))
            self.assertEqual((new / harness.OWNER).read_text(), harness.owner_text(os.getpid()))
            self.assertEqual(os.listdir(new), [harness.OWNER])

    def test_killed_run_leaves_a_directory_that_the_next_run_removes(self):
        with tempfile.TemporaryDirectory() as d:
            code = "import sys, harness, os; harness.chunk_dir(sys.argv[1]); os.kill(os.getpid(), 9)"
            subprocess.run([sys.executable, "-c", code, d], cwd=harness.HERE)
            (killed,) = os.listdir(d)
            harness.chunk_dir(d)
            self.assertNotIn(killed, os.listdir(d))
            self.assertEqual(len(os.listdir(d)), 1)


class CompareInvalid(unittest.TestCase):
    def setUp(self):
        self.spec = harness.Spec("test", [], "i", None)
        self.case = harness.Case([], [harness.Region(b"abcd", name="out", out=True)])
        self.n64 = dict(trap=None, ret=1, regions=[b"abcd"], flags=0)
        self.host = dict(mxcsr=1, ret=1, regions=[b"abcd"])

    def test_flush_value_allowance_does_not_cover_invalid(self):
        spec, = harness.load_specs(["fop.add.directed"])
        case = harness.Case([0xC44EDD03, 0xBFA00000], fcr31=0x01000801)
        host = dict(mxcsr=1, ret=0xFFC00000, regions=[])
        with patch.object(harness, "FLUSH", True), patch.object(harness, "run_c", return_value=[host]):
            result = harness.run_chunk(None, None, spec, [case])
        self.assertEqual(result["diffs"], {"value": 1, "trap": 1})
        self.assertIn("N64 C44F2D03, C FFC00000", result["first"]["value"][1])
        allowed = harness.read_expect(harness.HERE / "expected.tsv", "Clang-Release", True)
        self.assertEqual(set(result["diffs"]) - allowed[spec.name], {"trap"})

    def test_equal_outputs_leave_the_invalid_difference(self):
        self.assertEqual(set(harness.compare(self.spec, self.case, self.n64, self.host)), {"trap"})

    def test_wrong_return_and_invalid(self):
        self.host["ret"] = 0
        self.assertEqual(set(harness.compare(self.spec, self.case, self.n64, self.host)), {"value", "trap"})

    def test_wrong_output_and_invalid(self):
        self.host["regions"] = [b"abXd"]
        diffs = harness.compare(self.spec, self.case, self.n64, self.host)
        self.assertEqual(set(diffs), {"value", "trap"})
        self.assertIn("out + 2", diffs["value"])

    def test_n64_trap_has_no_outputs_to_compare(self):
        self.assertEqual(harness.compare(self.spec, self.case, {"trap": "V (invalid)"}, self.host), {})
        diffs = harness.compare(self.spec, self.case, {"trap": "E (NaN operand)"}, self.host)
        self.assertEqual(set(diffs), {"operand"})


class StarFieldCases(unittest.TestCase):
    def test_camera_sequence_survives_denormal_split(self):
        from specs import starfield

        spec, denormal = starfield.SPECS
        self.assertEqual(len(list(denormal.cases(random.Random(denormal.name), 1))), 4)
        cameras = [c for c in spec.cases(random.Random(spec.name), 1) if c.note.startswith("camera")]
        self.assertEqual(len(cameras), 16)
        # Case 64 before the split is the fifth camera. Clamping its negative left edge changes the result.
        case = cameras[4]
        self.assertEqual(case.note, "camera view 2")
        views = next(r.data for r in case.regions if r.addr == starfield.VIEWS)
        left = 2 * starfield.VIEW_SIZE + 0x2C
        self.assertEqual(views[left:left + 4].hex(), "c20b0ce7")  # -34.7626


class ExpectRows(unittest.TestCase):
    """The build and mode columns of --expect."""
    ROWS = ("# a comment\n"
            "fop.add.directed\toperand\tNaN operands\n"
            "fop.add.directed\tvalue\ta tiny result\t\tflush\n"
            "prop_waveVerticesWeighted\toperand\ta denormal weight\t\tflush\n"
            "math_cos\ttrap\tonly in one build\tClang-Release\n"
            "math_cos\toverflow\tonly in the default mode of one build\tGNU-Release\tdefault\n")

    def read(self, build, flush, rows=ROWS):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "expected.tsv"
            path.write_text(rows)
            return harness.read_expect(path, build, flush)

    def test_default_mode_leaves_out_the_flush_rows(self):
        self.assertEqual(self.read("GNU-Release", False),
                         {"fop.add.directed": {"operand"}, "math_cos": {"overflow"}})

    def test_flush_mode_takes_them(self):
        self.assertEqual(self.read("Clang-Release", True),
                         {"fop.add.directed": {"operand", "value"}, "prop_waveVerticesWeighted": {"operand"},
                          "math_cos": {"trap"}})

    def test_unknown_mode_fails(self):
        with self.assertRaises(SystemExit):
            self.read("Clang-Release", False, "math_cos\ttrap\treason\t\tflushed\n")

    def test_the_real_file_has_flush_only_rows(self):
        real = Path(__file__).resolve().parents[1] / "tools" / "equiv" / "expected.tsv"
        default, flush = harness.read_expect(real, "", False), harness.read_expect(real, "", True)
        self.assertNotIn("value", default["fop.add.directed"])
        self.assertIn("value", flush["fop.add.directed"])
        self.assertNotIn("prop_waveVerticesWeighted", default)
        self.assertNotIn("value", flush["effect_drawStarField"])
        self.assertNotIn("effect_drawStarField.denormal", default)
        self.assertEqual(flush["effect_drawStarField.denormal"], {"value"})


if __name__ == "__main__":
    unittest.main()
