import hashlib
from pathlib import Path
import struct
import tempfile
import unittest

import avcapture
import playback


class PlaybackTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.cav = self.root / 'output'
        self.play = self.root / 'played'
        self.clock = self.root / 'clock'
        self.write_capture()

    def write_capture(self, address=4096, length=16):
        packet = avcapture.HEADER.pack
        self.cav.write_bytes(b'CAV1' + packet(3, 0, 1, 1, 0, address, 22018, 2, length) + b'A'*length
                             + packet(1, 0, 1, 1, 0, 0, 0, 0, 0)
                             + packet(255, 2, 0, 0, 0, 0, 1, 1, 0))
        row = struct.Struct('>8I').pack
        self.span = row(1, 0, 0, 1, address, 0, 8, length)
        self.tail = row(2, 0, 1, 1, address, 8, length - 8, length)
        self.end = row(255, 1, 1, 1, 1, 2, 1, 0)
        self.play.write_bytes(b'CPS1' + self.span + b'BBBBBBBB' + self.tail + self.end)
        self.clock.write_text('CPT1\npoll 0 1 1 0 0 0\nsubmit 0 1 1 0 0 0\ntask 0 1 1 1 1 0\nspan 0 1 1 1 1 8\nend 1 1 1 1 1 4\n')

    def test_twelve_byte_dma_with_four_byte_tail_is_invalid(self):
        self.write_capture(length=12)
        with self.assertRaisesRegex(ValueError, "invalid playback DMA range"):
            playback.verify(self.cav, self.play, self.clock)

    def test_span_offset_and_size_each_require_eight_byte_alignment(self):
        for offset, size in ((4, 8), (0, 4)):
            with self.subTest(offset=offset, size=size):
                pack = playback.HEADER.pack
                span = pack(playback.SPAN, 0, 0, 1, 4096, offset, size, 16)
                end = pack(playback.END, 1, 1, 1, 1, size // 4, 0, 0)
                self.play.write_bytes(b"CPS1" + span + b"B"*size + end)
                with self.assertRaisesRegex(ValueError, "invalid playback DMA range"):
                    list(playback.records(self.play))

    def test_four_byte_tail_is_invalid_on_its_own(self):
        pack = playback.HEADER.pack
        tail = pack(playback.TAIL, 0, 1, 1, 4096, 12, 4, 16)
        end = pack(playback.END, 1, 1, 1, 0, 0, 1, 0)
        self.play.write_bytes(b"CPS1" + tail + end)
        with self.assertRaisesRegex(ValueError, "invalid playback DMA range"):
            list(playback.records(self.play))

    def test_four_byte_aligned_physical_address_is_valid(self):
        self.write_capture(address=0x1004)
        stats = playback.verify(self.cav, self.play, self.clock)
        self.assertEqual(stats.pending_ranges, ((0, 8, 8),))
        self.write_capture(address=0x1002)
        with self.assertRaisesRegex(ValueError, "invalid playback DMA range"):
            playback.verify(self.cav, self.play, self.clock)

    def test_real_overwrite_and_pending_tail(self):
        stats = playback.verify(self.cav, self.play, self.clock)
        self.assertEqual((stats.spans, stats.played_pairs, stats.different_pairs), (1, 2, 2))
        self.assertEqual(stats.pending_ranges, ((0, 8, 8),))
        self.assertEqual(stats.played_sha256, hashlib.sha256(b'B'*8).hexdigest())

    def test_full_fifo_poll_does_not_submit_and_both_tails_survive(self):
        raw = self.cav.read_bytes()
        packet = avcapture.HEADER.pack
        second = packet(3, 1, 1, 1, 0, 8192, 22018, 2, 8) + b"C"*8
        self.cav.write_bytes(raw[:56] + second + raw[56:-36] + packet(255, 3, 0, 0, 0, 0, 1, 2, 0))
        pack = struct.Struct(">8I").pack
        second_tail = pack(2, 1, 1, 1, 8192, 0, 8, 8)
        end = pack(255, 2, 1, 1, 1, 2, 2, 0)
        self.play.write_bytes(b"CPS1" + self.span + b"B"*8 + self.tail + second_tail + end)
        before = "poll 0 1 1 0 0 0\nsubmit 0 1 1 0 0 0\n"
        self.clock.write_text("CPT1\n" + before*2 + "poll 0 1 1 0 0 0\n"
                              + "span 0 1 1 0 0 8\nend 1 1 1 0 0 6\n")
        stats = playback.verify(self.cav, self.play, self.clock)
        self.assertEqual(stats.pending_ranges, ((0, 8, 8), (1, 0, 8)))
        self.clock.write_text(self.clock.read_text().replace("span 0", "submit 0 1 1 0 0 0\nspan 0"))
        with self.assertRaisesRegex(ValueError, "successful poll"):
            playback.verify(self.cav, self.play, self.clock)

    def test_retire_requires_completed_data(self):
        self.clock.write_text(self.clock.read_text().replace("end 1", "retire 0 1 1 1 1 0\nend 1"))
        with self.assertRaisesRegex(ValueError, "last sample"):
            playback.verify(self.cav, self.play, self.clock)

    def test_native_aliases_only_in_accepted_capture(self):
        raw = bytearray(self.cav.read_bytes())
        struct.pack_into(">I", raw, 4+5*4, 0xa0001000)
        self.cav.write_bytes(raw)
        with self.assertRaises(ValueError):
            playback.verify(self.cav, self.play, self.clock)
        self.assertEqual(playback.verify(self.cav, self.play, self.clock, native=True).played_pairs, 2)

    def test_post_horizon_timing_must_not_be_used(self):
        value = self.clock.read_text().replace("span 0 1", "span 1 1")
        self.clock.write_text(value)
        with self.assertRaises(ValueError):
            list(playback.timing_rows(self.clock))

    def test_tail_is_required_even_with_valid_counts(self):
        self.play.write_bytes(b'CPS1' + self.span + b'B'*8 + self.end)
        with self.assertRaises(ValueError):
            playback.verify(self.cav, self.play, self.clock)

    def test_disordered_offset_and_clock_corruption(self):
        raw = self.play.read_bytes()
        self.play.write_bytes(raw[:24] + (8).to_bytes(4,'big') + raw[28:])
        with self.assertRaises(ValueError):
            playback.verify(self.cav, self.play, self.clock)
        self.play.write_bytes(raw)
        self.clock.write_text(self.clock.read_text().replace('1 1 1 8','1 1 1 16'))
        with self.assertRaises(ValueError):
            playback.verify(self.cav, self.play, self.clock)

    def test_independent_sample_and_metadata_failure(self):
        other = self.root/'native'
        raw = self.play.read_bytes()
        other.write_bytes(raw.replace(b'BBBBBBBB',b'BAAAAAAA'))
        with self.assertRaisesRegex(ValueError,'left'):
            playback.compare(self.play,other)
        stats = playback.compare(self.play,other,stock_control=True)
        self.assertEqual((stats.changed_buffers,stats.first_changed_buffer),(1,0))
        other.write_bytes(raw[:-1])
        with self.assertRaises(ValueError):
            playback.compare(self.play,other,stock_control=True)
