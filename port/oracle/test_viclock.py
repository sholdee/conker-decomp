from pathlib import Path
import tempfile
import unittest
import zlib

import avcapture as av
import viclock as vc


class VideoClockTests(unittest.TestCase):
    def test_complete_attract_clock_requires_every_completion_through_the_last_vi(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            rec, first, repeat, clock = (root/name for name in ("ref", "first", "repeat", "vi"))
            rec.write_bytes(b"ORC1")
            mode = "entered_mode 0 0 1\n"
            field = "VI 0 0 1\n"
            completion = "endgfx 0 0 1\n"

            def measure(count):
                timing = mode + (completion + field) * count + field * (6127 - count) + completion
                for path in (first, repeat):
                    path.write_text(timing)
                vc.pack(rec, first, repeat, clock)

            measure(2400)
            self.assertEqual(sum(t[0] == vc.GFX_DONE for t in list(vc.trace_rows(clock))[1:]), 2400)
            with self.assertRaisesRegex(ValueError, "graphics completions"):
                measure(2399)

    def test_campaign_clock_ends_at_the_last_field_of_its_logic_frame(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            rec, first, repeat, clock = (root/name for name in ("ref", "first", "repeat", "vi"))
            rec.write_bytes(b"ORC1")
            timing = ("entered_mode 0 0 1\nVI 0 0 1\nendgfx 0 0 1\nVI 1 0 1\nVI 1 0 1\nendgfx 1 0 1\n"
                      "VI 2 0 1\nendgfx 2 0 1\nVI 3 0 1\n")
            for path in (first, repeat):
                path.write_text(timing)
            self.assertEqual(vc.pack(rec, first, repeat, clock, logic_frames=1),
                             {"fields": 3, "tail_fields": 2, "gfx_completions": 1})
            ticks = list(vc.trace_rows(clock))[1:]
            # The completion after the last field of logic frame 1 is not in the clock.
            self.assertEqual([t[0] for t in ticks], [vc.READY, vc.MODE, vc.VI, vc.GFX_DONE, vc.VI, vc.VI])
            self.assertEqual(vc.tail_fields(clock, 1), 2)
            self.assertEqual(vc.graphics_completions(clock), 1)
            self.assertEqual(vc.pack(rec, first, repeat, clock, logic_frames=2),
                             {"fields": 4, "tail_fields": 1, "gfx_completions": 2})
            self.assertEqual(vc.graphics_completions(clock), 2)
            # The captures end in logic frame 3, so they do not show that frame 3 is complete.
            for frames in (3, 4):
                with self.assertRaisesRegex(ValueError, f"no field after logic frame {frames}"):
                    vc.pack(rec, first, repeat, clock, logic_frames=frames)
            repeat.write_text(timing.replace("VI 3 0 1", "VI 2 0 1"))
            with self.assertRaisesRegex(ValueError, "differ after 4 fields"):
                vc.pack(rec, first, repeat, clock, logic_frames=1)
            first.write_text(timing.replace("VI 2 0 1", "VI 0 0 1"))
            repeat.write_text(timing.replace("VI 2 0 1", "VI 0 0 1"))
            with self.assertRaisesRegex(ValueError, "goes back to logic frame 0"):
                vc.pack(rec, first, repeat, clock, logic_frames=1)

    def test_native_swap_latch_clear_progress_and_dma(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            rec, schedule, native, result = (path / n for n in ("rec", "timing", "native", "result"))
            rec.write_bytes(b"test")
            raw = bytearray(b"NVO1")
            ops = 0

            def emit(kind, frame=0, arg=0, addr=0, w=0, h=0, data=b""):
                nonlocal ops
                raw.extend(vc.NATIVE.pack(kind, ops, frame, arg, addr, w, h, len(data)) + data)
                ops += 1

            before = bytes.fromhex("1234 abcd 2222 3333")
            after = bytes.fromhex("0001 0001 0001 0001")
            emit(vc.READY)
            emit(vc.MODE, arg=100, w=2)
            emit(vc.SWAP, addr=0x2000, w=2, h=1, data=before)
            emit(vc.STATE, frame=1)
            emit(vc.AI, frame=1, arg=2, addr=0x8300, w=22018, h=2, data=bytes.fromhex("002a ffcd 0000 0001"))
            emit(vc.CLEAR_BEGIN, w=2, h=1, data=before)
            emit(vc.CLEAR_END, w=2, h=1, data=after)
            # A write to the selected buffer before a later swap is observable.
            emit(vc.GFX_DONE, w=2, h=1, data=bytes.fromhex("beef 1111 2222 0000"))
            emit(vc.END, frame=1)
            native.write_bytes(raw)
            steps = [(vc.VI,0,0,vc.PROGRESS), (vc.READY,0,0,0), (vc.MODE,0,0,0), (vc.SWAP,0,0,0),
                     (vc.VI,0,1,vc.PROGRESS), (vc.VI,1,2,vc.PROGRESS),
                     (vc.CLEAR_BEGIN,0,0,0), (vc.VI,1,2,1), (vc.CLEAR_END,0,0,0),
                     (vc.VI,1,2,vc.PROGRESS), (vc.GFX_DONE,0,0,0), (vc.VI,1,2,vc.PROGRESS)]
            schedule.write_bytes(b"VIT1" + zlib.crc32(b"test").to_bytes(4,"big")
                                 + b"".join(vc.TICK.pack(*s) for s in steps))
            self.assertEqual(vc.run(rec, schedule, native, result), 1)
            with result.open("rb") as src:
                events = list(av.events(src))
            self.assertEqual([e.kind for e in events], [av.BLANK,av.BLANK,av.AUDIO] + [av.PICTURE]*4)
            self.assertEqual(events[2].payload.hex(), "002affcd00000001")
            self.assertEqual([e.payload.hex() for e in events[3:]], ["1234abcd","0001abcd","00010001","beef1111"])
            self.assertEqual([e.ready for e in events[:2]], [0,1])
            self.assertEqual(vc.tail_fields(schedule,1), 4)
            rec.write_bytes(b"different")
            with self.assertRaisesRegex(ValueError,"another recording"):
                vc.run(rec, schedule, native, result)

    def drain_journal(self, path, after_drain):
        """A journal that stops with one of the clock's two graphics completions, then drains."""
        rec, schedule, native, result = (path / n for n in ("rec", "timing", "native", "result"))
        rec.write_bytes(b"test")
        raw = bytearray(b"NVO1")
        ops = 0

        def emit(kind, frame=0, arg=0, addr=0, w=0, h=0, data=b""):
            nonlocal ops
            raw.extend(vc.NATIVE.pack(kind, ops, frame, arg, addr, w, h, len(data)) + data)
            ops += 1

        emit(vc.READY)
        emit(vc.MODE, arg=100, w=2)
        emit(vc.SWAP, addr=0x2000, w=2, h=1, data=bytes(8))
        emit(vc.STATE, frame=1)
        emit(vc.AI, frame=1, arg=1, addr=0x8300, w=22018, h=2, data=bytes(8))
        emit(vc.GFX_DONE, w=2, h=1, data=bytes.fromhex("beef 1111 2222 0000"))
        emit(vc.DRAIN, frame=1, arg=2, w=1)
        for kind, arg in after_drain:
            if kind == vc.AI:
                emit(vc.AI, frame=1, arg=arg, addr=0x8300, w=22018, h=2, data=bytes(8))
            elif kind == vc.GFX_DONE:
                emit(vc.GFX_DONE, w=2, h=1, data=bytes.fromhex("cafe 1111 2222 0000"))
            else:
                emit(kind, frame=arg if kind == vc.STATE else 1, arg=arg)
        emit(vc.END, frame=1)
        native.write_bytes(raw)
        # The original's second completion comes before the last field of logic frame 1, after one AI read.
        steps = [(vc.READY,0,0,0), (vc.MODE,0,0,0), (vc.SWAP,0,0,0), (vc.VI,0,0,vc.PROGRESS),
                 (vc.GFX_DONE,0,0,0), (vc.VI,1,1,vc.PROGRESS), (vc.GFX_DONE,0,0,0), (vc.VI,1,1,vc.PROGRESS)]
        schedule.write_bytes(b"VIT1" + zlib.crc32(b"test").to_bytes(4,"big")
                             + b"".join(vc.TICK.pack(*s) for s in steps))
        return rec, schedule, native, result

    def test_drain_reaches_the_clock_count(self):
        with tempfile.TemporaryDirectory() as directory:
            # The drain runs a retrace: an audio dispatch (2) after the last field, then the completion.
            rec, schedule, native, result = self.drain_journal(Path(directory),
                                                               [(vc.AUDIO_TASK, 1), (vc.AI, 2), (vc.GFX_DONE, 0)])
            drain = {}
            self.assertEqual(vc.run(rec, schedule, native, result, drain=drain), 2)
            self.assertEqual((drain["start"], drain["target"], [e.arg for e in drain["audio"]], drain["audio_tasks"]),
                             (1, 2, [2], 1))
            with result.open("rb") as src:
                events = list(av.events(src))
            # The last field shows the drained completion; the AI buffer of the drain is not compared.
            self.assertEqual([e.kind for e in events], [av.BLANK, av.AUDIO, av.PICTURE, av.PICTURE])
            self.assertEqual([e.payload.hex() for e in events[2:]], ["beef1111", "cafe1111"])

    def test_short_drain_fails(self):
        with tempfile.TemporaryDirectory() as directory:
            for after, message in (([(vc.AI, 2)], "drain at the cut ends with 1 of 2 graphics completions"),
                                   ([(vc.GFX_DONE, 0), (vc.AI, 2)], "follows the drained completion"),
                                   ([(vc.AI, 1), (vc.GFX_DONE, 0)], "invalid native accepted AI buffer"),
                                   # STATE 2 is in order: it fails only because it is in the drain.
                                   ([(vc.STATE, 2), (vc.GFX_DONE, 0)], "native STATE in the drain at the cut")):
                rec, schedule, native, result = self.drain_journal(Path(directory), after)
                with self.assertRaisesRegex(ValueError, message):
                    vc.run(rec, schedule, native, result)

    def test_drain_audio_of_a_compared_field_fails(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            rec, schedule, native, result = self.drain_journal(path, [(vc.GFX_DONE, 0)])
            # The clock's last field has read 2: an AI buffer of dispatch 2 in the drain belongs to it.
            schedule.write_bytes(schedule.read_bytes()[:-vc.TICK.size] + vc.TICK.pack(vc.VI, 1, 2, vc.PROGRESS))
            self.assertEqual(vc.run(rec, schedule, native, result), 2)
            rec, schedule, native, result = self.drain_journal(path, [(vc.AI, 2), (vc.GFX_DONE, 0)])
            schedule.write_bytes(schedule.read_bytes()[:-vc.TICK.size] + vc.TICK.pack(vc.VI, 1, 2, vc.PROGRESS))
            with self.assertRaisesRegex(ValueError, "belongs to a compared field"):
                vc.run(rec, schedule, native, result)

    def test_development_journal_marks_fields_and_strict_refuses_it(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            rec, schedule, native, result = (path / n for n in ("rec", "timing", "native", "result"))
            rec.write_bytes(b"test")
            raw = bytearray(b"NVD1")
            ops = 0

            def emit(kind, frame=0, arg=0, addr=0, w=0, h=0, data=b""):
                nonlocal ops
                raw.extend(vc.NATIVE.pack(kind, ops, frame, arg, addr, w, h, len(data)) + data)
                ops += 1

            emit(vc.READY)
            emit(vc.MODE, arg=100, w=2)
            emit(vc.SWAP, addr=0x2000, w=2, h=1, data=bytes(8))
            emit(vc.STATE, frame=1)
            # A marked task drew into framebuffer 0; framebuffer 1 holds no marked draw.
            emit(vc.GFX_DONE, arg=1, w=2, h=1, data=bytes.fromhex("beef 1111 2222 0000"))
            emit(vc.SWAP, arg=1, addr=0x3000, w=2, h=1, data=bytes.fromhex("beef 1111 2222 0000"))
            emit(vc.END, frame=1)
            native.write_bytes(raw)
            steps = [(vc.READY,0,0,0), (vc.MODE,0,0,0), (vc.SWAP,0,0,0), (vc.VI,0,0,vc.PROGRESS),
                     (vc.GFX_DONE,0,0,0), (vc.VI,1,0,vc.PROGRESS), (vc.SWAP,0,0,0), (vc.VI,1,0,vc.PROGRESS),
                     (vc.VI,1,0,vc.PROGRESS)]
            schedule.write_bytes(b"VIT1" + zlib.crc32(b"test").to_bytes(4,"big")
                                 + b"".join(vc.TICK.pack(*s) for s in steps))
            with self.assertRaisesRegex(ValueError, "development replay"):
                vc.run(rec, schedule, native, result)
            self.assertEqual(vc.run(rec, schedule, native, result, development=True), 1)
            with result.open("rb") as src:
                pictures = [e for e in av.events(src) if e.kind == av.PICTURE]
            self.assertEqual([e.cursor for e in pictures],
                             [av.DEVELOPMENT | 1, av.DEVELOPMENT | 1, av.DEVELOPMENT])
            raw[:4] = b"NVO1"
            native.write_bytes(raw)
            with self.assertRaisesRegex(ValueError, "framebuffer marks"):
                vc.run(rec, schedule, native, result)

    def test_development_marks_end_when_a_cpu_clear_begins(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            rec, schedule, native, result = (path / n for n in ("rec", "timing", "native", "result"))
            rec.write_bytes(b"test")
            raw = bytearray(b"NVD1")
            ops = 0

            def emit(kind, frame=0, arg=0, addr=0, w=0, h=0, data=b""):
                nonlocal ops
                raw.extend(vc.NATIVE.pack(kind, ops, frame, arg, addr, w, h, len(data)) + data)
                ops += 1

            drawn = bytes.fromhex("beef 1111 2222 0000")
            emit(vc.READY)
            emit(vc.MODE, arg=100, w=2)
            emit(vc.SWAP, addr=0x2000, w=2, h=1, data=bytes(8))
            emit(vc.STATE, frame=1)
            emit(vc.GFX_DONE, arg=1, w=2, h=1, data=drawn)
            emit(vc.CLEAR_BEGIN, w=2, h=1, data=drawn)
            emit(vc.CLEAR_END, w=2, h=1, data=bytes.fromhex("0001 0001 0001 0001"))
            emit(vc.END, frame=1)
            native.write_bytes(raw)
            # Fields: after the marked task, during the CPU clear, after the clear.
            steps = [(vc.READY,0,0,0), (vc.MODE,0,0,0), (vc.SWAP,0,0,0), (vc.VI,0,0,vc.PROGRESS),
                     (vc.GFX_DONE,0,0,0), (vc.VI,1,0,vc.PROGRESS), (vc.CLEAR_BEGIN,0,0,0), (vc.VI,1,0,1),
                     (vc.CLEAR_END,0,0,0), (vc.VI,1,0,vc.PROGRESS)]
            schedule.write_bytes(b"VIT1" + zlib.crc32(b"test").to_bytes(4,"big")
                                 + b"".join(vc.TICK.pack(*s) for s in steps))
            self.assertEqual(vc.run(rec, schedule, native, result, development=True), 1)
            with result.open("rb") as src:
                pictures = [e for e in av.events(src) if e.kind == av.PICTURE]
            self.assertEqual([e.cursor for e in pictures],
                             [av.DEVELOPMENT | 1, av.DEVELOPMENT, av.DEVELOPMENT])
