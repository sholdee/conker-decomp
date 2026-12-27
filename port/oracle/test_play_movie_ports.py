"""Multiplayer recording in play-movie: one SDL controller for each port, and the boot answer check."""
import contextlib
import io
import json
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

import live_movie
import orc
import play_movie
import route


def decoded(*errors):
    """A decoded recording (header, types, records) with one main-thread PADS record for each error word, and one PADS
    record of another thread that the check skips."""
    records = [(orc.PADS, orc.MAIN_THREAD, [0x8000 << 16, 0, 0, 0, word]) for word in errors]
    records.insert(1, (orc.PADS, 1, [0, 0, 0, 0, 0xFFFFFFFF]))
    return {}, [], records


class BootAnswerTests(unittest.TestCase):
    def test_every_main_thread_pads_record_must_show_the_mask(self):
        play_movie.check_boot_answer(decoded(0x08080800, 0x08080800), 1)
        play_movie.check_boot_answer(decoded(0x08080000, 0x08080000), 3)
        play_movie.check_boot_answer(decoded(0, 0), 15)
        with self.assertRaisesRegex(ValueError, "PADS record 1 has the error bytes 0x08080800, and port mask 3 gives "
                                                "0x08080000"):
            play_movie.check_boot_answer(decoded(0x08080000, 0x08080800), 3)
        with self.assertRaisesRegex(ValueError, "port mask 1"):
            play_movie.check_boot_answer(decoded(0x08080000), 1)


class RecordCommandTests(unittest.TestCase):
    def record(self, *controllers):
        """Runs play-movie record up to the emulator, which reports a failure. Returns orarun's arguments, the recipe
        and the exit message."""
        with TemporaryDirectory() as directory:
            directory = Path(directory)
            out, rom = directory / "session", directory / "rom.z64"
            rom.write_bytes(b"rom")
            calls = []
            argv = ["record", "--out", str(out), "--reference", str(directory), "--rom", str(rom),
                    "--m64p", str(directory)]
            for index in controllers:
                argv += ["--controller", str(index)]
            message = io.StringIO()
            with patch.object(play_movie.hashlib, "sha1", return_value=Mock(hexdigest=lambda: route.US_SHA1)), \
                    patch.object(play_movie.route, "check_archive"), \
                    patch.object(play_movie, "private_output", return_value=out), \
                    patch.object(play_movie.orarun, "main", side_effect=lambda argv, **_: calls.append(argv) or 3), \
                    contextlib.redirect_stderr(message), self.assertRaises(SystemExit):
                play_movie.main(argv)
            recipe = out / "controller-movie.json"
            loaded = route.recording_recipe(recipe) if recipe.exists() else None
            return (calls[0] if calls else None), loaded, message.getvalue()

    def test_two_controllers_record_ports_one_and_two(self):
        argv, recipe, message = self.record(2, 0)
        self.assertIn("emulation stopped", message)
        self.assertEqual(recipe["port_mask"], 3)
        options = [argv[i + 1] for i, word in enumerate(argv) if word == "--controller"]
        self.assertEqual(options, ["2", "0"])

    def test_one_or_no_controller_keeps_the_old_recipe(self):
        for controllers in ((), (4,)):
            with self.subTest(controllers=controllers):
                argv, recipe, _ = self.record(*controllers)
                self.assertEqual(recipe["port_mask"], 1)
                self.assertEqual(argv.count("--controller"), len(controllers))
                self.assertEqual(recipe, play_movie.recording_recipe(216000))

    def test_five_controllers_are_refused_before_the_emulator_starts(self):
        argv, recipe, message = self.record(0, 1, 2, 3, 4)
        self.assertIsNone(argv)
        self.assertIn("one to four controllers", message)


class RecipeMaskTests(unittest.TestCase):
    def test_a_movie_recipe_takes_ports_one_to_n_and_authored_holds_port_one(self):
        with TemporaryDirectory() as directory:
            path = Path(directory) / "controller-movie.json"
            for mask in (1, 3, 7, 15):
                path.write_bytes(live_movie.canonical_json(play_movie.recording_recipe(10, port_mask=mask)))
                self.assertEqual(route.recording_recipe(path)["port_mask"], mask)
            for mask in (2, 5, 6):
                path.write_bytes(live_movie.canonical_json(play_movie.recording_recipe(10, port_mask=mask)))
                with self.subTest(mask=mask), self.assertRaisesRegex(ValueError, "port"):
                    route.recording_recipe(path)

    def test_the_receipt_check_compares_movie_and_recipe_masks(self):
        movie = SimpleNamespace(digest="m", end={"rendered_callback": 1}, port_mask=3, parent=None, seed=b"")
        with TemporaryDirectory() as directory:
            directory = Path(directory)
            receipt = {"version": 1, "movie_sha256": "m", "end": movie.end, "orc_sha256": "", "game_pads": {},
                       "final_eeprom_sha256": ""}
            (directory / "movie-receipt.json").write_text(json.dumps(receipt))
            with patch.object(play_movie.live_movie.Movie, "load", return_value=movie), \
                    patch.object(play_movie, "final_eeprom", return_value=b""), \
                    patch.object(play_movie.live_movie, "sha256", return_value=""), \
                    patch.object(Path, "read_bytes", return_value=b""), \
                    patch.object(play_movie.route, "recording_recipe", return_value={"start": {}, "port_mask": 1}), \
                    patch.object(play_movie.route, "verify_seed"):
                with self.assertRaisesRegex(ValueError, "port masks differ"):
                    play_movie.check_receipt(directory)


if __name__ == "__main__":
    unittest.main()
