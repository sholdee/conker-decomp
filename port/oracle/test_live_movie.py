import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import Mock, patch

from live_movie import (ABSENT_WORD, BUTTONS, ControllerDisconnected, InputBridge, JoystickGUID, Movie,
                        ReconnectingPad, Xbox, canonical_json, live_word, map_pad, mupen_word, open_pads, pad_errors,
                        port_mask_for, sha256)


class LiveMovieTests(unittest.TestCase):
    def test_xbox_buttons_sticks_and_n64_order(self):
        self.assertEqual(map_pad({0, 1, 6, 9, 10, 11, 14}, [-32768, 32767, 32767, -32768, 32767, 0]),
                         (0xf939, -80, -80))
        self.assertEqual(map_pad(set(), [4096, -4096, 16000, -16000, 16000, 0]), (0, 0, 0))
        self.assertEqual(mupen_word(0x8001, -80, 80), 0x50b00180)

    def test_complete_movie_rejects_short_and_changed_input(self):
        identity = {"reference": "example"}
        movie = Movie(identity)
        movie.record(0, (0x8000, 75, -75))
        movie.record(0, (0, 0, 0))
        with TemporaryDirectory() as directory:
            path = Path(directory) / "movie.json"
            movie.save(path, 700, "stop", 1200)
            replay = Movie.load(path, identity)
            self.assertEqual(Movie.load(path).frame_limit, 1200)
            self.assertEqual(replay.poll(0), (0x8000, 75, -75))
            with self.assertRaisesRegex(ValueError, "consumed 1 of 2"):
                replay.check_end(700)
            self.assertEqual(replay.poll(0), (0, 0, 0))
            replay.check_end(700)
            with self.assertRaisesRegex(ValueError, "after 2"):
                replay.poll(0)
            with self.assertRaisesRegex(ValueError, "identity"):
                Movie.load(path, {"reference": "another"})
            payload = json.loads(path.read_text())
            payload["polls"][0][1] = 0
            path.write_bytes(canonical_json(payload))
            with self.assertRaisesRegex(ValueError, "digest"):
                Movie.load(path, identity)

    def test_stalled_prefix_stops_at_last_validated_callback(self):
        identity = {"reference": "example"}
        movie = Movie(identity, parent="a" * 64, seed=b"z" * 2048)
        with TemporaryDirectory() as directory:
            path = Path(directory) / "recovery.movie.json"
            movie.record(0, (0x8000, 75, -75))
            self.assertIsNone(movie.save_recovery(path, 1200))
            self.assertFalse(path.exists())
            movie.mark_boundary(300)
            movie.record(1, (0, 0, 0))
            movie.mark_boundary(700)
            movie.record(2, (0, 0, 0))
            self.assertEqual(movie.save_recovery(path, 1200), {"rendered_callback": 700, "poll_count": 2})
            self.assertEqual(len(movie.polls), 3)
            replay = Movie.load(path, identity)
            self.assertEqual(replay.frame_limit, 1200)
            self.assertEqual((replay.parent, replay.seed), (movie.parent, movie.seed))
            self.assertEqual(replay.poll(0), (0x8000, 75, -75))
            self.assertEqual(replay.poll(1), (0, 0, 0))
            replay.check_end(700)

    def test_absent_physical_ports_are_neutral_and_still_count(self):
        movie = Movie({})
        movie.record(1, (0, 0, 0))
        self.assertEqual(movie.poll(1), (0, 0, 0))
        with self.assertRaisesRegex(ValueError, "physical port"):
            movie.record(1, (0x8000, 0, 0))

    def test_detected_disconnect_records_a_distinct_neutral_tail(self):
        movie = Movie({})
        sample = Mock(side_effect=[(0x8000, 42, 0), ControllerDisconnected("detached")])
        with patch("live_movie.C.CDLL"):
            bridge = InputBridge("input.so", movie, sample)
        for port in (0, 1, 2, 3, 0, 1, 2, 3, 0):
            bridge.callback(port)
        self.assertIsNone(bridge.error)
        self.assertEqual(bridge.disconnect, {"first_physical_poll": 5, "neutral_controller_polls": 2})
        self.assertEqual(sample.call_count, 2)
        self.assertEqual(movie.polls, [[0, 0x8000, 42, 0],
                                      *[[port, 0, 0, 0] for port in (1, 2, 3, 0, 1, 2, 3, 0)]])

    def test_disconnect_on_the_first_request_still_records_the_neutral_reply(self):
        movie = Movie({})
        sample = Mock(side_effect=ControllerDisconnected("detached at boot"))
        with patch("live_movie.C.CDLL"):
            bridge = InputBridge("input.so", movie, sample)
        self.assertEqual(bridge.callback(0), 0)
        self.assertIsNone(bridge.error)
        self.assertEqual(bridge.disconnect, {"first_physical_poll": 1, "neutral_controller_polls": 1})
        self.assertEqual(movie.polls, [[0, 0, 0, 0]])

    def test_other_sampling_errors_discard_the_recording_instead_of_resuming(self):
        for error in (ValueError(), ValueError("unrelated error"), KeyboardInterrupt()):
            with self.subTest(error=repr(error)):
                movie = Movie({})
                sample = Mock(side_effect=[(0x8000, 42, 0), error, ControllerDisconnected()])
                with patch("live_movie.C.CDLL"):
                    bridge = InputBridge("input.so", movie, sample)
                for port in (0, 1, 2, 3, 0, 1, 2, 3, 0):
                    bridge.callback(port)
                self.assertEqual(bridge.error, repr(error))
                self.assertIsNone(bridge.disconnect)
                self.assertEqual(sample.call_count, 2)
                self.assertEqual(movie.polls,
                                 [[0, 0x8000, 42, 0], *[[port, 0, 0, 0] for port in (1, 2, 3)]])


    def test_session_movie_carries_and_checks_initial_eeprom(self):
        from live_movie import sha256
        seed = bytes(range(256)) * 8
        movie = Movie({}, parent="a" * 64, seed=seed)
        movie.record(0, (0, 0, 0))
        with TemporaryDirectory() as directory:
            path = Path(directory) / "movie.json"
            movie.save(path, 1, "limit", 1)
            replay = Movie.load(path)
            self.assertEqual((replay.parent, replay.seed), (movie.parent, seed))
            payload = json.loads(path.read_text())
            payload["initial_eeprom"] = bytes(2048).hex()
            del payload["sha256"]
            payload["sha256"] = sha256(canonical_json(payload))
            path.write_bytes(canonical_json(payload))
            with self.assertRaisesRegex(ValueError, "EEPROM"):
                Movie.load(path)


