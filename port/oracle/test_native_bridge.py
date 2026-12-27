import unittest

from native_bridge import GuestInput


class GuestInputTests(unittest.TestCase):
    def test_physical_repolls_hold_until_guest_consumes_sample(self):
        pads = [[0x8000, 30, -60], [0, 0, 0]]
        feed = GuestInput(pads)
        self.assertEqual(feed.sample(), pads[0])
        self.assertEqual(feed.sample(), pads[0])
        feed.consume([0x80001ec4, 0, 0, 0, 0x08080800])
        self.assertFalse(feed.done)
        self.assertEqual(feed.sample(), pads[1])
        feed.consume([0, 0, 0, 0, 0x08080800])
        self.assertTrue(feed.done)
        self.assertEqual(feed.sample(), [0, 0, 0])
        self.assertIsNone(feed.difference)
        feed.consume([0, 0, 0, 0, 0x08080800])
        self.assertEqual(feed.difference['pad'], 3)

    def test_first_wrong_sample_including_absent_ports_is_preserved(self):
        feed = GuestInput([[0, 0, 0], [0, 0, 0]])
        feed.consume([0, 0, 0, 0, 0])
        feed.consume([1, 0, 0, 0, 0])
        self.assertEqual(feed.difference['pad'], 1)
        self.assertEqual(feed.difference['original'], [0, 0, 0, 0, 0])

    def test_comparison_uses_last_logic_state_before_the_next_guest_read(self):
        import orc
        from native_bridge import bridge_report
        fields = ["level", "gCheckpointSpawn", "gFrontEndState", "gCutsceneStates[0]",
                  "player.xpos", "player.ypos", "player.zpos"]
        marker = dict(level=37, checkpoint_spawn=0, frontend=1, cutscene=0, player=[0., 0., 0.])
        native = dict(samples=[[0, 0, 0]] * 2, states=[marker, marker], endpoint=dict(pad_count=2, state=marker),
                      movie_sha256="native", final_sha256="final")
        pads = (orc.PADS, 0, [0, 0, 0, 0, 0x08080800])
        def state(logic, frontend):
            return (orc.STATE, 0, [logic, logic, 0, 37, 0, frontend, 0, 0, 0, 0])
        records = [pads, state(0, 11), state(1, 1), pads, state(2, 1)]
        report = bridge_report(native, ({}, [], records), fields, b"", "physical")
        self.assertIsNone(report["first_state_difference"])
        self.assertEqual(report["first_nonunit_state_interval"], dict(pad_count=1, original_states=2))
        self.assertEqual(report["endpoint_comparison"]["status"], "matched")
        from play_movie import incomplete_translation
        for suffix, name, incomplete in [
                ([pads], "missing", True), ([pads, state(2, 11)], "different", False),
                ([pads, state(2, 11), state(3, 1)], "matched", False),
                ([pads, state(2, 1), pads, state(3, 1)], "matched", True), ([], "missing", True)]:
            with self.subTest(name=name, suffix=suffix):
                actual = bridge_report(native, ({}, [], records[:3] + suffix), fields, b"", "physical")
                self.assertEqual(actual["endpoint_comparison"]["status"], name)
                self.assertEqual(bool(incomplete_translation(actual, {"reason": "stop"})), incomplete)
        self.assertTrue(incomplete_translation(report, {"reason": "limit"}))


    def test_even_a_matching_digest_cannot_certify_a_short_final_eeprom(self):
        import tempfile
        from pathlib import Path
        from live_movie import Movie, canonical_json, sha256
        from play_movie import check_receipt, final_eeprom
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            movie = Movie({})
            movie.record(0, (0, 0, 0))
            movie.save(directory / "movie.json", 1, "stop", 10)
            loaded = Movie.load(directory / "movie.json")
            (directory / "reference.orc").write_bytes(b"trace")
            for size in (0, 2047, 2049):
                with self.subTest(size=size):
                    data = bytes(size)
                    (directory / "final.eep").write_bytes(data)
                    receipt = dict(version=1, movie_sha256=loaded.digest, end=loaded.end,
                                   orc_sha256=sha256(b"trace"), final_eeprom_sha256=sha256(data))
                    (directory / "movie-receipt.json").write_bytes(canonical_json(receipt))
                    with self.assertRaisesRegex(ValueError, "2048 bytes"):
                        final_eeprom(directory)
                    with self.assertRaisesRegex(ValueError, "2048 bytes"):
                        check_receipt(directory)
