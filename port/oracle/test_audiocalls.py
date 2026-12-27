"""CPU producer timing controls, independent of AV captures, ROM and emulator."""
from pathlib import Path
import struct
import tempfile
import unittest
import zlib

import audiocalls
import orc


class AudioCallsTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        self.recording = root / "recording"
        self.timing = root / "timing"
        self.captures = [root/"first", root/"repeat"]
        records = [(orc.STATE, 3, [i, i, 0]) for i in range(2)]
        self.recording.write_bytes(orc.encode({"frames_run": 2}, [], [*records, (orc.END, 0, [2, 0])]))
        crc = zlib.crc32(self.recording.read_bytes())
        self.timing.write_bytes(struct.pack("<12I", 0x32343541, crc, 2, 2, 48, 1, 52, 2, 0, 736, 0, 736))
        stream = b"".join(struct.pack("<4I", orc.STATE | 3 << 8 | 3 << 24, *payload)
                          for _, _, payload in records)
        for capture in self.captures:
            capture.mkdir()
            (capture / "stream.bin").write_bytes(stream)
            (capture / "events.tsv").write_text(
                "ai_len_read 0 0 1 0 0 0 0 0 0 0 4\n"
                "entered_play_sound 0 0 1 0 0 0 0 6f 0 1 3\n"
                "ai_len_read 0 0 1 0 0 0 0 0 0 1 4\n"
                "entered_play_sound 1 16 1 0 0 0 0 21 0 2 4\n")

    def pack(self):
        return audiocalls.pack(self.recording, self.timing, *self.captures)

    def test_call_and_split_dispatch(self):
        rows = list(struct.iter_unpack("<4I", self.pack()[12:]))
        self.assertEqual(rows, [(audiocalls.PLAY_SOUND, 0, 0x6f, 1), (audiocalls.DISPATCH_PREFIX, 0, 0, 1)])

    def test_old_observer_gives_acp1(self):
        self.assertEqual(struct.unpack_from("<I", self.pack())[0], audiocalls.ACP1)

    def sequencer_rows(self, rows):
        for capture in self.captures:
            path = capture / "events.tsv"
            lines = path.read_text().splitlines(keepends=True)
            path.write_text("# kind logic cursor ready reserved reads swaps arg0 arg1 pc dispatches thread\n"
                            "# calls sequencer\n" + lines[0] + rows + "".join(lines[1:]))

    def test_sequencer_call(self):
        # audio_pauseSeq (21) on player 0 after the first dispatch; a call from another thread is not pinned.
        self.sequencer_rows("entered_sequencer 0 0 1 0 1 0 0 15 10008f5c 1 3\n"
                            "entered_sequencer 0 0 1 0 1 0 1 13 10008ee4 1 5\n")
        data = self.pack()
        self.assertEqual(struct.unpack_from("<I", data)[0], audiocalls.ACP2)
        rows = list(struct.iter_unpack("<4I", data[12:]))
        self.assertEqual(rows, [(audiocalls.SEQUENCER, 0, 21 << 8, 1), (audiocalls.PLAY_SOUND, 0, 0x6f, 1),
                                (audiocalls.DISPATCH_PREFIX, 0, 0, 1)])

    def test_sequencer_call_inside_dispatch_is_rejected(self):
        self.sequencer_rows("entered_sequencer 0 0 1 0 2 0 0 15 10008f5c 1 3\n")
        with self.assertRaisesRegex(ValueError, "sequencer call 21 inside audio dispatch 1 in frame 0"):
            self.pack()

    def test_unknown_sequencer_call_is_rejected(self):
        self.sequencer_rows("entered_sequencer 0 0 1 0 1 0 0 16 10008f5c 1 3\n")
        with self.assertRaisesRegex(ValueError, "unknown sequencer call 22"):
            self.pack()

    def test_sequencer_row_needs_its_observer(self):
        for capture in self.captures:
            path = capture / "events.tsv"
            path.write_text("entered_sequencer 0 0 1 0 1 0 0 15 10008f5c 1 3\n" + path.read_text())
        with self.assertRaisesRegex(ValueError, "without its observer header"):
            self.pack()

    def sound_stop_rows(self, rows, header="# calls sequencer\n# calls sound_stop\n"):
        for capture in self.captures:
            path = capture / "events.tsv"
            lines = path.read_text().splitlines(keepends=True)
            path.write_text(header + lines[0] + rows + "".join(lines[1:]))

    def test_sound_stop_call(self):
        # sound_stop(0x374) after the first dispatch, with the raw a0; a call from another thread is not pinned.
        self.sound_stop_rows("entered_sound_stop 0 0 1 0 1 0 00000374 00000000 100111cc 1 3\n"
                             "entered_sound_stop 0 0 1 0 1 0 00000011 00000000 100111cc 1 5\n")
        data = self.pack()
        self.assertEqual(struct.unpack_from("<I", data)[0], audiocalls.ACP3)
        rows = list(struct.iter_unpack("<4I", data[12:]))
        self.assertEqual(rows, [(audiocalls.SOUND_STOP, 0, 0x374, 1), (audiocalls.PLAY_SOUND, 0, 0x6f, 1),
                                (audiocalls.DISPATCH_PREFIX, 0, 0, 1)])

    def test_sound_stop_observer_without_calls_gives_acp3(self):
        # The header, not the rows, makes the version: a capture with no call still pins sound_stop.
        self.sound_stop_rows("")
        self.assertEqual(struct.unpack_from("<I", self.pack())[0], audiocalls.ACP3)

    def test_sound_stop_inside_dispatch_is_rejected(self):
        self.sound_stop_rows("entered_sound_stop 0 0 1 0 2 0 00000374 00000000 100111cc 1 3\n")
        with self.assertRaisesRegex(ValueError, "sound_stop call inside audio dispatch 1 in frame 0"):
            self.pack()

    def test_sound_stop_row_needs_its_observer(self):
        self.sound_stop_rows("entered_sound_stop 0 0 1 0 1 0 00000374 00000000 100111cc 1 3\n",
                             "# calls sequencer\n")
        with self.assertRaisesRegex(ValueError, "sound_stop row without its observer header"):
            self.pack()

    def test_sound_stop_needs_the_sequencer_calls(self):
        self.sound_stop_rows("", "# calls sound_stop\n")
        with self.assertRaisesRegex(ValueError, "without the sequencer calls"):
            self.pack()

    RELEASE = "entered_release_banks 0 0 1 0 1 0 00000001 80040000 15007c60 1 3\n"
    RELEASE_HEADER = "# calls sequencer\n# calls sound_stop\n# calls release_banks\n"

    def test_release_banks_store(self):
        # The store of gReleaseRawBanksPending after the first dispatch, before the sound call of the same frame.
        self.sound_stop_rows(self.RELEASE, self.RELEASE_HEADER)
        data = self.pack()
        self.assertEqual(struct.unpack_from("<I", data)[0], audiocalls.ACP4)
        rows = list(struct.iter_unpack("<4I", data[12:]))
        self.assertEqual(rows, [(audiocalls.RELEASE_BANKS, 0, 0, 1), (audiocalls.PLAY_SOUND, 0, 0x6f, 1),
                                (audiocalls.DISPATCH_PREFIX, 0, 0, 1)])

    def test_release_banks_observer_without_stores_gives_acp4(self):
        self.sound_stop_rows("", self.RELEASE_HEADER)
        self.assertEqual(struct.unpack_from("<I", self.pack())[0], audiocalls.ACP4)

    def test_release_banks_other_code_is_rejected(self):
        # Another overlay's code at the same address would not hold these registers.
        self.sound_stop_rows(self.RELEASE.replace("80040000", "80050000"), self.RELEASE_HEADER)
        with self.assertRaisesRegex(ValueError, "is not the store of gReleaseRawBanksPending"):
            self.pack()

    def test_release_banks_other_thread_is_rejected(self):
        self.sound_stop_rows(self.RELEASE.replace(" 1 3\n", " 1 5\n"), self.RELEASE_HEADER)
        with self.assertRaisesRegex(ValueError, "release_banks store on thread 5 in frame 0"):
            self.pack()

    def test_release_banks_inside_dispatch_is_rejected(self):
        self.sound_stop_rows(self.RELEASE.replace(" 1 0 1 0 ", " 1 0 2 0 "), self.RELEASE_HEADER)
        with self.assertRaisesRegex(ValueError, "release_banks store inside audio dispatch 1 in frame 0"):
            self.pack()

    def test_release_banks_row_needs_its_observer(self):
        self.sound_stop_rows(self.RELEASE)
        with self.assertRaisesRegex(ValueError, "release_banks row without its observer header"):
            self.pack()

    def test_release_banks_needs_the_sound_stop_calls(self):
        self.sound_stop_rows("", "# calls sequencer\n# calls release_banks\n")
        with self.assertRaisesRegex(ValueError, "without the sound_stop calls"):
            self.pack()

    QUEUE_HEADER = RELEASE_HEADER + "# calls sound_queue\n"
    ALLOC = "entered_sound_alloc 0 0 1 0 1 0 80080a40 0000006e 10017124 1 3\n"
    POST = "entered_sound_post 0 0 1 0 1 0 00004000 00000002 1001c260 1 3\n"

    def test_sound_queue_sections(self):
        # The allocation and the post of a play after the first dispatch, with the sound index (an s16 a1) and the
        # event type. The audio thread's rows are left out.
        self.sound_stop_rows(self.ALLOC.replace("0000006e", "ffff806e") + self.POST +
                             "entered_sound_post 0 0 1 0 1 0 00000020 00000003 1001c260 1 4\n"
                             "entered_sound_alloc 0 0 1 0 1 0 80080a40 00000021 10017124 1 4\n", self.QUEUE_HEADER)
        data = self.pack()
        self.assertEqual(struct.unpack_from("<I", data)[0], audiocalls.ACP5)
        rows = list(struct.iter_unpack("<4I", data[12:]))
        self.assertEqual(rows, [(audiocalls.SOUND_ALLOC, 0, 0x806e, 1), (audiocalls.SOUND_POST, 0, 0x4000, 1),
                                (audiocalls.PLAY_SOUND, 0, 0x6f, 1), (audiocalls.DISPATCH_PREFIX, 0, 0, 1)])

    def test_sound_loop(self):
        # audio_stopSoundsWithFlags(3) and audio_setSoundGroupVolume(1, 0x59d8), with a post in the second loop.
        self.sound_stop_rows("entered_sound_loop 0 0 1 0 1 0 00000001 00000003 1001761c 1 3\n"
                             "entered_sound_loop 0 0 1 0 1 0 00000002 000159d8 1001779c 1 3\n" +
                             self.POST.replace("00004000", "00000800"), self.QUEUE_HEADER)
        rows = list(struct.iter_unpack("<4I", self.pack()[12:]))
        self.assertEqual(rows[:3], [(audiocalls.SOUND_LOOP, 0, 1 << 24 | 3, 1),
                                    (audiocalls.SOUND_LOOP, 0, 2 << 24 | 0x159d8, 1),
                                    (audiocalls.SOUND_POST, 0, 0x800, 1)])

    def test_unknown_sound_loop_is_rejected(self):
        self.sound_stop_rows("entered_sound_loop 0 0 1 0 1 0 00000001 00000103 1001761c 1 3\n", self.QUEUE_HEADER)
        with self.assertRaisesRegex(ValueError, "sound player loop 1 with value 0x103 in frame 0"):
            self.pack()

    def test_sound_queue_observer_without_rows_gives_acp5(self):
        self.sound_stop_rows("", self.QUEUE_HEADER)
        self.assertEqual(struct.unpack_from("<I", self.pack())[0], audiocalls.ACP5)

    def test_sound_post_after_a_dispatch_takes_its_count(self):
        # A play call and its allocation before the first dispatch, and its post after it (measured at frame 32,507 of a
        # recording): the post's record has the later count.
        for capture in self.captures:
            (capture / "events.tsv").write_text(
                self.QUEUE_HEADER +
                "entered_play_sound 0 0 1 0 0 0 0 6f 0 0 3\n" +
                self.ALLOC.replace(" 1 0 1 0 ", " 1 0 0 0 ").replace(" 1 3\n", " 0 3\n") +
                "ai_len_read 0 0 1 0 0 0 0 0 0 0 4\n" + self.POST +
                "ai_len_read 0 0 1 0 0 0 0 0 0 1 4\n")
        rows = list(struct.iter_unpack("<4I", self.pack()[12:]))
        self.assertEqual(rows, [(audiocalls.PLAY_SOUND, 0, 0x6f, 0), (audiocalls.SOUND_ALLOC, 0, 0x6e, 0),
                                (audiocalls.SOUND_POST, 0, 0x4000, 1), (audiocalls.DISPATCH_PREFIX, 0, 0, 1)])

    def test_sound_post_without_mask_is_rejected(self):
        self.sound_stop_rows(self.POST.replace("00000002 1001c260", "00000001 1001c260"), self.QUEUE_HEADER)
        with self.assertRaisesRegex(ValueError, "post of type 0x4000 with flags 0x1 \\(no interrupt mask\\)"):
            self.pack()

    def test_sound_queue_other_thread_is_rejected(self):
        self.sound_stop_rows(self.ALLOC.replace(" 1 3\n", " 1 5\n"), self.QUEUE_HEADER)
        with self.assertRaisesRegex(ValueError, "sound-state allocation on thread 5 in frame 0"):
            self.pack()

    def test_sound_post_inside_dispatch_is_rejected(self):
        self.sound_stop_rows(self.POST.replace(" 1 0 1 0 ", " 1 0 2 0 "), self.QUEUE_HEADER)
        with self.assertRaisesRegex(ValueError, "post of type 0x4000 inside audio dispatch 1 in frame 0"):
            self.pack()

    def test_sound_queue_row_needs_its_observer(self):
        self.sound_stop_rows(self.POST, self.RELEASE_HEADER)
        with self.assertRaisesRegex(ValueError, "entered_sound_post row without its observer header"):
            self.pack()

    def test_sound_queue_needs_the_release_banks_calls(self):
        self.sound_stop_rows("", "# calls sequencer\n# calls sound_stop\n# calls sound_queue\n")
        with self.assertRaisesRegex(ValueError, "without the release_banks calls"):
            self.pack()

    def test_changed_capture_is_rejected(self):
        path = self.captures[1] / "events.tsv"
        path.write_text(path.read_text().replace(" 6f ", " 6a "))
        with self.assertRaisesRegex(ValueError, "CPU measurements differ"):
            self.pack()

    def test_wrong_recording_is_rejected(self):
        self.timing.write_bytes(self.timing.read_bytes().replace(self.timing.read_bytes()[4:8], bytes(4), 1))
        with self.assertRaisesRegex(ValueError, "invalid A542"):
            self.pack()


