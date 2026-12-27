import gzip
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest import mock

import avcapture
import campaign_av
import check_campaign
import orc
import playback

PACK = avcapture.HEADER.pack
ROW = playback.HEADER.pack


def picture(ordinal, frame, data=b"\0\1"):
    return PACK(avcapture.PICTURE, ordinal, 1, frame, 0, 0x1000, 1, 1, len(data)) + data


def audio(ordinal, frame, data, address=0x2000):
    return PACK(avcapture.AUDIO, ordinal, 1, frame, 0, address + 0x100 * ordinal, 22018, 2, len(data)) + data


def vi_row(logic, reads, dispatches):
    return f"VI {logic} 0 1 0 {reads} 0 00000000 00000000 1000117c {dispatches} 1\n"


class CampaignReferenceTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        # Three fields. Buffer 0 is accepted before field 0, buffer 1 before field 1, buffer 2 before field 2.
        self.cav = self.root / "output.gz"
        with gzip.open(self.cav, "wb") as out:
            out.write(b"CAV1" + audio(0, 0, b"A" * 16) + picture(0, 0) + audio(1, 1, b"B" * 16) + picture(1, 1)
                      + audio(2, 2, b"C" * 8) + picture(2, 2) + PACK(avcapture.END, 6, 0, 0, 0, 0, 3, 3, 0))
        # Device timing: buffer 0 plays in two spans and retires; buffer 1 plays 8 of 16 bytes before field 2.
        # As the observer, no row or span follows the last field.
        self.timing = self.root / "ai.tsv"
        rows = ["poll 0 0 1 0 0 0", "submit 0 0 1 0 0 0", "task 0 0 1 1 1 0", "span 1 1 1 1 1 8",
                "poll 1 1 2 1 1 0", "submit 1 1 2 1 1 0", "span 1 1 2 1 1 8", "retire 1 1 2 1 1 0",
                "span 2 2 2 2 1 8", "poll 2 2 3 2 1 0", "submit 2 2 3 2 1 0"]
        self.timing.write_text("CPT1\n" + "".join(r + "\n" for r in rows) + f"end 3 2 3 2 1 {len(rows)}\n")
        self.events = self.root / "events.tsv"
        self.events.write_text("entered_mode 0 0 1\n" + vi_row(0, 1, 0) + vi_row(1, 2, 1) + vi_row(2, 3, 2))
        span = lambda index, vi, logic, offset, data: (ROW(playback.SPAN, index, vi, logic, 0x2000 + 0x100 * index,
                                                           offset, len(data), 16) + data)
        self.played = self.root / "played.bin"
        self.played.write_bytes(b"CPS1" + span(0, 1, 1, 0, b"A" * 8) + span(0, 1, 1, 8, b"A" * 8)
                                + span(1, 2, 2, 0, b"B" * 8)
                                + ROW(playback.TAIL, 1, 3, 2, 0x2100, 8, 8, 16)
                                + ROW(playback.TAIL, 2, 3, 2, 0x2200, 0, 8, 8)
                                + ROW(playback.END, 3, 3, 2, 3, 6, 2, 0))

    def test_a_cut_at_the_last_field_writes_the_captured_files_again(self):
        cut = self.root / "cut.gz"
        self.assertEqual(campaign_av.cut_cav(self.cav, 3, cut), 2)
        self.assertEqual(gzip.open(cut).read(), gzip.open(self.cav).read())
        timing, played = self.root / "cut.tsv", self.root / "cut.cps"
        campaign_av.cut_played(cut, self.timing, self.played, self.events, 3, timing, played)
        self.assertEqual(timing.read_text(), self.timing.read_text())
        self.assertEqual(gzip.open(played).read(), self.played.read_bytes())

    def test_a_cut_keeps_the_accepted_buffers_and_the_pending_ranges_before_its_last_field(self):
        cut, timing, played = self.root / "cut.gz", self.root / "cut.tsv", self.root / "cut.cps"
        self.assertEqual(campaign_av.cut_cav(self.cav, 2, cut), 1)
        with avcapture.open_capture(cut) as left, avcapture.open_capture(cut) as right:
            stats = avcapture.compare(left, right)
        self.assertEqual((stats.video, stats.buffers, stats.samples), (2, 2, 8))
        campaign_av.cut_played(cut, self.timing, self.played, self.events, 2, timing, played)
        self.assertTrue(timing.read_text().endswith("end 2 1 2 1 1 8\n"))
        stats = playback.verify(cut, played, timing)
        # Buffer 0 played before field 1. Buffer 1 starts to play after it, so all its 4 pairs are pending.
        self.assertEqual((stats.spans, stats.played_pairs, stats.pending_ranges, stats.different_pairs),
                         (2, 4, ((1, 0, 16),), 0))
        with self.assertRaisesRegex(ValueError, "fewer than 4"):
            campaign_av.cut_cav(self.cav, 4, cut)
        with self.assertRaisesRegex(ValueError, "not 4"):
            campaign_av.cut_played(cut, self.timing, self.played, self.events, 4, timing, played)

    def test_played_samples_unlike_the_queued_buffer_are_counted(self):
        data = self.played.read_bytes().replace(b"B" * 8, b"b" * 8, 1)
        self.played.write_bytes(data)
        cut, timing, played = self.root / "cut.gz", self.root / "cut.tsv", self.root / "cut.cps"
        campaign_av.cut_cav(self.cav, 3, cut)
        campaign_av.cut_played(cut, self.timing, self.played, self.events, 3, timing, played)
        self.assertEqual(playback.verify(cut, played, timing).different_pairs, 2)

    def test_two_captures_must_be_byte_identical(self):
        first, repeat = self.root / "a", self.root / "b"
        for path in (first, repeat):
            path.mkdir()
            (path / "output.gz").write_bytes(b"same")
        self.assertIn("output.gz", campaign_av.same_files(first, repeat, ("output.gz",)))
        with self.assertRaisesRegex(ValueError, "independent"):
            campaign_av.same_files(first, first, ("output.gz",))
        (repeat / "output.gz").write_bytes(b"other")
        with self.assertRaisesRegex(ValueError, "differ in output.gz"):
            campaign_av.same_files(first, repeat, ("output.gz",))

    def test_the_compared_output_must_have_the_frozen_counts(self):
        with avcapture.open_capture(self.cav) as left, avcapture.open_capture(self.cav) as right:
            stats = avcapture.compare(left, right)
        counts = {"output": campaign_av.output_counts(self.cav)}
        campaign_av.require_output(stats, counts)
        counts["output"]["buffers"] = 4
        with self.assertRaisesRegex(ValueError, "output buffers 3, the segment's counts file has 4"):
            campaign_av.require_output(stats, counts)
        with self.assertRaisesRegex(ValueError, "output keys"):
            campaign_av.require_output(stats, {"output": {}})

    def test_counts_file_version(self):
        path = self.root / "counts.json"
        path.write_text(json.dumps({"version": campaign_av.COUNTS_VERSION, "end": campaign_av.END_RULE}))
        campaign_av.read_counts(path)
        for end in ({}, {"end": "other"}):
            path.write_text(json.dumps({"version": campaign_av.COUNTS_VERSION, **end}))
            with self.assertRaisesRegex(ValueError, "no end or an unknown end"):
                campaign_av.read_counts(path)
        path.write_text(json.dumps({"version": 0}))
        with self.assertRaisesRegex(ValueError, "version"):
            campaign_av.read_counts(path)


