from pathlib import Path
import tempfile
import unittest

import native_played
import playback
import viclock as vc

# Two native buffers. The original plays buffer 0 once before and once after audio task 2 writes its second half
# (an overwrite of an accepted buffer, ADR 0015). The native accepts buffer 1 after task 3 has written it, and the
# original plays its first half after task 2 only: the native rolls it back.
P = bytes(range(16))
X = bytes.fromhex("aaaa aaaa bbbb bbbb")
B = bytes.fromhex("1111 2222 3333 4444")
Q = bytes.fromhex("5555 6666 7777 8888 9999 0000 1212 3434")
TIMING = """CPT1
task 1 0 1 1 1 0
poll 1 0 1 1 1 0
submit 1 0 1 1 1 0
span 2 0 1 1 1 8
task 2 0 1 1 2 0
span 2 0 1 1 2 8
retire 2 0 1 1 2 0
poll 3 0 2 2 2 0
submit 3 0 2 2 2 0
span 3 0 2 2 2 8
task 3 0 2 2 3 0
end 4 0 2 2 3 11
"""


def journal(path, rows):
    raw = bytearray(b"NVO1")
    for seq, (kind, arg, address, data) in enumerate(rows + [(vc.END, 0, 0, b"")]):
        raw.extend(vc.NATIVE.pack(kind, seq, 0, arg, address, 0, 0, len(data)) + data)
    path.write_bytes(raw)


class NativePlayedTests(unittest.TestCase):
    def write(self, rows, timing=TIMING):
        directory = Path(self.enterContext(tempfile.TemporaryDirectory()))
        journal(directory / "native.nvo", rows)
        (directory / "ai.tsv").write_text(timing)
        native_played.write_played(directory / "native.nvo", directory / "ai.tsv", directory / "native.cps")
        return list(playback.records(directory / "native.cps"))

    ROWS = [(vc.AUDIO_TASK, 1, 0, b""), (vc.AI, 1, 0x80001000, P),
            (vc.AUDIO_TASK, 2, 0, b""), (vc.AUDIO_WRITE, 2, 0x1008, P[8:] + X),
            (vc.AUDIO_TASK, 3, 0, b""), (vc.AUDIO_WRITE, 3, 0x2000, B + Q[:8]), (vc.AI, 2, 0x80002000, Q)]

    def test_spans_roll_forward_and_back_to_the_original_task_count(self):
        records = self.write(self.ROWS)
        spans = [(r.index, r.address, r.offset, r.size, r.pcm) for r in records if r.kind == playback.SPAN]
        self.assertEqual(spans, [(0, 0x1000, 0, 8, P[:8]), (0, 0x1000, 8, 8, X), (1, 0x2000, 0, 8, B)])
        tail, end = records[-2:]
        self.assertEqual((tail.kind, tail.index, tail.vi, tail.offset, tail.size, tail.length),
                         (playback.TAIL, 1, 4, 8, 8, 16))
        self.assertEqual((end.kind, end.index, end.vi, end.address, end.offset, end.size),
                         (playback.END, 2, 4, 3, 6, 1))

    def test_no_write_plays_the_queued_bytes(self):
        rows = [row for row in self.ROWS if row[0] != vc.AUDIO_WRITE]
        spans = [r.pcm for r in self.write(rows) if r.kind == playback.SPAN]
        self.assertEqual(spans, [P[:8], P[8:], Q[:8]])

    def test_the_drain_and_missing_rows_are_not_played(self):
        # An AI buffer of the drain at the cut is not one that the original submitted.
        rows = self.ROWS[:-1] + [(vc.DRAIN, 2, 0, b""), (vc.AI, 2, 0x80002000, Q)]
        with self.assertRaisesRegex(ValueError, "the original submits AI buffer 1, the native accepted 1"):
            self.write(rows)
        with self.assertRaisesRegex(ValueError, "no audio task rows"):
            self.write([(vc.AI, 1, 0x80001000, P)])
        with self.assertRaisesRegex(ValueError, "the original played after audio task 2, the native ran 1"):
            self.write(self.ROWS[:2])


if __name__ == "__main__":
    unittest.main()