class MultiPortMovieTests(unittest.TestCase):
    """Two to four controllers on ports 1 to N: the movie's port_mask is the original's boot answer."""

    def two_port_movie(self):
        movie = Movie({"reference": "example"}, port_mask=3)
        for pads in (((0x8000, 10, -10), (0x1000, -80, 80)), ((0, 0, 0), (0x4000, 0, 5))):
            for port, pad in enumerate((*pads, (0, 0, 0), (0, 0, 0))):
                movie.record(port, pad)
        return movie

    def test_two_port_movie_round_trip(self):
        movie = self.two_port_movie()
        with TemporaryDirectory() as directory:
            path = Path(directory) / "movie.json"
            movie.save(path, 30, "stop", 1200)
            payload = json.loads(path.read_text())
            self.assertEqual((payload["version"], payload["port_mask"]), (2, 3))
            replay = Movie.load(path, {"reference": "example"})
            self.assertEqual(replay.port_mask, 3)
            self.assertEqual([replay.poll(port) for port in (0, 1, 2, 3, 0, 1, 2, 3)],
                             [(0x8000, 10, -10), (0x1000, -80, 80), (0, 0, 0), (0, 0, 0),
                              (0, 0, 0), (0x4000, 0, 5), (0, 0, 0), (0, 0, 0)])
            replay.check_end(30)
            with self.assertRaisesRegex(ValueError, "physical port differs"):
                Movie.load(path).poll(1)

    def test_a_port_outside_the_mask_cannot_report_input(self):
        movie = Movie({}, port_mask=3)
        movie.record(2, (0, 0, 0))
        with self.assertRaisesRegex(ValueError, "absent physical port"):
            movie.record(2, (0x8000, 0, 0))
        with TemporaryDirectory() as directory:
            path = Path(directory) / "movie.json"
            self.two_port_movie().save(path, 30, "stop", 1200)
            payload = json.loads(path.read_text())
            del payload["sha256"]
            payload["port_mask"] = 1  # the same polls with port 2 absent
            payload["sha256"] = sha256(canonical_json(payload))
            path.write_bytes(canonical_json(payload))
            with self.assertRaisesRegex(ValueError, "absent physical port"):
                Movie.load(path)

    def test_only_ports_one_to_n_are_masks(self):
        self.assertEqual([port_mask_for(n) for n in (1, 2, 3, 4)], [1, 3, 7, 15])
        for count in (0, 5, None):
            with self.assertRaises(ValueError):
                port_mask_for(count)
        for mask in (0, 2, 5, 16, True, 3.0):
            with self.subTest(mask=mask), self.assertRaisesRegex(ValueError, "port mask"):
                Movie({}, port_mask=mask)
        with TemporaryDirectory() as directory:
            path = Path(directory) / "movie.json"
            self.two_port_movie().save(path, 30, "stop", 1200)
            payload = json.loads(path.read_text())
            del payload["sha256"]
            payload["port_mask"] = 2
            payload["sha256"] = sha256(canonical_json(payload))
            path.write_bytes(canonical_json(payload))
            with self.assertRaisesRegex(ValueError, "port mask"):
                Movie.load(path)

    def test_a_one_controller_movie_is_byte_for_byte_the_old_format(self):
        import route
        movie = Movie({"reference": "example"})
        movie.record(0, (0x8000, 75, -75))
        movie.record(1, (0, 0, 0))
        old = {"rom_sha1": route.US_SHA1, "port_mask": 1, "mapping": "sdl-xbox-n64-v1",
               "identity": {"reference": "example"}, "frame_limit": 1200,
               "polls": [[0, 0x8000, 75, -75], [1, 0, 0, 0]],
               "end": {"rendered_callback": 700, "poll_count": 2, "reason": "stop"},
               "version": 2, "blank_eeprom_sha256": route.BLANK_SHA256}
        old["sha256"] = sha256(canonical_json(old))
        with TemporaryDirectory() as directory:
            path = Path(directory) / "movie.json"
            movie.save(path, 700, "stop", 1200)
            self.assertEqual(path.read_bytes(), canonical_json(old))
            self.assertEqual(Movie.load(path).port_mask, 1)

    def test_pads_error_word_of_each_mask(self):
        self.assertEqual([hex(pad_errors(m)) for m in (1, 3, 7, 15)],
                         ["0x8080800", "0x8080000", "0x8000000", "0x0"])

    def test_bridge_reads_each_port_from_its_own_controller(self):
        movie = Movie({}, port_mask=3)
        first = Mock(side_effect=[(0x8000, 1, 2), (0, 0, 0)])
        second = Mock(side_effect=[(0x1000, -3, 4), (0x2000, 0, 0)])
        with patch("live_movie.C.CDLL") as library:
            bridge = InputBridge("input.so", movie, [first, second])
        library.return_value.movie_set_input.assert_called_once()
        self.assertEqual(library.return_value.movie_set_input.call_args[0][1], 3)
        for port in (0, 1, 2, 3, 0, 1, 2, 3):
            bridge.callback(port)
        self.assertIsNone(bridge.error)
        self.assertEqual(movie.polls, [[0, 0x8000, 1, 2], [1, 0x1000, -3, 4], [2, 0, 0, 0], [3, 0, 0, 0],
                                       [0, 0, 0, 0], [1, 0x2000, 0, 0], [2, 0, 0, 0], [3, 0, 0, 0]])

    def test_bridge_replays_with_the_movie_mask(self):
        movie = Movie({}, port_mask=7)
        with patch("live_movie.C.CDLL") as library:
            InputBridge("input.so", movie, None)
        self.assertEqual(library.return_value.movie_set_input.call_args[0][1], 7)
        with patch("live_movie.C.CDLL"), self.assertRaisesRegex(ValueError, "port mask"):
            InputBridge("input.so", movie, [Mock(), Mock()])

    def test_a_disconnect_on_port_two_stops_every_port_and_names_it(self):
        movie = Movie({}, port_mask=3)
        first = Mock(return_value=(0x8000, 0, 0))
        second = Mock(side_effect=ControllerDisconnected("detached"))
        with patch("live_movie.C.CDLL"):
            bridge = InputBridge("input.so", movie, [first, second])
        for port in (0, 1, 2, 3, 0, 1):
            bridge.callback(port)
        self.assertIsNone(bridge.error)
        self.assertEqual(bridge.disconnect, {"first_physical_poll": 2, "neutral_controller_polls": 3,
                                             "physical_port": 2})
        self.assertEqual(first.call_count, 1)
        self.assertEqual(movie.polls, [[0, 0x8000, 0, 0], *[[port, 0, 0, 0] for port in (1, 2, 3, 0, 1)]])

    def test_open_pads_gives_each_port_its_own_sdl_device(self):
        sdl = FakeSDL()
        for device in range(3):
            sdl.attach(10 + device, bytes([device]) * 16, f"pad {device}")
        def factory():
            return unopened_xbox(sdl)

        pads, names = open_pads([2, 0], factory)
        self.assertEqual(names, ["pad 2", "pad 0"])
        self.assertEqual([p.handle for p in pads], [(12,), (10,)])
        sdl.pressed_by = {12: {0}, 10: {1}}  # A on port 1's device, B on port 2's
        self.assertEqual([p.sample() for p in pads], [(0x8000, 0, 0), (0x4000, 0, 0)])
        for indexes, error in (([1, 1], "twice"), ([0, None], "each port"), ([0, 1, 2, 0, 1], "one to four"),
                               ([0, 9], "controllers command")):
            with self.subTest(indexes=indexes), self.assertRaisesRegex(ValueError, error):
                open_pads(indexes, factory)
        single = FakeSDL()
        single.attach(5, bytes(16), "only pad")
        pads, names = open_pads([], lambda: unopened_xbox(single))
        self.assertEqual((names, pads[0].handle), (["only pad"], (5,)))


