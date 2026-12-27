"""Unit tests of the RT64 frame comparison's report (port/tools/rt64compare.py). No Vulkan, no game."""
from contextlib import chdir
import json
import os
from pathlib import Path
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time
import unittest
import zlib
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "oracle"))
import audiotiming
import orc
import rt64compare as rc

HEADER = ("frame\tfield\tfields\tstate\ttask\taddress\tvi_black\tflags\tlevel\tfrontend\tmissing\tblack\tmax\tover"
          "\tregion\tmean\tref_lit\trt64_lit\n")


def row(frame, task=1, max_=0, flags=0, missing=0, black=0, vi_black=0):
    return (f"{frame}\t{frame * 2}\t2\t{frame * 2}\t{task}\t100000\t{vi_black}\t{flags}\t3\t0\t{missing}\t{black}"
            f"\t{max_}\t0\t0\t1.00\t100\t100\n")


def grid(columns, rows, over, score):
    scores = bytearray(columns * rows)
    for i in over:
        scores[i] = score
    return bytes(scores)


class RunTest(unittest.TestCase):
    def recording(self):
        ref = Path(self.enterContext(tempfile.TemporaryDirectory())) / "ref"
        ref.mkdir()
        states = [(orc.STATE, orc.MAIN_THREAD, [frame, 0, 0]) for frame in range(2)]
        recording = orc.encode({}, [], states + [(orc.END, 0, [0, 0])])
        (ref / "reference-prefix.orc").write_bytes(recording)
        crc = zlib.crc32(recording)
        first = orc.FIXED_WORDS
        # A startup marker at the same word must stay before the normal boundary.
        bounds = [first | audiotiming.FIRST_CLIENT, 1, first, 2, first + 4, 3]
        inputs = [0, 736, 4, 736, 8, 736]
        timing = struct.pack("<16I", audiotiming.MAGIC, crc, 3, 3, *bounds, *inputs)
        calls = struct.pack("<4s10I", b"ACP5", crc, 2, 1, 0, 0, 2, 1, 1, 0, 3)
        (ref / "audio.bin").write_bytes(timing)
        (ref / "calls.bin").write_bytes(calls)
        return ref, crc, bounds, inputs

    def test_short_replay_keeps_audio_through_the_last_requested_state(self):
        ref, crc, bounds, inputs = self.recording()
        out = ref.parent / "run"
        timing = (ref / "audio.bin").read_bytes()
        calls = (ref / "calls.bin").read_bytes()

        audio, events = rc.audio_paths(ref, out, 1)
        self.assertEqual(audio.read_bytes(), struct.pack("<12I", audiotiming.MAGIC, crc, 2, 2,
                                                        *bounds[:4], *inputs[:4]))
        self.assertEqual(events.read_bytes(), struct.pack("<4s6I", b"ACP5", crc, 1, 1, 0, 0, 2))
        self.assertEqual((ref / "audio.bin").read_bytes(), timing)
        self.assertEqual((ref / "calls.bin").read_bytes(), calls)
        self.assertEqual(rc.audio_paths(ref, out, 2), (ref / "audio.bin", ref / "calls.bin"))
        with self.assertRaisesRegex(ValueError, "STATE"):
            rc.audio_paths(ref, out, 3)
        with self.assertRaises(FileExistsError):
            rc.audio_paths(ref, out, 1)
        (ref / "calls.bin").write_bytes(struct.pack("<4s2I", b"ACP5", crc ^ 1, 0))
        with self.assertRaisesRegex(ValueError, "audio calls"):
            rc.audio_paths(ref, out, 1)

    def test_run_rejects_output_in_the_recording_tree(self):
        def contents(root):
            return {p.relative_to(root): p.read_bytes() if p.is_file() else None for p in root.rglob("*")}

        for source, out in (("ref", "ref"), ("ref", "ref/run"), ("ref", "alias"),
                            ("ref", "alias/run"), ("alias", "ref/run")):
            with self.subTest(source=source, out=out):
                ref, *_ = self.recording()
                root = ref.parent
                (root / "alias").symlink_to(ref, target_is_directory=True)
                before = contents(ref)
                with self.assertRaises(SystemExit) as error:
                    rc.main(["run", "--ref", str(root / source), "--out", str(root / out), "--frames", "1",
                             "--game", sys.executable, "--rt64", sys.executable, "--rom", __file__])
                self.assertEqual(contents(ref), before)
                self.assertIn("--out", str(error.exception))

    def test_missing_executable_leaves_output_free_for_retry(self):
        ref, *_ = self.recording()
        out = ref.parent / "ref-run"
        args = ["run", "--ref", str(ref), "--out", str(out), "--frames", "1", "--rom", __file__,
                "--game", sys.executable, "--rt64", sys.executable, "--software-game", sys.executable]
        missing = ref.parent / "missing"
        for option in ("--game", "--rt64", "--software-game", "--rom"):
            with self.subTest(option=option), patch.object(rc, "LIBRARY", Path(__file__)):
                with self.assertRaisesRegex(SystemExit, "missing"):
                    rc.main(args + ["--handoff", "both", option, str(missing)])
                self.assertFalse(out.exists())
        with patch.object(rc, "LIBRARY", missing), self.assertRaisesRegex(SystemExit, "missing"):
            rc.main(args + ["--handoff", "inproc"])
        self.assertFalse(out.exists())
        with self.assertRaisesRegex(SystemExit, "not executable"):
            rc.main(args + ["--game", str(ref / "audio.bin")])
        self.assertFalse(out.exists())
        with patch.object(rc, "run", return_value={"failed": False}), patch("builtins.print"):
            self.assertEqual(rc.main(args + ["--feed", "gbi"]), 0)
        self.assertTrue((out / "prefix-audio.bin").is_file())
        self.assertTrue((out / "prefix-calls.bin").is_file())

    def test_relative_renderer_runs_from_the_output_directory(self):
        ref, *_ = self.recording()
        (ref / "seed.eep").touch()
        renderer = ref.parent / "renderer"
        renderer.write_text("#!/bin/sh\n"
                            f"printf '%s' '{HEADER + row(0)}' > frames.tsv\n"
                            "echo 'RT64 complete tasks=1 feed=gbi done'\n")
        renderer.chmod(0o755)
        with chdir(ref.parent), patch("builtins.print"), patch.object(rc, "time", wraps=time) as clock:
            clock.sleep.side_effect = lambda _: time.sleep(0.01)
            status = rc.main(["run", "--ref", "ref", "--out", "run", "--frames", "1", "--feed", "gbi",
                              "--game", "/bin/true", "--rt64", "./renderer", "--rom", __file__])
        out = ref.parent / "run"
        self.assertEqual(status, 0, (out / "rt64.log").read_text())
        self.assertEqual((out / "frames.tsv").read_text(), HEADER + row(0))

    def test_the_record_names_the_library_that_the_game_loaded(self):
        """LD_LIBRARY_PATH selects it, not the default path."""
        folder = Path(self.enterContext(tempfile.TemporaryDirectory()))
        compiler = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        if not compiler:
            self.skipTest("no C compiler")
        (folder / "lib.c").write_text("int number(void) { return N; }\n")
        (folder / "game.c").write_text("#include <unistd.h>\nint number(void);\nint main(void) { sleep(20); return number(); }\n")
        for number in 1, 2:
            (folder / str(number)).mkdir()
            subprocess.run([compiler, "-shared", "-fPIC", f"-DN={number}", folder / "lib.c", "-o",
                            folder / f"{number}/libconker-gpu.so"], check=True)
        subprocess.run([compiler, folder / "game.c", f"-L{folder / '1'}", "-lconker-gpu",
                        f"-Wl,-rpath,{folder / '1'},--enable-new-dtags", "-o", folder / "game"], check=True)
        (folder / "3").mkdir()
        shutil.copy(folder / "2/libconker-gpu.so", folder / "3/prior.so")
        (folder / "3/libconker-gpu.so").symlink_to("prior.so")
        for number in "", 2, 3:
            env = {**os.environ, **({"LD_LIBRARY_PATH": str(folder / str(number))} if number else {})}
            game = subprocess.Popen(["nice", folder / "game"], env=env)
            try:
                self.assertEqual(rc.loaded_library(game, env), (folder / f"{number or 1}/libconker-gpu.so").resolve())
            finally:
                game.kill()
                game.wait()
        ended = subprocess.Popen(["true"])
        ended.wait()
        self.assertIsNone(rc.loaded_library(ended, os.environ))

    def test_handoff_runs_the_same_play_walker_twice(self):
        calls = []

        def replay(args):
            calls.append((args.handoff, args.feed, args.play, args.game))
            args.out.mkdir(exist_ok=True)
            (args.out / "report.md").write_text(args.handoff + "\n")
            return {"failed": False, "state_check": "match"}

        with tempfile.TemporaryDirectory() as folder, patch.object(rc, "run", replay), patch("builtins.print"):
            with patch.object(rc, "compare_handoffs", return_value="paired"), patch.object(rc, "compare_reads"), \
                    patch.multiple(rc, PLAY=Path(sys.executable), SOFTWARE=Path("/bin/sh"),
                                   LIBRARY=Path(__file__), RT64=Path(sys.executable)):
                self.assertEqual(rc.main(["run", "--ref", folder + "/ref", "--out", folder, "--rom", __file__]), 0)
                self.assertEqual(calls, [("inproc", "gbi", True, rc.PLAY.resolve()),
                                         ("pipe", "gbi", True, rc.PLAY.resolve()),
                                         ("software", None, False, rc.SOFTWARE.resolve())])

    def test_read_order_and_task_inputs(self):
        folder = Path(self.enterContext(tempfile.TemporaryDirectory()))
        control = folder / "pipe"
        control.mkdir()
        data = [rc.READ.pack(kind, 1, 1, 0, 0, 0) for kind in (b"task", b"done", b"audio", b"field")]
        for path in (folder, control):
            (path / "reads.bin").write_bytes(b"".join(data))
            (path / "tasks.tsv").write_text("1\t44\t55\t66\n")
            (path / "frames.tsv").write_text(HEADER.rstrip() + "\tref_hash\trt64_hash\n"
                                             + row(0).rstrip() + "\t100\t200\n")
        self.assertIn("GPU hashes differ on 0", rc.compare_handoffs(folder))
        (control / "tasks.tsv").write_text("1\t44\t55\t67\n")
        with self.assertRaisesRegex(ValueError, "task inputs differ"):
            rc.compare_handoffs(folder)
        (control / "reads.bin").write_bytes(b"".join(reversed(data)))
        with self.assertRaisesRegex(ValueError, "read mismatch"):
            rc.compare_handoffs(folder)

    def test_both_feeds_at_both_scales(self):
        calls = []

        def replay(args):
            calls.append((args.scale, args.feed, args.out.relative_to(out)))
            self.assertTrue(args.play)
            self.assertEqual(args.save_states, [[2, 4], [9, 9]])
            args.out.mkdir(parents=True, exist_ok=True)
            (args.out / "report.md").write_text(args.scale + args.feed + "\n")
            return {"failed": len(calls) == 3}

        with tempfile.TemporaryDirectory() as folder, patch.object(rc, "run", replay), patch("builtins.print"):
            out = Path(folder)
            status = rc.main(["run", "--ref", folder + "/ref", "--out", folder, "--scale", "both", "--play",
                              "--feed", "both", "--game", sys.executable, "--rt64", sys.executable, "--rom", __file__,
                              "--save-states", "2", "4", "--save-states", "9", "9"])
            self.assertEqual(status, 1)
            self.assertEqual(calls, [("1", "gbi", Path(".")), ("1", "rdp", Path("rdp")),
                                     ("2", "gbi", Path("2x")), ("2", "rdp", Path("2x/rdp"))])
            self.assertEqual((out / "report.md").read_text().split(), ["1gbi", "1rdp", "2gbi", "2rdp"])


