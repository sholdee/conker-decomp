"""Tests of the heap refusal list (orc.py, HEAP_REFUSALS): its format and checks in the
strict reader, oracle.py pack --heap-refusals, orccompare.py --heap-refusals, the audio packers' argument, and the
list's generator (heaprefusals.py). All recordings, streams and logs are made here: no capture data."""
import argparse
import contextlib
import gzip
import hashlib
import io
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import types
import unittest
import zlib

import audiocalls
import audiotiming
import heaprefusals
import oracle
import orc
import stale

HERE = Path(__file__).resolve().parent
TYPES = [orc.TYPES["u32"]]
RECIPE = "6cfb3a8dcfa7d804870561c3b31d49fc3a8f4a2a88083451adfede22d19347c5"
MAIN = heaprefusals.MAIN_THREAD


def pads(n):
    return (orc.PADS, orc.MAIN_THREAD, [n << 16, 0, 0, 0, 0])


def state(frame):
    return (orc.STATE, orc.MAIN_THREAD, [frame, frame, 1, frame, 0])


def body(frames=4):
    """The records of a small run: one PADS and one STATE record in each logic frame."""
    out = []
    for f in range(frames):
        out += [pads(f + 1), state(f)]
    return out


def recording(failures=2, sound=0, frames=4, records=None, recipe=RECIPE):
    records = (body(frames) if records is None else records) + [(orc.END, 0, [frames + 10, 0])]
    header = {"frames_run": frames + 10, "heap_alloc_failures": failures, "sound_alloc_failures": sound}
    header.update(orc.recipe_fields(recipe))
    return orc.encode(header, TYPES, records)


ROWS = [(2, 5, 0x240, 1, 2, 0, 0x10003C5C, 0x151D5DD0), (3, 0, 0x34, 1, 0, 0, 0x15167A9C, 0)]


def listing(data, rows=ROWS, **change):
    """The heap refusal list of the recording `data`, with binding words changed by name."""
    h, _, records = orc.decode(data, allow_incomplete=True)
    binding = orc.heap_binding(h, records)
    names = ["frames_run", "pads_crc"] + list(orc.RECIPE_FIELDS)
    for name, value in change.items():
        binding[names.index(name)] = value
    return orc.encode_heap_refusals(binding, rows)