def unopened_xbox(sdl):
    xbox = Xbox.__new__(Xbox)
    xbox.sdl, xbox.handle, xbox.guid = sdl, None, None
    return xbox


class FakeSDL:
    """The SDL calls of Xbox, with controllers that a test attaches and detaches. A handle is (device id,)."""

    def __init__(self):
        self.devices = []  # [(device id, guid bytes, name)] in SDL index order
        self.pressed = set()
        self.pressed_by = {}  # device id: the buttons of that device, else self.pressed

    def attach(self, device, guid, name):
        self.devices.append((device, guid, name))

    def detach(self, device):
        self.devices = [d for d in self.devices if d[0] != device]

    def SDL_GameControllerUpdate(self):
        pass

    def SDL_NumJoysticks(self):
        return len(self.devices)

    def SDL_IsGameController(self, index):
        return 1

    def SDL_GameControllerNameForIndex(self, index):
        return self.devices[index][2].encode()

    def SDL_JoystickGetDeviceGUID(self, index):
        guid = JoystickGUID()
        guid.data[:] = list(self.devices[index][1])
        return guid

    def SDL_GameControllerOpen(self, index):
        return (self.devices[index][0],)

    def SDL_GameControllerClose(self, handle):
        pass

    def SDL_GameControllerGetAttached(self, handle):
        return any(d[0] == handle[0] for d in self.devices)

    def SDL_GameControllerGetButton(self, handle, button):
        return button in self.pressed_by.get(handle[0], self.pressed)

    def SDL_GameControllerGetAxis(self, handle, axis):
        return 0