class IsPlayingTest(unittest.TestCase):
    """The returns of sound_isPlaying. Frame 0 has two VALUE 2
    records, of 1 (bytes 0 to 12) and of 0 (bytes 12 to 24), then STATE 0 (bytes 24 to 40); frame 1 has STATE 1. The
    work at the STATE records is 1 and 2. A dispatch ends after the first read and before its return."""

    HEADER = "# calls sequencer\n# calls sound_stop\n# calls release_banks\n# calls sound_queue\n# calls is_playing\n"
    ONE = "returned_is_playing 0 12 1 0 1 0 00000001 00000374 1041108c 1 3\n"
    ZERO = "returned_is_playing 0 24 1 0 1 0 00000000 00000374 1041108c 1 3\n"

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)

    def pack(self, rows, header=HEADER):
        recording, timing = self.root / "recording", self.root / "timing"
        records = [(orc.VALUE, 3, [2, 1]), (orc.VALUE, 3, [2, 0]), (orc.STATE, 3, [0, 0, 0]), (orc.STATE, 3, [1, 1, 0])]
        recording.write_bytes(orc.encode({"frames_run": 2}, [], [*records, (orc.END, 0, [2, 0])]))
        crc = zlib.crc32(recording.read_bytes())
        timing.write_bytes(struct.pack("<12I", 0x32343541, crc, 2, 2, 54, 1, 58, 2, 0, 736, 0, 736))
        stream = b"".join(struct.pack(f"<{1 + len(payload)}I", kind | len(payload) << 8 | thread << 24, *payload)
                          for kind, thread, payload in records)
        events = (header + "ai_len_read 0 0 1 0 0 0 0 0 0 0 4\n" + "entered_play_sound 0 0 1 0 1 0 0 6f 0 1 3\n" + rows +
                  "ai_len_read 1 40 1 0 1 0 0 0 0 1 4\n")
        captures = [self.root / "first", self.root / "repeat"]
        for capture in captures:
            capture.mkdir(exist_ok=True)
            (capture / "stream.bin").write_bytes(stream)
            (capture / "events.tsv").write_text(events)
        data = audiocalls.pack(recording, timing, *captures)
        return struct.unpack_from("<I", data)[0], list(struct.iter_unpack("<4I", data[12:]))

    def test_returns_of_one_are_pinned(self):
        # The return of 1 has the count after the dispatch. The return of 0 is checked and left out.
        version, rows = self.pack(self.ONE + self.ZERO)
        self.assertEqual(version, audiocalls.ACP6)
        self.assertEqual(rows, [(audiocalls.PLAY_SOUND, 0, 0x6f, 1), (audiocalls.IS_PLAYING, 0, 0x374, 1)])

    def test_acp5_observer_pins_no_return(self):
        version, rows = self.pack("", IsPlayingTest.HEADER.replace("# calls is_playing\n", ""))
        self.assertEqual(version, audiocalls.ACP5)
        self.assertEqual(rows, [(audiocalls.PLAY_SOUND, 0, 0x6f, 1)])

    def test_early_rows_are_left_out(self):
        # A call before the trace code is ready has no record (ready 0).
        version, rows = self.pack("returned_is_playing 0 0 0 0 1 0 00000001 00000011 1041108c 1 3\n" + self.ONE +
                                  self.ZERO)
        self.assertEqual(rows[1:], [(audiocalls.IS_PLAYING, 0, 0x374, 1)])

    def test_missing_row_is_rejected(self):
        # A site that loses a run (or another trace build) gives fewer rows than records.
        with self.assertRaisesRegex(ValueError, "1 sound_isPlaying returns for 2 VALUE 2 records"):
            self.pack(self.ONE)

    def test_row_must_have_the_record_value(self):
        with self.assertRaisesRegex(ValueError, "return of 0 in frame 0 at byte 12 is not the return of the VALUE 2 "
                                                "record of 1 in frame 0 that ends at byte 12"):
            self.pack(self.ONE.replace("00000001", "00000000") + self.ZERO)

    def test_row_after_the_next_main_thread_record_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "at byte 24 is not the return of the VALUE 2 record of 1"):
            self.pack(self.ONE.replace(" 12 ", " 24 ") + self.ZERO)

    def test_row_before_its_record_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "at byte 0 is not the return"):
            self.pack(self.ONE.replace(" 12 ", " 0 ") + self.ZERO)

    def test_return_inside_dispatch_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "sound_isPlaying return inside audio dispatch 1 in frame 0"):
            self.pack(self.ONE.replace(" 1 0 1 0 ", " 1 0 2 0 ") + self.ZERO)

    def test_return_on_another_thread_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "sound_isPlaying return on thread 4 in frame 0"):
            self.pack(self.ONE.replace(" 1 3\n", " 1 4\n") + self.ZERO)

    def test_row_needs_its_observer(self):
        with self.assertRaisesRegex(ValueError, "returned_is_playing row without its observer header"):
            self.pack(self.ONE + self.ZERO, IsPlayingTest.HEADER.replace("# calls is_playing\n", ""))

    def test_is_playing_needs_the_sound_queue_calls(self):
        with self.assertRaisesRegex(ValueError, "an is_playing observer without the sound_queue calls"):
            self.pack(self.ONE + self.ZERO, IsPlayingTest.HEADER.replace("# calls sound_queue\n", ""))