class ReaderTest(unittest.TestCase):
    def test_failures_without_a_list_are_refused_as_before(self):
        with self.assertRaisesRegex(orc.FormatError, "2 heap and 0 sound-state allocations failed"):
            orc.decode(recording())

    def test_the_listed_failures_are_accepted(self):
        data = recording()
        h, _, records = orc.decode(data, heap_refusals=listing(data))
        self.assertEqual(h["heap_alloc_failures"], 2)
        self.assertEqual(orc.check_heap_refusals(listing(data), h, records), ROWS)

    def test_a_clean_recording_reads_as_before(self):
        data = recording(failures=0)
        self.assertEqual(orc.decode(data), orc.decode(data, allow_incomplete=False))

    def test_the_row_count_must_equal_the_failures(self):
        data = recording()
        with self.assertRaisesRegex(orc.FormatError, "has 1 rows, and 2 heap allocations failed"):
            orc.decode(data, heap_refusals=listing(data, ROWS[:1]))
        clean = recording(failures=0)
        with self.assertRaisesRegex(orc.FormatError, "has 2 rows, and 0 heap allocations failed"):
            orc.decode(clean, heap_refusals=listing(clean))
        # also when the reader allows an incomplete recording
        with self.assertRaisesRegex(orc.FormatError, "has 2 rows, and 0 heap allocations failed"):
            orc.decode(clean, allow_incomplete=True, heap_refusals=listing(clean))

    def test_each_binding_word_must_be_the_recordings(self):
        data = recording()
        for name in ("frames_run", "pads_crc", "recipe_sha256_0", "recipe_sha256_7"):
            with self.subTest(name), self.assertRaisesRegex(orc.FormatError, "belongs to another recording: " + name):
                orc.decode(data, heap_refusals=listing(data, **{name: 12345}))

    def test_a_list_of_another_movie_is_refused(self):
        """The same recipe, frames and failures, but other controller input: pads_crc differs."""
        other = recording(records=[pads(9)] + body()[1:])
        with self.assertRaisesRegex(orc.FormatError, "pads_crc"):
            orc.decode(recording(), heap_refusals=listing(other))

    def test_stale_records_do_not_change_the_binding(self):
        data = recording()
        rows = [{"offset": 48, "states": 1, "site": 3, "data": b"\0\0\0\1"}]
        added, count, _ = stale.add(data, rows)
        self.assertEqual(count, 1)
        orc.decode(added, heap_refusals=listing(data))

    def test_a_row_must_be_in_a_logic_frame_of_the_recording(self):
        data = recording()
        with self.assertRaisesRegex(orc.FormatError, "logic frame 4 of a recording with 4 STATE records"):
            orc.decode(data, heap_refusals=listing(data, [ROWS[0], (4, 0, 8, 1, 0, 0, 0, 0)]))

    def test_rows_must_be_sorted_and_distinct(self):
        data = recording()
        for rows in ([ROWS[1], ROWS[0]], [ROWS[0], ROWS[0]]):
            with self.subTest(rows), self.assertRaisesRegex(orc.FormatError, "not after the row before it"):
                orc.decode(data, heap_refusals=listing(data, rows))

    def test_a_row_in_frame_0_is_refused(self):
        data = recording()
        with self.assertRaisesRegex(orc.FormatError, "logic frame 0"):
            orc.decode(data, heap_refusals=listing(data, [(0, 0, 8, 1, 0, 0, 0, 0), ROWS[1]]))

    def test_align_and_from_end_must_be_in_range(self):
        data = recording()
        for row in ((2, 5, 8, 1, 5, 0, 0, 0), (2, 5, 8, 1, 0, 2, 0, 0)):
            with self.subTest(row), self.assertRaisesRegex(orc.FormatError, "out of range"):
                orc.decode(data, heap_refusals=listing(data, [row, ROWS[1]]))

    def test_a_bad_file_is_refused(self):
        data = recording()
        good = listing(data)
        for bad, why in ((b"\0" * 51, "51 bytes"), (b"XXXX" + good[4:], "version"),
                         (good[:4] + struct.pack("<I", 2) + good[8:], "version"), (good[:-4], "words for 2 rows"),
                         (good + b"\0\0\0\0", "words for 2 rows")):
            with self.subTest(why), self.assertRaisesRegex(orc.FormatError, why):
                orc.decode(data, heap_refusals=bad)

    def test_sound_failures_still_refuse(self):
        data = recording(sound=1)
        with self.assertRaisesRegex(orc.FormatError, "1 sound-state"):
            orc.decode(data, heap_refusals=listing(data))

    def test_read_takes_the_list_by_path(self):
        data = recording()
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "r.orc").write_bytes(data)
            (Path(d) / orc.HEAP_REFUSALS_NAME).write_bytes(listing(data))
            with self.assertRaises(orc.FormatError):
                orc.read(Path(d) / "r.orc")  # no lookup of a file next to it
            orc.read(Path(d) / "r.orc", heap_refusals=Path(d) / orc.HEAP_REFUSALS_NAME)