class RegionTest(unittest.TestCase):
    def test_regions_are_four_connected(self):
        # 4 x 3 tiles: a vertical pair at column 0, a diagonal neighbour that does not join, and one apart.
        scores = grid(4, 3, [0, 4, 9, 3], 40)
        found = rc.regions(4, 3, scores, 32)
        self.assertEqual([r[0] for r in found], [2, 1, 1])
        self.assertEqual(found[0][2], (0, 0, 0, 1))

    def test_threshold_is_inclusive(self):
        self.assertEqual(rc.regions(2, 1, bytes([32, 31]), 32), [(1, 32, (0, 0, 0, 0))])


class StateTest(unittest.TestCase):
    def test_state_verdict(self):
        end = ("first difference: STATE record {0}: the port stopped ({1}) after {0} STATE records; "
               "the recording has {2}")
        self.assertEqual(rc.state_verdict(0, "orccompare: 10 STATE records match", 10), "match")
        self.assertEqual(rc.state_verdict(1, end.format(10, "complete", 20), 10), "prefix")
        self.assertEqual(rc.state_verdict(1, end.format(8, "complete", 20), 10), "mismatch")  # Short of --frames.
        self.assertEqual(rc.state_verdict(1, end.format(10, "stalled", 20), 10), "mismatch")
        self.assertEqual(rc.state_verdict(2, "orccompare: bad file", 10), "mismatch")


