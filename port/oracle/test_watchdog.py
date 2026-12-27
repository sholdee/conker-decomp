import io
from contextlib import redirect_stderr
from pathlib import Path
import sys
import unittest
from unittest.mock import Mock, patch

with patch.object(sys, "path", [str(Path(__file__).resolve().parents[2] / "tools/dyntrace"), *sys.path]):
    import orarun


class RenderWatchdogTests(unittest.TestCase):
    def run_watchdog(self, paced, ticks, timeout=None):
        state = {"last": 6076, "finished": False}
        samples = iter(ticks)
        clock = Mock(return_value=0)
        core = Mock()

        def advance(_):
            now, frame, finished = next(samples)
            clock.return_value = now
            state.update(last=frame, finished=finished)

        output = io.StringIO()
        with patch.object(orarun.time, "monotonic", clock), patch.object(orarun.time, "sleep", advance), redirect_stderr(output):
            orarun.render_watchdog(state, core, paced, timeout)
        self.assertIsNone(next(samples, None), "watchdog returned before the last scheduled tick")
        self.assertEqual(core.cmd.call_count, int(bool(state.get("stalled"))))
        if state.get("stalled"):
            core.cmd.assert_called_once_with(orarun.m64run.CMD_STOP)
        return state, output.getvalue().splitlines()

    def test_paced_gaps_warn_once_resume_and_rearm(self):
        state, lines = self.run_watchdog(True, [(10, 6076, False), (100, 6076, False), (101, 6077, False),
                                               (111, 6077, False), (250, 6077, False), (251, 6077, False)])
        self.assertTrue(state["stalled"])
        self.assertEqual(len(lines), 3)
        self.assertIn("6076", lines[0])
        self.assertIn("150", lines[0])
        self.assertIn("resumed", lines[1])
        self.assertIn("6077", lines[2])

    def test_unpaced_and_explicit_short_timeouts_stop_quietly(self):
        for paced, timeout, expected in ((False, None, 60), (True, 2, 2), (False, 2, 2)):
            with self.subTest(paced=paced, timeout=timeout):
                state, lines = self.run_watchdog(paced, [(expected - 1, 6076, False), (expected, 6076, False)], timeout)
                self.assertTrue(state["stalled"])
                self.assertEqual(lines, [])

    def test_finished_while_waiting(self):
        state, lines = self.run_watchdog(True, [(151, 6076, True)])
        self.assertFalse(state.get("stalled"))
        self.assertEqual(lines, [])