def fake_xbox(sdl, index=0):
    xbox = Xbox.__new__(Xbox)
    xbox.sdl, xbox.handle, xbox.guid = sdl, None, None
    xbox.open(index)
    return xbox


class ReconnectingPadTests(unittest.TestCase):
    PAD_A, PAD_B = bytes(range(16)), bytes(range(16, 32))

    def setUp(self):
        self.sdl = FakeSDL()
        self.sdl.attach(1, self.PAD_A, "pad A")
        self.messages = []
        self.pad = ReconnectingPad(fake_xbox(self.sdl), self.messages.append)

    def test_detach_reads_absent_until_the_same_controller_attaches_again(self):
        self.sdl.pressed = {0}  # A
        self.assertEqual(self.pad.word(), 0x80000000)
        self.sdl.detach(1)
        self.assertEqual([self.pad.word() for _ in range(3)], [ABSENT_WORD] * 3)
        self.assertTrue(self.pad.absent)
        self.sdl.attach(7, self.PAD_A, "pad A")
        self.assertEqual(self.pad.word(), 0x80000000)
        self.assertFalse(self.pad.absent)
        self.assertEqual(len(self.messages), 2)
        self.assertIn("disconnected", self.messages[0])
        self.assertEqual(self.messages[1], "Controller 1 attached: pad A")

    def test_the_same_controller_wins_over_another(self):
        self.sdl.detach(1)
        self.assertEqual(self.pad.word(), ABSENT_WORD)
        self.sdl.attach(2, self.PAD_B, "pad B")
        self.sdl.attach(3, self.PAD_A, "pad A")
        self.pad.word()
        self.assertEqual(self.pad.xbox.handle, (3,))
        self.assertEqual(self.pad.guid, self.PAD_A.hex())

    def test_any_controller_ends_the_absence(self):
        self.sdl.detach(1)
        self.assertEqual(self.pad.word(), ABSENT_WORD)
        self.sdl.attach(2, self.PAD_B, "pad B")
        self.assertEqual(self.pad.word(), 0)
        self.assertEqual(self.pad.guid, self.PAD_B.hex())
        self.sdl.detach(2)
        self.assertEqual(self.pad.word(), ABSENT_WORD)
        self.sdl.attach(3, self.PAD_A, "pad A")
        self.sdl.attach(4, self.PAD_B, "pad B")
        self.pad.word()
        self.assertEqual(self.pad.xbox.handle, (4,))  # the last controller in use

    def test_poll_of_the_open_menu_keeps_the_controller_without_a_sample(self):
        # A controller that leaves and comes back while the menu is open is port 1's again.
        self.sdl.pressed = {0}
        self.pad.poll()
        self.assertEqual((self.pad.absent, self.messages), (False, []))
        self.sdl.detach(1)
        self.pad.poll()
        self.assertTrue(self.pad.absent)
        self.assertIsNone(self.pad.xbox.handle)
        self.pad.poll()  # still away
        self.sdl.attach(7, self.PAD_A, "pad A")
        self.pad.poll()
        self.assertEqual((self.pad.absent, self.pad.xbox.handle), (False, (7,)))
        self.assertEqual(self.messages[1:], ["Controller 1 attached: pad A"])
        self.assertIn("disconnected", self.messages[0])
        self.assertEqual(self.pad.word(), 0x80000000)  # the next read samples it, with no second open
        self.assertEqual(len(self.messages), 2)

    def test_no_real_pad_word_is_the_absent_word(self):
        # The button bits 0x0040 and 0x0080 are reserved: no mapped input sets them, and live_word refuses them.
        every = set(BUTTONS)
        for axes in ([0] * 6, [32767] * 6, [-32768] * 6):
            buttons, x, y = map_pad(every, axes)
            self.assertEqual(buttons & 0x00C0, 0)
            self.assertNotEqual(live_word(buttons, x, y), ABSENT_WORD)
        for bit in (0x0040, 0x0080):
            with self.assertRaises(ValueError):
                live_word(bit, 0, 0)
        self.assertEqual(live_word(0xFF3F, -1, -1), 0xFF3FFFFF)