class StateCommitWindowTest(unittest.TestCase):
    """AI register reads in the window after a STATE commit (the Barn to Cog shape: frame 37,507, dispatch 43,264).
    Three STATE records at stream bytes 0, 16 and 32. The work at the STATE records is 1, 3 and 4."""

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)

    def pack(self, reads, work=(1, 3, 4)):
        recording, timing = self.root / "recording", self.root / "timing"
        records = [(orc.STATE, 3, [i, i, 0]) for i in range(3)]
        recording.write_bytes(orc.encode({"frames_run": 3}, [], [*records, (orc.END, 0, [3, 0])]))
        crc = zlib.crc32(recording.read_bytes())
        bounds = [word for i, w in enumerate(work) for word in (48 + 4 * i, w)]
        inputs = [word for _ in range(work[-1]) for word in (0, 736)]
        timing.write_bytes(struct.pack(f"<{4 + len(bounds) + len(inputs)}I", 0x32343541, crc, len(work), work[-1],
                                       *bounds, *inputs))
        stream = b"".join(struct.pack("<4I", orc.STATE | 3 << 8 | 3 << 24, *payload) for _, _, payload in records)
        events = "entered_play_sound 0 0 1 0 0 0 0 6f 0 1 3\n" + "".join(
            f"ai_len_read {frame} {cursor} 1 0 0 0 0 0 0 {dispatch} 4\n" for dispatch, (frame, cursor) in enumerate(reads))
        captures = [self.root / "first", self.root / "repeat"]
        for capture in captures:
            capture.mkdir(exist_ok=True)
            (capture / "stream.bin").write_bytes(stream)
            (capture / "events.tsv").write_text(events)
        return list(struct.iter_unpack("<4I", audiocalls.pack(recording, timing, *captures)[12:]))

    def test_second_read_in_the_window_takes_its_position_frame(self):
        # Reads 1 and 2 come after the STATE record of frame 0 (byte 16) but still see frame 0. Read 1 is the
        # prefix of frame 0, as before. Read 2 outpaces frame 0's work (1), so it belongs to frame 1 (work 3).
        rows = self.pack([(0, 0), (0, 16), (0, 16), (2, 32)])
        self.assertEqual(rows, [(audiocalls.PLAY_SOUND, 0, 0x6f, 1), (audiocalls.DISPATCH_PREFIX, 0, 0, 1)])

    def test_position_frame_prefix(self):
        # With work 2 at frame 1, read 2 is the unfinished dispatch of frame 1, so frame 1 gets the prefix.
        rows = self.pack([(0, 0), (0, 16), (0, 16), (2, 32)], work=(1, 2, 4))
        self.assertEqual(rows, [(audiocalls.PLAY_SOUND, 0, 0x6f, 1), (audiocalls.DISPATCH_PREFIX, 0, 0, 1),
                                (audiocalls.DISPATCH_PREFIX, 1, 0, 2)])

    def test_outside_the_window_is_refused(self):
        # Negative control: the same reads at byte 0, before the STATE commit, are refused as the old rule did.
        with self.assertRaisesRegex(ValueError, "outpace synth work in frame 0"):
            self.pack([(0, 0), (0, 0), (0, 0), (2, 32)])

    def test_outpacing_the_position_frame_is_refused(self):
        # A third read in the window outpaces frame 1's work (2) too. It is refused, not dropped.
        with self.assertRaisesRegex(ValueError, "outpace synth work in frame 1"):
            self.pack([(0, 0), (0, 16), (0, 16), (0, 16)], work=(1, 2, 4))

    def test_label_must_fit_the_position(self):
        with self.assertRaisesRegex(ValueError, "invalid AI register read at dispatch 1"):
            self.pack([(0, 0), (2, 16), (2, 32), (2, 32)])


