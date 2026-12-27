#!/usr/bin/env python3
"""Tests for packing measured audio replay timing without a ROM or emulator."""
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

import orc

PRODUCER = Path(__file__).with_name("audiotiming.py")
ARCHIVE = os.environ.get("AUDIO_TIMING_ARCHIVE")


def run_producer(recording, captures, output, frames, *options):
    return subprocess.run(
        [sys.executable, str(PRODUCER), str(recording), *(str(path) for path in captures), str(output),
         "--frames", str(frames), *options],
        capture_output=True, text=True, check=False,
    )


class StartupThreadTest(unittest.TestCase):
    """capture_audio.measurements gives each MP3 startup row its thread."""

    @staticmethod
    def log(rows):
        lines = ["# pc frame stream_byte value ready", *rows, f"# end {len(rows)} overflow 0"]
        return ("\n".join(lines) + "\n").encode("ascii")

    @staticmethod
    def startup(thread):
        return [f"100126d0 2 32 {thread} 1", f"151f2b50 2 32 {thread} 1", f"100126d8 2 32 {thread} 1"]

    def measure(self, rows):
        import capture_audio
        return capture_audio.measurements(self.log(rows))["startup"]

    def test_main_thread_startup_outside_a_dispatch(self):
        for value in ("3", "0"):
            with self.subTest(value=value):
                self.assertEqual([row[4] for row in self.measure(self.startup(value))], [3, 3, 3])

    def test_audio_thread_startup_inside_a_dispatch(self):
        dispatch = ["100095d4 2 0 2944 1", "100096b4 2 32 736 1"]
        for value in ("4", "0"):
            with self.subTest(value=value):
                rows = self.measure([*dispatch, *self.startup(value), "100096bc 2 32 0 1"])
                self.assertEqual(rows, [[32, 0, 2, 2, 4], [32, 0, 2, 4, 4], [32, 0, 2, 3, 4]])

    def test_thread_must_agree_with_the_dispatch_bracket(self):
        dispatch = ["100095d4 2 0 2944 1", "100096b4 2 32 736 1"]
        with self.assertRaisesRegex(ValueError, "MP3 startup on thread 3 at byte 32 inside a synth dispatch"):
            self.measure([*dispatch, *self.startup("3"), "100096bc 2 32 0 1"])
        with self.assertRaisesRegex(ValueError, "MP3 startup on thread 4 at byte 32 outside a synth dispatch"):
            self.measure(self.startup("4"))