class StopTest(unittest.TestCase):
    """The game and conker-live must not stay behind when the tool stops: by a signal, or by SIGKILL."""

    def start(self):
        folder = Path(self.enterContext(tempfile.TemporaryDirectory()))
        (folder / "ref").mkdir()
        (folder / "ref" / "pack.json").write_text('{"states": 10}')
        (folder / "ref" / "seed.eep").write_bytes(bytes(512))
        (folder / "rom").write_bytes(b"")
        fake = folder / "fake"
        fake.write_text("#!/bin/sh\nexec sleep 300\n")
        fake.chmod(0o755)
        tool = subprocess.Popen([sys.executable, "-B", rc.__file__, "run", "--ref", str(folder / "ref"),
                                 "--out", str(folder / "out"), "--no-state-check",
                                 "--game", str(fake), "--rt64", str(fake), "--rom", str(folder / "rom")],
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for _ in range(100):
            meta = folder / "out" / "run.json"
            if meta.exists() and "game_pid" in meta.read_text():
                return tool, json.loads(meta.read_text())
            time.sleep(0.1)
        tool.kill()
        self.fail("the tool did not start its processes")

    def gone(self, pid):
        for _ in range(100):
            try:
                with open(f"/proc/{pid}/stat") as f:
                    if f.read().rsplit(")", 1)[1].split()[0] == "Z":
                        return True
            except (FileNotFoundError, ProcessLookupError):
                # A child reaped between open and read gives ESRCH on the open stat file.
                return True
            time.sleep(0.1)
        os.kill(pid, signal.SIGKILL)
        return False

    def test_sigterm(self):
        tool, meta = self.start()
        tool.send_signal(signal.SIGTERM)
        self.assertNotEqual(tool.wait(60), 0)
        self.assertTrue(self.gone(meta["game_pid"]) & self.gone(meta["rt64_pid"]))

    def test_sigkill(self):
        tool, meta = self.start()
        tool.kill()
        tool.wait(60)
        self.assertTrue(self.gone(meta["game_pid"]) & self.gone(meta["rt64_pid"]))


class StoppedTasksTest(unittest.TestCase):
    def test_stale_trap_notice_is_not_a_stopped_task(self):
        with tempfile.TemporaryDirectory() as d:
            log = Path(d) / "game.log"
            log.write_text(
                "conker: stale picture memory: a picture task stopped; a read of the memory "
                "that it should have written stops the run\n"
                "conker: picture task 7: stopped at 80123456 (fill state)\n"
                "conker: picture task 8: end at 80123460\n")
            stops = rc.stopped_tasks(log)
            self.assertEqual(len(stops), 1)
            self.assertIn("picture task 7", stops[0])


class ReportTest(unittest.TestCase):
    def make(self, lines, grids, columns=4, rows=3, tile=8, meta=None):
        folder = Path(self.enterContext(tempfile.TemporaryDirectory()))
        (folder / "frames.tsv").write_text(HEADER + "".join(lines))
        data = struct.pack("<6I", rc.GRID_MAGIC, columns * tile, rows * tile, tile, columns, rows)
        for frame, scores in grids.items():
            data += struct.pack("<I", frame) + scores
        (folder / "grids.bin").write_bytes(data)
        (folder / "run.json").write_text(json.dumps(dict({"threshold": 32, "floor": 12, "gap": 2}, **(meta or {}))))
        (folder / "saved").mkdir()
        return folder

    def test_single_tile_is_not_over_but_a_region_or_a_peak_is(self):
        folder = self.make([row(0, max_=40), row(1, max_=40), row(2, max_=70)],
                           {0: grid(4, 3, [5], 40), 1: grid(4, 3, [4, 5, 6], 40), 2: grid(4, 3, [5], 70)})
        summary = rc.report(folder, panels=0)
        self.assertEqual(summary["over"], 2)
        episodes = (folder / "episodes.tsv").read_text().splitlines()
        self.assertEqual(len(episodes), 2)  # The header and one episode: frames 1 and 2 are within the gap.
        self.assertTrue(episodes[1].startswith("unexplained\t1\t2\t2\t"))
        self.assertTrue(episodes[1].endswith("\t0,8-23,15:3t:40"))

    def test_labels(self):
        lines = [row(0, max_=40), row(1, max_=40, flags=2),            # cpu, by the flag of its own frame
                 row(5), row(6, max_=40),                               # cpu, by the frame before it
                 row(20, max_=40, flags=4),                             # stopped
                 row(30, max_=40),                                      # unexplained
                 row(40, max_=40, black=1), row(50, missing=1, task=0),          # hard, then the boot frame
                 row(60, max_=40, flags=16)]                            # reused
        lines[2] = row(5, flags=1)
        three = grid(4, 3, [0, 1, 2], 40)
        folder = self.make(lines, {0: three, 1: three, 6: three, 20: three, 30: three, 60: three})
        summary = rc.report(folder, panels=0)
        self.assertEqual(summary["episodes"], {"cpu": 2, "stopped": 1, "unexplained": 1, "hard": 1, "reused": 1})
        self.assertEqual(summary["hard"], ["1 black frames"])

    def test_few_flagged_frames_leave_an_episode_unexplained(self):
        # 30 frames over, one CPU flag at the start: it flags frames 0 to 8 (the lookback), 9 of 30.
        three = grid(4, 3, [0, 1, 2], 40)
        lines = [row(i, max_=40, flags=2 if i == 0 else 0) for i in range(30)]
        summary = rc.report(self.make(lines, {i: three for i in range(30)}), panels=0)
        self.assertEqual(summary["episodes"], {"unexplained": 1})
        lines = [row(i, max_=40, flags=2 if i % 4 == 0 else 0) for i in range(30)]
        summary = rc.report(self.make(lines, {i: three for i in range(30)}), panels=0)
        self.assertEqual(summary["episodes"], {"cpu": 1})

    def test_a_failed_state_check_is_hard_but_a_prefix_is_not(self):
        prefix = "orccompare rc 1: first difference: STATE record 10: the port stopped (complete) after 10 STATE " \
                 "records; the recording has 20"
        summary = rc.report(self.make([row(0)], {}, meta={"frames": 10, "state_check": prefix}), panels=0)
        self.assertEqual((summary["state"], summary["hard"], summary["failed"]), ("prefix", [], False))
        mismatch = "orccompare rc 1: first difference: STATE record 4 (logic frame 4 of the recording, 4 of the port)"
        summary = rc.report(self.make([row(0)], {}, meta={"frames": 10, "state_check": mismatch}), panels=0)
        self.assertEqual((summary["state"], summary["failed"]), ("mismatch", True))
        self.assertTrue(summary["hard"][0].startswith("the state check failed"))

    def test_threshold_under_floor_is_refused(self):
        folder = self.make([row(0)], {})
        with self.assertRaises(SystemExit):
            rc.report(folder, threshold=8, panels=0)

    def test_requested_frames_require_frame_rows_even_if_the_feed_completes(self):
        meta = {"feed": "gbi", "frames": 10, "game_rc": 0, "rt64_rc": 0, "state": "match"}
        folder = self.make([], {}, meta=meta)
        for completion in ("", "RT64 complete tasks=1 feed=gbi frames=0\n"):
            with self.subTest(completion=completion):
                (folder / "rt64.log").write_text(completion)
                summary = rc.report(folder, panels=0)
                self.assertTrue(summary["failed"])
                self.assertIn("No frames were recorded", summary["hard"])
                self.assertEqual("No completed gbi stream" in summary["hard"], not completion)

    def test_vi_black_frames_are_not_compared(self):
        folder = self.make([row(0, vi_black=1, black=1), row(1)], {})
        summary = rc.report(folder, panels=0)
        self.assertEqual((summary["shown"], summary["compared"], summary["over"]), (2, 1, 0))


if __name__ == "__main__":
    unittest.main()
