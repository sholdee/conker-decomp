"""A complete rendered-frame header can still contain a truncated logic trace."""
import contextlib
import io
from pathlib import Path
import tempfile
import unittest
import zlib

import check_attract
import oracle
import orc


class AttractCheckTest(unittest.TestCase):
    def test_replay_environment_never_carries_development_mode(self):
        env = check_attract.replay_environment({"PORT_ORACLE_DEVELOPMENT": "1", "PORT_PICTURE": "1", "HOME": "/h"})
        self.assertEqual(env, {"HOME": "/h"})

    def test_task_log_must_finish_every_original_graphics_task(self):
        def end(i):
            return f"conker: picture task {i}: end at 80000000 (00000000 ffffffff), 0 pixel changes\n"
        check_attract.check_picture_tasks(end(1) + end(2), 2)
        for actual in (end(1), end(2) + end(1), end(1) + end(2).replace("end at", "display list at")):
            with self.subTest(actual=actual), self.assertRaises(ValueError):
                check_attract.check_picture_tasks(actual, 2)

    def test_given_audio_calls_must_be_packed_for_the_recording(self):
        with tempfile.TemporaryDirectory() as temp:
            recording, calls = Path(temp) / "reference.orc", Path(temp) / "audio-calls.bin"
            recording.write_bytes(b"recording")
            data = (0x33504341).to_bytes(4, "little") + zlib.crc32(b"recording").to_bytes(4, "little") + bytes(4)
            calls.write_bytes(data)
            self.assertEqual(check_attract.audio_calls(recording, None, None, None, calls), data)
            calls.write_bytes(data[:4] + bytes(8))
            with self.assertRaisesRegex(ValueError, "not packed for this recording"):
                check_attract.audio_calls(recording, None, None, None, calls)

    def test_only_the_clang_builds_are_the_gate(self):
        clang = {"clang-debug": True, "clang-release": True}
        with contextlib.redirect_stdout(io.StringIO()) as printed:
            self.assertEqual(check_attract.verdict({**clang, "gcc-debug": False, "gcc-release": True}), 0)
        self.assertIn("gcc-debug: failed (information only", printed.getvalue())
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(check_attract.verdict(clang), 0)
            for name in clang:
                for result in (False, None):
                    with self.subTest(name=name, result=result):
                        builds = {**clang, "gcc-debug": True, "gcc-release": True}
                        if result is None:
                            del builds[name]
                        else:
                            builds[name] = result
                        self.assertEqual(check_attract.verdict(builds), 1)

    def test_short_reference_with_the_full_rendered_frame_count(self):
        fields, crc = oracle.read_state(Path(__file__).with_name("state.us.tsv"))
        types = [orc.TYPES[field["type"]] for field in fields]
        header = {"frames_requested": 2400, "frames_run": 2400, "emu_mode": 2, "state_crc": crc}
        records = [(orc.SITES, 0, []), (orc.VALUE, orc.MAIN_THREAD, [1, 0]),
                   (orc.STATE, orc.MAIN_THREAD, [0] * orc.state_payload_words(len(types))),
                   (orc.END, 0, [2400, 0])]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "short.orc"
            path.write_bytes(orc.encode(header, types, records))
            with self.assertRaisesRegex(ValueError, "2403 consecutive STATE"):
                check_attract.reference_counts(path)


if __name__ == "__main__":
    unittest.main()