class PackTest(unittest.TestCase):
    """oracle.py pack of a small run without a recipe (the form that writes the file before its checks)."""

    def pack(self, d, failures, refusals=None, sound=0):
        d = Path(d)
        gen = d / "gen"
        gen.mkdir(exist_ok=True)
        (gen / "gen.json").write_text(json.dumps({"files": [], "sites": [], "state": [{"name": "x", "type": "u32"}],
                                                  "state_crc": 7}))
        (d / "stamp.json").write_text(json.dumps({"commit": "00" * 20, "diff_crc": 0}))
        (d / "code.bin").write_bytes(b"code")
        (d / "rom.z64").write_bytes(b"rom")
        run = d / "run"
        run.mkdir(exist_ok=True)
        words = []
        for kind, thread, payload in body():
            words += [kind | len(payload) << 8 | thread << 24] + payload
        (run / "stream.bin").write_bytes(struct.pack("<%dI" % len(words), *words))
        (run / "run.json").write_text(json.dumps({
            "frames_run": 14, "status": 0, "drops": 0, "emumode": 2, "randomize_interrupt": 0,
            "heap_alloc_failures": failures, "sound_alloc_failures": sound, "code_crc": zlib.crc32(b"code")}))
        out = d / "out.orc"
        a = argparse.Namespace(gen=gen, stamp=d / "stamp.json", run=run, route=None, level=-1, spawn=0, input="",
                               out=out, base=d, tree=d, frames=0, rom=d / "rom.z64", code=d / "code.bin")
        if refusals is not None:
            a.heap_refusals = refusals
        text = io.StringIO()
        with contextlib.redirect_stdout(text):
            try:
                oracle.cmd_pack(a)
                code = 0
            except SystemExit as stop:
                code = stop.code
        return code, text.getvalue(), out

    def listing_for(self, d, rows=ROWS, **change):
        _, _, out = self.pack(d, len(rows) or 0)
        path = Path(d) / "refusals.bin"
        path.write_bytes(listing(out.read_bytes(), rows, **change))
        return path

    def test_a_clean_run_packs_as_before(self):
        with tempfile.TemporaryDirectory() as d:
            code, text, out = self.pack(d, 0)
            self.assertEqual(code, 0, text)
            orc.decode(out.read_bytes())

    def test_failures_without_a_list_are_refused_as_before(self):
        with tempfile.TemporaryDirectory() as d:
            code, text, _ = self.pack(d, 2)
            self.assertEqual(code, 1)
            self.assertIn("oracle:   2 heap allocations failed (heap_alloc_failures)", text)

    def test_the_listed_failures_pack(self):
        with tempfile.TemporaryDirectory() as d:
            path = self.listing_for(d)
            code, text, out = self.pack(d, 2, path)
            self.assertEqual(code, 0, text)
            orc.decode(out.read_bytes(), heap_refusals=path.read_bytes())

    def test_a_list_with_another_count_is_refused(self):
        with tempfile.TemporaryDirectory() as d:
            path = self.listing_for(d)
            code, text, _ = self.pack(d, 3, path)
            self.assertEqual(code, 1)
            self.assertIn("has 2 rows, and 3 heap allocations failed", text)

    def test_a_list_with_other_binding_words_is_refused(self):
        with tempfile.TemporaryDirectory() as d:
            path = self.listing_for(d, pads_crc=1)
            code, text, _ = self.pack(d, 2, path)
            self.assertEqual(code, 1)
            self.assertIn("belongs to another recording: pads_crc", text)

    def test_a_list_does_not_excuse_sound_failures(self):
        with tempfile.TemporaryDirectory() as d:
            path = self.listing_for(d)
            code, text, _ = self.pack(d, 2, path, sound=1)
            self.assertEqual(code, 1)
            self.assertIn("1 sound-state allocations failed", text)
            self.assertNotIn("heap allocations failed", text)

    def test_pack_refusal_keeps_its_two_argument_form(self):
        run, header = {"status": 0, "drops": 0}, {"heap_alloc_failures": 2, "sound_alloc_failures": 0}
        self.assertEqual(oracle.pack_refusal(run, header), ["2 heap allocations failed (heap_alloc_failures)"])
        self.assertEqual(oracle.pack_refusal(run, header, True), [])