class WindowEdgeTest(unittest.TestCase):
    """Where the window after a STATE commit ends. STATE 0 at byte 0, a TICKS record at 16, STATE 1 at 24 and STATE 2
    at 40; the work at the STATE records is 1, 3 and 4. A main-thread record closes the window, and a record of
    another thread leaves it open (in Barn to Cog about 1,460 bytes of other threads' records lie between STATE
    37,507 and the reads)."""

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)

    def pack(self, reads, ticks_thread, work=(1, 3, 4)):
        recording, timing = self.root / "recording", self.root / "timing"
        records = [(orc.STATE, 3, [0, 0, 0]), (orc.TICKS, ticks_thread, [7]), (orc.STATE, 3, [1, 1, 0]),
                   (orc.STATE, 3, [2, 2, 0])]
        recording.write_bytes(orc.encode({"frames_run": 3}, [], [*records, (orc.END, 0, [3, 0])]))
        crc = zlib.crc32(recording.read_bytes())
        bounds = [word for at, w in zip((48, 54, 58), work) for word in (at, w)]
        inputs = [word for _ in range(work[-1]) for word in (0, 736)]
        timing.write_bytes(struct.pack(f"<{4 + len(bounds) + len(inputs)}I", 0x32343541, crc, len(work), work[-1],
                                       *bounds, *inputs))
        stream = b"".join(struct.pack(f"<{1 + len(payload)}I", kind | len(payload) << 8 | thread << 24, *payload)
                          for kind, thread, payload in records)
        events = "entered_play_sound 0 0 1 0 0 0 0 6f 0 1 3\n" + "".join(
            f"ai_len_read {frame} {cursor} 1 0 0 0 0 0 0 {dispatch} 4\n" for dispatch, (frame, cursor) in enumerate(reads))
        captures = [self.root / "first", self.root / "repeat"]
        for capture in captures:
            capture.mkdir(exist_ok=True)
            (capture / "stream.bin").write_bytes(stream)
            (capture / "events.tsv").write_text(events)
        return list(struct.iter_unpack("<4I", audiocalls.pack(recording, timing, *captures)[12:]))

    def test_main_thread_record_closes_the_window(self):
        # Read 2 comes after a main-thread TICKS record, so the window is closed and label 0 does not fit.
        with self.assertRaisesRegex(ValueError, "invalid AI register read at dispatch 2"):
            self.pack([(0, 0), (0, 16), (0, 24), (2, 40)], ticks_thread=3)

    def test_other_thread_record_keeps_the_window_open(self):
        rows = self.pack([(0, 0), (0, 16), (0, 24), (2, 40)], ticks_thread=4)
        self.assertEqual(rows, [(audiocalls.PLAY_SOUND, 0, 0x6f, 1), (audiocalls.DISPATCH_PREFIX, 0, 0, 1)])


if __name__ == "__main__":
    unittest.main()
