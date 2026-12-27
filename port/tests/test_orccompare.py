"""Tests of port/tools/orccompare.py and port/tools/genstate.py (the port side of the oracle)."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

PORT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(PORT / "oracle"))
import oracle  # noqa: E402
import orc  # noqa: E402

ENTRIES, CRC = oracle.read_state(PORT / "oracle" / "state.us.tsv")
TYPES = [orc.TYPES[e["type"]] for e in ENTRIES]
N = len(TYPES)


def state(frame, values):
    return (orc.STATE, orc.MAIN_THREAD, [frame, 100 + frame, 1] + values + [0] * orc.state_masks(N))


def write(path, states, status=0, mode=0):
    records = list(states) + [(orc.END, 0, [len(states), status])]
    orc.write(path, {"state_crc": CRC, "status": status, "mode": mode}, TYPES, records)


def stale(data):
    return (orc.STALE, orc.MAIN_THREAD, [1, len(data)] + orc.bytes_payload(data))


class OrcCompareTest(unittest.TestCase):
    def run_compare(self, rec_states, port_states, port_status=0, port_mode=1):
        with tempfile.TemporaryDirectory() as d:
            rec, out = Path(d) / "rec.orc", Path(d) / "port.orc"
            write(rec, rec_states)
            write(out, port_states, port_status, port_mode)
            p = subprocess.run([sys.executable, str(PORT / "tools" / "orccompare.py"), str(rec), str(out)],
                               capture_output=True, text=True)
            return p.returncode, p.stdout

    def test_equal_runs_match(self):
        s = [state(i, [i] * N) for i in range(3)]
        code, out = self.run_compare(s, s)
        self.assertEqual(code, 0, out)
        self.assertIn("3 STATE records match", out)

    def test_development_replay_is_never_a_strict_result(self):
        """Header mode 2: a banner on the first and last lines, and status 3 for a full match."""
        s = [state(i, [i] * N) for i in range(3)]
        code, out = self.run_compare(s, s, port_mode=2)
        lines = out.strip().splitlines()
        self.assertEqual(code, 3, out)
        self.assertIn("DEVELOPMENT REPLAY", lines[0])
        self.assertIn("not a strict result", lines[-1])
        code, out = self.run_compare(s, s[:1] + [state(1, [9] * N)], port_mode=2)
        self.assertEqual(code, 1, out)
        self.assertIn("not a strict result", out)

    def test_stale_reads_must_match(self):
        """STALE records: the port's must be the recording's in each frame that it finished."""
        a, b = bytes.fromhex("be11929cbe7e75"), bytes.fromhex("03f824f0000000")
        rec = [state(0, [0] * N), stale(a), state(1, [1] * N), stale(b)]
        self.assertEqual(self.run_compare(rec, rec)[0], 0)
        code, out = self.run_compare(rec, [state(0, [0] * N), stale(b), state(1, [1] * N), stale(b)])
        self.assertEqual(code, 1, out)
        self.assertIn("STALE read 0", out)
        self.assertIn("be11929cbe7e75", out)
        code, out = self.run_compare(rec, [state(0, [0] * N), state(1, [1] * N)])
        self.assertEqual(code, 1, out)
        self.assertIn("did not take site 1 of logic frame 1", out)
        # The port stopped inside logic frame 1, before its read: only the stop is a difference.
        code, out = self.run_compare(rec, [state(0, [0] * N)])
        self.assertEqual(code, 1, out)
        self.assertNotIn("STALE", out)
        self.assertIn("the port stopped", out)

    def test_rendered_frame_is_left_out(self):
        a = [state(0, [7] * N)]
        b = [(orc.STATE, orc.MAIN_THREAD, [0, 999, 1] + [7] * N + [0] * orc.state_masks(N))]
        self.assertEqual(self.run_compare(a, b)[0], 0)

    def test_first_difference_names_the_entry(self):
        a = [state(i, [i] * N) for i in range(3)]
        b = [state(0, [0] * N), state(1, [1] * (N - 1) + [5]), state(2, [9] * N)]
        code, out = self.run_compare(a, b)
        self.assertEqual(code, 1)
        self.assertIn("STATE record 1", out)
        self.assertIn(ENTRIES[-1]["name"], out)
        self.assertNotIn("STATE record 2", out)

    def test_short_port_run_says_where_it_stopped(self):
        a = [state(i, [i] * N) for i in range(3)]
        code, out = self.run_compare(a, a[:1], port_status=2)
        self.assertEqual(code, 1)
        self.assertIn("stopped (stalled) after 1 STATE records; the recording has 3", out)


class GenStateTest(unittest.TestCase):
    def test_table_matches_the_list(self):
        with tempfile.TemporaryDirectory() as d:
            out = Path(d) / "state_tab.c"
            subprocess.run([sys.executable, str(PORT / "tools" / "genstate.py"),
                            str(PORT / "oracle" / "state.us.tsv"), str(out)], check=True)
            c = out.read_text()
        self.assertIn(f"port_stateCount = {N};", c)
        self.assertIn(f"port_stateCrc = 0x{CRC:08X}u;", c)
        self.assertIn("{" + ", ".join(map(str, TYPES)) + "}", c)
        # the big-endian word view of the u64 random state reads the high word first
        self.assertIn("(u32)(gRandomState >> 32)", c)
        for i in range(N):
            self.assertIn(f"values[{i}] =", c)


if __name__ == "__main__":
    unittest.main()