class ToolsTest(unittest.TestCase):
    def test_orccompare_reads_the_reference_with_its_list(self):
        data = recording()
        with tempfile.TemporaryDirectory() as d:
            rec, out, lst = Path(d) / "rec.orc", Path(d) / "port.orc", Path(d) / "list.bin"
            rec.write_bytes(data)
            lst.write_bytes(listing(data))
            out.write_bytes(orc.encode({"mode": 1, "frames_run": 14}, TYPES,
                                       [state(f) for f in range(4)] + [(orc.END, 3, [0, 0])]))
            tool = [sys.executable, str(HERE.parent / "tools" / "orccompare.py"), str(rec), str(out)]
            p = subprocess.run(tool, capture_output=True, text=True)
            self.assertEqual(p.returncode, 2, p.stdout)
            self.assertIn("2 heap and 0 sound-state allocations failed", p.stdout)
            p = subprocess.run(tool + ["--heap-refusals", str(lst)], capture_output=True, text=True)
            self.assertEqual(p.returncode, 0, p.stdout)
            self.assertIn("4 STATE records match", p.stdout)
            lst.write_bytes(listing(data, frames_run=1))
            p = subprocess.run(tool + ["--heap-refusals", str(lst)], capture_output=True, text=True)
            self.assertEqual(p.returncode, 2, p.stdout)

    def test_the_audio_packers_read_the_reference_with_its_list(self):
        """Without the list, both refuse at the strict reader; with it they get past it (and stop later, at the
        capture directory, which this test does not make)."""
        data = recording()
        with tempfile.TemporaryDirectory() as d:
            rec, lst, none = Path(d) / "rec.orc", Path(d) / "list.bin", Path(d) / "none"
            rec.write_bytes(data)
            lst.write_bytes(listing(data))
            for pack in (lambda r: audiotiming.pack(rec, none, none, 0, 4, heap_refusals=r),
                         lambda r: audiocalls.pack(rec, none, none, none, heap_refusals=r)):
                with self.assertRaisesRegex(orc.FormatError, "heap"):
                    pack(None)
                with self.assertRaises((OSError, ValueError)) as stop:
                    pack(lst)
                self.assertNotIsInstance(stop.exception, orc.FormatError)

    def test_every_timing_capture_gets_the_recordings_failures(self):
        """pack passes the recording's heap_alloc_failures to read_capture for the capture, the repeat and the prior
        capture when it has a list, and 0 without one. The checks between the reads are stubbed."""
        from unittest import mock

        class Prior(Exception):
            pass

        def encoded(failures):
            records = body(4) + [(orc.END, 0, [14, 0])]
            header = {"frames_run": 14, "heap_alloc_failures": failures, "code_crc": 1}
            header.update(orc.recipe_fields(RECIPE))
            return orc.encode(header, TYPES, records)

        for failures, with_list in ((2, True), (0, False)):
            calls = []

            def read_capture(path, heap_failures=0):
                calls.append((path.name, heap_failures))
                if path.name == "prior":
                    raise Prior()
                return b"", b"{}", {}

            with self.subTest(failures=failures), tempfile.TemporaryDirectory() as d:
                d = Path(d)
                data = encoded(failures)
                (d / "rec.orc").write_bytes(data)
                lst = None
                if with_list:
                    lst = d / "list.bin"
                    lst.write_bytes(listing(data))
                with mock.patch.object(audiotiming, "read_capture", read_capture), \
                        mock.patch.object(audiotiming, "check_core_settings"), \
                        mock.patch.object(audiotiming, "dispatch_width", return_value=4), \
                        mock.patch.object(audiotiming, "check_measurements", return_value=([], [])), \
                        self.assertRaises(Prior):
                    audiotiming.pack(d / "rec.orc", d / "one", d / "two", 0, 4, prior_capture=d / "prior",
                                     heap_refusals=lst)
                self.assertEqual(calls, [("one", failures), ("two", failures), ("prior", failures)])

    def test_the_timing_capture_has_the_recordings_failures_only_with_a_list(self):
        """The audio timing capture of a recording with a list ran the same refused calls: its heap_alloc_failures
        must be the recording's. Without a list it must be 0, as before."""
        import json
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            (d / "stream.bin").write_bytes(b"\0" * 8)
            (d / "audio-capture.json").write_bytes(b"{}")
            run = {"status": 0, "drops": 0, "bytes": 8, "mode": 0, "sound_alloc_failures": 0, "code_crc": 1,
                   "unhooked_init_calls": 0}
            for failures, given, ok in ((0, 0, True), (2, 0, False), (2, 2, True), (3, 2, False), (0, 2, False)):
                (d / "run.json").write_text(json.dumps(dict(run, heap_alloc_failures=failures)))
                if ok:
                    audiotiming.read_capture(d, given)
                else:
                    with self.assertRaisesRegex(ValueError, "heap_alloc_failures"):
                        audiotiming.read_capture(d, given)
            (d / "run.json").write_text(json.dumps(dict(run, heap_alloc_failures=2)))
            with self.assertRaisesRegex(ValueError, "heap_alloc_failures"):
                audiotiming.read_capture(d)


