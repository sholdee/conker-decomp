"""The messages when oracle.cmd_pack refuses a run (port/oracle/oracle.py, pack_refusal) and when play_movie.py keeps
the stream and the movie (pack_reference). They need no ROM."""
import contextlib
import io
from pathlib import Path
import sys
import unittest

PORT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(PORT / "oracle"))
import oracle  # noqa: E402
import play_movie  # noqa: E402

CLEAN_RUN = {"status": 0, "drops": 0}
CLEAN_HEADER = {"heap_alloc_failures": 0, "sound_alloc_failures": 0}


class PackRefusalTest(unittest.TestCase):
    def test_a_clean_run_is_not_refused(self):
        self.assertEqual(oracle.pack_refusal(CLEAN_RUN, CLEAN_HEADER), [])

    def test_heap_failures_alone_are_named_with_their_count(self):
        # A complete run with 108 failed heap allocations and no error string.
        header = dict(CLEAN_HEADER, heap_alloc_failures=108)
        self.assertEqual(oracle.pack_refusal(CLEAN_RUN, header),
                         ["108 heap allocations failed (heap_alloc_failures)"])

    def test_each_check_is_named(self):
        run = {"status": 2, "drops": 7}
        header = {"heap_alloc_failures": 3, "sound_alloc_failures": 5}
        self.assertEqual(oracle.pack_refusal(run, header),
                         ["the run ended with status 2, stalled (status)",
                          "the game dropped 7 trace records (drops)",
                          "3 heap allocations failed (heap_alloc_failures)",
                          "5 sound-state allocations failed (sound_alloc_failures)"])

    def test_an_unknown_status_is_named_unknown(self):
        self.assertEqual(oracle.pack_refusal(dict(CLEAN_RUN, status=9), CLEAN_HEADER),
                         ["the run ended with status 9, unknown (status)"])


class PackReferenceTest(unittest.TestCase):
    def test_a_refused_pack_names_the_kept_files_and_exits_as_pack_did(self):
        out, movie = Path("/build/session"), Path("/build/session/movie.json")

        def refuse():
            print("oracle: no recording was written")
            sys.exit(1)

        text = io.StringIO()
        with contextlib.redirect_stdout(text), self.assertRaises(SystemExit) as stop:
            play_movie.pack_reference(out, movie, refuse)
        self.assertEqual(stop.exception.code, 1)
        self.assertEqual(text.getvalue().splitlines(),
                         ["oracle: no recording was written",
                          "movie: no reference.orc. The stream (/build/session/stream.bin) and the movie "
                          "(/build/session/movie.json) are kept, with run.json, in /build/session"])

    def test_a_pack_that_succeeds_prints_nothing_more(self):
        text = io.StringIO()
        with contextlib.redirect_stdout(text):
            play_movie.pack_reference(Path("/build/session"), Path("/build/session/movie.json"), lambda: None)
        self.assertEqual(text.getvalue(), "")


if __name__ == "__main__":
    unittest.main()