class CampaignCheckTests(unittest.TestCase):
    def test_each_counts_file_matches_its_format(self):
        for path in (Path(__file__).parent / "campaign").glob("*.json"):
            counts = campaign_av.read_counts(path)
            self.assertEqual(counts["end"], campaign_av.END_RULE)
            self.assertEqual(set(counts["refs"]), set(check_campaign.REFS))
            self.assertEqual(set(counts["output"]), {"fields", "pictures", "buffers", "samples", "nonzero_buffers",
                                                     "picture_sha256", "pcm_sha256"})
            self.assertEqual(counts["output"]["fields"], counts["fields"])
            self.assertGreaterEqual(counts["fields"], counts["tail_fields"])
            if "played" in counts:
                played = counts["played"]
                self.assertEqual(counts["output"]["samples"] - played["pairs"], played["queued_pairs_minus_played"])
                self.assertEqual(played["pending_pairs"], sum(size // 4 for _, _, size in played["pending"]))


    def test_an_ai_buffer_must_be_accepted_before_the_same_field(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            end = PACK(avcapture.END, 3, 0, 0, 0, 0, 2, 1, 0)
            reference, native = root / "reference", root / "native"
            reference.write_bytes(b"CAV1" + audio(0, 0, b"A" * 8) + picture(0, 0) + picture(1, 0) + end)
            native.write_bytes(b"CAV1" + audio(0, 0, b"A" * 8) + picture(0, 0) + picture(1, 0) + end)
            check_campaign.same_order(reference, native)
            # The same payloads, the buffer one field later: the audio-only comparison alone does not see it.
            native.write_bytes(b"CAV1" + picture(0, 0) + audio(0, 0, b"A" * 8) + picture(1, 0) + end)
            with reference.open("rb") as left, native.open("rb") as right:
                avcapture.compare(left, right, kinds=(avcapture.AUDIO,))
            with self.assertRaisesRegex(ValueError, "position 0: the reference has event 3/0, the native event 2/0"):
                check_campaign.same_order(reference, native)

    def test_a_longer_recording_is_the_only_allowed_state_difference(self):
        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory) / "log"
            log.write_text("conker: oracle: 3 STATE records, 7 equal VALUE reads\n")
            stopped = ("first difference: STATE record 3: the port stopped (complete) after 3 STATE records; "
                       "the recording has 5\n")
            for code, text, allowed in ((1, stopped, True), (0, "orccompare: 3 STATE records match\n", True),
                                        (1, "first difference: STATE record 2 (logic frame 2)\n", False),
                                        (1, stopped.replace("after 3", "after 2"), False)):
                result = subprocess.CompletedProcess([], code, text)
                with (mock.patch.object(check_campaign.subprocess, "run", return_value=result),
                      mock.patch.object(check_campaign.orc, "read",
                                        return_value=({"mode": 1}, [], [(orc.STATE, orc.MAIN_THREAD, [])] * 3))):
                    if allowed:
                        self.assertEqual(check_campaign.state_check("p", "r", log, 3),
                                         ["3 STATE records match, 7 equal VALUE reads"])
                    else:
                        with self.assertRaisesRegex(ValueError, "STATE records differ"):
                            check_campaign.state_check("p", "r", log, 3)


if __name__ == "__main__":
    unittest.main()