class ReceiptTest(unittest.TestCase):
    """play_movie.check_receipt reads the copy of the list in the session folder, and the receipt binds it. The movie,
    recipe, boot answer and manifest checks are stubbed: they do not change."""

    def check(self, failures, with_list, receipt_sha):
        import play_movie
        from unittest import mock
        data = recording(failures=failures)
        movie = types.SimpleNamespace(digest="m", end={"rendered_callback": 14}, seed=b"", parent=None, frame_limit=0,
                                      port_mask=1)
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            (d / "reference.orc").write_bytes(data)
            (d / "final.eep").write_bytes(b"\xff" * 2048)
            if with_list:
                (d / orc.HEAP_REFUSALS_NAME).write_bytes(listing(data))
            receipt = {"version": 1, "movie_sha256": "m", "end": movie.end, "game_pads": 4,
                       "orc_sha256": hashlib.sha256(data).hexdigest(),
                       "final_eeprom_sha256": hashlib.sha256(b"\xff" * 2048).hexdigest()}
            if receipt_sha == "list":
                receipt["heap_refusals_sha256"] = hashlib.sha256(listing(data)).hexdigest()
            elif receipt_sha is not None:
                receipt["heap_refusals_sha256"] = receipt_sha
            (d / "movie-receipt.json").write_text(json.dumps(receipt))
            with mock.patch.object(play_movie.live_movie.Movie, "load", return_value=movie), \
                    mock.patch.object(play_movie.route, "recording_recipe", return_value={"start": {}, "port_mask": 1}), \
                    mock.patch.object(play_movie.route, "verify_seed"), \
                    mock.patch.object(play_movie, "check_boot_answer"), \
                    mock.patch.object(play_movie.route, "recording_manifest", return_value={"captured_pads": 4}):
                return play_movie.check_receipt(d)

    def test_a_receipt_without_a_list_reads_as_before(self):
        self.check(0, False, None)
        with self.assertRaisesRegex(orc.FormatError, "2 heap and 0 sound-state"):
            self.check(2, False, None)

    def test_the_list_must_be_the_receipts(self):
        self.check(2, True, "list")
        for with_list, sha in ((True, None), (False, "list"), (True, "00")):
            with self.subTest((with_list, sha)), self.assertRaisesRegex(ValueError, "heap refusal list and receipt"):
                self.check(2, with_list, sha)


def log(*lines):
    return [line + "\n" for line in lines]


A1 = "A 5 %08x 10003c5c 240 1 2 0 1 151d5dd0" % MAIN
N_LOW = "N 5 %08x 1000 10003c5c 151d5dd0 1 240 1 2 0 1 7628 8f80 5e 7628 0 0 0 0 0 0 99" % MAIN