class TimingTest(unittest.TestCase):
    def setUp(self):
        workspace = tempfile.TemporaryDirectory()
        self.addCleanup(workspace.cleanup)
        self.root = Path(workspace.name)
        self.recording = self.root / "saved.orc"
        self.captures = [self.root / name for name in ("capture-1", "capture-2")]
        self.output = self.root / "timing.bin"

    def write_capture(self, count, dispatch, *, capture_count=None, mutate=None, bracket=True, startup=(),
                      timers=None, layout="ai-length"):
        records = [(orc.STATE, 3, [i, i, 0]) for i in range(count)]
        saved = records.copy()
        header = {"game_version": 0, "mode": 0, "frames_run": count, "code_crc": 0x567890AB}
        if timers:
            sites, saved_timers, _ = timers
            header["site_count"] = len(sites) // 4
            saved[1:1] = saved_timers
            saved.insert(0, (orc.SITES, 0, sites))
        self.recording.write_bytes(orc.encode(header, [], [*saved, (orc.END, 0, [count, 0])]))
        # Each STATE is the header and three payload words. The captured video count can differ.
        captured = [(kind, thread, [payload[0], 1000 + payload[1], payload[2]])
                    for kind, thread, payload in records[:capture_count]]
        if timers:
            captured[1:1] = timers[2]
        if mutate:
            mutate(captured)
        raw = b"".join(struct.pack(f"<{1 + len(payload)}I", kind | len(payload) << 8 | thread << 24, *payload)
                       for kind, thread, payload in captured)
        if bracket:
            dispatch = [[0, 0, 736, 0], *dispatch, [len(raw), len(raw), 736, 0]]
        for path in self.captures:
            path.mkdir(exist_ok=True)
            (path / "stream.bin").write_bytes(raw)
            (path / "audio-capture.json").write_text(json.dumps({"dispatch": dispatch, "startup": startup}))
            (path / "run.json").write_text(json.dumps({
                "status": 0, "drops": 0, "bytes": len(raw), "audio_dispatch_layout": layout,
                "emumode": 0, "randomize_interrupt": 0, "save_type": 0, "count_per_op": 0,
                "rdram_bytes": 0, "sched_inframe_writes": 0, "unhooked_init_calls": 0, "code_crc": 0x12345678,
                "mode": 0, "heap_alloc_failures": 0, "sound_alloc_failures": 0,
            }))

    def pack(self, frames):
        return run_producer(self.recording, self.captures, self.output, frames, "--start-frame", "1")

    def assert_rejected(self, run, diagnosis):
        self.assertEqual(run.returncode, 1, run.stderr)
        self.assertIn(diagnosis, run.stderr)
        self.assertFalse(self.output.exists())

    def test_more_than_512_boundaries_with_two_short_dispatches(self):
        self.write_capture(514, [[32, 32, 552, 250], [48, 48, 736, 250], [64, 64, 736, 250],
                                 [80, 80, 552, 249]])
        run = self.pack(514)
        self.assertEqual(run.returncode, 0, run.stderr)
        words = [word for word, in struct.iter_unpack("<I", self.output.read_bytes())]
        self.assertEqual(words[:4], [0x32343541, zlib.crc32(self.recording.read_bytes()), 513, 4])
        self.assertEqual(words[4:16], [52, 0, 56, 1, 60, 2, 64, 3, 68, 4, 72, 4])
        self.assertEqual(words[-10:], [2100, 4, 1000, 552, 1000, 736, 1000, 736, 996, 552])

    def test_from_boot_keeps_dispatches_before_the_first_record(self):
        self.write_capture(3, [[0, 0, 736, 3], [16, 16, 736, 4]])
        def from_boot():
            return run_producer(self.recording, self.captures, self.output, 3, "--start-frame", "0")

        self.assert_rejected(from_boot(), "first synth client")
        for client, succeeds in (([0, 3, 0], False), ([0, 1, 0], True)):
            for path in self.captures:
                measurement = path / "audio-capture.json"
                data = json.loads(measurement.read_text())
                data["first_client"] = client
                measurement.write_text(json.dumps(data))
            run = from_boot()
            if not succeeds:
                self.assert_rejected(run, "first synth client")
        self.assertEqual(run.returncode, 0, run.stderr)
        words = [word for word, in struct.iter_unpack("<I", self.output.read_bytes())]
        self.assertEqual(words[2:12], [4, 3, 0xC0000030, 1, 48, 2, 52, 3, 56, 3])
        self.assertEqual(words[-6:], [0, 736, 12, 736, 16, 736])

    def test_many_dispatches_can_complete_at_one_boundary(self):
        self.write_capture(5, [[32, 32, 736, 0]] * 12)
        result = self.pack(5)
        self.assertEqual(result.returncode, 0, result.stderr)
        words = [word for word, in struct.iter_unpack("<I", self.output.read_bytes())]
        self.assertEqual(words[2:10], [4, 12, 52, 0, 56, 12, 60, 12])

    def write_interleaved_dispatch(self, between, mirrored_frame, startup=()):
        records = [between]
        # The first STATE ends at byte 16. The interleaved record ends at byte 28.
        self.write_capture(4, [[0, 0, 736, 0, 0], [28, 28, 736, mirrored_frame, 0],
                               [44, 44, 736, 2, 0], [76, 76, 736, 4, 0]],
                           bracket=False, timers=([], records, records), startup=startup,
                           layout="frame-and-ai-length")

    def test_dispatch_can_observe_old_frame_after_state_commit(self):
        self.write_interleaved_dispatch((orc.TICKW, 20, [2, 0]), 0)
        run = self.pack(4)
        self.assertEqual(run.returncode, 0, run.stderr)

    def test_old_frame_after_main_thread_resumes_is_rejected(self):
        self.write_interleaved_dispatch((orc.MSG, 3, [1, 2]), 0)
        self.assert_rejected(self.pack(4), "invalid dispatch 1")

    def test_frame_older_than_last_committed_state_is_rejected(self):
        self.write_interleaved_dispatch((orc.TICKW, 20, [2, 0]), -1)
        self.assert_rejected(self.pack(4), "invalid dispatch 1")

    def write_dispatches_at_same_cursor(self, first_frame, second_frame):
        self.write_capture(5, [[0, 0, 736, 0, 0], [32, 32, 736, first_frame, 0],
                               [32, 32, 736, second_frame, 0], [80, 80, 736, 5, 0]],
                           bracket=False, layout="frame-and-ai-length")

    def test_dispatch_mirror_can_advance_at_the_same_cursor(self):
        self.write_dispatches_at_same_cursor(1, 2)
        result = self.pack(5)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_dispatch_mirror_cannot_regress_at_the_same_cursor(self):
        self.write_dispatches_at_same_cursor(2, 1)
        self.assert_rejected(self.pack(5), "invalid dispatch 2")

    def test_startup_mirror_remains_exact_at_the_same_cursor(self):
        for return_frame in (2, 1):
            with self.subTest(return_frame=return_frame):
                self.write_interleaved_dispatch((orc.TICKW, 20, [2, 0]), 0,
                                                startup=[[44, 2, 2, 2], [44, 2, return_frame, 3]])
                result = self.pack(4)
                if return_frame == 2:
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.output.unlink()
                else:
                    self.assert_rejected(result, "invalid startup event 1")

    def test_duplicate_capture_must_agree_on_ai_lengths(self):
        self.write_capture(3, [[32, 32, 736, 200]])
        (self.captures[1] / "audio-capture.json").write_text(
            json.dumps({"dispatch": [[32, 32, 736, 201]], "startup": []}))
        self.assert_rejected(self.pack(3), "audio measurements differ")

    def test_dispatch_beyond_raw_stream_is_rejected(self):
        self.write_capture(3, [[64, 64, 736, 200]])
        self.assert_rejected(self.pack(3), "invalid dispatch")

    def test_measured_sample_count_must_agree_with_native_cadence(self):
        self.write_capture(3, [[32, 32, 736, 250]])
        self.assert_rejected(self.pack(3), "dispatch 0")

    def test_request_beyond_partial_capture_fails(self):
        self.write_capture(5, [[32, 32, 736, 0]], capture_count=3)
        self.assert_rejected(self.pack(4), "capture ended after 3 STATE records")

    def test_state_comparison_includes_every_field_except_video_count(self):
        self.write_capture(3, [[32, 32, 736, 0]],
                           mutate=lambda records: records[1][2].__setitem__(2, 1))
        self.assert_rejected(self.pack(3), "first record difference at logic frame 1")

    def test_measurements_must_cover_the_requested_raw_prefix(self):
        # Both raw streams agree through all six STATE records. Audio measurements stop earlier.
        self.write_capture(6, [[0, 0, 736, 0], [32, 32, 736, 0], [48, 48, 736, 0]], bracket=False)
        self.assert_rejected(self.pack(6), "audio measurements end before")

    def test_four_word_dispatch_layout_must_be_known(self):
        self.write_capture(4, [[32, 32, 736, 2]])
        for path in self.captures:
            metadata = path / "run.json"
            run = json.loads(metadata.read_bytes())
            del run["audio_dispatch_layout"]
            metadata.write_text(json.dumps(run))
        self.assert_rejected(self.pack(4), "unknown audio dispatch layout")

    def test_capture_core_settings_must_match_saved_recording(self):
        self.write_capture(4, [[32, 32, 736, 0]])
        for path in self.captures:
            metadata = path / "run.json"
            run = json.loads(metadata.read_bytes())
            run["count_per_op"] = 2
            metadata.write_text(json.dumps(run))
        self.assert_rejected(self.pack(4), "count_per_op differs from the recording")

    def test_startup_without_table_initialization_packs_only_entry(self):
        self.write_capture(5, [[32, 32, 736, 0]], startup=[[48, 2, 3, 2], [48, 2, 3, 3]])
        result = self.pack(5)
        self.assertEqual(result.returncode, 0, result.stderr)
        words = [word for word, in struct.iter_unpack("<I", self.output.read_bytes())]
        self.assertIn(0x8000003C, words)
        self.assertNotIn(0x4000003C, words)

    def test_startup_with_table_initialization_packs_both_boundaries_in_order(self):
        self.write_capture(5, [[32, 32, 736, 0]], startup=[[32, 1, 2, 2], [32, 2, 2, 4], [32, 2, 2, 3]])
        result = self.pack(5)
        self.assertEqual(result.returncode, 0, result.stderr)
        words = [word for word, in struct.iter_unpack("<I", self.output.read_bytes())]
        self.assertEqual(words[6:12], [0x80000038, 0, 0x40000038, 1, 56, 1])

    def test_two_startups_at_one_boundary_pack_in_measured_order(self):
        # seg11, logic frame 21,915: entry, tables, return, then entry, tables, return again before one record.
        self.write_capture(5, [[32, 32, 736, 0]], startup=[
            [32, 1, 2, 2, 3], [32, 2, 2, 4, 3], [32, 2, 2, 3, 3], [32, 2, 2, 2, 3], [32, 2, 2, 4, 3], [32, 2, 2, 3, 3]])
        result = self.pack(5)
        self.assertEqual(result.returncode, 0, result.stderr)
        words = [word for word, in struct.iter_unpack("<I", self.output.read_bytes())]
        self.assertEqual(words[2], 8)
        self.assertEqual(words[6:16], [0x80000038, 0, 0x40000038, 1, 0x80000038, 1, 0x40000038, 1, 56, 1])

    def test_two_startups_without_tables_at_one_boundary(self):
        self.write_capture(5, [[32, 32, 736, 0]], startup=[[48, 2, 3, 2], [48, 2, 3, 3], [48, 2, 3, 2], [48, 2, 3, 3]])
        result = self.pack(5)
        self.assertEqual(result.returncode, 0, result.stderr)
        words = [word for word, in struct.iter_unpack("<I", self.output.read_bytes())]
        self.assertEqual(words[8:14], [0x8000003C, 1, 0x8000003C, 1, 60, 1])

    def test_boundary_order_at_one_word(self):
        import audiotiming
        start, tables, client = 0x80000000, 0x40000000, audiotiming.FIRST_CLIENT
        for markers in ([client, start, tables, 0], [start, tables, start, tables, 0], [start, start, 0],
                        [tables, start, 0]):
            with self.subTest(accepted=markers):
                bounds = []
                for phase in markers:
                    audiotiming.check_boundary(bounds, 60 | phase, 1)
                self.assertEqual(bounds, [(60 | phase, 1) for phase in markers])
        for markers in ([tables, tables], [start, client], [tables, client], [0, start], [0, tables], [0, 0]):
            with self.subTest(refused=markers), self.assertRaisesRegex(ValueError, "invalid audio work at"):
                bounds = []
                for phase in markers:
                    audiotiming.check_boundary(bounds, 60 | phase, 1)

    def test_main_thread_startup_is_a_timing_boundary(self):
        # A row with the main thread packs as before.
        self.write_capture(5, [[32, 32, 736, 0]],
                           startup=[[32, 1, 2, 2, 3], [32, 2, 2, 4, 3], [32, 2, 2, 3, 3]])
        result = self.pack(5)
        self.assertEqual(result.returncode, 0, result.stderr)
        words = [word for word, in struct.iter_unpack("<I", self.output.read_bytes())]
        self.assertEqual(words[6:12], [0x80000038, 0, 0x40000038, 1, 56, 1])

    def test_audio_thread_startup_is_left_out(self):
        # A sequence starts the stream on the audio thread, inside a synth dispatch. The replay
        # meets it in that dispatch, so the sidecar holds no boundary for it.
        self.write_capture(5, [[32, 32, 736, 0]])
        result = self.pack(5)
        self.assertEqual(result.returncode, 0, result.stderr)
        without = self.output.read_bytes()
        self.output.unlink()
        self.write_capture(5, [[32, 32, 736, 0]],
                           startup=[[32, 1, 2, 2, 4], [32, 2, 2, 4, 4], [32, 2, 2, 3, 4]])
        result = self.pack(5)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.output.read_bytes(), without)

    def test_startup_on_another_thread_is_rejected(self):
        self.write_capture(5, [[32, 32, 736, 0]], startup=[[48, 2, 3, 2, 5], [48, 2, 3, 3, 5]])
        self.assert_rejected(self.pack(5), "invalid startup event 0")

    def test_startup_cannot_do_unobserved_work_after_entry(self):
        self.write_capture(5, [[32, 32, 736, 0]],
                           startup=[[32, 1, 2, 2], [32, 2, 2, 3]])
        self.assert_rejected(self.pack(5), "invalid startup event 1")

    def test_capture_trace_crc_must_be_present_and_in_range(self):
        for code_crc in (None, 0, 1 << 32, -1, True):
            with self.subTest(code_crc=code_crc):
                self.write_capture(4, [[32, 32, 736, 0]])
                for path in self.captures:
                    metadata = path / "run.json"
                    run = json.loads(metadata.read_bytes())
                    if code_crc is None:
                        del run["code_crc"]
                    else:
                        run["code_crc"] = code_crc
                    metadata.write_text(json.dumps(run))
                self.assert_rejected(self.pack(4), "invalid trace code CRC")

    def test_capture_must_match_saved_initialization_coverage(self):
        for unhooked in (None, 5):
            with self.subTest(unhooked=unhooked):
                self.write_capture(4, [[32, 32, 736, 0]])
                metadata = self.captures[1] / "run.json"
                run = json.loads(metadata.read_bytes())
                if unhooked is None:
                    del run["unhooked_init_calls"]
                else:
                    run["unhooked_init_calls"] = unhooked
                metadata.write_text(json.dumps(run))
                self.assert_rejected(self.pack(4), "unhooked_init_calls")

    def test_saved_reference_must_be_an_original_us_recording(self):
        for field in ("mode", "game_version"):
            with self.subTest(field=field):
                self.write_capture(4, [[32, 32, 736, 0]])
                header, types, records = orc.read(self.recording)
                header[field] = 1
                self.recording.write_bytes(orc.encode(header, types, records))
                self.assert_rejected(self.pack(4), "saved reference must be an original US recording")

    def test_saved_reference_end_must_match_the_recording(self):
        for end in ((orc.END, 3, [4, 0]), (orc.END, 0, [3, 0])):
            with self.subTest(end=end):
                self.write_capture(4, [[32, 32, 736, 0]])
                header, types, records = orc.read(self.recording)
                records[-1] = end
                self.recording.write_bytes(orc.encode(header, types, records))
                self.assert_rejected(self.pack(4), "invalid END record")

    def test_capture_requires_explicit_zero_mode_and_allocation_counters(self):
        for field in ("mode", "heap_alloc_failures", "sound_alloc_failures"):
            for value in (None, 1, False):
                with self.subTest(field=field, value=value):
                    self.write_capture(4, [[32, 32, 736, 0]])
                    metadata = self.captures[1] / "run.json"
                    run = json.loads(metadata.read_bytes())
                    if value is None:
                        del run[field]
                    else:
                        run[field] = value
                    metadata.write_text(json.dumps(run))
                    self.assert_rejected(self.pack(4), f"{field} must be present and zero")

    def test_saved_recording_must_have_a_trace_crc(self):
        self.write_capture(4, [[32, 32, 736, 0]])
        header, types, records = orc.read(self.recording)
        header["code_crc"] = 0
        self.recording.write_bytes(orc.encode(header, types, records))
        self.assert_rejected(self.pack(4), "saved recording has no trace code CRC")

    def write_timer_capture(self, count_value=123, count_site=0x011234, time_value=456):
        sites = [1, 2, 0, 0x011234, 1, 2, 1, 0x011254]
        saved = [(orc.COUNT, 3, [0, 123]), (orc.TIME, 3, [1, 456, 789])]
        raw = [(orc.COUNT, 3, [count_site, count_value]), (orc.TIME, 3, [0x011254, time_value, 789])]
        self.write_capture(4, [[60, 60, 736, 0]], timers=(sites, saved, raw))

    def test_timer_sites_use_the_raw_codes_from_the_saved_site_table(self):
        self.write_timer_capture()
        run = self.pack(4)
        self.assertEqual(run.returncode, 0, run.stderr)

    def test_timer_records_still_compare_the_captured_counter_value(self):
        self.write_timer_capture(count_value=124)
        self.assert_rejected(self.pack(4), "first record difference at logic frame 1, byte 16")

    def test_timer_records_reject_a_different_raw_call_site(self):
        self.write_timer_capture(count_site=0x011254)
        self.assert_rejected(self.pack(4), "first record difference at logic frame 1, byte 16")

    def test_timer_records_still_compare_the_captured_time_value(self):
        self.write_timer_capture(time_value=457)
        self.assert_rejected(self.pack(4), "first record difference at logic frame 1, byte 28")


@unittest.skipUnless(ARCHIVE, "set AUDIO_TIMING_ARCHIVE to the archived experiment on the lengths of the audio buffers")
class ArchivedTimingTest(unittest.TestCase):
    def test_pinned_prefix_and_first_ordering_difference(self):
        root = Path(ARCHIVE)
        captures = [root / "same-size-1", root / "same-size-2"]
        prior = root / "prior-capture"
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "timing.bin"
            run = run_producer(root / "saved.orc", captures, output, 493, "--prior-capture", str(prior))
            self.assertEqual(run.returncode, 0, run.stderr)
            self.assertEqual(output.read_bytes(), (root / "ai-timing.bin").read_bytes())
            rejected = output.with_name("frame-494.bin")
            run = run_producer(root / "saved.orc", captures, rejected, 494, "--prior-capture", str(prior))
            self.assertEqual(run.returncode, 1, run.stderr)
            self.assertIn("first record difference at logic frame 493", run.stderr)
            self.assertFalse(rejected.exists())


if __name__ == "__main__":
    unittest.main()
