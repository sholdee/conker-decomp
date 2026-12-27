import io
import struct
import unittest

import avcapture


def record(kind, seq, address, a, b, data=b"", frame=3, cursor=40):
    return struct.pack(">9I", kind, seq, 1, frame, cursor, address, a, b, len(data)) + data


def complete(color=b"\x12\x34\x56\x78", audio=b"\x01\x02\xfe\xdf", address=0x1100, audio_address=0x1200,
             cursor=40):
    return (b"CAV1" + record(1, 0, 0, 0, 0) + record(2, 1, address, 2, 1, color, cursor=cursor)
            + record(3, 0, audio_address, 22018, 2, audio) + record(255, 3, 0, 2, 1))


class CaptureTests(unittest.TestCase):
    def test_valid_capture(self):
        stats = avcapture.compare(io.BytesIO(complete()), io.BytesIO(complete()))
        self.assertEqual((stats.video, stats.pictures, stats.buffers, stats.samples), (2, 1, 1, 1))

    def test_short_matching_recordings_do_not_qualify(self):
        stats = avcapture.compare(io.BytesIO(complete()), io.BytesIO(complete()))
        with self.assertRaisesRegex(ValueError, "US attract"):
            avcapture.require_attract(stats)

    def test_channel_and_pixel(self):
        for second, message in [(complete(audio=b"\xfe\xdf\x01\x02"), "left"),
                                (complete(color=b"\x12\x34\x56\x79"), "pixel \\(1, 0\\)")]:
            with self.assertRaisesRegex(ValueError, message):
                avcapture.compare(io.BytesIO(complete()), io.BytesIO(second))

    def test_stock_control_still_checks_every_picture(self):
        changed = complete(audio=b"\x09\x02\xfe\xdf")
        stats = avcapture.compare(io.BytesIO(complete()), io.BytesIO(changed), stock_control=True)
        self.assertEqual((stats.first_changed_buffer, stats.changed_buffers), (0, 1))
        with self.assertRaisesRegex(ValueError, "pixel"):
            avcapture.compare(io.BytesIO(complete()), io.BytesIO(complete(color=b"\x13\x34\x56\x78")),
                              stock_control=True)

    def test_reject_partial_and_trailing(self):
        for data in (complete()[:-1], complete()[:-36], complete() + b"x"):
            with self.assertRaises(ValueError):
                list(avcapture.events(io.BytesIO(data)))

    def test_reject_duplicate_ordinal(self):
        data = b"CAV1" + record(1, 0, 0, 0, 0) * 2 + record(255, 2, 0, 2, 0)
        with self.assertRaisesRegex(ValueError, "ordinal"):
            list(avcapture.events(io.BytesIO(data)))

    def test_reject_length_before_allocation(self):
        value = struct.pack(">9I", 3, 0, 1, 0, 0, 4096, 22018, 2, 0xfffffffc)
        with self.assertRaisesRegex(ValueError, "size"):
            list(avcapture.events(io.BytesIO(b"CAV1" + value)))

    def test_reject_displaced_event(self):
        data = bytearray(complete())
        struct.pack_into(">I", data, 4 + 36 + 12, 4)
        with self.assertRaisesRegex(ValueError, "frame, expected 3, got 4"):
            avcapture.compare(io.BytesIO(complete()), io.BytesIO(data))

    def test_native_image_and_dma_must_use_the_original_physical_addresses(self):
        aliased = complete(address=0x80001100, audio_address=0xa0001200)
        with self.assertRaisesRegex(ValueError, "address"):
            avcapture.compare(io.BytesIO(complete()), io.BytesIO(aliased))
        avcapture.compare(io.BytesIO(complete()), io.BytesIO(aliased), native=True)
        for change in ({"address": 0x80002100}, {"audio_address": 0x80002200}, {"address": 0xe0001100}):
            with self.subTest(change=change), self.assertRaisesRegex(ValueError, "address"):
                avcapture.compare(io.BytesIO(complete()), io.BytesIO(complete(**change)), native=True)

    def test_development_marked_fields_are_counted_not_raised(self):
        dev = avcapture.DEVELOPMENT
        marked = complete(color=b"\x13\x34\x56\x78", cursor=dev | 1)
        stats = avcapture.compare(io.BytesIO(complete()), io.BytesIO(marked), native=True, development=True)
        self.assertEqual((stats.marked_fields, stats.marked_differences, stats.first_marked_difference), (1, 1, 1))
        self.assertEqual((stats.video, stats.pictures), (2, 1))
        # A marked field that matches is counted as marked, not as a difference.
        stats = avcapture.compare(io.BytesIO(complete()), io.BytesIO(complete(cursor=dev | 1)), native=True,
                                  development=True)
        self.assertEqual((stats.marked_fields, stats.marked_differences), (1, 0))
        # An unmarked field of a development replay is still gated.
        with self.assertRaisesRegex(ValueError, "pixel"):
            avcapture.compare(io.BytesIO(complete()), io.BytesIO(complete(color=b"\x13\x34\x56\x78", cursor=dev)),
                              native=True, development=True)
        # Audio stays exact.
        with self.assertRaisesRegex(ValueError, "left"):
            avcapture.compare(io.BytesIO(complete()), io.BytesIO(complete(audio=b"\x09\x02\xfe\xdf", cursor=dev | 1)),
                              native=True, development=True)

    def test_strict_comparison_refuses_a_development_capture(self):
        for cursor in (avcapture.DEVELOPMENT, avcapture.DEVELOPMENT | 1):
            with self.subTest(cursor=cursor), self.assertRaisesRegex(ValueError, "development replay"):
                avcapture.compare(io.BytesIO(complete()), io.BytesIO(complete(cursor=cursor)), native=True)


if __name__ == "__main__":
    unittest.main()