class GeneratorTest(unittest.TestCase):
    def test_rows_from_a_log(self):
        rows = heaprefusals.rows_from_log(log(
            "R 0 %08x 803d6300" % MAIN,                       # the first R line: the observer missed its A line
            "A 5 %08x 10003c5c 100 1 2 0 1 151d5dd0" % MAIN, "R 5 %08x 800e9d20" % MAIN,
            "A 5 80032000 10001234 70 0 0 0 0 00000000",       # the audio thread, mode 0
            "A 5 %08x 15167a9c 34 1 0 0 2 00000000" % MAIN,    # mode 2 does not count
            "R 5 80032000 800ea000", "R 5 %08x 800eb000" % MAIN,
            A1, "R 5 %08x 00000000" % MAIN, N_LOW, "S 5 %08x 3c:15000000" % MAIN,
            "F 6 %08x 10001000 800e9d20" % MAIN,
            "A 6 %08x 15167a9c 34 1 0 0 1 00000000" % MAIN, "R 6 %08x 00000000" % MAIN,
            "N 6 %08x 1001 15167a9c 0 1 34 1 0 0 1 7628 8f80 5e 7628 0 0 0 0 0 0 99" % MAIN))
        self.assertEqual(rows, [(5, 1, 0x240, 1, 2, 0, 0x10003C5C, 0x151D5DD0), (6, 0, 0x34, 1, 0, 0, 0x15167A9C, 0)])

    def test_a_null_that_is_not_a_threshold_refusal_is_refused(self):
        cases = {
            "only main-thread mode 1": log("A 5 %08x 15167a9c 34 1 0 0 2 0" % MAIN, "R 5 %08x 0" % MAIN),
            "thread 80032000": log("A 5 80032000 10001234 70 0 0 0 1 0", "R 5 80032000 0"),
            "largest free block of 0x7800": log(A1, "R 5 %08x 0" % MAIN, N_LOW.replace(" 7628 8f80", " 7800 8f80")),
            "without its N line": log(A1, "R 5 %08x 0" % MAIN, "F 5 %08x 1 2" % MAIN),
            "ends after a NULL": log(A1, "R 5 %08x 0" % MAIN),
            "logic frame 0": log(A1.replace("A 5", "A 0"), "R 0 %08x 0" % MAIN),
            "R line without its A line": log("R 5 %08x 1" % MAIN, "R 5 %08x 1" % MAIN),
            "open call": log(A1, A1),
        }
        for why, lines in cases.items():
            with self.subTest(why), self.assertRaisesRegex(heaprefusals.LogError, why):
                heaprefusals.rows_from_log(lines)

    def test_only_the_first_r_line_in_frame_0_can_lack_its_a_line(self):
        self.assertEqual(heaprefusals.rows_from_log(log("R 0 %08x 803d6300" % MAIN)), [])
        for lines in (log("R 5 %08x 803d6300" % MAIN), log("R 1 %08x 803d6300" % MAIN),
                      log("R 0 %08x 0" % MAIN)):
            with self.subTest(lines), self.assertRaisesRegex(heaprefusals.LogError, "R line without its A line"):
                heaprefusals.rows_from_log(lines)

    def make_dirs(self, d, logs, owner_failures=1, observer=None):
        d = Path(d)
        words = []
        for kind, thread, payload in body(6):
            words += [kind | len(payload) << 8 | thread << 24] + payload
        stream = struct.pack("<%dI" % len(words), *words)
        run = {"frames_run": 16, "status": 0, "drops": 0, "heap_alloc_failures": owner_failures,
               "sound_alloc_failures": 0, "recipe_sha256": RECIPE, "stream_sha256": hashlib.sha256(stream).hexdigest()}
        (d / "owner").mkdir()
        (d / "owner/stream.bin").write_bytes(stream)
        (d / "owner/run.json").write_text(json.dumps(run))
        dirs = []
        for i, lines in enumerate(logs):
            o = d / ("obs%d" % i)
            o.mkdir()
            (o / "run.json").write_text(json.dumps(dict(run, **(observer or {}))))
            with gzip.open(o / "heap.txt.gz", "wt") as f:
                f.writelines(lines)
            dirs.append(o)
        return d / "owner", dirs

    def test_make_binds_the_list_to_the_owners_run(self):
        good = log(A1, "R 5 %08x 0" % MAIN, N_LOW)
        with tempfile.TemporaryDirectory() as d:
            owner, dirs = self.make_dirs(d, [good, good])
            binding, rows = heaprefusals.make(owner, dirs)
            data = recording(failures=1, frames=6)
            self.assertEqual(binding, orc.heap_binding(*orc.decode(data, allow_incomplete=True)[::2]))
            orc.decode(data, heap_refusals=orc.encode_heap_refusals(binding, rows))

    def test_make_refuses(self):
        good = log(A1, "R 5 %08x 0" % MAIN, N_LOW)
        other = log(A1.replace(" 240 ", " 200 "), "R 5 %08x 0" % MAIN, N_LOW)
        cases = (("other rows", [good, other], 1, None), ("two or more", [good], 1, None),
                 ("1 refusals in the logs, and 2", [good, good], 2, None),
                 ("stream_sha256 differs", [good, good], 1, {"stream_sha256": "00"}),
                 ("observer run is incomplete", [good, good], 1, {"drops": 1}))
        for why, logs, failures, observer in cases:
            with self.subTest(why), tempfile.TemporaryDirectory() as d:
                owner, dirs = self.make_dirs(d, logs, failures, observer)
                with self.assertRaisesRegex(heaprefusals.LogError, why):
                    heaprefusals.make(owner, dirs)

    def test_the_stream_pads_crc_is_the_records(self):
        words = []
        for kind, thread, payload in body():
            words += [kind | len(payload) << 8 | thread << 24] + payload
        data = struct.pack("<%dI" % len(words), *words)
        self.assertEqual(heaprefusals.stream_pads_crc(data), orc.pads_crc(body()))
        self.assertNotEqual(orc.pads_crc(body()), 0)


if __name__ == "__main__":
    unittest.main()
