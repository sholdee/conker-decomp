"""compare_play's rule for stalls.log: noise of the machine on one side is no difference, the fake game's wait is."""
import importlib.util
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest

SOURCE = Path(__file__).resolve().parents[1] / "launcher/play/tests/compare_play.py"
NOISE = (b"faults t=3916.350 thread=launcher count=4\n"
         b"stall t=3917.100 ms=61.2 thread=launcher call=journal-write faults=0\n"
         b"stall t=3917.900 ms=210.0 thread=launcher call=game-state-wait faults=0\n")
LONG_WAIT = b"stall t=3943.035 ms=500.1 thread=launcher call=game-state-wait faults=0\n"


def load():
    spec = importlib.util.spec_from_file_location("compare_play", SOURCE)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class StallsTest(unittest.TestCase):
    def setUp(self):
        self.module = load()
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory()))

    def side(self, name, stalls):
        session = self.root / name / "sessions/2026-12-22_13-26-20"
        session.mkdir(parents=True)
        (session / "journal").write_bytes(b"pads")
        if stalls is not None:
            (session / "stalls.log").write_bytes(stalls)
        return {"status": 0, "stderr": [], "children": [], "messages": [], "mix": {"channel": 0, "log": None},
                "files": self.module.collect(self.root / name)}

    def problems(self, python, native, name="stand-in"):
        # A name that is not in WAITS, so that only the files are compared.
        case = SimpleNamespace(name=name, status=0, mkdir_fails=False, mix=None)
        number = len(list(self.root.iterdir()))
        return self.module.compare(case, self.side(f"python{number}", python), self.side(f"native{number}", native))

    def test_noise_on_one_side_is_no_difference(self):
        for python, native in ((None, NOISE), (NOISE, None), (LONG_WAIT, NOISE + LONG_WAIT)):
            self.assertEqual(self.problems(python, native), [])

    def test_the_long_wait_must_be_on_both_sides(self):
        for python, native, side in ((LONG_WAIT, None, "native"), (None, LONG_WAIT, "python"),
                                     (LONG_WAIT, NOISE, "native")):
            problems = self.problems(python, native)
            self.assertEqual(len(problems), 1)
            self.assertIn("stalls.log: missing in " + side, problems[0])

    def test_a_case_of_waits_needs_its_stalls_log(self):
        # A loss on both sides looks equal: a case of WAITS (Linux) must have the long wait in each stalls.log.
        name = sorted(self.module.WAITS)[0]
        problems = self.problems(None, None, name)
        if self.module.WINDOWS:
            self.assertEqual(problems, [])
        else:
            self.assertEqual(problems, ["python: no stalls.log with the long wait of the fake game",
                                        "native: no stalls.log with the long wait of the fake game"])
        self.assertEqual(self.problems(LONG_WAIT, LONG_WAIT, name), [])


if __name__ == "__main__":
    unittest.main()
