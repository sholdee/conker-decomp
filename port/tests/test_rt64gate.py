"""Run with python3 -B -m unittest discover -s port/tests -p test_rt64gate.py."""
import contextlib
import fcntl
import io
import os
from pathlib import Path
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import threading
import unittest
from unittest.mock import Mock, call, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import frontcheck
import rt64compare
import rt64gate as gate


class GateTest(unittest.TestCase):
    def setUp(self):
        # The tests below assume the default game limit of 4; the cap tests set their own.
        env = patch.dict(os.environ, {"PORT_GAME_CAP": ""})
        env.start()
        self.addCleanup(env.stop)
        build = gate.ROOT / "port/build"
        build.mkdir(exist_ok=True)
        work = tempfile.TemporaryDirectory(dir=build)
        self.addCleanup(work.cleanup)
        self.out = Path(work.name)
        self.compare = self.out / "compare.py"
        self.compare.touch()

    def test_jobs_and_selection(self):
        path = self.out / "jobs"
        path.write_text("# jobs\nw2 /long 456\nbrt /three 34\nw3 /one 11\nb1 /two 22\n")
        jobs = gate.read_jobs(path, self.out)
        self.assertEqual(jobs["w3"], (Path("/one"), 11))

        def args(*names):
            return gate.arguments([*names, "--out", str(self.out), "--jobs", str(path),
                                   "--refs-root", str(self.out)])[0]

        self.assertEqual(args("w3").segments, ["w3"])
        self.assertEqual(args("b1", "w3").segments, ["b1", "w3"])
        self.assertEqual(args("short").segments, ["w3", "b1", "brt"])
        self.assertTrue(args("short").inproc)
        self.assertFalse(args("short", "--pipe").inproc)
        self.assertTrue(args("short", "--inproc").inproc)
        self.assertEqual(args("all").segments, list(jobs))
        self.assertEqual(args("all", "-j4").parallel, 4)
        self.assertEqual(args("short").wait_timeout, 7200)
        self.assertEqual(args("short", "--wait-timeout", "0").wait_timeout, 0)
        for bad in [(), ("w3", "w3"), ("missing",), ("all", "w3"), ("short", "-j0"), ("all", "-j5"),
                    ("w3", "--wait-timeout", "-1"), ("short", "--pipe", "--inproc")]:
            with self.subTest(bad=bad), contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                args(*bad)

    def test_jobs_and_refs_defaults_and_overrides(self):
        current, pinned = self.out / "current", self.out / "pinned"
        current.write_text("w3 current/w3 11\n")
        pinned.write_text("w3 old/w3 10\n")
        argv = ["w3", "--out", str(self.out)]
        with patch.dict(os.environ, CONKER_GATE_JOBS=str(current), CONKER_GATE_REFS_ROOT=str(self.out)):
            args, jobs = gate.arguments(argv)
            self.assertEqual(jobs["w3"], (self.out / "current/w3", 11))
            self.assertEqual(args.compare, self.out / "strict-segments/tools/compare.py")
            args, jobs = gate.arguments(argv + ["--jobs", str(pinned), "--refs-root", "/refs"])
            self.assertEqual(jobs["w3"], (Path("/refs/old/w3"), 10))
            self.assertEqual(args.compare, Path("/refs/strict-segments/tools/compare.py"))

    def test_game_count(self):
        self.assertEqual(gate.game_count([]), 0)
        self.assertEqual(gate.PS, ["ps", "-eo", "stat=,comm="])  # -e lists the processes of all terminals
        for names, count in ((["conker-live", "Conker", "xc32", "bash", "conker-gbi-prob"], 0),
                             (["conker", "conker-rt64", "conker-live", "c32-old", "c64-frozen", "conker-gbi-prob"], 4),
                             (["c32", "c64", "c64", "conker-live2", "conker2", "c32x"], 6)):
            living = [f"{state:4} {name}" for name, state in zip(names, ("S", "R+", "SNs", "D", "Sl", "T"))]
            thread = [f"{state:4} {name} <defunct>" for name, state in zip(names, ("Zl", "ZNl") * 3)]
            finished = [f"{state:4} {name} <defunct>" for state in ("Z", "ZNs", "Z+") for name in names]
            with self.subTest(names):
                self.assertEqual(gate.game_count(living), count)
                self.assertEqual(gate.game_count(finished + living), count)
                self.assertEqual(gate.game_count(finished + thread), count)
                self.assertEqual(self.wine_count(finished + living + thread), 2 * count)

    def wine_count(self, lines):
        """The count of port/toolchain/windows/wine-tests.sh, with this process list."""
        script = Path(__file__).resolve().parents[1] / "toolchain/windows/wine-tests.sh"
        line, = [line for line in script.read_text().splitlines() if line.startswith("games() ")]
        code = 'ps() { [ "$*" = "-eo stat=,comm=" ] && printf "%s\\n" "$LINES_OF_PS"; }\n' + line + "\ngames"
        return int(subprocess.run(["bash", "-c", code], env=dict(os.environ, LINES_OF_PS="\n".join(lines)), check=True,
                                  stdout=subprocess.PIPE, text=True).stdout)

    @unittest.skipUnless(shutil.which("ps"), "needs ps")
    def test_a_finished_process(self):
        with tempfile.TemporaryDirectory() as folder:
            game = Path(folder, f"c32-{os.getpid()}")  # its own name, also beside another run of this test
            game.symlink_to(shutil.which("cat"))
            with subprocess.Popen([game], stdin=subprocess.PIPE) as child:
                def count():
                    listed = subprocess.check_output(gate.PS, text=True).splitlines()
                    mine = [line for line in listed if line.split()[1] == game.name]
                    self.assertEqual(len(mine), 1)
                    return gate.game_count(mine)
                self.assertEqual(count(), 1)
                child.stdin.close()
                os.waitid(os.P_PID, child.pid, os.WEXITED | os.WNOWAIT)  # it ends, and nobody collects it
                self.assertEqual(count(), 0)

    def test_the_windows_container_collects_finished_processes(self):
        script = Path(__file__).resolve().parents[1] / "toolchain/windows/run.sh"
        self.assertIn("exec podman run --rm --init ", script.read_text())

    def test_wait_until_below_cap(self):
        cancelled = Mock()
        cancelled.is_set.return_value = False
        with patch("subprocess.check_output", side_effect=["S c32\n" * 5, "S c64\n" * 4, "S conker\n" * 3]), \
                patch("time.monotonic", side_effect=[0, 0, 30, 60]):
            with gate.game_slot(self.compare, 90, cancelled) as remaining:
                self.assertEqual(remaining, 30)
        self.assertEqual(cancelled.wait.call_args_list, [call(30), call(30)])

    def test_game_cap_from_environment(self):
        for value, cap in (("", 4), ("1", 1), ("12", 12), ("16", 16), ("8", 8)):
            with patch.dict(os.environ, {"PORT_GAME_CAP": value}):
                self.assertEqual(gate.game_cap(), cap)
        with patch.dict(os.environ, {}, clear=True):
            self.assertEqual(gate.game_cap(), 4)
        for value in ("0", "17", "04", "-1", "x", " 8"):
            with patch.dict(os.environ, {"PORT_GAME_CAP": value}), \
                    patch("sys.stderr", new_callable=io.StringIO) as err:
                self.assertEqual(gate.game_cap(), 4)
            self.assertIn(f"PORT_GAME_CAP={value!r} is not 1 to 16; using 4", err.getvalue())

    def test_wait_uses_the_environment_cap(self):
        cancelled = Mock()
        cancelled.is_set.return_value = False
        with patch.dict(os.environ, {"PORT_GAME_CAP": "12"}), \
                patch("subprocess.check_output", side_effect=["S c32\n" * 12, "S c64\n" * 11]), \
                patch("time.monotonic", side_effect=[0, 0, 30]):
            with gate.game_slot(self.compare, 90, cancelled) as remaining:
                self.assertEqual(remaining, 60)
        self.assertEqual(cancelled.wait.call_args_list, [call(30)])

    def test_timeout_before_launch(self):
        cancelled = Mock()
        cancelled.is_set.return_value = False
        with patch("subprocess.check_output", return_value="S c64-frozen\n" * 4), \
                patch("time.monotonic", side_effect=[0, 0, 30, 35]), patch("subprocess.Popen") as launch:
            with self.assertRaisesRegex(RuntimeError, "timed out.*4 games running"):
                gate.play({}, self.out, cancelled, self.compare, 35)
            launch.assert_not_called()
        self.assertEqual(cancelled.wait.call_args_list, [call(30), call(5)])

    def test_lock_timeout_before_launch(self):
        # The lock becomes free only after the one-second deadline.
        cancelled = threading.Event()
        with patch("fcntl.flock", side_effect=[BlockingIOError, None]) as lock, \
                patch("time.monotonic", side_effect=[0, 0.9375, 1.25]), \
                patch.object(cancelled, "wait") as wait, patch("subprocess.check_output") as ps, \
                patch("subprocess.Popen") as launch:
            with self.assertRaisesRegex(RuntimeError, "timed out.*lock"):
                gate.play({}, self.out, cancelled, self.compare, 1)
            self.assertEqual(lock.call_args.args[1], fcntl.LOCK_EX | fcntl.LOCK_NB)
            wait.assert_called_once_with(0.0625)
            ps.assert_not_called()
            launch.assert_not_called()

    def test_interrupt_and_failed_ps_prevent_launch(self):
        cancelled = threading.Event()
        with patch("subprocess.check_output", return_value="S conker\n" * 4) as ps, \
                patch.object(cancelled, "wait", side_effect=lambda _: cancelled.set()), \
                patch("subprocess.Popen") as launch:
            with self.assertRaisesRegex(RuntimeError, "interrupted"):
                gate.play({}, self.out, cancelled, self.compare, 60)
            ps.side_effect = subprocess.CalledProcessError(1, "ps")
            with self.assertRaises(subprocess.CalledProcessError):
                gate.play({}, self.out, threading.Event(), self.compare, 60)
            launch.assert_not_called()

    def test_replay_has_no_ambient_devices_or_diagnostics(self):
        with patch.dict(os.environ, PORT_LIVE_RDP_FD="2", PORT_LIVE_UNKNOWN="1", PORT_REALTIME="1",
                        PORT_DIAG_NOSTALE="1", PORT_RT64_COMPARE_FD="3", PORT_RT64_REPLAY_FD="4",
                        PORT_ORACLE_DEVELOPMENT="1", PORT_ORACLE_HEAP_REFUSALS="wrong"):
            env = gate.replay_environment(self.out, 15, self.out)
            self.assertEqual({k for k in env if k.startswith("PORT_")},
                             {"PORT_PICTURE", "PORT_AUDIO_MIXER", "PORT_ORACLE_REPLAY", "PORT_ORACLE_AUDIO_TIMING",
                              "PORT_ORACLE_AUDIO_CALLS", "PORT_ORACLE_FRAMES", "PORT_ORACLE_EEPROM", "PORT_ORACLE_OUT"})
            heap = self.out / "heap-refusals.bin"
            heap.touch()
            self.assertEqual(gate.replay_environment(self.out, 15, self.out)["PORT_ORACLE_HEAP_REFUSALS"], str(heap))

    def test_hidden_inproc_uses_one_slot_and_one_log(self):
        game = self.out / "play"
        game.write_text("""#!/usr/bin/env python3
import os
from pathlib import Path
assert os.environ['DISPLAY'] == ':0' and os.environ['SDL_VIDEODRIVER'] == 'x11'
assert os.environ['PORT_ORACLE_FRAMES'] == '10'
assert Path(os.environ['CONKER_LIVE_COMPARE']) == Path(os.environ['PORT_ORACLE_OUT']).parent
assert not any(key.startswith(('PORT_RT64_', 'PORT_LIVE_')) for key in os.environ)
print('conker: oracle: 10 STATE records, 40 equal VALUE reads')
print('RT64 complete tasks=9 presentations=9 field=20')
""")
        game.chmod(0o700)
        env = gate.replay_environment(self.out, 10, self.out)
        with patch.multiple(gate, PLAY=game, GAME=None, RT64=None), patch(
                "subprocess.check_output", return_value="") as ps:
            codes = gate.play(env, self.out, threading.Event(), self.compare, 0, inproc=True)
            self.assertEqual(codes, (0, None))
            ps.assert_called_once()
        self.assertFalse((self.out / "rt64.log").exists())
        (self.out / "compare").write_text("10 exact STATEs of 10 native\n")
        (self.out / "orccompare").write_text("orccompare: 10 STATE records match\n")
        self.pictures(9)
        ok, line = gate.summary("w3", 10, self.out, *codes, 0, 0, inproc=True)
        self.assertTrue(ok, line)
        self.assertIn("conker-play rc=0", line)
        self.assertFalse(gate.summary("w3", 10, self.out, -9, None, 0, 0, inproc=True)[0])
        with (self.out / "game.log").open("a") as log:
            print("RT64 preview: failed to draw", file=log)
        self.assertFalse(gate.summary("w3", 10, self.out, *codes, 0, 0, inproc=True)[0])

    def test_hidden_pipe_and_second_capacity_check(self):
        # Use tiny stand-ins for the two binaries. The reader needs EOF to exit.
        renderer, game = self.out / "reader", self.out / "writer"
        renderer.write_text("""#!/usr/bin/env python3
import os, sys
from pathlib import Path
assert os.environ['DISPLAY'] == ':0' and os.environ['SDL_VIDEODRIVER'] == 'x11'
assert Path(os.environ['CONKER_LIVE_COMPARE']) == Path.cwd()
Path('frames.tsv').touch()
assert sys.stdin.buffer.read() == b'packet'
""")
        game.write_text("""#!/usr/bin/env python3
import os
assert not any(key.startswith('PORT_LIVE_') for key in os.environ)
os.write(int(os.environ['PORT_RT64_REPLAY_FD']), b'packet')
""")
        for binary in (renderer, game):
            binary.chmod(0o700)
        env = gate.replay_environment(self.out, 1, self.out)
        with patch.multiple(gate, GAME=game, RT64=renderer), patch("subprocess.check_output", return_value="") as ps:
            self.assertEqual(gate.play(env, self.out, threading.Event(), self.compare, 0, inproc=False), (0, 0))
            (self.out / "frames.tsv").unlink()
            ps.side_effect = ["", "S c32\n" * 4]
            with patch.object(gate, "stop", wraps=gate.stop) as cleanup, self.assertRaisesRegex(RuntimeError, "timed out"):
                gate.play(env, self.out, threading.Event(), self.compare, 0, inproc=False)
            children = cleanup.call_args.args[0]
            self.assertEqual(len(children), 1)
            self.assertIsNotNone(children[0].returncode)

    def test_every_live_option_is_covered_by_the_strict_replay_test(self):
        # CI runs oracle_environment against the real host_getenv with every listed
        # name set. Require each newly allowed live device to join that test.
        source = (gate.ROOT / "port/tests/test_oracleenv.c").read_text()
        options = source.split("liveOptions[] = {", 1)[1].split("};", 1)[0]
        for key in frontcheck.GAME_ENV:
            if key.startswith("PORT_LIVE_"):
                self.assertIn(f'"{key}"', options)

    def test_release_binaries(self):
        strict = gate.GAME.with_name("conker")
        if not (strict.is_file() and gate.GAME.is_file()):
            self.skipTest("needs both Clang Release programs")
        self.assertNotIn(b"PORT_RT64_REPLAY_FD", strict.read_bytes())
        self.assertIn(b"PORT_RT64_REPLAY_FD", gate.GAME.read_bytes())

    def test_release_pipe_isolation(self):
        # Both targets draw the same copy task. Only test_picture_live links
        # the play objects that conker-rt64 uses.
        release = gate.GAME.parent
        if not (release / "test_oracleenv").is_file():
            self.skipTest("needs the Clang Release tests built by port/ci.sh --quick")
        env = gate.replay_environment(self.out, 1, self.out)
        env.update(PORT_LIVE_RDP_FD="1", PORT_LIVE_VIDEO_FD="1")
        probe = subprocess.run([release / "test_oracleenv"], env=env)
        if probe.returncode == -signal.SIGSYS:
            self.skipTest("sandbox blocked 32-bit execution (SIGSYS)")
        probe.check_returncode()

        def packet(binary):
            return subprocess.check_output([release / binary, "copy"], env=env, stderr=subprocess.PIPE)

        # The gate passes a bare descriptor for GBI. Only :rdp requests raw words.
        for fd, magic in (("1", b"GBI1"), ("1:rdp", b"RDP1")):
            env["PORT_RT64_REPLAY_FD"] = fd
            self.assertEqual(packet("test_picture"), b"")
            self.assertEqual(packet("test_picture_live")[:4], magic)
            env["PORT_ORACLE_AV_OUT"] = str(self.out / "capture")
            self.assertEqual(packet("test_picture_live"), b"")
            del env["PORT_ORACLE_AV_OUT"]
        del env["PORT_RT64_REPLAY_FD"]
        self.assertEqual(packet("test_picture_live"), b"")
        del env["PORT_LIVE_RDP_FD"], env["PORT_ORACLE_REPLAY"]
        env["PORT_RT64_REPLAY_FD"] = "1"
        self.assertEqual(packet("test_picture_live"), b"")

    def result(self, first, rc=1, name="w3", exact=10, extra="", complete=True):
        (self.out / "game.log").write_text("conker: oracle: 10 STATE records, 40 equal VALUE reads\n"
                                           "picture task 1: end at 123\npicture task 1: first change\n"
                                           "picture task 2: stopped\n" + extra)
        (self.out / "rt64.log").write_text("RT64 complete tasks=2 presentations=4 field=5\n" if complete else "")
        (self.out / "compare").write_text(f"{exact} exact STATEs of 10 native\n")
        (self.out / "orccompare").write_text(first + f"\norccompare rc={rc}\n")
        return gate.summary(name, 10, self.out, 0, 0, 0, rc, inproc=False)

    def pictures(self, count, scores=None, vi_black=()):
        scores = scores or {}
        with (self.out / "frames.tsv").open("w") as rows, (self.out / "grids.bin").open("wb") as grids:
            rows.write("frame\tfield\tfields\tstate\ttask\taddress\tvi_black\tflags\tlevel\tfrontend\tmissing\tblack"
                       "\tmax\tover\tregion\tmean\tref_lit\trt64_lit\tref_hash\trt64_hash\n")
            grids.write(struct.pack("<6I", rt64compare.GRID_MAGIC, 64, 8, 8, 8, 1))
            for frame in range(count):
                tiles = scores.get(frame, ())
                rows.write(f"{frame}\t{frame * 2}\t2\t{frame}\t{frame}\t100000\t{int(frame in vi_black)}\t0\t3\t0\t0\t0"
                           f"\t{max(tiles, default=0)}\t0\t0\t0.00\t0\t0\t123\t1234567890123456789\n")
                if tiles:
                    grids.write(struct.pack("<I8s", frame, bytes(tiles)))

    def inproc_result(self, count, name="w3", *, tasks=None):
        if tasks is None:
            tasks = count
        (self.out / "game.log").write_text("conker: oracle: 600 STATE records, 40 equal VALUE reads\n"
                                           f"RT64 complete tasks={tasks} presentations={count} field=1200\n")
        (self.out / "compare").write_text("600 exact STATEs of 600 native\n")
        (self.out / "orccompare").write_text("orccompare: 600 STATE records match\n")
        return gate.summary(name, 600, self.out, 0, None, 0, 0, inproc=True)

    def test_probe_cases_must_all_run(self):
        test = self.out / "probe_test.py"
        for body, passed in (("print('OK')", True), ("print('OK (skipped=1)')", False), ("", False),
                             ("print('OK'); raise SystemExit(1)", False), ("print('FAILED (failures=1)')", False)):
            test.write_text(body)
            with self.subTest(body=body), patch.object(gate, "PROBE_TEST", test):
                ok, line = gate.probe(self.out)
                self.assertEqual((ok, line.endswith("| PASS")), (passed, passed), line)

    def test_failed_probe_fails_the_gate(self):
        jobs = self.out / "jobs"
        jobs.write_text("w3 w3 10\n")
        (self.out / "w3").mkdir()
        compare = self.out / "strict-segments/tools/compare.py"
        compare.parent.mkdir(parents=True)
        compare.touch()
        present = dict.fromkeys(("PLAY", "LIBRARY", "PROBE", "ROM"), compare)
        for passed in (True, False):
            out = self.out / f"out-{passed}"
            argv = ["w3", "--jobs", str(jobs), "--refs-root", str(self.out), "--out", str(out)]
            with self.subTest(passed=passed), patch.multiple(gate, **present), \
                    patch.object(gate, "probe", return_value=(passed, "probe line")), \
                    patch.object(gate, "replay", return_value=(True, "w3 line")) as replay, \
                    patch("os.nice"), patch("resource.setrlimit"), patch("signal.signal"), \
                    contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(gate.main(argv), int(not passed))
                replay.assert_called_once()
            self.assertEqual((out / "summary").read_text(), "probe line\nw3 line\n")
        with patch.multiple(gate, **present | {"PROBE": self.out / "missing"}), \
                self.assertRaisesRegex(SystemExit, "missing"):
            gate.main(argv)
        # Without the recordings, the message names the folder and says what belongs in it.
        (self.out / "w3").rmdir()
        with patch.multiple(gate, **present), \
                self.assertRaisesRegex(SystemExit, "missing .*/w3, the reference of w3, in the folder of your own"):
            gate.main(argv)
        compare.unlink()
        with patch.multiple(gate, **present | dict.fromkeys(("PLAY", "LIBRARY", "PROBE", "ROM"), jobs)), \
                self.assertRaisesRegex(SystemExit, "missing .*/compare.py in the folder of your own reference"):
            gate.main(argv)

    def test_new_frame_fails_even_next_to_a_known_frame(self):
        self.pictures(551, {549: (32, 32, 32), 550: (64, 0, 0)})
        ok, line = self.inproc_result(551)
        self.assertFalse(ok, line)
        self.assertIn("compared=551 over32=2 known=1 [550] new=1 [549]", line)

    def test_known_frame_is_specific_to_its_segment(self):
        self.pictures(551, {550: (32, 32, 32)})
        ok, line = self.inproc_result(551)
        self.assertTrue(ok, line)
        self.assertIn("compared=551 over32=1 known=1 [550] new=0", line)
        ok, line = self.inproc_result(551, "brt")
        self.assertFalse(ok, line)
        self.assertIn("new=1 [550]", line)

    def test_listed_frame_below_threshold_is_reported(self):
        self.pictures(551, {550: (63, 32, 31)})
        ok, line = self.inproc_result(551)
        self.assertTrue(ok, line)
        self.assertIn("over32=0 known=0 new=0", line)
        self.assertIn("no longer over=1 [550]", line)

    def test_inproc_requires_frames(self):
        for contents in (None, "", "frame\tmax\n"):
            with self.subTest(contents=contents):
                if contents is not None:
                    (self.out / "frames.tsv").write_text(contents)
                ok, line = self.inproc_result(1)
                self.assertFalse(ok, line)
                self.assertIn("frames.tsv", line)
        self.pictures(1, vi_black=(0,))
        self.assertFalse(self.inproc_result(1)[0])

    def test_inproc_requires_complete_picture_data(self):
        self.pictures(1, {0: (32, 32, 32)})
        ok, line = self.inproc_result(2)
        self.assertFalse(ok, line)
        self.assertIn("frames.tsv", line)
        path = self.out / "grids.bin"
        path.write_bytes(path.read_bytes()[:-1])
        ok, line = self.inproc_result(1)
        self.assertFalse(ok, line)
        self.assertIn("grids.bin", line)

    def test_truncated_grid_at_save_floor_fails(self):
        self.pictures(2, {1: (12, 0, 0)})
        self.assertTrue(self.inproc_result(2)[0])
        path = self.out / "grids.bin"
        data = path.read_bytes()
        for cut in (6, 12):  # Partial scores, then the entire record.
            with self.subTest(cut=cut):
                path.write_bytes(data[:-cut])
                ok, line = self.inproc_result(2)
                self.assertFalse(ok, line)
                self.assertIn("grids.bin", line)
                self.assertIn("frame 1", line)

    def test_incomplete_trailing_grid_record_fails(self):
        self.pictures(1)
        path = self.out / "grids.bin"
        header = path.read_bytes()
        for tail in (b"\x01", header[:12], struct.pack("<I", 1) + b"\x00"):
            with self.subTest(tail=tail):
                path.write_bytes(header + tail)
                ok, line = self.inproc_result(1)
                self.assertFalse(ok, line)
                self.assertIn("grids.bin", line)

    def test_truncated_frame_row_fails_even_with_numeric_hash(self):
        self.pictures(2)
        path = self.out / "frames.tsv"
        data = path.read_bytes()
        for cut in (6, 1):
            with self.subTest(cut=cut):
                path.write_bytes(data[:-cut])
                ok, line = self.inproc_result(2)
                self.assertFalse(ok, line)
                self.assertIn("frames.tsv", line)

    def test_inproc_requires_both_frame_hashes(self):
        self.pictures(1)
        path = self.out / "frames.tsv"
        header, row = path.read_text().splitlines()
        short = row.rsplit("\t", 1)[0]
        for fields, values in ((header, short), (header.rsplit("\t", 1)[0], short),
                               (header, f"{short}\t{2**64}")):
            with self.subTest(values=values):
                path.write_text(f"{fields}\n{values}\n")
                ok, line = self.inproc_result(1)
                self.assertFalse(ok, line)
                self.assertIn("frames.tsv", line)

    def test_inproc_requires_one_presentation_per_task(self):
        self.pictures(1)
        ok, line = self.inproc_result(1, tasks=1726)
        self.assertFalse(ok, line)
        self.assertIn("1726 tasks", line)

    def test_inproc_requires_every_picture_to_be_compared(self):
        self.pictures(2, vi_black=(1,))
        ok, line = self.inproc_result(2)
        self.assertFalse(ok, line)
        self.assertIn("frames.tsv", line)

    def test_repeated_task_cannot_replace_a_missing_one(self):
        self.pictures(2)
        path = self.out / "frames.tsv"
        path.write_text(path.read_text().replace("\t1\t100000", "\t0\t100000"))
        ok, line = self.inproc_result(2)
        self.assertFalse(ok, line)
        self.assertIn("task", line)

    def test_pipe_compares_no_pictures(self):
        (self.out / "frames.tsv").write_text("frame\tmax\n")
        (self.out / "grids.bin").touch()
        ok, line = self.result("orccompare: 10 STATE records match", 0)
        self.assertTrue(ok, line)
        self.assertIn("no pictures compared", line)
        self.assertFalse(gate.summary("w3", 10, self.out, 0, 1, 0, 0, inproc=False)[0])

    def test_early_exit_reports_last_fatal_message(self):
        fatal = "conker: segmentation fault at 0x1234 (instruction 0x5678)"
        (self.out / "game.log").write_text(
            "conker: earlier message\n" + fatal + "\nbacktrace\n"
            "conker: oracle: 3 STATE records, 4 equal VALUE reads; stopped: a fault\n"
            "conker: oracle: 2 stale reads from the recording (STALE records)\n")
        ok, line = gate.summary("w3", 10, self.out, -11, 0, None, None)
        self.assertFalse(ok)
        self.assertIn(fatal, line)
        self.assertNotIn("earlier message", line)
        self.assertNotIn("\n", line)
        fatal = "conker: oracle: invalid recording size"
        (self.out / "game.log").write_text(fatal + "\n")
        self.assertIn(fatal, gate.summary("w3", 10, self.out, -6, 0, None, None)[1])

    def test_only_known_complete_tail_passes(self):
        tail = "first difference: STATE record 10: the port stopped (complete) after 10 STATE records; the recording has 210"
        for name in gate.SHORT:
            ok, line = self.result(tail, name=name)
            self.assertTrue(ok)
            self.assertIn("stopped picture tasks: 1", line)
            self.assertIn("orccompare rc=1", line)
        self.assertFalse(self.result(tail, name="w2")[0])
        self.assertFalse(self.result(tail.replace("210", "211"))[0])
        self.assertFalse(self.result(tail.replace("complete", "error"))[0])
        self.assertFalse(self.result(tail, rc=2)[0])
        ok, line = self.result("first difference: STATE record 3 (logic frame 3)", exact=3)
        self.assertFalse(ok)
        self.assertIn("3 exact STATEs of 10 native", line)
        self.assertIn("first difference: STATE record 3", line)

    def test_requires_render_and_no_live_errors(self):
        match = "orccompare: 10 STATE records match"
        self.assertTrue(self.result(match, 0, "w2")[0])
        self.assertFalse(self.result(match, 0, "w2", complete=False)[0])
        ok, line = self.result(match, 0, "w2", extra="conker: live RT64 task 3: error\n")
        self.assertFalse(ok)
        self.assertIn("live RT64 errors: 1", line)

    def test_oracle_stop_reason_does_not_count_as_another_live_error(self):
        for reason in ("live RT64 command limit", "live video pipe closed"):
            with self.subTest(reason=reason):
                (self.out / "game.log").write_text(
                    f"conker: {reason}\n"
                    f"conker: oracle: 3 STATE records, 4 equal VALUE reads; stopped: {reason}\n")
                ok, line = gate.summary("w3", 10, self.out, -6, 0, None, None)
                self.assertFalse(ok)
                self.assertIn("live RT64 errors: 1 |", line)
                self.assertIn(f"conker: {reason}", line)

    def test_software_stops_allow_rt64_to_continue(self):
        # The three stops in the parent process of test_picture_live stop.
        stops = ("conker: live RT64 task 1: software stopped at 80001020 (fill state)\n"
                 "conker: live RT64 task 3: software stopped at 80001018 (texture rectangle state)\n"
                 "conker: live RT64 task 5: software stopped at 800010f8 (triangle packet format)\n")
        match = "orccompare: 10 STATE records match"
        ok, line = self.result(match, 0, "seg11", extra=stops)
        self.assertTrue(ok, line)
        # result() also supplies one ordinary picture stop.
        self.assertIn("stopped picture tasks: 4 | live RT64 errors: 0", line)
        self.assertEqual(gate.last_game_message(self.out / "game.log"), "")

        stop = "conker: live RT64 task 1: software stopped at 80001000 (fill state)\n"
        for error in ("conker: live RT64 task 1: opcode at 80001008 (eb000000 00000000)",
                      "conker: live video pipe closed"):
            with self.subTest(error=error):
                ok, line = self.result(match, 0, "seg11", extra=stop + error + "\n")
                self.assertFalse(ok)
                self.assertIn("stopped picture tasks: 2 | live RT64 errors: 1", line)
                self.assertIn(error, line)


if __name__ == "__main__":
    unittest.main()
