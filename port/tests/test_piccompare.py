"""Run with python3 -B -m unittest discover -s port/tests -p test_piccompare.py."""
import json
import os
from pathlib import Path
import signal
import struct
import subprocess
import sys
import tempfile
import threading
import time
import types
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import piccompare as pc

REC = "0123456789abcdef"


def picture_records(tasks):
    """Tasks alternate between framebuffers 0 and 1, as the game draws them: each task changes one buffer."""
    hashes, out = [1000, 2000], []
    for task in range(1, tasks + 1):
        hashes[task % 2] += 1
        out.append([task, task + 4, 320 << 16 | 240, 0, hashes[0], hashes[1]])
    return out


class CompareTest(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name)
        self.known = self.root / "known.tsv"
        self.known.write_text("segment\trecording\tfirst\tlast\tgroup\tproof\n")

    def write_run(self, name, width, records, *, reasons=None, meta=None, bits=None, tail=b"", states=None):
        folder = self.root / name
        folder.mkdir()
        with (folder / "hash.bin").open("wb") as file:
            file.write(struct.pack("<4sIII", b"NPH1", 32, bits or width, 0))
            for record in records:
                file.write(struct.pack("<IIIIQQ", *record))
            file.write(tail)
        lines = []
        for record in records:
            reason = (reasons or {}).get(record[0], "end")
            lines.append(f"conker: picture task {record[0]}: {reason} at 8010baa0 (df000000 00000000), 5 pixel changes")
            lines.append(f"conker: picture task {record[0]}: first change (2,0) at 800e9d84: f7ee -> fffc")
        lines.append(f"conker: oracle: {states or 30} STATE records, 9 equal VALUE reads")
        (folder / "game.log").write_text("\n".join(lines) + "\n")
        info = dict(segment="w3", width=width, frames=30, recording=REC, commit="abc", build_commit="abc", rc=0,
                    replay_ok=True)
        info.update(meta or {})
        (folder / "run.json").write_text(json.dumps(info))
        return folder

    def known_row(self, first, last, group="6", recording=REC):
        with self.known.open("a") as file:
            file.write(f"w3\t{recording}\t{first}\t{last}\t{group}\tgroup {group}: a reason\n")

    def check(self, a, b):
        return pc.compare(a, b, self.known)

    def test_equal_runs_pass(self):
        ok, line = self.check(self.write_run("a", 32, picture_records(20)), self.write_run("b", 64, picture_records(20)))
        self.assertTrue(ok, line)
        self.assertEqual(line, "PASS: 20 pictures compared, 0 differ, all listed")

    def test_changed_picture_fails_at_its_task_only(self):
        other = picture_records(20)
        # Task 5 draws framebuffer 1. Its hash stays different until task 7 draws that buffer again.
        other[4][5] += 77
        other[5][5] += 77
        ok, line = self.check(self.write_run("a", 32, picture_records(20)), self.write_run("b", 64, other))
        self.assertFalse(ok)
        self.assertIn("1 differ, 1 not listed. First not listed: task 5 (STATE 9), framebuffer 1", line)
        self.assertIn("tasks 5 to 5 (1): not listed", line)

    def test_listed_range_passes_and_vanished_range_gives_a_note(self):
        other = picture_records(20)
        other[4][5] += 77
        other[5][5] += 77
        self.known_row(4, 6)
        self.known_row(15, 16, group="9")
        self.known_row(4, 6, recording="ffffffffffffffff")
        ok, line = self.check(self.write_run("a", 32, picture_records(20)), self.write_run("b", 64, other))
        self.assertTrue(ok, line)
        self.assertIn("PASS: 20 pictures compared, 1 differ, all listed (group 6)", line)
        self.assertIn("note: listed group 9 tasks 15 to 16 no longer differ", line)

    def test_a_wide_listed_row_fails(self):
        other = picture_records(20)
        other[9][4] += 77
        self.known_row(1, 20)
        ok, line = self.check(self.write_run("a", 32, picture_records(20)), self.write_run("b", 64, other))
        self.assertFalse(ok, line)
        self.assertIn("listed group 6 tasks 1 to 20 is wider than its pictures 10 to 10 (margin 2)", line)
        self.known.write_text("segment\trecording\tfirst\tlast\tgroup\tproof\n")
        self.known_row(8, 12)
        ok, line = self.check(self.root / "a", self.root / "b")
        self.assertTrue(ok, line)

    def test_a_listed_row_with_a_gap_fails(self):
        records = picture_records(1100)
        other = picture_records(1100)
        for task in (500, 750, 1000):
            other[task - 1][4] += 77
        self.known_row(500, 1000)
        ok, line = self.check(self.write_run("a", 32, records), self.write_run("b", 64, other))
        self.assertFalse(ok, line)
        self.assertIn("listed group 6 tasks 500 to 1000 holds pictures with gaps over 3 tasks "
                      "(500 to 500, 750 to 750, 1000 to 1000)", line)

    def test_a_stop_inside_a_listed_row_fails(self):
        self.known_row(11, 13)
        other = picture_records(20)
        other[11][5] += 77
        ok, line = self.check(self.write_run("a", 32, picture_records(20)),
                              self.write_run("b", 64, other, reasons={12: "texture rectangle state"}))
        self.assertFalse(ok, line)
        self.assertIn("1 stops differ. First stop: task 12", line)

    def test_degenerate_runs_fail(self):
        constant = [[t, t + 4, 320 << 16 | 240, 0, 5, 5] for t in range(1, 21)]
        no_size = picture_records(20)
        no_size[3][2] = 0
        no_buffer = picture_records(20)
        no_buffer[0][4] = 0
        for what, records, message in (("constant", constant, "only 1 different framebuffer hashes in 20 tasks"),
                                       ("size", no_size, "task 4 has screen size 0"),
                                       ("buffer", no_buffer, "task 1 has no framebuffer")):
            with self.subTest(what):
                ok, line = self.check(self.write_run(f"a-{what}", 32, records),
                                      self.write_run(f"b-{what}", 64, records))
                self.assertFalse(ok, line)
                self.assertIn(message, line)

    def test_a_listed_row_of_another_recording_does_not_apply(self):
        other = picture_records(20)
        other[4][5] += 77
        self.known_row(4, 6, recording="ffffffffffffffff")
        ok, line = self.check(self.write_run("a", 32, picture_records(20)), self.write_run("b", 64, other))
        self.assertFalse(ok, line)

    def test_other_stop_reason_fails(self):
        ok, line = self.check(self.write_run("a", 32, picture_records(20)),
                              self.write_run("b", 64, picture_records(20), reasons={12: "texture rectangle state"}))
        self.assertFalse(ok)
        self.assertIn("task 12 (STATE 16), stop: 'end' at 32 bits, 'texture rectangle state' at 64 bits", line)

    def test_incomplete_or_mismatched_runs_fail(self):
        good = picture_records(20)
        cases = {
            "part record": dict(tail=b"\0" * 7),
            "status": dict(meta=dict(rc=1)),
            "replay": dict(meta=dict(replay_ok=False)),
            "header bits": dict(bits=32),
            "STATE line": dict(states=29),
            "recording": dict(meta=dict(recording="ffffffffffffffff")),
            "commit": dict(meta=dict(commit="other")),
            "build": dict(meta=dict(build_commit="other")),
            "stale build at both widths": dict(meta=dict(build_commit=None)),
        }
        for what, change in cases.items():
            with self.subTest(what):
                a = self.write_run(f"a-{what}", 32, good, meta=change.get("meta") if what.startswith("stale") else None)
                b = self.write_run(f"b-{what}", 64, good, **change)
                ok, line = self.check(a, b)
                self.assertFalse(ok, line)
                self.assertTrue(line.startswith("FAIL: "), line)

    def test_missing_or_empty_hash_file_fails(self):
        a = self.write_run("a", 32, picture_records(5))
        b = self.write_run("b", 64, [])
        self.assertIn("has no records", self.check(a, b)[1])
        (b / "hash.bin").unlink()
        self.assertIn("cannot read", self.check(a, b)[1])

    def test_two_runs_of_one_width_fail(self):
        ok, line = self.check(self.write_run("a", 32, picture_records(5)), self.write_run("b", 32, picture_records(5)))
        self.assertFalse(ok)
        self.assertIn("expected a 32-bit and a 64-bit run", line)

    def test_other_task_counts_fail(self):
        ok, line = self.check(self.write_run("a", 32, picture_records(5)), self.write_run("b", 64, picture_records(6)))
        self.assertFalse(ok)
        self.assertIn("5 and 6 picture tasks", line)

    def test_log_without_the_last_task_fails(self):
        a = self.write_run("a", 32, picture_records(5))
        b = self.write_run("b", 64, picture_records(5))
        log = (b / "game.log").read_text().replace("picture task 5:", "picture task 4:")
        (b / "game.log").write_text(log)
        ok, line = self.check(a, b)
        self.assertFalse(ok)
        self.assertIn("last picture task is 4", line)

    def test_other_state_fails(self):
        other = picture_records(5)
        other[2][1] += 1
        ok, line = self.check(self.write_run("a", 32, picture_records(5)), self.write_run("b", 64, other))
        self.assertFalse(ok)
        self.assertIn("task 3: STATE 7 at 32 bits, 8 at 64 bits", line)

    def run_tool(self, planted, replay=None):
        """run with the game replaced by fixture runs: the exit status that a gate step reads."""
        refs = self.root / "refs"
        (refs / "w3").mkdir(parents=True, exist_ok=True)
        (refs / "w3" / "reference-prefix.orc").write_bytes(b"recording")
        (refs / "strict-segments/tools").mkdir(parents=True, exist_ok=True)
        (refs / "strict-segments/tools/compare.py").write_text("")
        jobs = self.root / "jobs.txt"
        jobs.write_text("w3 w3 30\nb1 w3 30\n")
        for width in (32, 64):
            (self.root / f"tree{width}").mkdir(exist_ok=True)
            (self.root / f"tree{width}" / "conker").write_bytes(b"")
        rom = self.root / "rom.z64"
        rom.write_bytes(b"")

        started = []

        def fake(segment, width, ref, frames, args, cancelled, build):
            if cancelled.is_set():
                return segment, width, "RuntimeError: not started: the run was stopped"
            started.append((segment, width))
            if planted == "error":
                cancelled.set()
                return segment, width, "RuntimeError: a failure"
            records = picture_records(20)
            if planted and width == 64:
                records[9][4] += 1
            folder = self.write_run(f"fixture-{planted}-{segment}-{width}", width, records,
                                    meta=dict(recording=pc.recording_id(ref), commit=build["commit"],
                                              build_commit=build["build_commit"]))
            (args.out / segment / str(width)).mkdir(parents=True)
            for name in ("hash.bin", "game.log", "run.json"):
                (folder / name).rename(args.out / segment / str(width) / name)
            return segment, width, None

        def identity(args):
            return dict(commit="c0ffee", build_commit="c0ffee", binary={32: "x", 64: "y"}), []

        out = self.root / f"out-{planted}"
        argv = ["run", "w3", "b1", "-j", "1", "--no-wait-file", "--jobs", str(jobs), "--refs-root", str(refs), "--out", str(out), "--known",
                str(self.known), "--build32", str(self.root / "tree32"), "--build64", str(self.root / "tree64")]
        with patch.object(pc, "replay", replay or fake), patch.object(pc, "build_identity", identity), \
                patch.object(pc, "ROM", rom), patch("os.nice"), patch("resource.setrlimit"), patch("signal.signal"):
            status = pc.main(argv)
        return status, (out / "summary").read_text(), started

    def test_run_exit_status(self):
        status, summary, _ = self.run_tool(planted=False)
        self.assertEqual(status, 0, summary)
        self.assertIn("w3 PASS: 20 pictures compared, 0 differ", summary)
        status, summary, _ = self.run_tool(planted=True)
        self.assertEqual(status, 1, summary)
        self.assertIn("w3 FAIL: 20 pictures compared, 1 differ, 1 not listed. First not listed: task 10", summary)

    def test_a_failed_run_stops_the_rest(self):
        status, summary, started = self.run_tool(planted="error")
        self.assertEqual(status, 1, summary)
        self.assertIn("w3 32 bits: RuntimeError: a failure", summary)
        self.assertEqual(started, [("w3", 32)])
        self.assertEqual(summary.count("not started: the run was stopped"), 3, summary)
        self.assertNotIn("PASS", summary)

    def fake_game(self):
        """A program that runs until it is stopped and writes its process id first."""
        game = self.root / "fakegame"
        game.write_text("#!/bin/sh\necho $$ > \"$0.pid\"\nexec sleep 300\n")
        game.chmod(0o755)
        lock = self.root / "lock"
        lock.write_text("")
        return game, lock

    def wait_pid(self, game):
        for _ in range(100):
            if Path(f"{game}.pid").exists() and Path(f"{game}.pid").read_text().strip():
                return int(Path(f"{game}.pid").read_text())
            time.sleep(0.05)
        self.fail("the fake game did not start")

    @staticmethod
    def alive(pid):
        try:
            os.kill(pid, 0)
        except ProcessLookupError:
            return False
        state = Path(f"/proc/{pid}/stat").read_text().split()[2] if Path(f"/proc/{pid}/stat").exists() else "Z"
        return state != "Z"

    @unittest.skipUnless(sys.platform.startswith("linux"), "Linux process control")
    def test_a_stopped_run_stops_its_game(self):
        game, lock = self.fake_game()
        refs = self.root / "ref"
        refs.mkdir()
        for name in ("reference-prefix.orc", "seed.eep"):
            (refs / name).write_bytes(b"x")
        args = types.SimpleNamespace(out=self.root / "out", games={32: game}, wait_file=None, wait_timeout=60,
                                     lock=lock, count=None)
        build = dict(commit="c", build_commit="c", binary={32: pc.file_sha(game)})
        cancelled = threading.Event()
        with patch.object(pc, "START_GAP", 0), patch.object(pc, "game_cap", lambda: 99):
            worker = threading.Thread(target=lambda: setattr(self, "result",
                                                             pc.replay("w3", 32, refs, 30, args, cancelled, build)))
            worker.start()
            pid = self.wait_pid(game)
            self.assertTrue(self.alive(pid))
            cancelled.set()
            worker.join(60)
        self.assertFalse(worker.is_alive())
        self.assertIn("interrupted", self.result[2])
        self.assertFalse(self.alive(pid))

    def test_a_failed_setup_stops_the_run(self):
        game, lock = self.fake_game()
        refs = self.root / "ref"
        refs.mkdir()
        (refs / "reference-prefix.orc").write_bytes(b"x")  # no seed.eep
        args = types.SimpleNamespace(out=self.root / "out", games={32: game}, wait_file=None, wait_timeout=60,
                                     lock=lock, count=None)
        cancelled = threading.Event()
        segment, width, error = pc.replay("w3", 32, refs, 30, args, cancelled,
                                          dict(commit="c", build_commit="c", binary={32: "x"}))
        self.assertIn("seed.eep", error)
        self.assertTrue(cancelled.is_set())
        self.assertFalse(Path(f"{game}.pid").exists(), "a game started")
        meta = json.loads((self.root / "out/w3/32/run.json").read_text())
        self.assertIn("seed.eep", meta["error"])

    def test_an_error_in_the_run_loop_stops_the_queued_replays(self):
        calls = []

        def fake(segment, width, ref, frames, args, cancelled, build):
            # A b1 replay records whether the stop comes (the real replay then starts no game).
            calls.append(cancelled.wait(5) if segment == "b1" else cancelled.is_set())
            return segment, width, None

        def broken(*_):
            raise ValueError("broken compare")

        with patch.object(pc, "compare", broken):
            with self.assertRaises(ValueError):
                self.run_tool(planted=False, replay=fake)
        # w3 32 and w3 64 ran; the compare failed; the queued b1 replays saw the stop.
        self.assertEqual(calls, [False, False, True, True])

    @unittest.skipUnless(sys.platform.startswith("linux"), "Linux process control")
    def test_a_killed_tool_stops_its_game(self):
        game, lock = self.fake_game()
        tools = Path(pc.__file__).parent
        code = ("import sys, threading, types; sys.path.insert(0, sys.argv[1]); import piccompare as pc; "
                "pc.START_GAP = 0; pc.game_cap = lambda: 99; "
                "args = types.SimpleNamespace(wait_file=None, wait_timeout=60, lock=pc.Path(sys.argv[3]), count=None); "
                "g = pc.start_game([sys.argv[2]], None, None, args, threading.Event()); g.wait()")
        tool = subprocess.Popen([sys.executable, "-B", "-c", code, str(tools), str(game), str(lock)])
        try:
            pid = self.wait_pid(game)
            self.assertTrue(self.alive(pid))
            tool.send_signal(signal.SIGKILL)
            tool.wait(30)
            for _ in range(100):
                if not self.alive(pid):
                    break
                time.sleep(0.05)
            self.assertFalse(self.alive(pid), "the game outlived the killed tool")
        finally:
            if tool.poll() is None:
                tool.kill()

    def test_build_identity_refuses_other_trees_and_changes(self):
        tree = self.root / "tree"
        tree.mkdir()
        (tree / "CMakeCache.txt").write_text("CMAKE_HOME_DIRECTORY:INTERNAL=/somewhere/else/port\n")
        args = types.SimpleNamespace(trees={64: tree}, games={64: tree / "conker"}, no_build_check=False)
        clean = subprocess.CompletedProcess([], 0, stdout="")
        with patch.object(pc.subprocess, "run", side_effect=[clean, clean, clean]) as run:
            build, problems = pc.build_identity(args)
        self.assertEqual(problems, [f"the 64-bit tree {tree} is configured for /somewhere/else/port, "
                                    f"not for {pc.ROOT / 'port'}"])
        self.assertIsNone(build["build_commit"])
        self.assertEqual(run.call_count, 3, "no build may start")
        dirty = subprocess.CompletedProcess([], 0, stdout=" M port/src/platform/sp.c")
        untracked = subprocess.CompletedProcess([], 0, stdout="?? port/src/asm/new.c")
        for outputs, expected in (([clean, untracked, clean], ["port/ or conker/ has untracked files: port/src/asm/new.c"]),
                                  ([clean, dirty, dirty], ["the worktree has changes to tracked files"])):
            with patch.object(pc.subprocess, "run", side_effect=outputs):
                build, problems = pc.build_identity(args)
            self.assertEqual(problems, expected)
            self.assertIsNone(build["build_commit"])

    def test_build_identity_links_the_program_again(self):
        tree = self.root / "tree"
        tree.mkdir()
        (tree / "CMakeCache.txt").write_text(f"CMAKE_HOME_DIRECTORY:INTERNAL={pc.ROOT / 'port'}\n")
        (tree / "conker").write_bytes(b"a program copied into the tree")
        args = types.SimpleNamespace(trees={64: tree}, games={64: tree / "conker"}, no_build_check=False)
        clean = subprocess.CompletedProcess([], 0, stdout="")

        def run(command, **_):
            if command[0] == "git":
                return subprocess.CompletedProcess([], 0, stdout="c0ffee" if "rev-parse" in command else "")
            self.assertFalse((tree / "conker").exists(), "the old program must be gone before the build")
            (tree / "conker").write_bytes(b"linked")
            return clean

        with patch.object(pc.subprocess, "run", run):
            build, problems = pc.build_identity(args)
        self.assertEqual(problems, [])
        self.assertEqual(build["build_commit"], "c0ffee")
        self.assertEqual(build["binary"][64], pc.file_sha(tree / "conker"))

    def test_the_game_count_without_games_sh_is_the_one_of_rt64gate(self):
        lines = "S conker\nZ conker <defunct>\nZl c64\nR conker-live\nS bash\n"
        with patch.object(pc.subprocess, "check_output", return_value=lines) as ps:
            self.assertEqual(pc.count_games(None), 2)
        self.assertEqual(ps.call_args.args[0], ["ps", "-eo", "stat=,comm="])

    def test_ranges(self):
        self.assertEqual(pc.ranges([1, 2, 5, 9, 10]), [[1, 5, 3], [9, 10, 2]])

    def test_known_file_of_the_port_is_valid(self):
        with pc.KNOWN.open() as file:
            segments = {line.split("\t")[0] for line in file.read().splitlines()[1:]}
        for segment in segments:
            for recording in {line.split("\t")[1] for line in pc.KNOWN.read_text().splitlines()[1:]
                              if line.startswith(segment + "\t")}:
                rows = pc.read_known(pc.KNOWN, segment, recording)
                self.assertTrue(rows)
                for first, last, group, proof in rows:
                    self.assertIn(group, {"6", "7", "8", "9", "10"})
                    self.assertRegex(proof, rf"^group {group}: \w")


if __name__ == "__main__":
    unittest.main()
